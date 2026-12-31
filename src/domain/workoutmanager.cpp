/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "workoutmanager.h"
#include "../core/database.h"
#include "../core/healthrecordmanager.h"
#include "../core/pluginregistry.h"
#include "../core/workoutbackend.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonValue>
#include <QQmlEngine>
#include <QSet>
#include <QtGlobal>
#include <algorithm>
#include <mgconfitem.h>

namespace {

const QString GLANCE_PREFIX =
    QStringLiteral("/org/bolideos/glance/bolide-fitness");
const int STATE_POLL_INTERVAL_MS = 5000;
const int ACTIVE_POLL_INTERVAL_MS = 2000;
const int CLOCK_INTERVAL_MS = 1000;

QJsonObject metricsObject(const QJsonObject &state)
{
    QJsonValue metrics = state.value(QStringLiteral("metrics"));
    return metrics.isObject() ? metrics.toObject() : QJsonObject();
}

QJsonValue stateValue(const QJsonObject &state, const QString &key)
{
    const QJsonValue direct = state.value(key);
    if (!direct.isUndefined())
        return direct;

    const QJsonObject metrics = metricsObject(state);
    return metrics.value(key);
}

template <typename T>
void updateAndEmit(T &target, const T &value, WorkoutManager *receiver,
                   void (WorkoutManager::*signal)())
{
    if (target == value)
        return;
    target = value;
    emit (receiver->*signal)();
}

QString canonicalStateType(const QJsonObject &state)
{
    const QString workoutType = state.value(QStringLiteral("workout_type"))
                                    .toString();
    return workoutType.isEmpty()
        ? state.value(QStringLiteral("type")).toString()
        : workoutType;
}

qint64 workoutTimestampSeconds(
    const QVariantMap &workout,
    const QString &normalizedKey,
    const QString &legacyKey,
    const QString &millisecondKey)
{
    QVariant timestamp = workout.value(normalizedKey);
    if (!timestamp.isValid() || timestamp.toLongLong() <= 0)
        timestamp = workout.value(legacyKey);
    if ((!timestamp.isValid() || timestamp.toLongLong() <= 0)
            && workout.value(
                millisecondKey).toLongLong()
                    > 0) {
        timestamp = workout.value(millisecondKey);
    }

    qint64 value = timestamp.toLongLong();
    if (value > 10000000000LL)
        value /= 1000;
    return value;
}

qint64 workoutStartSeconds(const QVariantMap &workout)
{
    return workoutTimestampSeconds(
        workout,
        QStringLiteral("startTime"),
        QStringLiteral("start_time"),
        QStringLiteral("start_timestamp_ms"));
}

QVariantMap normalizedHistoryWorkout(const QVariantMap &workout)
{
    QVariantMap normalized =
        WorkoutBackend::normalizedWorkout(workout);
    const qint64 start =
        workoutStartSeconds(normalized);
    if (start > 0)
        normalized[QStringLiteral("startTime")] = start;
    const qint64 end = workoutTimestampSeconds(
        normalized,
        QStringLiteral("endTime"),
        QStringLiteral("end_time"),
        QStringLiteral("end_timestamp_ms"));
    if (end > 0)
        normalized[QStringLiteral("endTime")] = end;
    return normalized;
}

QVariantList mergeRecentWorkouts(const QVariantList &powerdHistory,
                                 const QVariantList &legacyHistory)
{
    QVariantList merged;
    QSet<QString> identities;
    for (const QVariant &item : powerdHistory) {
        const QVariantMap workout =
            normalizedHistoryWorkout(item.toMap());
        if (workout.isEmpty())
            continue;
        const QString identity =
            WorkoutBackend::stableWorkoutIdentity(workout);
        if (identities.contains(identity))
            continue;
        identities.insert(identity);
        merged.append(workout);
    }

    for (const QVariant &item : legacyHistory) {
        const QVariantMap candidate =
            normalizedHistoryWorkout(item.toMap());
        const QString identity =
            WorkoutBackend::stableWorkoutIdentity(candidate);
        if (identities.contains(identity))
            continue;
        identities.insert(identity);
        merged.append(candidate);
    }

    std::sort(merged.begin(), merged.end(), [](const QVariant &a,
                                               const QVariant &b) {
        const QVariantMap left = a.toMap();
        const QVariantMap right = b.toMap();
        const qint64 leftTime = workoutStartSeconds(left);
        const qint64 rightTime = workoutStartSeconds(right);
        return leftTime > rightTime;
    });

    while (merged.size() > 20)
        merged.removeLast();
    return merged;
}

} // namespace

WorkoutManager *WorkoutManager::s_instance = nullptr;

QObject *WorkoutManager::qmlInstance(QQmlEngine *engine, QJSEngine *scriptEngine)
{
    Q_UNUSED(engine);
    Q_UNUSED(scriptEngine);
    return instance();
}

WorkoutManager *WorkoutManager::instance()
{
    if (!s_instance)
        s_instance = new WorkoutManager();
    return s_instance;
}

