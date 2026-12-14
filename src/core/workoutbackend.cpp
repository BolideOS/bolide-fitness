/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "workoutbackend.h"

#include <QDBusConnectionInterface>
#include <QDBusMessage>
#include <QDBusPendingCall>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusReply>
#include <QDateTime>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>
#include <QTimer>
#include <cmath>

namespace {

const char POWERD_SERVICE[] = "org.bolideos.powerd";
const char POWERD_PATH[] = "/org/bolideos/powerd";
const char POWERD_INTERFACE[] = "org.bolideos.powerd.ProfileManager";
const int DBUS_TIMEOUT_MS = 5000;

} // namespace

bool WorkoutBackend::getAuthoritativeRecentWorkouts(
    int limit, QVariantList &workouts)
{
    QString json;
    const int requestedLimit =
        limit <= 0 ? 500 : qBound(1, limit, 500);
    if (!getRecentWorkoutJson(requestedLimit, json))
        return false;

    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(json.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError)
        return false;
    if (document.isArray()) {
        workouts = document.array().toVariantList();
        return true;
    }
    if (document.isObject()
            && document.object().value(
                QStringLiteral("workouts")).isArray()) {
        workouts = document.object().value(
            QStringLiteral("workouts")).toArray().toVariantList();
        return true;
    }
    return false;
}

bool WorkoutBackend::getAuthoritativeWorkout(
    const QString &sessionId, QVariantMap &reply)
{
    if (sessionId.isEmpty())
        return false;
    QString json;
    if (!getWorkoutJson(sessionId, json))
        return false;
    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(json.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError
            || !document.isObject())
        return false;
    reply = document.object().toVariantMap();
    return true;
}

QVariantMap WorkoutBackend::normalizedWorkout(const QVariantMap &workout)
{
    QVariantMap normalized = workout;
    if (workout.value(QStringLiteral("workout")).canConvert<QVariantMap>())
        normalized = workout.value(QStringLiteral("workout")).toMap();

    const QVariantMap metrics =
        normalized.value(QStringLiteral("metrics")).toMap();
    const auto metric = [&metrics, &normalized](const QString &key,
                                               const QStringList &aliases) {
        QVariant value = normalized.value(key);
        if (!value.isValid()) {
            value = metrics.value(key);
            for (const QString &alias : aliases) {
                if (value.isValid())
                    break;
                value = metrics.value(alias);
            }
            for (const QString &alias : aliases) {
                if (value.isValid())
                    break;
                value = normalized.value(alias);
            }
        }
        return value;
    };

    if (!normalized.contains(QStringLiteral("type")))
        normalized[QStringLiteral("type")] =
            normalized.value(QStringLiteral("workout_type"));
    if (!normalized.contains(QStringLiteral("startTime"))) {
        qint64 startMs = normalized.value(
            QStringLiteral("start_timestamp_ms")).toLongLong();
        if (startMs > 0)
            normalized[QStringLiteral("startTime")] = startMs / 1000;
        else
            normalized[QStringLiteral("startTime")] =
                normalized.value(QStringLiteral("start_time"));
    }
    if (!normalized.contains(QStringLiteral("endTime"))) {
        qint64 endMs = normalized.value(
            QStringLiteral("end_timestamp_ms")).toLongLong();
        if (endMs > 0)
            normalized[QStringLiteral("endTime")] = endMs / 1000;
        else
            normalized[QStringLiteral("endTime")] =
                normalized.value(QStringLiteral("end_time"));
    }
    normalized[QStringLiteral("duration")] = metric(
        QStringLiteral("duration"),
        QStringList() << QStringLiteral("duration_seconds")
                      << QStringLiteral("elapsed_seconds"));
    normalized[QStringLiteral("distance")] = metric(
        QStringLiteral("distance"),
        QStringList() << QStringLiteral("distance_m"));
    normalized[QStringLiteral("elevationGain")] = metric(
        QStringLiteral("elevationGain"),
        QStringList() << QStringLiteral("elevation_gain_m"));
    normalized[QStringLiteral("avgHR")] = metric(
        QStringLiteral("avgHR"),
        QStringList() << QStringLiteral("avg_hr")
                      << QStringLiteral("average_hr")
                      << QStringLiteral("heart_rate"));
    normalized[QStringLiteral("maxHR")] = metric(
        QStringLiteral("maxHR"),
        QStringList() << QStringLiteral("max_hr"));
    normalized[QStringLiteral("calories")] = metric(
        QStringLiteral("calories"), QStringList());
    normalized[QStringLiteral("avgPace")] = metric(
        QStringLiteral("avgPace"),
        QStringList() << QStringLiteral("avg_pace")
                      << QStringLiteral("pace_seconds_per_km"));
    normalized[QStringLiteral("source")] =
        normalized.value(QStringLiteral("source"),
                         QStringLiteral("powerd"));
    if (!normalized.contains(QStringLiteral("legacy_source_id"))) {
        const QVariantMap metadata =
            normalized.value(QStringLiteral("metadata")).toMap();
        const QString legacySourceId =
            metadata.value(
                QStringLiteral("legacy_source_id")).toString();
        if (!legacySourceId.isEmpty())
            normalized[QStringLiteral("legacy_source_id")] =
                legacySourceId;
    }
    normalized[QStringLiteral("authoritative")] =
        normalized.value(QStringLiteral("persistence_authoritative")).toBool();
    return normalized;
}