WorkoutManager::WorkoutManager(QObject *parent)
    : QObject(parent)
    , m_backend(nullptr)
    , m_database(nullptr)
    , m_healthRecords(nullptr)
    , m_pluginRegistry(nullptr)
    , m_statePollTimer(new QTimer(this))
    , m_clockTimer(new QTimer(this))
    , m_elapsedReadMs(0)
    , m_displayVisible(false)
    , m_profileDataReady(false)
    , m_recentWorkoutsDirty(true)
    , m_operationInProgress(false)
    , m_reconciling(false)
    , m_mutationOffline(false)
    , m_pendingMutation(NoPendingMutation)
    , m_lastReconciliationSucceeded(false)
    , m_active(false)
    , m_paused(false)
    , m_starting(false)
    , m_gpsState(QStringLiteral("off"))
    , m_persistenceAuthoritative(false)
    , m_elapsedSeconds(0)
    , m_heartRate(0)
    , m_distance(0.0)
    , m_elevationGain(0.0)
    , m_currentAltitude(0.0f)
    , m_calories(0)
    , m_steps(0)
    , m_latitude(0.0)
    , m_longitude(0.0)
    , m_currentPace(0.0f)
    , m_currentSpeed(0.0f)
{
    m_statePollTimer->setInterval(STATE_POLL_INTERVAL_MS);
    m_statePollTimer->setSingleShot(false);
    connect(m_statePollTimer, &QTimer::timeout,
            this, &WorkoutManager::onStatePoll);
    m_clockTimer->setInterval(CLOCK_INTERVAL_MS);
    connect(m_clockTimer, &QTimer::timeout,
            this, &WorkoutManager::onClockTick);

    m_glanceTitle = new MGConfItem(
        GLANCE_PREFIX + QStringLiteral("/title"), this);
    m_glanceValue = new MGConfItem(
        GLANCE_PREFIX + QStringLiteral("/value"), this);
    m_glanceSubtitle = new MGConfItem(
        GLANCE_PREFIX + QStringLiteral("/subtitle"), this);
    m_glanceGraph = new MGConfItem(
        GLANCE_PREFIX + QStringLiteral("/graph"), this);
    m_glanceColors = new MGConfItem(
        GLANCE_PREFIX + QStringLiteral("/colors"), this);
    m_glanceTimestamp = new MGConfItem(
        GLANCE_PREFIX + QStringLiteral("/timestamp"), this);
    publishGlance();
}

void WorkoutManager::setWorkoutBackend(WorkoutBackend *backend)
{
    if (m_backend == backend)
        return;

    if (m_backend) {
        disconnect(m_backend, nullptr, this, nullptr);
        m_backend->setStateUpdatesEnabled(false);
    }

    m_backend = backend;
    m_workoutProfiles.clear();
    m_availableProfiles.clear();
    m_profileDataReady = false;
    emit profileDataChanged();
    if (m_backend) {
        connect(m_backend, &WorkoutBackend::availabilityChanged,
                this, &WorkoutManager::onBackendAvailabilityChanged);
        connect(m_backend, &WorkoutBackend::workoutStateChanged,
                this, &WorkoutManager::onWorkoutStateChanged);
        connect(m_backend, &WorkoutBackend::activeProfileChanged,
                this, &WorkoutManager::onPowerdActiveProfileChanged);
    }

    emit backendAvailabilityChanged();
    emit backendModeChanged();
    emit canMutateChanged();
    updatePolling();

    if (m_backend)
        refreshWorkoutState();
}

void WorkoutManager::setDatabase(Database *database)
{
    m_database = database;
    m_recentWorkoutsDirty = true;
    emit recentWorkoutsChanged();
}

void WorkoutManager::setHealthRecordManager(
    HealthRecordManager *manager)
{
    m_healthRecords = manager;
}

void WorkoutManager::setPluginRegistry(PluginRegistry *registry)
{
    m_pluginRegistry = registry;
    m_recentWorkoutsDirty = true;
    emit workoutTypesChanged();
    emit recentWorkoutsChanged();
}

QString WorkoutManager::workoutName() const
{
    if (!m_pluginRegistry)
        return m_workoutType;
    const QVariantMap type = m_pluginRegistry->workoutType(m_workoutType);
    return type.value(QStringLiteral("name"), m_workoutType).toString();
}

QString WorkoutManager::workoutIcon() const
{
    if (!m_pluginRegistry)
        return QStringLiteral("ios-run");
    const QVariantMap type = m_pluginRegistry->workoutType(m_workoutType);
    return type.value(QStringLiteral("icon"),
                      QStringLiteral("ios-run")).toString();
}

bool WorkoutManager::backendAvailable() const
{
    return m_backend && m_backend->isAvailable();
}

bool WorkoutManager::powerdAvailable() const
{
    return backendAvailable() && !simulated() && !m_mutationOffline;
}

bool WorkoutManager::canMutate() const
{
    return backendAvailable() && !m_reconciling && !m_mutationOffline;
}

bool WorkoutManager::simulated() const
{
    return m_backend && m_backend->isSimulated();
}

QVariantList WorkoutManager::workoutTypes() const
{
    return m_pluginRegistry ? m_pluginRegistry->workoutTypes()
                            : QVariantList();
}

QVariantList WorkoutManager::recentWorkouts() const
{
    if (!m_recentWorkoutsDirty)
        return m_recentWorkoutsCache;

    const QVariantList legacy = m_database
        ? m_database->recentWorkouts(20)
        : QVariantList();
    QVariantList result;
    for (const QVariant &entry :
         mergeRecentWorkouts(m_powerdHistory, legacy)) {
        QVariantMap workout = entry.toMap();
        QString type = workout.value(QStringLiteral("type")).toString();
        if (type.isEmpty())
            type = workout.value(QStringLiteral("workout_type")).toString();
        workout[QStringLiteral("type")] = type;
        if (!workout.contains(QStringLiteral("name"))) {
            const QVariantMap definition =
                m_pluginRegistry ? m_pluginRegistry->workoutType(type)
                                 : QVariantMap();
            workout[QStringLiteral("name")] =
                definition.value(QStringLiteral("name"), type).toString();
        }
        const QVariant duration =
            workout.value(QStringLiteral("duration"));
        if (!duration.isValid()
                || duration.type() != QVariant::String) {
            int seconds = duration.toInt();
            if (seconds <= 0)
                seconds =
                    workout.value(
                        QStringLiteral(
                            "duration_seconds")).toInt();
            if (seconds <= 0)
                seconds =
                    workout.value(
                        QStringLiteral(
                            "elapsed_seconds")).toInt();
            workout[QStringLiteral("duration")] =
                QStringLiteral("%1:%2")
                    .arg(seconds / 60)
                    .arg(seconds % 60, 2, 10, QLatin1Char('0'));
        }
        result.append(workout);
    }
    m_recentWorkoutsCache = result;
    m_recentWorkoutsDirty = false;
    return result;
}