QString WorkoutBackend::stableWorkoutIdentity(
    const QVariantMap &workout)
{
    QVariantMap normalized = workout;
    if (normalized.value(
            QStringLiteral("workout")).canConvert<QVariantMap>())
        normalized = normalized.value(
            QStringLiteral("workout")).toMap();

    QString legacySourceId =
        normalized.value(
            QStringLiteral("legacy_source_id")).toString();
    if (legacySourceId.isEmpty()) {
        legacySourceId = normalized.value(
            QStringLiteral("metadata")).toMap().value(
                QStringLiteral("legacy_source_id")).toString();
    }
    if (!legacySourceId.isEmpty())
        return QStringLiteral("legacy:")
               + legacySourceId;

    const QString sessionId =
        normalized.value(
            QStringLiteral("session_id")).toString();
    if (!sessionId.isEmpty())
        return QStringLiteral("session:") + sessionId;

    const QVariant id = normalized.value(QStringLiteral("id"));
    if (id.isValid())
        return QStringLiteral("local:") + id.toString();

    return QStringLiteral("workout:%1:%2")
        .arg(normalized.value(
                 QStringLiteral("type"),
                 normalized.value(
                     QStringLiteral("workout_type"))).toString())
        .arg(normalized.value(
                 QStringLiteral("startTime"),
                 normalized.value(
                     QStringLiteral("start_time"))).toLongLong());
}

QVariantList WorkoutBackend::decodedWorkoutSamples(
    const QVariantMap &workoutReply)
{
    const QVariant samplesValue =
        workoutReply.value(QStringLiteral("samples"));
    if (samplesValue.canConvert<QVariantList>())
        return samplesValue.toList();

    const QVariantMap groups = samplesValue.toMap();
    QVariantList result;
    const QVariantList raw =
        groups.value(QStringLiteral("raw")).toList();
    QSet<qint64> rawTimestamps;
    for (const QVariant &value : raw) {
        QVariantMap sample = value.toMap();
        const qint64 timestamp = sample.value(
            QStringLiteral("ts"),
            sample.value(QStringLiteral("timestamp"))).toLongLong();
        rawTimestamps.insert(timestamp);
        const QVariantMap metadata =
            sample.value(QStringLiteral("metadata")).toMap();
        QVariantMap original = metadata;
        if (original.isEmpty())
            original = sample;
        if (!original.contains(QStringLiteral("timestamp")))
            original[QStringLiteral("timestamp")] = timestamp;
        original[QStringLiteral("sample_ts")] = timestamp;
        if (sample.contains(QStringLiteral("quality")))
            original[QStringLiteral("quality")] =
                sample.value(QStringLiteral("quality"));
        if (sample.contains(QStringLiteral("source")))
            original[QStringLiteral("source")] =
                sample.value(QStringLiteral("source"));
        result.append(original);
    }

    for (const QVariant &value :
         groups.value(QStringLiteral("heart_rate")).toList()) {
        QVariantMap sample = value.toMap();
        const qint64 timestamp =
            sample.value(QStringLiteral("ts")).toLongLong();
        if (rawTimestamps.contains(timestamp))
            continue;
        sample[QStringLiteral("timestamp")] = timestamp;
        sample[QStringLiteral("heartRate")] =
            sample.value(QStringLiteral("value"));
        result.append(sample);
    }
    return result;
}

QVariantList WorkoutBackend::decodedGpsSamples(
    const QVariantMap &workoutReply)
{
    QVariantList result;
    for (const QVariant &value :
         decodedWorkoutSamples(workoutReply)) {
        const QVariantMap sample = value.toMap();
        if (sample.contains(QStringLiteral("latitude"))
                || sample.contains(QStringLiteral("lat"))) {
            result.append(sample);
        }
    }
    return result;
}

PowerdWorkoutBackend::PowerdWorkoutBackend(QObject *parent)
    : WorkoutBackend(parent)
    , m_bus(QDBusConnection::systemBus())
    , m_serviceWatcher(QString::fromLatin1(POWERD_SERVICE), m_bus,
                       QDBusServiceWatcher::WatchForRegistration
                           | QDBusServiceWatcher::WatchForUnregistration,
                       this)
    , m_available(false)
    , m_stateUpdatesEnabled(false)
    , m_stateSignalsConnected(false)
{
    connect(&m_serviceWatcher, &QDBusServiceWatcher::serviceRegistered,
            this, &PowerdWorkoutBackend::onServiceRegistered);
    connect(&m_serviceWatcher, &QDBusServiceWatcher::serviceUnregistered,
            this, &PowerdWorkoutBackend::onServiceUnregistered);
    refreshInterface();
}

PowerdWorkoutBackend::~PowerdWorkoutBackend()
{
    disconnectStateSignals();
}

WorkoutBackend::CallResult
PowerdWorkoutBackend::startWorkout(const QString &type,
                                   const QString &policyId)
{
    if (type.isEmpty() || policyId.isEmpty()) {
        m_lastError = QStringLiteral("Workout type and power policy are required");
        return CallResult::result(CallResult::Rejected, m_lastError,
                                  QStringLiteral("profile"));
    }

    CallResult profileResult = setWorkoutProfile(type, policyId);
    if (!profileResult.succeeded())
        return profileResult;

    CallResult result = callBool(
        QStringLiteral("StartWorkout"), QVariantList() << type);
    result.stage = QStringLiteral("start");
    if (result.status == CallResult::Rejected
            && !m_lastError.contains(QStringLiteral("failed"))) {
        result.error =
            QStringLiteral("powerd rejected workout or profile activation");
        m_lastError = result.error;
    }
    return result;
}

WorkoutBackend::CallResult PowerdWorkoutBackend::pauseWorkout()
{
    CallResult result = callBool(QStringLiteral("PauseWorkout"));
    result.stage = QStringLiteral("pause");
    return result;
}

WorkoutBackend::CallResult PowerdWorkoutBackend::resumeWorkout()
{
    CallResult result = callBool(QStringLiteral("ResumeWorkout"));
    result.stage = QStringLiteral("resume");
    return result;
}

WorkoutBackend::CallResult PowerdWorkoutBackend::stopWorkout()
{
    CallResult result = callBool(QStringLiteral("StopWorkout"));
    result.stage = QStringLiteral("stop");
    return result;
}