bool WorkoutManager::startWorkout(const QString &type)
{
    setLastError(QString());
    if (m_reconciling) {
        setLastError(QStringLiteral(
            "Cannot start workout until powerd state reconciliation completes"));
        return false;
    }
    if (m_mutationOffline) {
        setLastError(QStringLiteral(
            "Cannot start workout while powerd mutation transport is offline"));
        return false;
    }
    if (!ensureBackend(QStringLiteral("start workout")))
        return false;
    if (m_active) {
        setLastError(QStringLiteral("A workout is already active"));
        return false;
    }
    if (m_pluginRegistry && !m_pluginRegistry->hasWorkoutType(type)) {
        setLastError(QStringLiteral("Unknown workout type: ") + type);
        return false;
    }

    const QString policyId =
        resolveProfileForWorkout(type, true);
    if (policyId.isEmpty()) {
        setLastError(QStringLiteral("No power policy is mapped for %1").arg(type));
        return false;
    }

    m_operationInProgress = true;
    const WorkoutBackend::CallResult result =
        m_backend->startWorkout(type, policyId);
    m_operationInProgress = false;
    if (!result.succeeded())
        return handleMutationResult(
            result,
            result.stage == QStringLiteral("profile")
                ? PendingProfileForStart
                : PendingStart,
            type, policyId);

    applyAcknowledgedStart(type, policyId);
    setMutationOffline(false);
    setOperationState(QStringLiteral("started"));
    refreshWorkoutState();
    return true;
}

bool WorkoutManager::pauseWorkout()
{
    setLastError(QString());
    if (m_reconciling) {
        setLastError(QStringLiteral(
            "Cannot pause workout until powerd state reconciliation completes"));
        return false;
    }
    if (m_mutationOffline) {
        setLastError(QStringLiteral(
            "Cannot pause workout while powerd mutation transport is offline"));
        return false;
    }
    if (!ensureBackend(QStringLiteral("pause workout")))
        return false;
    if (!m_active || m_paused) {
        setLastError(QStringLiteral("No running workout can be paused"));
        return false;
    }
    m_operationInProgress = true;
    const WorkoutBackend::CallResult result =
        m_backend->pauseWorkout();
    m_operationInProgress = false;
    if (!result.succeeded())
        return handleMutationResult(
            result, PendingPause, m_workoutType, m_activeProfileId);

    applyAcknowledgedPause();
    setMutationOffline(false);
    setOperationState(QStringLiteral("paused"));
    refreshWorkoutState();
    return true;
}

bool WorkoutManager::resumeWorkout()
{
    setLastError(QString());
    if (m_reconciling) {
        setLastError(QStringLiteral(
            "Cannot resume workout until powerd state reconciliation completes"));
        return false;
    }
    if (m_mutationOffline) {
        setLastError(QStringLiteral(
            "Cannot resume workout while powerd mutation transport is offline"));
        return false;
    }
    if (!ensureBackend(QStringLiteral("resume workout")))
        return false;
    if (!m_active || !m_paused) {
        setLastError(QStringLiteral("No paused workout can be resumed"));
        return false;
    }
    m_operationInProgress = true;
    const WorkoutBackend::CallResult result =
        m_backend->resumeWorkout();
    m_operationInProgress = false;
    if (!result.succeeded())
        return handleMutationResult(
            result, PendingResume, m_workoutType, m_activeProfileId);

    applyAcknowledgedResume();
    setMutationOffline(false);
    setOperationState(QStringLiteral("resumed"));
    refreshWorkoutState();
    return true;
}

bool WorkoutManager::stopWorkout()
{
    setLastError(QString());
    if (m_reconciling) {
        setLastError(QStringLiteral(
            "Cannot stop workout until powerd state reconciliation completes"));
        return false;
    }
    if (m_mutationOffline) {
        setLastError(QStringLiteral(
            "Cannot stop workout while powerd mutation transport is offline"));
        return false;
    }
    if (!ensureBackend(QStringLiteral("stop workout")))
        return false;
    if (!m_active) {
        setLastError(QStringLiteral("No workout is active"));
        return false;
    }

    const QString completionCandidate = m_sessionId;
    m_operationInProgress = true;
    const WorkoutBackend::CallResult result =
        m_backend->stopWorkout();
    m_operationInProgress = false;
    if (!result.succeeded()) {
        if (result.ambiguous() && !completionCandidate.isEmpty())
            m_completionCandidateSession = completionCandidate;
        return handleMutationResult(
            result, PendingStop, m_workoutType, m_activeProfileId);
    }

    if (!completionCandidate.isEmpty())
        m_completionCandidateSession = completionCandidate;
    applyAcknowledgedStop();
    setMutationOffline(false);
    setOperationState(QStringLiteral("stopped"));
    refreshWorkoutState();
    return true;
}

bool WorkoutManager::refreshWorkoutState(bool liveOnly)
{
    if (!ensureBackend(QStringLiteral("read workout state")))
        return false;

    QString json;
    if (!(liveOnly ? m_backend->getLiveWorkoutState(json)
                   : m_backend->getWorkoutState(json))) {
        if (m_pendingMutation != NoPendingMutation) {
            setMutationOffline(true);
            setOperationState(QStringLiteral("reconciling_offline"));
        } else {
            setMutationOffline(true);
        }
        setLastError(m_backend->lastError().isEmpty()
            ? QStringLiteral("powerd did not return workout state")
            : m_backend->lastError());
        return false;
    }
    return applyWorkoutStateJson(json);
}

void WorkoutManager::setDisplayVisible(bool visible)
{
    if (m_displayVisible == visible)
        return;
    m_displayVisible = visible;
    emit displayVisibleChanged();
    updatePolling();
    if (visible)
        refreshWorkoutState();
}

QString WorkoutManager::profileForWorkout(const QString &workoutType)
{
    return m_workoutProfiles.value(workoutType);
}

QString WorkoutManager::resolveProfileForWorkout(
    const QString &workoutType, bool refreshIfNeeded)
{
    if (m_profileDataReady)
        return m_workoutProfiles.value(workoutType);
    if (!refreshIfNeeded || !refreshProfileData())
        return QString();
    return m_workoutProfiles.value(workoutType);
}

bool WorkoutManager::parseWorkoutProfiles(
    const QString &json, QMap<QString, QString> &profiles) const
{
    profiles.clear();
    QJsonParseError error;
    const QJsonDocument document =
        QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError
            || !document.isObject())
        return false;
    const QJsonObject object = document.object();
    for (auto it = object.constBegin();
         it != object.constEnd(); ++it) {
        profiles.insert(it.key(), it.value().toString());
    }
    return true;
}

bool WorkoutManager::parseAvailableProfiles(
    const QString &json, QVariantList &profiles) const
{
    profiles.clear();
    QJsonParseError error;
    const QJsonDocument document =
        QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError
            || !document.isArray())
        return false;
    for (const QJsonValue &value : document.array()) {
        if (!value.isObject())
            continue;
        const QJsonObject profile = value.toObject();
        QVariantMap item;
        item[QStringLiteral("id")] =
            profile.value(QStringLiteral("id")).toString();
        item[QStringLiteral("name")] =
            profile.value(QStringLiteral("name")).toString();
        item[QStringLiteral("icon")] =
            profile.value(QStringLiteral("icon")).toString();
        item[QStringLiteral("color")] =
            profile.value(QStringLiteral("color")).toString();
        QJsonValue description =
            profile.value(QStringLiteral("description"));
        if (!description.isString())
            description =
                profile.value(QStringLiteral("desc"));
        item[QStringLiteral("desc")] =
            description.toString();
        item[QStringLiteral("heart_rate")] =
            profile.value(QStringLiteral("heart_rate_ms")).toInt() > 0;
        item[QStringLiteral("gps")] =
            profile.value(QStringLiteral("gps_ms")).toInt() > 0;
        if (!item.value(QStringLiteral("id")).toString().isEmpty())
            profiles.append(item);
    }
    return true;
}

bool WorkoutManager::refreshProfileData()
{
    if (!m_backend || !m_backend->isAvailable())
        return false;

    QString mappingsJson;
    QString profilesJson;
    if (!m_backend->getWorkoutProfiles(mappingsJson)
            || !m_backend->getProfiles(profilesJson))
        return false;

    QMap<QString, QString> mappings;
    QVariantList profiles;
    if (!parseWorkoutProfiles(mappingsJson, mappings)
            || !parseAvailableProfiles(profilesJson, profiles))
        return false;

    const bool changed =
        m_workoutProfiles != mappings
        || m_availableProfiles != profiles
        || !m_profileDataReady;
    m_workoutProfiles = mappings;
    m_availableProfiles = profiles;
    m_profileDataReady = true;
    if (changed)
        emit profileDataChanged();
    return true;
}

bool WorkoutManager::setProfileForWorkout(const QString &workoutType,
                                          const QString &profileId)
{
    setLastError(QString());
    if (m_reconciling) {
        setLastError(QStringLiteral(
            "Cannot change policy until powerd state reconciliation completes"));
        return false;
    }
    if (m_mutationOffline) {
        setLastError(QStringLiteral(
            "Cannot change policy while powerd mutation transport is offline"));
        return false;
    }
    if (!ensureBackend(QStringLiteral("select workout policy")))
        return false;
    if (workoutType.isEmpty() || profileId.isEmpty()) {
        setLastError(QStringLiteral("Workout type and power policy are required"));
        return false;
    }
    const WorkoutBackend::CallResult result =
        m_backend->setWorkoutProfile(workoutType, profileId);
    if (!result.succeeded())
        return handleMutationResult(
            result, PendingProfile, workoutType, profileId);
    setMutationOffline(false);
    setOperationState(QStringLiteral("profile_selected"));
    m_workoutProfiles[workoutType] = profileId;
    emit profileDataChanged();
    emit workoutTypesChanged();
    return true;
}

QVariantList WorkoutManager::availableProfiles()
{
    return m_availableProfiles;
}

QStringList WorkoutManager::dataScreensForWorkout(const QString &workoutType)
{
    if (!m_pluginRegistry) {
        return QStringList() << QStringLiteral("default_timer")
                             << QStringLiteral("default_hr");
    }
    return m_pluginRegistry->defaultScreensForWorkout(workoutType);
}

QVariantMap WorkoutManager::dataScreenDefinition(
    const QString &screenId)
{
    return m_pluginRegistry
        ? m_pluginRegistry->screenLayout(screenId)
        : QVariantMap();
}

QVariantMap WorkoutManager::userProfile()
{
    QVariantMap profile =
        m_database ? m_database->getUserProfile() : QVariantMap();
    QVariantMap authoritative;
    if (m_healthRecords
            && m_healthRecords->getUserProfile(authoritative)) {
        for (auto it = authoritative.constBegin();
             it != authoritative.constEnd(); ++it)
            profile.insert(it.key(), it.value());
        profile[QStringLiteral("source")] =
            authoritative.isEmpty()
                ? QStringLiteral("fitness_legacy_cache")
                : QStringLiteral("powerd_with_legacy_cache");
        profile[QStringLiteral("authoritative")] =
            !authoritative.isEmpty();
    } else if (!profile.isEmpty()) {
        profile[QStringLiteral("source")] =
            QStringLiteral("fitness_legacy_cache");
        profile[QStringLiteral("authoritative")] = false;
    }
    return profile;
}

bool WorkoutManager::setUserProfile(const QVariantMap &profile)
{
    if (!m_healthRecords || profile.isEmpty())
        return false;
    QVariantList rows;
    for (auto it = profile.constBegin();
         it != profile.constEnd(); ++it) {
        if (it.key() == QLatin1String("source")
                || it.key() == QLatin1String("authoritative"))
            continue;
        QVariantMap payload;
        payload[QStringLiteral("key")] = it.key();
        payload[QStringLiteral("value")] = it.value().toString();
        rows.append(HealthRecordManager::makeRow(
            QStringLiteral("user_profile"),
            QStringLiteral("profile:") + it.key(), payload));
    }
    const QVariantMap result = m_healthRecords->enqueueRows(
        QStringLiteral("user_profile"), rows);
    return result.value(QStringLiteral("accepted")).toBool();
}

void WorkoutManager::onStatePoll()
{
    // Past workouts don't change while one runs.
    if (m_displayVisible)
        refreshWorkoutState(m_active && !m_starting
                            && m_pendingMutation == NoPendingMutation
                            && m_completionCandidateSession.isEmpty());
}