bool PowerdWorkoutBackend::getWorkoutState(QString &json)
{
    return getString(QStringLiteral("GetWorkoutState"), json);
}

bool PowerdWorkoutBackend::getWorkoutProfiles(QString &json)
{
    return getString(QStringLiteral("GetWorkoutProfiles"), json);
}

WorkoutBackend::CallResult
PowerdWorkoutBackend::setWorkoutProfile(const QString &type,
                                        const QString &profileId)
{
    CallResult result = callBool(
        QStringLiteral("SetWorkoutProfile"),
        QVariantList() << type << profileId);
    result.stage = QStringLiteral("profile");
    if (result.status == CallResult::Rejected) {
        m_lastError = QStringLiteral("powerd could not activate workout policy %1 for %2")
                          .arg(profileId, type);
        result.error = m_lastError;
    }
    return result;
}

bool PowerdWorkoutBackend::getProfiles(QString &json)
{
    return getString(QStringLiteral("GetProfiles"), json);
}

WorkoutBackend::CallResult
PowerdWorkoutBackend::importWorkout(const QString &payloadJson)
{
    QString response;
    CallResult result = callString(
        QStringLiteral("ImportWorkout"), response,
        QVariantList() << payloadJson);
    result.stage = QStringLiteral("import");
    result.response = response;
    return result;
}

bool PowerdWorkoutBackend::getRecentWorkoutJson(int limit, QString &json)
{
    return getString(QStringLiteral("GetRecentWorkouts"), json,
                     QVariantList() << limit);
}

bool PowerdWorkoutBackend::getWorkoutJson(
    const QString &sessionId, QString &json)
{
    return getString(QStringLiteral("GetWorkout"), json,
                     QVariantList() << sessionId);
}

bool PowerdWorkoutBackend::getWorkoutSamplesJson(
    const QString &sessionId, int offset, int limit, QString &json)
{
    return getString(
        QStringLiteral("GetWorkoutSamples"), json,
        QVariantList() << sessionId << qMax(0, offset)
                       << qBound(1, limit, 500));
}

WorkoutBackend::CallResult
PowerdWorkoutBackend::importLegacyHealthBatch(
    const QString &payloadJson)
{
    QString response;
    CallResult result = callString(
        QStringLiteral("ImportLegacyHealthBatch"), response,
        QVariantList() << payloadJson);
    result.stage = QStringLiteral("import_legacy_health");
    result.response = response;
    return result;
}

bool PowerdWorkoutBackend::getImportedHealthRecord(
    const QString &destinationId, QString &json)
{
    return getString(
        QStringLiteral("GetImportedHealthRecord"), json,
        QVariantList() << destinationId);
}

bool PowerdWorkoutBackend::getImportedHealthRecords(
    const QString &kind, int offset, int limit, QString &json)
{
    return getString(
        QStringLiteral("GetImportedHealthRecords"), json,
        QVariantList() << kind << offset << qBound(1, limit, 500));
}

bool PowerdWorkoutBackend::requestImportedHealthRecords(
    quint64 requestId,
    const QString &kind, int offset, int limit)
{
    if (!m_available || kind.isEmpty()) {
        m_lastError = QStringLiteral("powerd health reads are unavailable");
        return false;
    }

    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(POWERD_SERVICE),
        QString::fromLatin1(POWERD_PATH),
        QString::fromLatin1(POWERD_INTERFACE),
        QStringLiteral("GetImportedHealthRecords"));
    message.setArguments(
        QVariantList()
            << kind << qMax(0, offset)
            << qBound(1, limit, 500));
    const QDBusPendingCall pending =
        m_bus.asyncCall(message, DBUS_TIMEOUT_MS);
    auto *watcher = new QDBusPendingCallWatcher(pending, this);
    connect(
        watcher, &QDBusPendingCallWatcher::finished, this,
        [this, requestId](QDBusPendingCallWatcher *replyWatcher) {
            QDBusPendingReply<QString> reply = *replyWatcher;
            if (reply.isError()) {
                m_lastError =
                    QStringLiteral("GetImportedHealthRecords failed: ")
                    + reply.error().message();
                qWarning() << "PowerdWorkoutBackend:"
                           << m_lastError;
                emit importedHealthRecordsReply(
                    requestId, false, QString(), m_lastError);
            } else {
                m_lastError.clear();
                emit importedHealthRecordsReply(
                    requestId, true, reply.value(), QString());
            }
            replyWatcher->deleteLater();
        });
    return true;
}

bool PowerdWorkoutBackend::requestHealthLatest(
    quint64 requestId,
    const QString &metric, int count)
{
    if (!m_available || metric.isEmpty()) {
        m_lastError =
            QStringLiteral(
                "powerd health reads are unavailable");
        return false;
    }

    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(POWERD_SERVICE),
        QString::fromLatin1(POWERD_PATH),
        QString::fromLatin1(POWERD_INTERFACE),
        QStringLiteral("GetHealthLatest"));
    message.setArguments(
        QVariantList()
            << metric
            << qBound(1, count, 100));
    const QDBusPendingCall pending =
        m_bus.asyncCall(message, DBUS_TIMEOUT_MS);
    auto *watcher =
        new QDBusPendingCallWatcher(pending, this);
    connect(
        watcher, &QDBusPendingCallWatcher::finished, this,
        [this, requestId](
            QDBusPendingCallWatcher *replyWatcher) {
            QDBusPendingReply<QString> reply =
                *replyWatcher;
            if (reply.isError()) {
                m_lastError =
                    QStringLiteral(
                        "GetHealthLatest failed: ")
                    + reply.error().message();
                qWarning()
                    << "PowerdWorkoutBackend:"
                    << m_lastError;
                emit healthDataReply(
                    requestId, false,
                    QString(), m_lastError);
            } else {
                m_lastError.clear();
                emit healthDataReply(
                    requestId, true,
                    reply.value(), QString());
            }
            replyWatcher->deleteLater();
        });
    return true;
}