// The seconds on screen run on their own between two reads of powerd's state.
void WorkoutManager::onClockTick()
{
    const int seconds = static_cast<int>(
        (m_elapsedReadMs + m_sinceElapsedRead.elapsed()) / 1000);
    if (seconds == m_elapsedSeconds)
        return;
    m_elapsedSeconds = seconds;
    emit elapsedSecondsChanged();
}

void WorkoutManager::onBackendAvailabilityChanged(bool available)
{
    emit backendAvailabilityChanged();
    emit canMutateChanged();
    updatePolling();
    setMutationOffline(!backendAvailable());
    if (!available) {
        m_workoutProfiles.clear();
        m_availableProfiles.clear();
        m_profileDataReady = false;
        emit profileDataChanged();
        if (m_backend)
            setLastError(QStringLiteral(
                "powerd is offline; workout state is last-known"));
        return;
    }
    QTimer::singleShot(0, this, [this]() {
        refreshProfileData();
    });
    if (backendAvailable() && m_displayVisible)
        refreshWorkoutState();
}

void WorkoutManager::onWorkoutStateChanged(const QString &json)
{
    const bool cadenceElapsed =
        !m_lastStateRefresh.isValid()
        || m_lastStateRefresh.elapsed() >= m_statePollTimer->interval();
    const bool awaitingChange =
        m_starting || !m_completionCandidateSession.isEmpty();
    if (m_displayVisible && !m_operationInProgress
            && (cadenceElapsed || awaitingChange))
        applyWorkoutStateJson(json);
}

void WorkoutManager::onPowerdActiveProfileChanged(const QString &id,
                                                  const QString &name)
{
    Q_UNUSED(name);
    if (m_operationInProgress)
        return;
    if (m_activeProfileId == id)
        return;
    m_activeProfileId = id;
    emit activeProfileIdChanged();
}

bool WorkoutManager::ensureBackend(const QString &operation)
{
    if (!backendAvailable()) {
        const QString service = simulated()
            ? QStringLiteral("simulated workout backend")
            : QStringLiteral("bolide-powerd");
        setLastError(QStringLiteral("Cannot %1: %2 is unavailable")
                         .arg(operation, service));
        return false;
    }
    return true;
}

bool WorkoutManager::handleMutationResult(
    const WorkoutBackend::CallResult &result,
    PendingMutation pendingMutation,
    const QString &type,
    const QString &profileId)
{
    if (result.status == WorkoutBackend::CallResult::Ambiguous) {
        beginReconciliation(pendingMutation, type, profileId);
        setLastError(result.error.isEmpty()
            ? QStringLiteral(
                "Powerd did not return a definitive mutation reply")
            : result.error);

        refreshWorkoutState();
        if (m_pendingMutation == NoPendingMutation)
            return m_lastReconciliationSucceeded;
        return false;
    }

    if (result.status == WorkoutBackend::CallResult::Unavailable) {
        setMutationOffline(true);
        setOperationState(QStringLiteral("offline"));
        setLastError(result.error.isEmpty()
            ? QStringLiteral("Powerd mutation transport is offline")
            : result.error);
        return false;
    }

    setOperationState(QStringLiteral("rejected"));
    setLastError(result.error.isEmpty()
        ? QStringLiteral("Powerd rejected the mutation")
        : result.error);
    return false;
}

void WorkoutManager::beginReconciliation(PendingMutation mutation,
                                         const QString &type,
                                         const QString &profileId)
{
    m_pendingMutation = mutation;
    m_pendingMutationType = type;
    m_pendingProfileId = profileId;
    m_pendingSessionId =
        mutation == PendingStart
            ? QString()
            : m_sessionId;
    m_lastReconciliationSucceeded = false;
    m_reconciling = true;
    emit reconciliationChanged();
    emit canMutateChanged();
    setOperationState(QStringLiteral("reconciling"));
}

void WorkoutManager::finishReconciliation(bool succeeded)
{
    m_pendingMutation = NoPendingMutation;
    m_pendingMutationType.clear();
    m_pendingProfileId.clear();
    m_pendingSessionId.clear();
    m_lastReconciliationSucceeded = succeeded;
    m_reconciling = false;
    emit reconciliationChanged();
    emit canMutateChanged();
}

bool WorkoutManager::resolvePendingFromAuthoritativeState()
{
    if (m_pendingMutation == NoPendingMutation)
        return true;

    bool satisfied = false;
    switch (m_pendingMutation) {
    case PendingStart:
        satisfied = m_active
            && m_workoutType == m_pendingMutationType;
        break;
    case PendingPause:
        satisfied = m_active && m_paused
            && (m_pendingSessionId.isEmpty()
                || m_sessionId == m_pendingSessionId);
        break;
    case PendingResume:
        satisfied = m_active && !m_paused
            && (m_pendingSessionId.isEmpty()
                || m_sessionId == m_pendingSessionId);
        break;
    case PendingStop: {
        satisfied = !m_active;
        if (satisfied && !m_pendingSessionId.isEmpty()) {
            satisfied = m_sessionId == m_pendingSessionId;
            if (!satisfied) {
                for (const QVariant &value : m_powerdHistory) {
                    if (value.toMap().value(
                            QStringLiteral("session_id")).toString()
                            == m_pendingSessionId) {
                        satisfied = true;
                        break;
                    }
                }
            }
        }
        break;
    }
    case PendingProfile:
    case PendingProfileForStart: {
        QString json;
        if (!m_backend->getWorkoutProfiles(json)) {
            setMutationOffline(true);
            setOperationState(QStringLiteral("reconciling_offline"));
            setLastError(m_backend->lastError().isEmpty()
                ? QStringLiteral(
                    "Powerd profile state is unavailable during reconciliation")
                : m_backend->lastError());
            return false;
        }
        QJsonParseError parseError;
        const QJsonDocument document =
            QJsonDocument::fromJson(json.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError
                || !document.isObject()) {
            setMutationOffline(true);
            setLastError(QStringLiteral(
                "Powerd returned invalid profile state during reconciliation"));
            return false;
        }
        satisfied = document.object()
            .value(m_pendingMutationType).toString()
                == m_pendingProfileId;
        QMap<QString, QString> mappings;
        if (parseWorkoutProfiles(json, mappings)) {
            m_workoutProfiles = mappings;
            emit profileDataChanged();
        }
        break;
    }
    default:
        break;
    }

    const bool wasStartPrerequisite =
        m_pendingMutation == PendingProfileForStart;
    const bool selectedProfile =
        m_pendingMutation == PendingProfile;
    finishReconciliation(
        satisfied && !wasStartPrerequisite);
    if (satisfied) {
        setMutationOffline(false);
        if (wasStartPrerequisite) {
            setOperationState(QStringLiteral("profile_reconciled_retry_start"));
            setLastError(QStringLiteral(
                "Powerd applied the profile; retry Start once"));
        } else {
            setOperationState(QStringLiteral("reconciled"));
            setLastError(QString());
        }
        if (selectedProfile)
            emit workoutTypesChanged();
        return !wasStartPrerequisite;
    }

    setOperationState(QStringLiteral("retry_available"));
    setLastError(QStringLiteral(
        "Powerd state confirmed the mutation was not applied; retry is now safe"));
    return false;
}

void WorkoutManager::setMutationOffline(bool offline)
{
    if (m_mutationOffline == offline)
        return;
    m_mutationOffline = offline;
    emit mutationOfflineChanged();
    emit reconciliationChanged();
    emit canMutateChanged();
    emit backendAvailabilityChanged();
}

void WorkoutManager::setOperationState(const QString &state)
{
    if (m_operationState == state)
        return;
    m_operationState = state;
    emit operationStateChanged();
}

bool WorkoutManager::applyWorkoutStateJson(const QString &json)
{
    const bool wasActive = m_active;
    const QString previousSessionId = m_sessionId;
    m_lastStateRefresh.restart();
    QJsonParseError parseError;
    QJsonDocument document =
        QJsonDocument::fromJson(json.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError
            || !document.isObject()) {
        setMutationOffline(true);
        setLastError(QStringLiteral("Invalid workout state from powerd: %1")
                         .arg(parseError.errorString()));
        return false;
    }

    QJsonObject state = document.object();
    if (state.value(QStringLiteral("workout")).isObject())
        state = state.value(QStringLiteral("workout")).toObject();

    const QString status =
        state.value(QStringLiteral("status")).toString().toLower();
    const bool starting = status == QStringLiteral("starting")
        || status == QStringLiteral("resuming");
    const bool stopping = status == QStringLiteral("stopping");
    bool hasState = false;
    bool active = false;
    if (state.contains(QStringLiteral("active"))) {
        active = state.value(QStringLiteral("active")).toBool();
        hasState = true;
    } else {
        if (!status.isEmpty()) {
            active = status != QStringLiteral("idle")
                     && status != QStringLiteral("stopped")
                     && status != QStringLiteral("completed");
            hasState = true;
        }
    }
    if (!hasState) {
        setMutationOffline(true);
        setLastError(QStringLiteral("Workout state omitted active/status"));
        return false;
    }
    // For the wearer a workout lasts from Start to Stop, not from the moment
    // the sensors answered until they are off.
    active = (active || starting) && !stopping;

    const bool paused = !starting
        && state.value(QStringLiteral("paused")).toBool(
            status == QStringLiteral("paused"));
    const QString sessionId =
        state.value(QStringLiteral("session_id")).toString();
    const QString workoutType = canonicalStateType(state);
    const QString profileId =
        state.value(QStringLiteral("profile_id")).toString();
    const QString source =
        state.value(QStringLiteral("source")).toString(
            simulated() ? QStringLiteral("simulated")
                        : QStringLiteral("powerd"));
    const bool persistenceAuthoritative =
        !simulated()
        && state.value(QStringLiteral("persistence_authoritative")).toBool(false);

    updateAndEmit(m_active, active, this, &WorkoutManager::activeChanged);
    updateAndEmit(m_paused, active && paused, this,
                  &WorkoutManager::pausedChanged);
    updateAndEmit(m_sessionId, active ? sessionId : QString(),
                  this, &WorkoutManager::sessionIdChanged);
    updateAndEmit(m_workoutType, active ? workoutType : QString(),
                  this, &WorkoutManager::workoutTypeChanged);
    updateAndEmit(m_activeProfileId, profileId, this,
                  &WorkoutManager::activeProfileIdChanged);
    updateAndEmit(m_dataSource, source, this,
                  &WorkoutManager::dataSourceChanged);
    updateAndEmit(m_persistenceAuthoritative, persistenceAuthoritative,
                  this,
                  &WorkoutManager::persistenceAuthoritativeChanged);
    const bool startFailed = m_starting
        && status == QStringLiteral("failed");
    if (wasActive && !active && !startFailed
            && !previousSessionId.isEmpty())
        m_completionCandidateSession = previousSessionId;
    setStarting(starting);

    const QJsonObject policy =
        state.value(QStringLiteral("sampling_policy")).toObject();
    const QString gpsFault =
        state.value(QStringLiteral("faults")).toObject()
            .value(QStringLiteral("gps")).toString();
    if (!active
            || !policy.value(QStringLiteral("gps_required")).toBool())
        setGpsState(QStringLiteral("off"));
    else if (starting || gpsFault == QStringLiteral("gps_searching"))
        setGpsState(QStringLiteral("searching"));
    else if (gpsFault == QStringLiteral("gps_no_signal"))
        setGpsState(QStringLiteral("no_signal"));
    else
        setGpsState(gpsFault.isEmpty() ? QStringLiteral("fix")
                                       : QStringLiteral("failed"));

    if (active) {
        m_elapsedSeconds = stateValue(
            state, QStringLiteral("elapsed_seconds")).toInt();
        m_elapsedReadMs = qMax<qint64>(
            stateValue(state, QStringLiteral("elapsed_ms"))
                .toVariant().toLongLong(),
            m_elapsedSeconds * 1000LL);
        m_sinceElapsedRead.restart();
        m_heartRate = stateValue(
            state, QStringLiteral("heart_rate")).toInt();
        m_heartRateFromStrap =
            state.value(QStringLiteral("heart_rate_source")).toString()
                == QLatin1String("strap");
        m_distance = stateValue(
            state, QStringLiteral("distance_m")).toDouble();
        m_elevationGain = stateValue(
            state, QStringLiteral("elevation_gain_m")).toDouble();
        m_currentAltitude = static_cast<float>(stateValue(
            state, QStringLiteral("altitude_m")).toDouble());
        m_calories = stateValue(
            state, QStringLiteral("calories")).toInt();
        m_steps = stateValue(
            state, QStringLiteral("steps")).toInt();

        QJsonValue latitude = stateValue(
            state, QStringLiteral("latitude"));
        QJsonValue longitude = stateValue(
            state, QStringLiteral("longitude"));
        const QJsonObject position =
            state.value(QStringLiteral("position")).toObject();
        if (latitude.isUndefined())
            latitude = position.value(QStringLiteral("latitude"));
        if (longitude.isUndefined())
            longitude = position.value(QStringLiteral("longitude"));
        m_latitude = latitude.toDouble();
        m_longitude = longitude.toDouble();
        m_currentPace = static_cast<float>(stateValue(
            state, QStringLiteral("current_pace")).toDouble());
        if (m_currentPace <= 0.0f)
            m_currentPace = static_cast<float>(stateValue(
                state, QStringLiteral("pace_seconds_per_km")).toDouble());
        m_currentSpeed = static_cast<float>(stateValue(
            state, QStringLiteral("speed_mps")).toDouble());
        updateAndEmit(m_elevationHistory,
                      state.value(QStringLiteral("elevation_history"))
                          .toArray().toVariantList(),
                      this, &WorkoutManager::elevationHistoryChanged);
    } else {
        resetLiveState();
    }

    emit elapsedSecondsChanged();
    emit heartRateChanged();
    emit distanceChanged();
    emit elevationChanged();
    emit caloriesChanged();
    emit stepsChanged();
    emit positionChanged();
    emit paceChanged();

    QJsonArray history = state.value(
        QStringLiteral("hr_history")).toArray();
    if (history.isEmpty()) {
        const QJsonObject samples =
            state.value(QStringLiteral("samples")).toObject();
        history = samples.value(QStringLiteral("heart_rate")).toArray();
    }
    if (state.contains(QStringLiteral("hr_history"))
            || !history.isEmpty()) {
        m_hrHistory = jsonArrayToVariantList(history);
        while (m_hrHistory.size() > 60)
            m_hrHistory.removeFirst();
        emit hrHistoryChanged();
    }

    QJsonObject metrics = metricsObject(state);
    if (metrics.isEmpty())
        metrics = state.value(QStringLiteral("summary")).toObject();
    if (!metrics.isEmpty()) {
        m_lastMetrics = metrics.toVariantMap();
        emit metricsChanged();
    }

    QJsonArray recent = state.value(
        QStringLiteral("recent_workouts")).toArray();
    if (recent.isEmpty())
        recent = state.value(QStringLiteral("history")).toArray();
    if (state.contains(QStringLiteral("recent_workouts"))
            || state.contains(QStringLiteral("history"))) {
        const QVariantList history = jsonArrayToVariantList(recent);
        if (m_powerdHistory != history) {
            m_powerdHistory = history;
            m_recentWorkoutsDirty = true;
            emit recentWorkoutsChanged();
        }
    }

    updatePolling();
    setMutationOffline(false);
    setLastError(startFailed
        ? QStringLiteral("The workout couldn't start. Try again.")
        : QString());
    publishGlance();
    if (m_pendingMutation != NoPendingMutation)
        resolvePendingFromAuthoritativeState();

    if (!m_completionCandidateSession.isEmpty() && !stopping) {
        QVariantMap completed;
        if (!active
                && state.value(QStringLiteral("session_id")).toString()
                    == m_completionCandidateSession) {
            completed = state.toVariantMap();
        } else {
            for (const QVariant &value : m_powerdHistory) {
                QVariantMap entry = value.toMap();
                if (entry.value(QStringLiteral("session_id")).toString()
                        == m_completionCandidateSession) {
                    completed = entry;
                    break;
                }
            }
        }
        const bool authoritative =
            completed.value(
                QStringLiteral("persistence_authoritative")).toBool();
        if (authoritative
                && m_completionCandidateSession
                    != m_lastCompletedSession) {
            m_lastCompletedSession = m_completionCandidateSession;
            completed = WorkoutBackend::normalizedWorkout(completed);
            completed[QStringLiteral("session_id")] =
                m_lastCompletedSession;
            completed[QStringLiteral("authoritative")] = true;
            emit authoritativeWorkoutCompleted(
                m_lastCompletedSession, completed);
            m_completionCandidateSession.clear();
        }
    }
    return true;
}