bool PowerdWorkoutBackend::requestHealthAggregated(
    quint64 requestId, const QString &metric,
    qint64 fromMs, qint64 toMs, int bucketMinutes)
{
    if (!m_available || metric.isEmpty() || toMs <= fromMs) {
        m_lastError =
            QStringLiteral(
                "powerd health reads are unavailable");
        return false;
    }

    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(POWERD_SERVICE),
        QString::fromLatin1(POWERD_PATH),
        QString::fromLatin1(POWERD_INTERFACE),
        QStringLiteral("GetHealthDataAggregated"));
    message.setArguments(
        QVariantList()
            << metric
            << fromMs
            << toMs
            << qBound(1, bucketMinutes, 1440));
    const QDBusPendingCall pending =
        m_bus.asyncCall(message, DBUS_TIMEOUT_MS);
    auto *watcher =
        new QDBusPendingCallWatcher(pending, this);
    connect(
        watcher, &QDBusPendingCallWatcher::finished, this,
        [this, requestId](
            QDBusPendingCallWatcher *replyWatcher) {
            QDBusPendingReply<QString> reply =
                *replyWatcher;
            if (reply.isError()) {
                m_lastError =
                    QStringLiteral(
                        "GetHealthDataAggregated failed: ")
                    + reply.error().message();
                qWarning()
                    << "PowerdWorkoutBackend:"
                    << m_lastError;
                emit healthDataReply(
                    requestId, false,
                    QString(), m_lastError);
            } else {
                m_lastError.clear();
                emit healthDataReply(
                    requestId, true,
                    reply.value(), QString());
            }
            replyWatcher->deleteLater();
        });
    return true;
}

bool PowerdWorkoutBackend::requestHealthSummary(quint64 requestId)
{
    if (!m_available) {
        m_lastError =
            QStringLiteral(
                "powerd health summary is unavailable");
        return false;
    }

    QDBusMessage message = QDBusMessage::createMethodCall(
        QString::fromLatin1(POWERD_SERVICE),
        QString::fromLatin1(POWERD_PATH),
        QString::fromLatin1(POWERD_INTERFACE),
        QStringLiteral("GetHealthSummary"));
    const QDBusPendingCall pending =
        m_bus.asyncCall(message, DBUS_TIMEOUT_MS);
    auto *watcher =
        new QDBusPendingCallWatcher(pending, this);
    connect(
        watcher, &QDBusPendingCallWatcher::finished, this,
        [this, requestId](
            QDBusPendingCallWatcher *replyWatcher) {
            QDBusPendingReply<QString> reply =
                *replyWatcher;
            if (reply.isError()) {
                m_lastError =
                    QStringLiteral(
                        "GetHealthSummary failed: ")
                    + reply.error().message();
                qWarning()
                    << "PowerdWorkoutBackend:"
                    << m_lastError;
                emit healthSummaryReply(
                    requestId, false,
                    QString(), m_lastError);
            } else {
                m_lastError.clear();
                emit healthSummaryReply(
                    requestId, true,
                    reply.value(), QString());
            }
            replyWatcher->deleteLater();
        });
    return true;
}

void PowerdWorkoutBackend::setStateUpdatesEnabled(bool enabled)
{
    if (m_stateUpdatesEnabled == enabled)
        return;

    m_stateUpdatesEnabled = enabled;
    if (enabled)
        connectStateSignals();
    else
        disconnectStateSignals();
}

void PowerdWorkoutBackend::onServiceRegistered(const QString &service)
{
    Q_UNUSED(service);
    refreshInterface();
}

void PowerdWorkoutBackend::onServiceUnregistered(const QString &service)
{
    Q_UNUSED(service);
    disconnectStateSignals();
    setAvailable(false, QStringLiteral("powerd service is offline"));
}

void PowerdWorkoutBackend::onWorkoutStateChanged(const QString &json)
{
    if (m_stateUpdatesEnabled)
        emit workoutStateChanged(json);
}

void PowerdWorkoutBackend::onActiveProfileChanged(const QString &id,
                                                  const QString &name)
{
    if (m_stateUpdatesEnabled)
        emit activeProfileChanged(id, name);
}

void PowerdWorkoutBackend::refreshInterface()
{
    disconnectStateSignals();

    if (!m_bus.isConnected()) {
        setAvailable(false, QStringLiteral("system D-Bus is unavailable"));
        return;
    }

    const QDBusReply<bool> registered =
        m_bus.interface()->isServiceRegistered(
            QString::fromLatin1(POWERD_SERVICE));
    if (!registered.isValid() || !registered.value()) {
        const QString error = registered.error().message();
        setAvailable(false, error.isEmpty()
                        ? QStringLiteral("powerd service is unavailable")
                        : error);
        return;
    }

    setAvailable(true);
    if (m_stateUpdatesEnabled)
        connectStateSignals();
}

void PowerdWorkoutBackend::disconnectStateSignals()
{
    if (!m_stateSignalsConnected)
        return;

    m_bus.disconnect(
        QString::fromLatin1(POWERD_SERVICE),
        QString::fromLatin1(POWERD_PATH),
        QString::fromLatin1(POWERD_INTERFACE),
        QStringLiteral("WorkoutStateChanged"),
        this,
        SLOT(onWorkoutStateChanged(QString)));
    m_bus.disconnect(
        QString::fromLatin1(POWERD_SERVICE),
        QString::fromLatin1(POWERD_PATH),
        QString::fromLatin1(POWERD_INTERFACE),
        QStringLiteral("ActiveProfileChanged"),
        this,
        SLOT(onActiveProfileChanged(QString,QString)));
    m_stateSignalsConnected = false;
}