void WorkoutManager::applyAcknowledgedStart(const QString &type,
                                            const QString &policyId)
{
    m_workoutType = type;
    m_activeProfileId = policyId;
    m_active = true;
    m_paused = false;
    m_sessionId.clear();
    m_dataSource = simulated()
        ? QStringLiteral("simulated")
        : QStringLiteral("powerd");
    m_persistenceAuthoritative = false;
    m_lastMetrics.clear();
    resetLiveState();
    setStarting(true);
    updatePolling();

    emit workoutTypeChanged();
    emit activeProfileIdChanged();
    emit activeChanged();
    emit pausedChanged();
    emit sessionIdChanged();
    emit dataSourceChanged();
    emit persistenceAuthoritativeChanged();
    emit elapsedSecondsChanged();
    emit heartRateChanged();
    emit distanceChanged();
    emit elevationChanged();
    emit caloriesChanged();
    emit stepsChanged();
    emit positionChanged();
    emit paceChanged();
    emit hrHistoryChanged();
    emit metricsChanged();
    publishGlance();
}

void WorkoutManager::applyAcknowledgedPause()
{
    if (m_paused)
        return;
    m_paused = true;
    m_elapsedReadMs += m_sinceElapsedRead.isValid()
        ? m_sinceElapsedRead.elapsed() : 0;
    updatePolling();
    emit pausedChanged();
    publishGlance();
}