void PowerdWorkoutBackend::connectStateSignals()
{
    if (!m_available || !m_stateUpdatesEnabled || m_stateSignalsConnected)
        return;

    const bool stateConnected = m_bus.connect(
        QString::fromLatin1(POWERD_SERVICE),
        QString::fromLatin1(POWERD_PATH),
        QString::fromLatin1(POWERD_INTERFACE),
        QStringLiteral("WorkoutStateChanged"),
        this,
        SLOT(onWorkoutStateChanged(QString)));
    const bool profileConnected = m_bus.connect(
        QString::fromLatin1(POWERD_SERVICE),
        QString::fromLatin1(POWERD_PATH),
        QString::fromLatin1(POWERD_INTERFACE),
        QStringLiteral("ActiveProfileChanged"),
        this,
        SLOT(onActiveProfileChanged(QString,QString)));

    m_stateSignalsConnected = stateConnected || profileConnected;
    if (!stateConnected)
        qWarning() << "PowerdWorkoutBackend: WorkoutStateChanged subscription failed";
    if (!profileConnected)
        qWarning() << "PowerdWorkoutBackend: ActiveProfileChanged subscription failed";
}

void PowerdWorkoutBackend::setAvailable(bool available, const QString &error)
{
    const bool changed = m_available != available;
    m_available = available;
    m_lastError = available ? QString() : error;
    if (changed)
        emit availabilityChanged(available);
}

WorkoutBackend::CallResult
PowerdWorkoutBackend::callBool(const QString &method,
                               const QVariantList &arguments)
{
    if (!m_available) {
        m_lastError = QStringLiteral("powerd is offline");
        return CallResult::result(
            CallResult::Unavailable, m_lastError, method);
    }

    QDBusMessage request = QDBusMessage::createMethodCall(
        QString::fromLatin1(POWERD_SERVICE),
        QString::fromLatin1(POWERD_PATH),
        QString::fromLatin1(POWERD_INTERFACE),
        method);
    request.setAutoStartService(false);
    request.setArguments(arguments);
    const QDBusMessage reply = m_bus.call(
        request, QDBus::Block, DBUS_TIMEOUT_MS);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        m_lastError = method + QStringLiteral(" failed: ") + reply.errorMessage();
        qWarning() << "PowerdWorkoutBackend:" << m_lastError;
        return CallResult::result(
            CallResult::Ambiguous, m_lastError, method);
    }

    if (reply.arguments().isEmpty()
            || reply.arguments().first().type() != QVariant::Bool
            || !reply.arguments().first().toBool()) {
        m_lastError = method + QStringLiteral(" rejected the request");
        return CallResult::result(
            CallResult::Rejected, m_lastError, method);
    }

    m_lastError.clear();
    return CallResult::result(
        CallResult::Succeeded, QString(), method);
}

WorkoutBackend::CallResult
PowerdWorkoutBackend::callString(const QString &method, QString &result,
                                 const QVariantList &arguments)
{
    if (!m_available) {
        m_lastError = QStringLiteral("powerd is offline");
        return CallResult::result(
            CallResult::Unavailable, m_lastError, method);
    }

    QDBusMessage request = QDBusMessage::createMethodCall(
        QString::fromLatin1(POWERD_SERVICE),
        QString::fromLatin1(POWERD_PATH),
        QString::fromLatin1(POWERD_INTERFACE),
        method);
    request.setAutoStartService(false);
    request.setArguments(arguments);
    const QDBusMessage reply = m_bus.call(
        request, QDBus::Block, DBUS_TIMEOUT_MS);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        m_lastError = method + QStringLiteral(" failed: ") + reply.errorMessage();
        qWarning() << "PowerdWorkoutBackend:" << m_lastError;
        return CallResult::result(
            CallResult::Ambiguous, m_lastError, method);
    }

    if (reply.arguments().isEmpty()
            || reply.arguments().first().type() != QVariant::String) {
        m_lastError = method + QStringLiteral(" returned no string result");
        return CallResult::result(
            CallResult::Ambiguous, m_lastError, method);
    }

    result = reply.arguments().first().toString();
    m_lastError.clear();
    return CallResult::result(
        CallResult::Succeeded, QString(), method);
}

bool PowerdWorkoutBackend::getString(const QString &method, QString &result,
                                     const QVariantList &arguments)
{
    return callString(method, result, arguments).succeeded();
}

SimulatedWorkoutBackend::SimulatedWorkoutBackend(QObject *parent)
    : WorkoutBackend(parent)
    , m_active(false)
    , m_paused(false)
    , m_stateUpdatesEnabled(false)
    , m_sessionStartMs(0)
    , m_elapsedBeforeResumeMs(0)
{
    m_workoutProfiles.insert(QStringLiteral("outdoor_run"),
                             QStringLiteral("balanced"));
    m_workoutProfiles.insert(QStringLiteral("indoor_run"),
                             QStringLiteral("balanced"));
    m_workoutProfiles.insert(QStringLiteral("treadmill"),
                             QStringLiteral("balanced"));
    m_workoutProfiles.insert(QStringLiteral("strength"),
                             QStringLiteral("balanced"));
    m_workoutProfiles.insert(QStringLiteral("yoga"),
                             QStringLiteral("low_power"));
    m_workoutProfiles.insert(QStringLiteral("swimming"),
                             QStringLiteral("balanced"));
    m_workoutProfiles.insert(QStringLiteral("cycling"),
                             QStringLiteral("balanced"));
    m_workoutProfiles.insert(QStringLiteral("hike"),
                             QStringLiteral("low_power"));
    m_workoutProfiles.insert(QStringLiteral("ultra_hike"),
                             QStringLiteral("balanced"));
    m_workoutProfiles.insert(QStringLiteral("outdoor_walk"),
                             QStringLiteral("low_power"));
    m_workoutProfiles.insert(QStringLiteral("other"),
                             QStringLiteral("balanced"));
}