void WorkoutManager::applyAcknowledgedResume()
{
    if (!m_paused)
        return;
    m_paused = false;
    m_sinceElapsedRead.restart();
    updatePolling();
    emit pausedChanged();
    publishGlance();
}

void WorkoutManager::applyAcknowledgedStop()
{
    m_active = false;
    m_paused = false;
    m_sessionId.clear();
    m_workoutType.clear();
    m_activeProfileId.clear();
    m_persistenceAuthoritative = false;
    m_lastMetrics.clear();
    resetLiveState();
    setStarting(false);
    setGpsState(QStringLiteral("off"));
    updatePolling();
    emit activeChanged();
    emit pausedChanged();
    emit sessionIdChanged();
    emit workoutTypeChanged();
    emit activeProfileIdChanged();
    emit persistenceAuthoritativeChanged();
    emit elapsedSecondsChanged();
    emit heartRateChanged();
    emit distanceChanged();
    emit elevationChanged();
    emit caloriesChanged();
    emit stepsChanged();
    emit positionChanged();
    emit paceChanged();
    emit hrHistoryChanged();
    emit metricsChanged();
    publishGlance();
}

void WorkoutManager::resetLiveState()
{
    m_elapsedSeconds = 0;
    m_elapsedReadMs = 0;
    m_heartRate = 0;
    m_heartRateFromStrap = false;
    m_distance = 0.0;
    m_elevationGain = 0.0;
    m_currentAltitude = 0.0f;
    updateAndEmit(m_elevationHistory, QVariantList(), this,
                  &WorkoutManager::elevationHistoryChanged);
    m_calories = 0;
    m_steps = 0;
    m_latitude = 0.0;
    m_longitude = 0.0;
    m_currentPace = 0.0f;
    m_currentSpeed = 0.0f;
    m_hrHistory.clear();
}

void WorkoutManager::setStarting(bool starting)
{
    if (m_starting == starting)
        return;
    m_starting = starting;
    emit startingChanged();
}

void WorkoutManager::setGpsState(const QString &state)
{
    if (m_gpsState == state)
        return;
    m_gpsState = state;
    emit gpsStateChanged();
}

void WorkoutManager::setLastError(const QString &error)
{
    if (m_lastError == error)
        return;
    m_lastError = error;
    emit lastErrorChanged();
    if (!error.isEmpty())
        emit workoutError(error);
}

void WorkoutManager::updatePolling()
{
    if (m_backend)
        m_backend->setStateUpdatesEnabled(
            m_displayVisible && m_backend->isAvailable());

    const int interval = m_active ? ACTIVE_POLL_INTERVAL_MS
                                  : STATE_POLL_INTERVAL_MS;
    if (m_statePollTimer->interval() != interval)
        m_statePollTimer->setInterval(interval);
    if (m_displayVisible && m_active && !m_paused && !m_starting) {
        if (!m_clockTimer->isActive())
            m_clockTimer->start();
    } else {
        m_clockTimer->stop();
    }

    const bool shouldPoll = m_displayVisible && backendAvailable();
    const bool wasActive = m_statePollTimer->isActive();
    if (shouldPoll && !wasActive)
        m_statePollTimer->start();
    else if (!shouldPoll && wasActive)
        m_statePollTimer->stop();

    if (wasActive != m_statePollTimer->isActive())
        emit statePollingActiveChanged();
}

void WorkoutManager::publishGlance()
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    if (!m_active) {
        m_glanceTitle->set(QStringLiteral("Workout"));
        m_glanceValue->set(QStringLiteral("Ready"));
        m_glanceSubtitle->set(simulated()
            ? QStringLiteral("Simulated")
            : QStringLiteral("Tap to start"));
        m_glanceGraph->set(QString());
        m_glanceColors->set(QString());
        m_glanceTimestamp->set(now);
        return;
    }

    m_glanceTitle->set(workoutName());
    const int hours = m_elapsedSeconds / 3600;
    const int minutes = (m_elapsedSeconds % 3600) / 60;
    const int seconds = m_elapsedSeconds % 60;
    const QString elapsed = hours > 0
        ? QString::asprintf("%d:%02d:%02d", hours, minutes, seconds)
        : QString::asprintf("%d:%02d", minutes, seconds);
    m_glanceValue->set(elapsed);
    m_glanceSubtitle->set(simulated()
        ? QStringLiteral("SIMULATED")
        : (m_paused
            ? QStringLiteral("Paused")
            : (m_heartRate > 0
                ? QString::number(m_heartRate) + QStringLiteral(" bpm")
                : QString::number(m_calories) + QStringLiteral(" cal"))));

    if (!m_hrHistory.isEmpty()) {
        QStringList graphParts;
        const int count = qMin(m_hrHistory.size(), 30);
        const int start = m_hrHistory.size() - count;
        for (int i = start; i < m_hrHistory.size(); ++i) {
            const QVariantMap sample = m_hrHistory.at(i).toMap();
            const int bpm = sample.value(QStringLiteral("bpm")).toInt();
            const double normalized = qBound(
                0.0, (static_cast<double>(bpm) - 60.0) / 140.0, 1.0);
            graphParts.append(QString::number(normalized, 'f', 2));
        }
        m_glanceGraph->set(graphParts.join(QStringLiteral(",")));
        m_glanceColors->set(QStringLiteral("#4CAF50,#FF9800,#F44336"));
    }
    m_glanceTimestamp->set(now);
}

void WorkoutManager::clearGlance()
{
    m_glanceTitle->unset();
    m_glanceValue->unset();
    m_glanceSubtitle->unset();
    m_glanceGraph->unset();
    m_glanceColors->unset();
    m_glanceTimestamp->unset();
}

QVariantList WorkoutManager::jsonArrayToVariantList(
    const QJsonArray &array)
{
    QVariantList result;
    result.reserve(array.size());
    for (const QJsonValue &value : array) {
        if (value.isDouble()) {
            QVariantMap sample;
            sample[QStringLiteral("bpm")] = value.toInt();
            result.append(sample);
        } else if (value.isObject()) {
            result.append(value.toObject().toVariantMap());
        }
    }
    return result;
}