WorkoutBackend::CallResult
SimulatedWorkoutBackend::startWorkout(const QString &type,
                                      const QString &policyId)
{
    if (m_active) {
        m_lastError = QStringLiteral("A simulated workout is already active");
        return CallResult::result(
            CallResult::Rejected, m_lastError, QStringLiteral("start"));
    }
    if (type.isEmpty() || policyId.isEmpty()) {
        m_lastError = QStringLiteral("Workout type and power policy are required");
        return CallResult::result(
            CallResult::Rejected, m_lastError, QStringLiteral("profile"));
    }

    m_workoutType = type;
    m_profileId = policyId;
    m_workoutProfiles.insert(type, policyId);
    m_sessionId = QStringLiteral("sim-")
                  + QString::number(QDateTime::currentMSecsSinceEpoch());
    m_sessionStartMs = QDateTime::currentMSecsSinceEpoch();
    m_elapsedBeforeResumeMs = 0;
    m_active = true;
    m_paused = false;
    m_lastError.clear();
    emitState();
    return CallResult::result(
        CallResult::Succeeded, QString(), QStringLiteral("start"));
}

WorkoutBackend::CallResult SimulatedWorkoutBackend::pauseWorkout()
{
    if (!m_active || m_paused) {
        m_lastError = QStringLiteral("No active simulated workout to pause");
        return CallResult::result(
            CallResult::Rejected, m_lastError, QStringLiteral("pause"));
    }
    m_elapsedBeforeResumeMs = elapsedMilliseconds();
    m_paused = true;
    m_lastError.clear();
    emitState();
    return CallResult::result(
        CallResult::Succeeded, QString(), QStringLiteral("pause"));
}

WorkoutBackend::CallResult SimulatedWorkoutBackend::resumeWorkout()
{
    if (!m_active || !m_paused) {
        m_lastError = QStringLiteral("No paused simulated workout to resume");
        return CallResult::result(
            CallResult::Rejected, m_lastError, QStringLiteral("resume"));
    }
    m_sessionStartMs = QDateTime::currentMSecsSinceEpoch()
                       - m_elapsedBeforeResumeMs;
    m_paused = false;
    m_lastError.clear();
    emitState();
    return CallResult::result(
        CallResult::Succeeded, QString(), QStringLiteral("resume"));
}

WorkoutBackend::CallResult SimulatedWorkoutBackend::stopWorkout()
{
    if (!m_active) {
        m_lastError = QStringLiteral("No active simulated workout to stop");
        return CallResult::result(
            CallResult::Rejected, m_lastError, QStringLiteral("stop"));
    }

    const qint64 elapsedMs = elapsedMilliseconds();
    QJsonObject completed;
    completed[QStringLiteral("id")] = m_sessionId;
    completed[QStringLiteral("session_id")] = m_sessionId;
    completed[QStringLiteral("type")] = m_workoutType;
    completed[QStringLiteral("start_time")] = m_sessionStartMs / 1000;
    completed[QStringLiteral("end_time")] =
        QDateTime::currentSecsSinceEpoch();
    completed[QStringLiteral("duration_seconds")] =
        static_cast<double>(elapsedMs / 1000);
    completed[QStringLiteral("profile_id")] = m_profileId;
    completed[QStringLiteral("source")] = QStringLiteral("simulated");
    m_recentWorkouts.prepend(completed);
    while (m_recentWorkouts.size() > 20)
        m_recentWorkouts.removeLast();

    m_active = false;
    m_paused = false;
    m_lastError.clear();
    emitState();
    return CallResult::result(
        CallResult::Succeeded, QString(), QStringLiteral("stop"));
}

bool SimulatedWorkoutBackend::getWorkoutState(QString &json)
{
    json = buildStateJson();
    m_lastError.clear();
    return true;
}

bool SimulatedWorkoutBackend::getWorkoutProfiles(QString &json)
{
    QJsonObject result;
    for (auto it = m_workoutProfiles.constBegin();
         it != m_workoutProfiles.constEnd(); ++it) {
        result[it.key()] = it.value();
    }
    json = QString::fromUtf8(
        QJsonDocument(result).toJson(QJsonDocument::Compact));
    return true;
}

WorkoutBackend::CallResult
SimulatedWorkoutBackend::setWorkoutProfile(const QString &type,
                                           const QString &profileId)
{
    if (type.isEmpty() || profileId.isEmpty()) {
        m_lastError = QStringLiteral("Workout type and power policy are required");
        return CallResult::result(
            CallResult::Rejected, m_lastError, QStringLiteral("profile"));
    }
    m_workoutProfiles.insert(type, profileId);
    m_lastError.clear();
    return CallResult::result(
        CallResult::Succeeded, QString(), QStringLiteral("profile"));
}

bool SimulatedWorkoutBackend::getProfiles(QString &json)
{
    QJsonArray profiles;
    const QStringList ids = {
        QStringLiteral("low_power"),
        QStringLiteral("balanced"),
        QStringLiteral("high_perf"),
        QStringLiteral("ultra")
    };
    const QStringList names = {
        QStringLiteral("Low power"),
        QStringLiteral("Balanced"),
        QStringLiteral("High performance"),
        QStringLiteral("Ultra")
    };
    for (int i = 0; i < ids.size(); ++i) {
        QJsonObject profile;
        profile[QStringLiteral("id")] = ids.at(i);
        profile[QStringLiteral("name")] = names.at(i);
        profiles.append(profile);
    }
    json = QString::fromUtf8(
        QJsonDocument(profiles).toJson(QJsonDocument::Compact));
    return true;
}

WorkoutBackend::CallResult
SimulatedWorkoutBackend::importWorkout(const QString &payloadJson)
{
    Q_UNUSED(payloadJson);
    m_lastError =
        QStringLiteral("Simulation is not an authoritative workout importer");
    return CallResult::result(
        CallResult::Unavailable, m_lastError, QStringLiteral("import"));
}

bool SimulatedWorkoutBackend::getRecentWorkoutJson(
    int limit, QString &json)
{
    QJsonArray result;
    const int count = qMin(limit, m_recentWorkouts.size());
    for (int i = 0; i < count; ++i)
        result.append(m_recentWorkouts.at(i));
    json = QString::fromUtf8(
        QJsonDocument(result).toJson(QJsonDocument::Compact));
    return true;
}

bool SimulatedWorkoutBackend::getWorkoutJson(
    const QString &sessionId, QString &json)
{
    QJsonObject reply;
    for (const QJsonValue &value : m_recentWorkouts) {
        if (!value.isObject())
            continue;
        const QJsonObject workout = value.toObject();
        if (workout.value(QStringLiteral("session_id")).toString()
                != sessionId) {
            continue;
        }
        reply[QStringLiteral("found")] = true;
        reply[QStringLiteral("workout")] = workout;
        reply[QStringLiteral("samples")] = workout.value(
            QStringLiteral("samples"));
        reply[QStringLiteral("truncated")] = false;
        reply[QStringLiteral("max_results")] = 0;
        json = QString::fromUtf8(
            QJsonDocument(reply).toJson(QJsonDocument::Compact));
        return true;
    }
    reply[QStringLiteral("found")] = false;
    reply[QStringLiteral("workout")] = QJsonObject();
    reply[QStringLiteral("samples")] = QJsonArray();
    reply[QStringLiteral("truncated")] = false;
    reply[QStringLiteral("max_results")] = 0;
    json = QString::fromUtf8(
        QJsonDocument(reply).toJson(QJsonDocument::Compact));
    return true;
}

bool SimulatedWorkoutBackend::getWorkoutSamplesJson(
    const QString &sessionId, int offset, int limit, QString &json)
{
    QJsonObject reply;
    reply[QStringLiteral("found")] = false;
    reply[QStringLiteral("session_id")] = sessionId;
    reply[QStringLiteral("offset")] = qMax(0, offset);
    reply[QStringLiteral("limit")] = qBound(1, limit, 500);
    reply[QStringLiteral("next_offset")] = qMax(0, offset);
    reply[QStringLiteral("samples")] = QJsonArray();
    reply[QStringLiteral("truncated")] = false;
    reply[QStringLiteral("retryable")] = false;
    reply[QStringLiteral("simulated")] = true;
    json = QString::fromUtf8(
        QJsonDocument(reply).toJson(QJsonDocument::Compact));
    m_lastError.clear();
    return true;
}

WorkoutBackend::CallResult
SimulatedWorkoutBackend::importLegacyHealthBatch(
    const QString &payloadJson)
{
    Q_UNUSED(payloadJson);
    m_lastError =
        QStringLiteral("Simulation does not persist health data");
    return CallResult::result(
        CallResult::Unavailable, m_lastError,
        QStringLiteral("import_legacy_health"));
}

bool SimulatedWorkoutBackend::getImportedHealthRecord(
    const QString &destinationId, QString &json)
{
    QJsonObject reply;
    reply[QStringLiteral("found")] = false;
    reply[QStringLiteral("destination_id")] = destinationId;
    reply[QStringLiteral("simulated")] = true;
    reply[QStringLiteral("retryable")] = false;
    json = QString::fromUtf8(
        QJsonDocument(reply).toJson(QJsonDocument::Compact));
    m_lastError.clear();
    return true;
}

bool SimulatedWorkoutBackend::getImportedHealthRecords(
    const QString &kind, int offset, int limit, QString &json)
{
    QJsonObject reply;
    reply[QStringLiteral("found")] = true;
    reply[QStringLiteral("kind")] = kind;
    reply[QStringLiteral("offset")] = qMax(0, offset);
    reply[QStringLiteral("limit")] = qBound(1, limit, 500);
    reply[QStringLiteral("records")] = QJsonArray();
    reply[QStringLiteral("next_offset")] = qMax(0, offset);
    reply[QStringLiteral("truncated")] = false;
    reply[QStringLiteral("simulated")] = true;
    reply[QStringLiteral("retryable")] = false;
    json = QString::fromUtf8(
        QJsonDocument(reply).toJson(QJsonDocument::Compact));
    m_lastError.clear();
    return true;
}

bool SimulatedWorkoutBackend::requestHealthLatest(
    quint64 requestId,
    const QString &metric, int count)
{
    Q_UNUSED(metric);
    Q_UNUSED(count);
    QTimer::singleShot(
        0, this, [this, requestId]() {
            emit healthDataReply(
                requestId, true,
                QStringLiteral("[]"), QString());
        });
    return true;
}

bool SimulatedWorkoutBackend::requestHealthAggregated(
    quint64 requestId, const QString &metric,
    qint64 fromMs, qint64 toMs, int bucketMinutes)
{
    Q_UNUSED(metric);
    Q_UNUSED(fromMs);
    Q_UNUSED(toMs);
    Q_UNUSED(bucketMinutes);
    QTimer::singleShot(
        0, this, [this, requestId]() {
            emit healthDataReply(
                requestId, true,
                QStringLiteral("[]"), QString());
        });
    return true;
}

bool SimulatedWorkoutBackend::requestHealthSummary(quint64 requestId)
{
    QJsonObject steps{
        {QStringLiteral("available"), true},
        {QStringLiteral("total"), 8240},
        {QStringLiteral("sample_count"), 48},
        {QStringLiteral("latest_ts_ms"),
         static_cast<double>(
             QDateTime::currentMSecsSinceEpoch())}};
    QJsonObject heartRate{
        {QStringLiteral("available"), true},
        {QStringLiteral("bpm"), 68},
        {QStringLiteral("quality"), 0},
        {QStringLiteral("source"), QStringLiteral("simulation")},
        {QStringLiteral("ts_ms"),
         static_cast<double>(
             QDateTime::currentMSecsSinceEpoch())}};
    QJsonObject activity{
        {QStringLiteral("available"), true},
        {QStringLiteral("recent_steps"), 420},
        {QStringLiteral("state"), QStringLiteral("active")},
        {QStringLiteral("confidence"), 0.9},
        {QStringLiteral("window_ms"), 600000}};
    QJsonObject sleep{
        {QStringLiteral("available"), true},
        {QStringLiteral("duration_minutes"), 453},
        {QStringLiteral("deep_minutes"), 84},
        {QStringLiteral("light_minutes"), 238},
        {QStringLiteral("rem_minutes"), 112},
        {QStringLiteral("awake_minutes"), 19},
        {QStringLiteral("quality_score"), 84.0}};
    QJsonObject summary{
        {QStringLiteral("version"), 1},
        {QStringLiteral("available"), true},
        {QStringLiteral("generated_at_ms"),
         static_cast<double>(
             QDateTime::currentMSecsSinceEpoch())},
        {QStringLiteral("day"),
         QDate::currentDate().toString(Qt::ISODate)},
        {QStringLiteral("steps"), steps},
        {QStringLiteral("heart_rate"), heartRate},
        {QStringLiteral("activity"), activity},
        {QStringLiteral("sleep"), sleep}};
    const QString json = QString::fromUtf8(
        QJsonDocument(summary).toJson(QJsonDocument::Compact));
    QTimer::singleShot(
        0, this, [this, requestId, json]() {
            emit healthSummaryReply(
                requestId, true, json, QString());
        });
    return true;
}

void SimulatedWorkoutBackend::setStateUpdatesEnabled(bool enabled)
{
    m_stateUpdatesEnabled = enabled;
}

qint64 SimulatedWorkoutBackend::elapsedMilliseconds() const
{
    if (!m_active)
        return 0;
    if (m_paused)
        return m_elapsedBeforeResumeMs;
    return qMax<qint64>(
        0, QDateTime::currentMSecsSinceEpoch() - m_sessionStartMs);
}

QString SimulatedWorkoutBackend::buildStateJson() const
{
    const qint64 elapsedMs = elapsedMilliseconds();
    const qint64 elapsedSeconds = elapsedMs / 1000;
    QJsonObject state;
    state[QStringLiteral("active")] = m_active;
    state[QStringLiteral("paused")] = m_paused;
    state[QStringLiteral("status")] = m_active
        ? (m_paused ? QStringLiteral("paused") : QStringLiteral("active"))
        : QStringLiteral("idle");
    state[QStringLiteral("session_id")] = m_sessionId;
    state[QStringLiteral("workout_type")] = m_workoutType;
    state[QStringLiteral("profile_id")] = m_profileId;
    state[QStringLiteral("elapsed_seconds")] =
        static_cast<double>(elapsedSeconds);
    state[QStringLiteral("source")] = QStringLiteral("simulated");
    state[QStringLiteral("simulated")] = true;
    state[QStringLiteral("persistence_authoritative")] = false;

    QJsonObject metrics;
    if (m_active) {
        metrics[QStringLiteral("heart_rate")] =
            118.0 + 10.0 * std::sin(static_cast<double>(elapsedSeconds) / 17.0);
        metrics[QStringLiteral("distance_m")] =
            static_cast<double>(elapsedSeconds) * 1.6;
        metrics[QStringLiteral("elevation_gain_m")] =
            static_cast<double>(elapsedSeconds) * 0.03;
        metrics[QStringLiteral("altitude_m")] =
            35.0 + 4.0 * std::sin(static_cast<double>(elapsedSeconds) / 31.0);
        metrics[QStringLiteral("calories")] =
            static_cast<double>(elapsedSeconds) / 7.0;
        metrics[QStringLiteral("steps")] =
            static_cast<double>(elapsedSeconds) * 1.7;
        metrics[QStringLiteral("current_pace")] = 375.0;
        metrics[QStringLiteral("speed_mps")] = 2.67;
        metrics[QStringLiteral("latitude")] =
            48.8566 + std::sin(static_cast<double>(elapsedSeconds) / 900.0) * 0.001;
        metrics[QStringLiteral("longitude")] =
            2.3522 + std::cos(static_cast<double>(elapsedSeconds) / 900.0) * 0.001;
    } else {
        metrics[QStringLiteral("heart_rate")] = 0;
        metrics[QStringLiteral("distance_m")] = 0;
        metrics[QStringLiteral("elevation_gain_m")] = 0;
        metrics[QStringLiteral("altitude_m")] = 0;
        metrics[QStringLiteral("calories")] = 0;
        metrics[QStringLiteral("steps")] = 0;
        metrics[QStringLiteral("current_pace")] = 0;
        metrics[QStringLiteral("speed_mps")] = 0;
        metrics[QStringLiteral("latitude")] = 0;
        metrics[QStringLiteral("longitude")] = 0;
    }
    state[QStringLiteral("metrics")] = metrics;

    QJsonArray hrHistory;
    if (m_active) {
        const qint64 start = qMax<qint64>(0, elapsedSeconds - 295);
        for (qint64 second = start; second <= elapsedSeconds; second += 5) {
            QJsonObject sample;
            sample[QStringLiteral("timestamp")] =
                static_cast<double>(m_sessionStartMs + second * 1000);
            sample[QStringLiteral("bpm")] =
                118 + static_cast<int>(10.0 * std::sin(
                    static_cast<double>(second) / 17.0));
            hrHistory.append(sample);
        }
    }
    state[QStringLiteral("hr_history")] = hrHistory;
    state[QStringLiteral("recent_workouts")] = m_recentWorkouts;
    return QString::fromUtf8(
        QJsonDocument(state).toJson(QJsonDocument::Compact));
}

void SimulatedWorkoutBackend::emitState()
{
    if (m_stateUpdatesEnabled)
        emit workoutStateChanged(buildStateJson());
}
