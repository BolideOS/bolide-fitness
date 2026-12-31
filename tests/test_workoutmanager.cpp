/*
 * Focused Phase 2 authority and ownership tests.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <QtTest>

#include "core/sensorservice.h"
#include "core/screenregistry.h"
#include "core/healthrecordmanager.h"
#include "core/healthrecordspool.h"
#include "core/workoutbackend.h"
#include "core/database.h"
#include "core/workoutimportmanager.h"
#include "core/workoutimportspool.h"
#include "domain/readinessscore.h"
#include "domain/healthhistorymanager.h"
#include "domain/legacymigrationmanager.h"
#include "domain/workoutmanager.h"
#include "export/fitexporter.h"

#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QDirIterator>
#include <QRegularExpression>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <QCryptographicHash>
#include <QFile>
#include <QDBusConnection>
#include <QMutex>
#include <QThread>
#include <QWaitCondition>
#include <atomic>
#include <memory>
#include <sqlite3.h>

class ReopenPowerdState
{
public:
    void setState(
        int elapsedSeconds, int heartRate,
        double distanceMetres, int steps,
        const QString &heartRateSource = {})
    {
        QJsonObject state;
        state[QStringLiteral("heart_rate_source")] = heartRateSource;
        state[QStringLiteral("active")] = true;
        state[QStringLiteral("paused")] = false;
        state[QStringLiteral("status")] =
            QStringLiteral("active");
        state[QStringLiteral("session_id")] =
            QStringLiteral("powerd-session-42");
        state[QStringLiteral("workout_type")] =
            QStringLiteral("hike");
        state[QStringLiteral("profile_id")] =
            QStringLiteral("low_power");
        state[QStringLiteral("source")] =
            QStringLiteral("powerd");
        state[QStringLiteral(
            "persistence_authoritative")] = true;
        state[QStringLiteral("elapsed_seconds")] =
            elapsedSeconds;

        QJsonObject metrics;
        metrics[QStringLiteral("heart_rate")] =
            heartRate;
        metrics[QStringLiteral("distance_m")] =
            distanceMetres;
        metrics[QStringLiteral("steps")] = steps;
        state[QStringLiteral("metrics")] = metrics;

        QMutexLocker locker(&m_stateMutex);
        m_stateJson = QString::fromUtf8(
            QJsonDocument(state).toJson(
                QJsonDocument::Compact));
    }

    QString stateJson() const
    {
        QMutexLocker locker(&m_stateMutex);
        return m_stateJson;
    }

    void recordStateRead()
    {
        m_stateReads.fetch_add(
            1, std::memory_order_relaxed);
    }

    void recordStart()
    {
        m_startCalls.fetch_add(
            1, std::memory_order_relaxed);
    }

    void recordStop()
    {
        m_stopCalls.fetch_add(
            1, std::memory_order_relaxed);
    }

    int stateReads() const
    {
        return m_stateReads.load(
            std::memory_order_relaxed);
    }

    int startCalls() const
    {
        return m_startCalls.load(
            std::memory_order_relaxed);
    }

    int stopCalls() const
    {
        return m_stopCalls.load(
            std::memory_order_relaxed);
    }

private:
    mutable QMutex m_stateMutex;
    QString m_stateJson;
    std::atomic<int> m_stateReads{0};
    std::atomic<int> m_startCalls{0};
    std::atomic<int> m_stopCalls{0};
};

class ReopenPowerdService : public QObject
{
    Q_OBJECT
    Q_CLASSINFO(
        "D-Bus Interface",
        "org.bolideos.powerd.ProfileManager")

public:
    ReopenPowerdService(
        ReopenPowerdState *state,
        const QDBusConnection &bus)
        : m_state(state)
        , m_bus(bus)
    {
    }

    Q_INVOKABLE bool setOnline(bool online)
    {
        return online
            ? m_bus.registerService(
                QStringLiteral(
                    "org.bolideos.powerd"))
            : m_bus.unregisterService(
                QStringLiteral(
                    "org.bolideos.powerd"));
    }

public slots:
    QString GetWorkoutState()
    {
        m_state->recordStateRead();
        return m_state->stateJson();
    }

    QString GetWorkoutProfiles()
    {
        return QStringLiteral("{}");
    }

    QString GetProfiles()
    {
        return QStringLiteral("[]");
    }

    bool SetWorkoutProfile(
        const QString &, const QString &)
    {
        return true;
    }

    bool StartWorkout(const QString &)
    {
        m_state->recordStart();
        return true;
    }

    bool PauseWorkout()
    {
        return true;
    }

    bool ResumeWorkout()
    {
        return true;
    }

    bool StopWorkout()
    {
        m_state->recordStop();
        return true;
    }

private:
    ReopenPowerdState *m_state;
    QDBusConnection m_bus;
};

class ReopenPowerdFixture final : public QThread
{
public:
    ReopenPowerdFixture()
        : m_service(nullptr)
        , m_readyNotified(false)
        , m_ready(false)
    {
        start();
        QMutexLocker locker(&m_readyMutex);
        if (!m_readyNotified)
            m_readyCondition.wait(
                &m_readyMutex, 5000);
    }

    ~ReopenPowerdFixture() override
    {
        quit();
        wait();
    }

    bool ready() const
    {
        QMutexLocker locker(&m_readyMutex);
        return m_ready;
    }

    void setState(
        int elapsedSeconds, int heartRate,
        double distanceMetres, int steps,
        const QString &heartRateSource = {})
    {
        m_state.setState(
            elapsedSeconds, heartRate,
            distanceMetres, steps, heartRateSource);
    }

    bool setOnline(bool online)
    {
        ReopenPowerdService *service = nullptr;
        {
            QMutexLocker locker(
                &m_readyMutex);
            service = m_service;
        }
        if (!service)
            return false;

        bool result = false;
        const bool invoked =
            QMetaObject::invokeMethod(
                service, "setOnline",
                Qt::BlockingQueuedConnection,
                Q_RETURN_ARG(bool, result),
                Q_ARG(bool, online));
        return invoked && result;
    }

    int stateReads() const
    {
        return m_state.stateReads();
    }

    int startCalls() const
    {
        return m_state.startCalls();
    }

    int stopCalls() const
    {
        return m_state.stopCalls();
    }

protected:
    void run() override
    {
        const QString connectionName =
            QStringLiteral(
                "fitness-reopen-powerd-service");
        QDBusConnection bus =
            QDBusConnection::connectToBus(
                QDBusConnection::SessionBus,
                connectionName);
        if (!bus.isConnected()) {
            notifyReady(nullptr, false);
            return;
        }

        ReopenPowerdService service(
            &m_state, bus);
        const bool registered =
            bus.registerObject(
                QStringLiteral(
                    "/org/bolideos/powerd"),
                &service,
                QDBusConnection::ExportAllSlots
                    | QDBusConnection::
                        ExportAllSignals)
            && bus.registerService(
                QStringLiteral(
                    "org.bolideos.powerd"));
        notifyReady(
            registered ? &service : nullptr,
            registered);
        if (!registered) {
            bus.unregisterObject(
                QStringLiteral(
                    "/org/bolideos/powerd"));
            QDBusConnection::disconnectFromBus(
                connectionName);
            return;
        }

        exec();

        bus.unregisterService(
            QStringLiteral(
                "org.bolideos.powerd"));
        bus.unregisterObject(
            QStringLiteral(
                "/org/bolideos/powerd"));
        {
            QMutexLocker locker(
                &m_readyMutex);
            m_service = nullptr;
        }
        QDBusConnection::disconnectFromBus(
            connectionName);
    }

private:
    void notifyReady(
        ReopenPowerdService *service,
        bool ready)
    {
        QMutexLocker locker(&m_readyMutex);
        m_service = service;
        m_ready = ready;
        m_readyNotified = true;
        m_readyCondition.wakeAll();
    }

    ReopenPowerdState m_state;
    mutable QMutex m_readyMutex;
    QWaitCondition m_readyCondition;
    ReopenPowerdService *m_service;
    bool m_readyNotified;
    bool m_ready;
};

class FakeWorkoutBackend : public WorkoutBackend
{
    Q_OBJECT

public:
    explicit FakeWorkoutBackend(QObject *parent = nullptr)
        : WorkoutBackend(parent)
        , available(true)
        , rejectStart(false)
        , rejectProfile(false)
        , ambiguousStart(false)
        , suppressStartSideEffect(false)
        , ambiguousPause(false)
        , ambiguousResume(false)
        , ambiguousStop(false)
        , deferCompletionHistory(false)
        , ambiguousProfile(false)
        , stateReadFails(false)
        , ambiguousImport(false)
        , ambiguousAppend(false)
        , ambiguousHealthImport(false)
        , rejectHealthImport(false)
        , suppressHealthReadback(false)
        , suppressWorkoutSampleReadback(false)
        , asyncHealthListFailure(false)
        , failHealthLatest(false)
        , malformedHealthLatest(false)
        , updatesEnabled(false)
        , startCalls(0)
        , pauseCalls(0)
        , resumeCalls(0)
        , stopCalls(0)
        , profileCalls(0)
        , getWorkoutProfilesCalls(0)
        , getProfilesCalls(0)
        , getStateCalls(0)
        , getLiveStateCalls(0)
        , importCalls(0)
        , healthImportCalls(0)
        , healthReadCalls(0)
        , healthListCalls(0)
        , healthLatestCalls(0)
        , healthAggregatedCalls(0)
        , profileForHike(QStringLiteral("low_power"))
        , importResponse(
            QStringLiteral(
                "{\"accepted\":true,\"persistence_authoritative\":true,"
                "\"session_id\":\"powerd-import-1\"}"))
    {
        setActiveState(false);
    }

    bool available;
    bool rejectStart;
    bool rejectProfile;
    bool ambiguousStart;
    bool suppressStartSideEffect;
    bool ambiguousPause;
    bool ambiguousResume;
    bool ambiguousStop;
    bool deferCompletionHistory;
    bool ambiguousProfile;
    bool stateReadFails;
    bool ambiguousImport;
    bool ambiguousAppend;
    bool ambiguousHealthImport;
    bool rejectHealthImport;
    bool suppressHealthReadback;
    bool suppressWorkoutSampleReadback;
    bool asyncHealthListFailure;
    bool failHealthLatest;
    bool malformedHealthLatest;
    bool updatesEnabled;
    int startCalls;
    int pauseCalls;
    int resumeCalls;
    int stopCalls;
    int profileCalls;
    int getWorkoutProfilesCalls;
    int getProfilesCalls;
    int getStateCalls;
    int getLiveStateCalls;
    int importCalls;
    int healthImportCalls;
    int healthReadCalls;
    int healthListCalls;
    int healthLatestCalls;
    int healthAggregatedCalls;
    qint64 lastAggregatedFromMs = 0;
    qint64 lastAggregatedToMs = 0;
    int lastAggregatedBucketMinutes = 0;
    QMap<QString, QString> healthAggregatedResponses;
    QString error;
    QString startedType;
    QString startedPolicy;
    QString state;
    QString profileForHike;
    QString importResponse;
    QString lastImportPayload;
    QMap<QString, QString> importSessions;
    QMap<QString, QString> importPayloads;
    QMap<QString, QJsonArray> healthLatestResponses;
    QJsonArray importHistory;
    QMap<QString, QString> manifestPayloads;
    QMap<QString, QJsonObject> workoutManifests;
    QMap<QString, QMap<int, QJsonArray>> workoutChunks;
    QMap<QString, QJsonArray> workoutSamplesBySession;
    QMap<QString, QJsonObject> workoutStateBySession;
    QMap<QString, QJsonObject> importedHealthByDestination;
    QMap<QString, QString> healthDestinationBySource;

    bool isAvailable() const override { return available; }
    bool isSimulated() const override { return false; }
    QString lastError() const override { return error; }

    CallResult startWorkout(const QString &type,
                            const QString &policyId) override
    {
        ++startCalls;
        startedType = type;
        startedPolicy = policyId;
        if (!available) {
            error = QStringLiteral("powerd offline");
            return CallResult::result(
                CallResult::Unavailable, error, QStringLiteral("start"));
        }
        if (rejectStart || rejectProfile) {
            error = QStringLiteral("powerd profile activation rejected");
            return CallResult::result(
                CallResult::Rejected, error, QStringLiteral("start"));
        }
        error.clear();
        if (!suppressStartSideEffect) {
            setActiveState(true, false, type, policyId);
            emitStateIfEnabled();
        }
        return CallResult::result(
            ambiguousStart ? CallResult::Ambiguous : CallResult::Succeeded,
            ambiguousStart ? QStringLiteral("reply lost after start")
                           : QString(),
            QStringLiteral("start"));
    }

    CallResult pauseWorkout() override
    {
        ++pauseCalls;
        if (!available) {
            error = QStringLiteral("powerd offline");
            return CallResult::result(
                CallResult::Unavailable, error, QStringLiteral("pause"));
        }
        QJsonObject object = QJsonDocument::fromJson(
            state.toUtf8()).object();
        object[QStringLiteral("paused")] = true;
        object[QStringLiteral("status")] = QStringLiteral("paused");
        state = QString::fromUtf8(
            QJsonDocument(object).toJson(QJsonDocument::Compact));
        emitStateIfEnabled();
        return CallResult::result(
            ambiguousPause ? CallResult::Ambiguous
                           : CallResult::Succeeded,
            ambiguousPause ? QStringLiteral("reply lost after pause")
                           : QString(),
            QStringLiteral("pause"));
    }

    CallResult resumeWorkout() override
    {
        ++resumeCalls;
        if (!available) {
            error = QStringLiteral("powerd offline");
            return CallResult::result(
                CallResult::Unavailable, error, QStringLiteral("resume"));
        }
        QJsonObject object = QJsonDocument::fromJson(
            state.toUtf8()).object();
        object[QStringLiteral("paused")] = false;
        object[QStringLiteral("status")] = QStringLiteral("active");
        state = QString::fromUtf8(
            QJsonDocument(object).toJson(QJsonDocument::Compact));
        emitStateIfEnabled();
        return CallResult::result(
            ambiguousResume ? CallResult::Ambiguous
                            : CallResult::Succeeded,
            ambiguousResume ? QStringLiteral("reply lost after resume")
                            : QString(),
            QStringLiteral("resume"));
    }

    CallResult stopWorkout() override
    {
        ++stopCalls;
        if (!available) {
            error = QStringLiteral("powerd offline");
            return CallResult::result(
                CallResult::Unavailable, error, QStringLiteral("stop"));
        }
        QJsonObject completed =
            QJsonDocument::fromJson(state.toUtf8()).object();
        completed[QStringLiteral("active")] = false;
        completed[QStringLiteral("paused")] = false;
        completed[QStringLiteral("status")] =
            QStringLiteral("completed");
        completed[QStringLiteral("persistence_authoritative")] = true;
        if (!deferCompletionHistory) {
            QJsonArray recent;
            recent.append(completed);
            completed[QStringLiteral("recent_workouts")] = recent;
        } else {
            completed[QStringLiteral("active")] = true;
            completed[QStringLiteral("status")] =
                QStringLiteral("stopping");
            completed[QStringLiteral("recent_workouts")] =
                QJsonArray();
        }
        state = QString::fromUtf8(
            QJsonDocument(completed).toJson(
                QJsonDocument::Compact));
        emitStateIfEnabled();
        return CallResult::result(
            ambiguousStop ? CallResult::Ambiguous
                          : CallResult::Succeeded,
            ambiguousStop ? QStringLiteral("reply lost after stop")
                          : QString(),
            QStringLiteral("stop"));
    }

    bool getWorkoutState(QString &json) override
    {
        ++getStateCalls;
        if (!available || stateReadFails) {
            error = QStringLiteral("powerd offline");
            return false;
        }
        json = state;
        return true;
    }

    bool getLiveWorkoutState(QString &json) override
    {
        ++getLiveStateCalls;
        if (!available || stateReadFails)
            return false;
        QJsonObject live = QJsonDocument::fromJson(state.toUtf8()).object();
        live.remove(QStringLiteral("recent_workouts"));
        json = QString::fromUtf8(QJsonDocument(live).toJson());
        return true;
    }

    bool getWorkoutProfiles(QString &json) override
    {
        ++getWorkoutProfilesCalls;
        QJsonObject mappings;
        mappings[QStringLiteral("hike")] = profileForHike;
        mappings[QStringLiteral("outdoor_run")] =
            QStringLiteral("balanced");
        json = QString::fromUtf8(
            QJsonDocument(mappings).toJson(QJsonDocument::Compact));
        return true;
    }

    CallResult setWorkoutProfile(const QString &type,
                                 const QString &profileId) override
    {
        ++profileCalls;
        if (rejectProfile) {
            error = QStringLiteral("profile mapping rejected");
            return CallResult::result(
                CallResult::Rejected, error, QStringLiteral("profile"));
        }
        if (type == QStringLiteral("hike"))
            profileForHike = profileId;
        error.clear();
        return CallResult::result(
            ambiguousProfile ? CallResult::Ambiguous
                             : CallResult::Succeeded,
            ambiguousProfile ? QStringLiteral("reply lost after profile")
                             : QString(),
            QStringLiteral("profile"));
    }

    bool getProfiles(QString &json) override
    {
        ++getProfilesCalls;
        json = QStringLiteral("[{\"id\":\"low_power\",\"name\":\"Low power\"},"
                              "{\"id\":\"balanced\",\"name\":\"Balanced\"}]");
        return true;
    }

    CallResult importWorkout(const QString &payloadJson) override
    {
        ++importCalls;
        lastImportPayload = payloadJson;
        QJsonParseError parseError;
        const QJsonDocument payload =
            QJsonDocument::fromJson(payloadJson.toUtf8(), &parseError);
        if (parseError.error == QJsonParseError::NoError
                && payload.isObject()
                && payload.object().value(
                    QStringLiteral("schema_version")).toInt()
                        == 2) {
            return importWorkoutV2(payloadJson, payload.object());
        }
        const QString key = parseError.error == QJsonParseError::NoError
            ? payload.object().value(
                QStringLiteral("idempotency_key")).toString()
            : QStringLiteral("invalid-import");
        const bool duplicate = importSessions.contains(key);
        if (duplicate
                && importPayloads.value(key) != payloadJson) {
            QJsonObject collision;
            collision[QStringLiteral("accepted")] = false;
            collision[QStringLiteral("retryable")] = false;
            collision[QStringLiteral("error")] =
                QStringLiteral("idempotency key payload collision");
            CallResult result = CallResult::result(
                CallResult::Succeeded, QString(),
                QStringLiteral("import"));
            result.response = QString::fromUtf8(
                QJsonDocument(collision).toJson(
                    QJsonDocument::Compact));
            return result;
        }
        QString sessionId = importSessions.value(key);
        if (!duplicate) {
            sessionId = QStringLiteral("powerd-import-")
                        + QString::number(importSessions.size() + 1);
            importSessions.insert(key, sessionId);
            importPayloads.insert(key, payloadJson);
            QJsonObject workout = payload.object().value(
                QStringLiteral("workout")).toObject();
            workout[QStringLiteral("active")] = false;
            workout[QStringLiteral("status")] =
                QStringLiteral("completed");
            workout[QStringLiteral("session_id")] = sessionId;
            workout[QStringLiteral("workout_type")] =
                workout.value(QStringLiteral("type"));
            workout[QStringLiteral("persistence_authoritative")] = true;
            workout[QStringLiteral("source")] =
                QStringLiteral("powerd");
            if (payload.object().contains(
                    QStringLiteral("source_id")))
                workout[QStringLiteral("source_id")] =
                    payload.object().value(
                        QStringLiteral("source_id"));
            if (payload.object().contains(
                    QStringLiteral("source_hash")))
                workout[QStringLiteral("source_hash")] =
                    payload.object().value(
                        QStringLiteral("source_hash"));
            if (payload.object().contains(
                    QStringLiteral("legacy_source_id")))
                workout[QStringLiteral("legacy_source_id")] =
                    payload.object().value(
                        QStringLiteral("legacy_source_id"));
            if (payload.object().contains(
                    QStringLiteral("workout_metrics")))
                workout[QStringLiteral("workout_metrics")] =
                    payload.object().value(
                        QStringLiteral("workout_metrics"));
            workout[QStringLiteral("idempotency_key")] = key;
            workout[QStringLiteral("samples")] = payload.object().value(
                QStringLiteral("samples"));
            importHistory.prepend(workout);
        }
        QJsonObject reply;
        reply[QStringLiteral("accepted")] = true;
        reply[QStringLiteral("duplicate")] = duplicate;
        reply[QStringLiteral("status")] =
            duplicate ? QStringLiteral("duplicate")
                      : QStringLiteral("accepted");
        reply[QStringLiteral("persistence_authoritative")] = true;
        reply[QStringLiteral("session_id")] = sessionId;
        reply[QStringLiteral("idempotency_key")] = key;
        importResponse = QString::fromUtf8(
            QJsonDocument(reply).toJson(QJsonDocument::Compact));
        if (ambiguousImport) {
            error = QStringLiteral("reply lost after import");
            return CallResult::result(
                CallResult::Ambiguous, error, QStringLiteral("import"));
        }
        CallResult result = CallResult::result(
            CallResult::Succeeded, QString(), QStringLiteral("import"));
        result.response = importResponse;
        return result;
    }

    bool getRecentWorkoutJson(int limit, QString &json) override
    {
        QJsonArray result;
        const int count = qMin(limit, importHistory.size());
        for (int i = 0; i < count; ++i)
            result.append(importHistory.at(i));
        json = QString::fromUtf8(
            QJsonDocument(result).toJson(QJsonDocument::Compact));
        return true;
    }

    void publishCompletionHistory()
    {
        QJsonObject completed =
            QJsonDocument::fromJson(state.toUtf8()).object();
        completed[QStringLiteral("active")] = false;
        completed[QStringLiteral("status")] =
            QStringLiteral("completed");
        completed[QStringLiteral("persistence_authoritative")] = true;
        QJsonArray recent;
        recent.append(completed);
        completed[QStringLiteral("recent_workouts")] = recent;
        state = QString::fromUtf8(
            QJsonDocument(completed).toJson(
                QJsonDocument::Compact));
    }

    bool getWorkoutJson(const QString &sessionId, QString &json) override
    {
        QJsonObject reply;
        reply[QStringLiteral("found")] = false;
        reply[QStringLiteral("samples")] = QJsonArray();
        reply[QStringLiteral("truncated")] = false;
        reply[QStringLiteral("max_results")] = 500;
        for (const QJsonValue &value : importHistory) {
            if (!value.isObject())
                continue;
            const QJsonObject workout = value.toObject();
            if (workout.value(QStringLiteral("session_id")).toString()
                    != sessionId)
                continue;
            reply[QStringLiteral("found")] = true;
            reply[QStringLiteral("workout")] = workout;
            const QJsonArray samples =
                workoutSamplesBySession.value(
                    sessionId,
                    workout.value(
                        QStringLiteral("samples")).toArray());
            reply[QStringLiteral("samples")] = samples;
            reply[QStringLiteral("truncated")] =
                samples.size() > 1000;
            break;
        }
        json = QString::fromUtf8(
            QJsonDocument(reply).toJson(QJsonDocument::Compact));
        return true;
    }

    bool getWorkoutSamplesJson(
        const QString &sessionId, int offset, int limit,
        QString &json) override
    {
        if (suppressWorkoutSampleReadback)
            return false;
        QJsonObject reply;
        const QJsonObject workout =
            workoutStateBySession.value(sessionId);
        const QJsonArray allSamples =
            workoutSamplesBySession.value(sessionId);
        if (workout.isEmpty()) {
            reply[QStringLiteral("found")] = false;
            reply[QStringLiteral("retryable")] = false;
            reply[QStringLiteral("error")] =
                QStringLiteral("not_found");
        } else {
            const int boundedOffset = qMax(0, offset);
            const int boundedLimit = qBound(1, limit, 500);
            QJsonArray page;
            while (boundedOffset + page.size() < allSamples.size()
                   && page.size() < boundedLimit) {
                page.append(
                    allSamples.at(
                        boundedOffset + page.size()));
            }
            reply[QStringLiteral("found")] = true;
            reply[QStringLiteral("session_id")] = sessionId;
            reply[QStringLiteral("idempotency_key")] =
                workout.value(
                    QStringLiteral("idempotency_key"));
            reply[QStringLiteral("migration_id")] =
                workout.value(
                    QStringLiteral("migration_id"));
            reply[QStringLiteral("legacy_source_id")] =
                workout.value(
                    QStringLiteral("legacy_source_id"));
            reply[QStringLiteral("source_id")] =
                workout.value(
                    QStringLiteral("source_id"));
            reply[QStringLiteral("source_hash")] =
                workout.value(
                    QStringLiteral("source_hash"));
            reply[QStringLiteral("manifest_sha256")] =
                workout.value(
                    QStringLiteral("manifest_sha256"));
            reply[QStringLiteral("total_payload_sha256")] =
                workout.value(
                    QStringLiteral("total_payload_sha256"));
            reply[QStringLiteral("sample_count")] =
                allSamples.size();
            reply[QStringLiteral("chunk_count")] =
                workout.value(QStringLiteral("chunk_count"));
            reply[QStringLiteral("workout_metrics_count")] =
                workout.value(
                    QStringLiteral(
                        "workout_metrics_count"));
            reply[QStringLiteral("offset")] = boundedOffset;
            reply[QStringLiteral("limit")] = boundedLimit;
            reply[QStringLiteral("samples")] = page;
            reply[QStringLiteral("next_offset")] =
                boundedOffset + page.size();
            reply[QStringLiteral("truncated")] =
                boundedOffset + page.size() < allSamples.size();
            reply[QStringLiteral("retryable")] = false;
        }
        json = QString::fromUtf8(
            QJsonDocument(reply).toJson(QJsonDocument::Compact));
        return true;
    }

    CallResult importLegacyHealthBatch(
        const QString &payloadJson) override
    {
        ++healthImportCalls;
        lastImportPayload = payloadJson;
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(
            payloadJson.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError
                || !document.isObject()) {
            return CallResult::result(
                CallResult::Rejected,
                QStringLiteral("invalid health batch"));
        }
        const QJsonObject batch = document.object();
        if (rejectHealthImport) {
            QJsonObject rejected;
            rejected[QStringLiteral("accepted")] = false;
            rejected[QStringLiteral("persistence_authoritative")] =
                false;
            rejected[QStringLiteral("migration_version")] =
                batch.value(QStringLiteral("migration_version"));
            rejected[QStringLiteral("kind")] =
                batch.value(QStringLiteral("kind"));
            rejected[QStringLiteral("batch_sha256")] =
                batch.value(QStringLiteral("batch_sha256"));
            rejected[QStringLiteral("source_sha256")] =
                batch.value(QStringLiteral("source_sha256"));
            rejected[QStringLiteral("copied_count")] = 0;
            rejected[QStringLiteral("skipped_count")] = 0;
            rejected[QStringLiteral("failed_count")] = 1;
            rejected[QStringLiteral("row_count")] =
                batch.value(QStringLiteral("row_count"));
            rejected[QStringLiteral("next_offset")] =
                batch.value(QStringLiteral("offset"));
            rejected[QStringLiteral("retryable")] = false;
            rejected[QStringLiteral("accepted_source_ids")] =
                QJsonArray();
            rejected[QStringLiteral("destinations")] =
                QJsonArray();
            rejected[QStringLiteral("failed")] = QJsonArray{
                QJsonObject{
                    {QStringLiteral("source_id"),
                     QStringLiteral("batch")},
                    {QStringLiteral("error"),
                     QStringLiteral("injected conflict")},
                    {QStringLiteral("retryable"), false}}};
            rejected[QStringLiteral("error")] =
                QStringLiteral("injected conflict");
            CallResult result =
                CallResult::result(CallResult::Succeeded);
            result.response = QString::fromUtf8(
                QJsonDocument(rejected).toJson(
                    QJsonDocument::Compact));
            return result;
        }
        QJsonArray acceptedSourceIds;
        QJsonArray destinations;
        int copied = 0;
        int skipped = 0;
        const QJsonArray rows =
            batch.value(QStringLiteral("rows")).toArray();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            const QString kind =
                row.value(QStringLiteral("kind")).toString();
            const QString sourceId =
                row.value(QStringLiteral("source_id")).toString();
            const QString sourceKey = kind + QLatin1Char('\n')
                                      + sourceId;
            QString destinationId =
                healthDestinationBySource.value(sourceKey);
            const bool duplicate = !destinationId.isEmpty();
            if (destinationId.isEmpty()) {
                destinationId = QStringLiteral("health-")
                    + QString::number(
                        healthDestinationBySource.size() + 1);
                healthDestinationBySource.insert(
                    sourceKey, destinationId);
                ++copied;
            } else {
                ++skipped;
            }
            QJsonObject stored;
            stored[QStringLiteral("found")] = true;
            stored[QStringLiteral("migration_version")] =
                batch.value(QStringLiteral("migration_version"));
            stored[QStringLiteral("kind")] = kind;
            stored[QStringLiteral("source_id")] = sourceId;
            stored[QStringLiteral("source_hash")] =
                row.value(QStringLiteral("source_hash"));
            stored[QStringLiteral("payload_hash")] =
                row.value(QStringLiteral("source_hash"));
            stored[QStringLiteral("payload")] =
                row.value(QStringLiteral("payload"));
            stored[QStringLiteral("destination_type")] = kind;
            stored[QStringLiteral("destination_id")] =
                destinationId;
            stored[QStringLiteral("status")] =
                QStringLiteral("accepted");
            stored[QStringLiteral("source_path")] =
                batch.value(QStringLiteral("source_path"));
            stored[QStringLiteral("source_sha256")] =
                batch.value(QStringLiteral("source_sha256"));
            stored[QStringLiteral("batch_sha256")] =
                batch.value(QStringLiteral("batch_sha256"));
            stored[QStringLiteral("created_at_ms")] =
                static_cast<double>(
                    QDateTime::currentMSecsSinceEpoch());
            stored[QStringLiteral("updated_at_ms")] =
                stored.value(QStringLiteral("created_at_ms"));
            stored[QStringLiteral("retryable")] = false;
            if (!duplicate)
                importedHealthByDestination.insert(
                    destinationId, stored);

            acceptedSourceIds.append(sourceId);
            destinations.append(QJsonObject{
                {QStringLiteral("source_id"), sourceId},
                {QStringLiteral("destination_id"), destinationId},
                {QStringLiteral("destination_type"), kind},
                {QStringLiteral("status"),
                 duplicate ? QStringLiteral("skipped")
                           : QStringLiteral("copied")}
            });
        }
        QJsonObject reply;
        reply[QStringLiteral("accepted")] = true;
        reply[QStringLiteral("persistence_authoritative")] = true;
        reply[QStringLiteral("migration_version")] =
            batch.value(QStringLiteral("migration_version"));
        reply[QStringLiteral("kind")] =
            batch.value(QStringLiteral("kind"));
        reply[QStringLiteral("batch_sha256")] =
            batch.value(QStringLiteral("batch_sha256"));
        reply[QStringLiteral("accepted_batch_sha256")] =
            batch.value(QStringLiteral("batch_sha256"));
        reply[QStringLiteral("source_sha256")] =
            batch.value(QStringLiteral("source_sha256"));
        reply[QStringLiteral("copied_count")] = copied;
        reply[QStringLiteral("skipped_count")] = skipped;
        reply[QStringLiteral("failed_count")] = 0;
        reply[QStringLiteral("row_count")] = rows.size();
        reply[QStringLiteral("next_offset")] =
            batch.value(QStringLiteral("offset")).toInt()
            + rows.size();
        reply[QStringLiteral("retryable")] = false;
        reply[QStringLiteral("accepted_source_ids")] =
            acceptedSourceIds;
        reply[QStringLiteral("destinations")] = destinations;
        reply[QStringLiteral("failed")] = QJsonArray();

        if (ambiguousHealthImport) {
            return CallResult::result(
                CallResult::Ambiguous,
                QStringLiteral("health reply lost"));
        }
        CallResult result = CallResult::result(
            CallResult::Succeeded);
        result.response = QString::fromUtf8(
            QJsonDocument(reply).toJson(QJsonDocument::Compact));
        return result;
    }

    bool getImportedHealthRecord(
        const QString &destinationId, QString &json) override
    {
        ++healthReadCalls;
        QJsonObject reply;
        if (suppressHealthReadback
                || !importedHealthByDestination.contains(
                    destinationId)) {
            reply[QStringLiteral("found")] = false;
            reply[QStringLiteral("retryable")] = true;
            reply[QStringLiteral("error")] =
                QStringLiteral("readback unavailable");
        } else {
            reply = importedHealthByDestination.value(destinationId);
        }
        json = QString::fromUtf8(
            QJsonDocument(reply).toJson(QJsonDocument::Compact));
        return true;
    }

    bool getImportedHealthRecords(
        const QString &kind, int offset, int limit,
        QString &json) override
    {
        ++healthListCalls;
        QJsonArray records;
        for (const QJsonObject &record :
             importedHealthByDestination) {
            if (record.value(QStringLiteral("kind")).toString()
                    == kind)
                records.append(record);
        }
        QJsonArray page;
        const int boundedOffset = qMax(0, offset);
        const int boundedLimit = qBound(1, limit, 500);
        for (int i = boundedOffset;
             i < records.size()
                 && page.size() < boundedLimit; ++i)
            page.append(records.at(i));
        QJsonObject reply;
        reply[QStringLiteral("found")] = true;
        reply[QStringLiteral("kind")] = kind;
        reply[QStringLiteral("offset")] = boundedOffset;
        reply[QStringLiteral("limit")] = boundedLimit;
        reply[QStringLiteral("records")] = page;
        reply[QStringLiteral("next_offset")] =
            boundedOffset + page.size();
        reply[QStringLiteral("truncated")] =
            boundedOffset + page.size() < records.size();
        reply[QStringLiteral("retryable")] = false;
        json = QString::fromUtf8(
            QJsonDocument(reply).toJson(QJsonDocument::Compact));
        return true;
    }

    bool requestImportedHealthRecords(
        quint64 requestId,
        const QString &kind, int offset, int limit) override
    {
        if (asyncHealthListFailure) {
            ++healthListCalls;
            QTimer::singleShot(
                0, this, [this, requestId]() {
                    emit importedHealthRecordsReply(
                        requestId, false, QString(),
                        QStringLiteral(
                            "asynchronous health read failed"));
                });
            return true;
        }

        QString json;
        const bool built =
            getImportedHealthRecords(
                kind, offset, limit, json);
        QTimer::singleShot(
            0, this, [this, requestId, built, json]() {
                emit importedHealthRecordsReply(
                    requestId, built, json,
                    built
                        ? QString()
                        : QStringLiteral(
                            "asynchronous health read failed"));
            });
        return true;
    }

    bool requestHealthLatest(
        quint64 requestId,
        const QString &metric, int count) override
    {
        ++healthLatestCalls;
        QJsonArray records =
            healthLatestResponses.value(metric);
        while (records.size() > count)
            records.removeLast();
        const QString json =
            malformedHealthLatest
                ? QStringLiteral("{bad")
                : QString::fromUtf8(
                    QJsonDocument(
                        records).toJson(
                            QJsonDocument::Compact));
        QTimer::singleShot(
            0, this,
            [this, requestId, json]() {
                if (failHealthLatest)
                    emit healthDataReply(
                        requestId, false,
                        QString(),
                        QStringLiteral(
                            "health history unavailable"));
                else
                    emit healthDataReply(
                        requestId, true,
                        json, QString());
            });
        return true;
    }

    bool requestHealthAggregated(
        quint64 requestId, const QString &metric,
        qint64 fromMs, qint64 toMs,
        int bucketMinutes) override
    {
        ++healthAggregatedCalls;
        lastAggregatedFromMs = fromMs;
        lastAggregatedToMs = toMs;
        lastAggregatedBucketMinutes = bucketMinutes;
        const QString json =
            healthAggregatedResponses.value(
                metric, QStringLiteral("[]"));
        QTimer::singleShot(
            0, this,
            [this, requestId, json]() {
                if (failHealthLatest)
                    emit healthDataReply(
                        requestId, false,
                        QString(),
                        QStringLiteral(
                            "health history unavailable"));
                else
                    emit healthDataReply(
                        requestId, true,
                        json, QString());
            });
        return true;
    }

    void setStateUpdatesEnabled(bool enabled) override
    {
        updatesEnabled = enabled;
    }

    void setActiveState(
        bool active,
        bool paused = false,
        const QString &type = QStringLiteral("hike"),
        const QString &profile = QStringLiteral("low_power"))
    {
        QJsonObject object;
        object[QStringLiteral("active")] = active;
        object[QStringLiteral("paused")] = paused;
        object[QStringLiteral("status")] = active
            ? (paused ? QStringLiteral("paused") : QStringLiteral("active"))
            : QStringLiteral("idle");
        object[QStringLiteral("session_id")] =
            active ? QStringLiteral("session-42") : QString();
        object[QStringLiteral("workout_type")] = active ? type : QString();
        object[QStringLiteral("profile_id")] = active ? profile : QString();
        object[QStringLiteral("elapsed_seconds")] = active ? 123 : 0;
        object[QStringLiteral("source")] = QStringLiteral("powerd");
        object[QStringLiteral("persistence_authoritative")] = true;

        QJsonObject metrics;
        metrics[QStringLiteral("heart_rate")] = active ? 126 : 0;
        metrics[QStringLiteral("distance_m")] = active ? 456.0 : 0.0;
        metrics[QStringLiteral("elevation_gain_m")] = active ? 28.0 : 0.0;
        metrics[QStringLiteral("steps")] = active ? 640 : 0;
        object[QStringLiteral("metrics")] = metrics;
        state = QString::fromUtf8(
            QJsonDocument(object).toJson(QJsonDocument::Compact));
    }

    void forceStateSignal(const QString &json)
    {
        emit workoutStateChanged(json);
    }

private:
    CallResult importWorkoutV2(
        const QString &payloadJson, const QJsonObject &envelope)
    {
        const QString operation =
            envelope.value(
                QStringLiteral("operation")).toString();
        const QString key =
            envelope.value(
                QStringLiteral("idempotency_key")).toString();
        QJsonObject reply;
        reply[QStringLiteral("idempotency_key")] = key;
        reply[QStringLiteral("migration_id")] =
            envelope.value(QStringLiteral("migration_id"));
        reply[QStringLiteral("legacy_source_id")] =
            envelope.value(
                QStringLiteral("legacy_source_id"));
        reply[QStringLiteral("source_id")] =
            envelope.value(QStringLiteral("source_id"));
        reply[QStringLiteral("source_hash")] =
            envelope.value(QStringLiteral("source_hash"));
        reply[QStringLiteral("manifest_sha256")] =
            envelope.value(QStringLiteral("manifest_sha256"));
        reply[QStringLiteral("total_payload_sha256")] =
            envelope.value(
                QStringLiteral("total_payload_sha256"));
        reply[QStringLiteral("failed")] = QJsonArray();
        reply[QStringLiteral("accepted")] = true;
        reply[QStringLiteral("retryable")] = false;
        reply[QStringLiteral("operation")] = operation;

        if (operation == QLatin1String("manifest")) {
            const bool duplicate =
                workoutManifests.contains(key);
            workoutManifests.insert(key, envelope);
            manifestPayloads.insert(key, payloadJson);
            reply[QStringLiteral(
                "persistence_authoritative")] = false;
            reply[QStringLiteral("status")] =
                duplicate
                    ? QStringLiteral("duplicate_manifest")
                    : QStringLiteral("manifested");
            reply[QStringLiteral("sample_count")] =
                envelope.value(
                    QStringLiteral("sample_count"));
            reply[QStringLiteral("chunk_count")] =
                envelope.value(
                    QStringLiteral("chunk_count"));
            reply[QStringLiteral("workout_metrics_count")] =
                envelope.value(
                    QStringLiteral(
                        "workout_metrics")).toArray().size();
        } else {
            const QJsonObject manifest =
                workoutManifests.value(key);
            const int index =
                envelope.value(
                    QStringLiteral("chunk_index")).toInt();
            QMap<int, QJsonArray> &chunks =
                workoutChunks[key];
            const bool duplicate = chunks.contains(index);
            chunks.insert(
                index,
                envelope.value(
                    QStringLiteral("samples")).toArray());
            int sampleCount = 0;
            for (const QJsonArray &chunk : chunks)
                sampleCount += chunk.size();
            const int expectedChunks =
                manifest.value(
                    QStringLiteral("chunk_count")).toInt();
            const int expectedSamples =
                manifest.value(
                    QStringLiteral("sample_count")).toInt();
            const bool complete =
                chunks.size() == expectedChunks
                && sampleCount == expectedSamples;
            QString sessionId = importSessions.value(key);
            if (complete && sessionId.isEmpty()) {
                sessionId = QStringLiteral("powerd-import-")
                    + QString::number(
                        importSessions.size() + 1);
                importSessions.insert(key, sessionId);
                QJsonArray allSamples;
                for (int chunkIndex = 0;
                     chunkIndex < expectedChunks;
                     ++chunkIndex) {
                    const QJsonArray chunk =
                        chunks.value(chunkIndex);
                    for (const QJsonValue &sample : chunk)
                        allSamples.append(sample);
                }
                QJsonObject workout =
                    manifest.value(
                        QStringLiteral("workout")).toObject();
                workout[QStringLiteral("session_id")] =
                    sessionId;
                workout[QStringLiteral("active")] = false;
                workout[QStringLiteral("status")] =
                    QStringLiteral("completed");
                workout[QStringLiteral("workout_type")] =
                    workout.value(
                        QStringLiteral("type"));
                workout[QStringLiteral("source")] =
                    QStringLiteral("powerd");
                workout[QStringLiteral(
                    "persistence_authoritative")] = true;
                workout[QStringLiteral(
                    "idempotency_key")] = key;
                workout[QStringLiteral("migration_id")] = key;
                workout[QStringLiteral(
                    "manifest_sha256")] =
                    manifest.value(
                        QStringLiteral(
                            "manifest_sha256"));
                workout[QStringLiteral(
                    "total_payload_sha256")] =
                    manifest.value(
                        QStringLiteral(
                            "total_payload_sha256"));
                workout[QStringLiteral("sample_count")] =
                    expectedSamples;
                workout[QStringLiteral("chunk_count")] =
                    expectedChunks;
                workout[QStringLiteral("chunk_sha256")] =
                    manifest.value(
                        QStringLiteral("chunk_sha256"));
                workout[QStringLiteral("workout_metrics")] =
                    manifest.value(
                        QStringLiteral("workout_metrics"));
                workout[QStringLiteral(
                    "workout_metrics_count")] =
                    manifest.value(
                        QStringLiteral(
                            "workout_metrics")).toArray().size();
                workout[QStringLiteral("workout_payload")] =
                    manifest.value(
                        QStringLiteral("workout"));
                workoutSamplesBySession.insert(
                    sessionId, allSamples);
                workoutStateBySession.insert(
                    sessionId, workout);
                importHistory.prepend(workout);
            }
            reply[QStringLiteral(
                "persistence_authoritative")] =
                !sessionId.isEmpty();
            reply[QStringLiteral("status")] =
                !sessionId.isEmpty()
                    ? QStringLiteral("committed")
                    : (duplicate
                        ? QStringLiteral("duplicate_chunk")
                        : QStringLiteral("chunk_appended"));
            reply[QStringLiteral("chunk_count")] =
                envelope.value(
                    QStringLiteral("chunk_count"));
            reply[QStringLiteral("chunk_index")] = index;
            reply[QStringLiteral("chunk_sha256")] =
                envelope.value(
                    QStringLiteral("chunk_sha256"));
            reply[QStringLiteral(
                "appended_chunk_count")] = chunks.size();
            reply[QStringLiteral(
                "appended_sample_count")] = sampleCount;
            reply[QStringLiteral("sample_count")] =
                expectedSamples;
            reply[QStringLiteral(
                "workout_metrics_count")] =
                manifest.value(
                    QStringLiteral(
                        "workout_metrics")).toArray().size();
            if (!sessionId.isEmpty())
                reply[QStringLiteral("session_id")] =
                    sessionId;
        }
        importResponse = QString::fromUtf8(
            QJsonDocument(reply).toJson(
                QJsonDocument::Compact));
        if (ambiguousImport
                || (ambiguousAppend
                    && operation
                        == QLatin1String("append"))) {
            error = QStringLiteral(
                "reply lost after chunk import");
            return CallResult::result(
                CallResult::Ambiguous, error,
                QStringLiteral("import"));
        }
        CallResult result = CallResult::result(
            CallResult::Succeeded);
        result.response = importResponse;
        return result;
    }

    void emitStateIfEnabled()
    {
        if (updatesEnabled)
            emit workoutStateChanged(state);
    }
};

class TestWorkoutManager : public QObject
{
    Q_OBJECT

private:
    static QString sourceFile(const QString &relativePath)
    {
        QFile file(QStringLiteral(BOLIDE_FITNESS_SOURCE_DIR)
                   + QStringLiteral("/") + relativePath);
        if (!file.open(QIODevice::ReadOnly))
            return QString();
        return QString::fromUtf8(file.readAll());
    }

private slots:
    void offlineStartDoesNotBecomeActive()
    {
        FakeWorkoutBackend backend;
        backend.available = false;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);

        QVERIFY(!manager.startWorkout(QStringLiteral("hike")));
        QVERIFY(!manager.active());
        QVERIFY(!manager.backendAvailable());
        QVERIFY(!manager.lastError().isEmpty());
    }

    void rejectedStartDoesNotBecomeActive()
    {
        FakeWorkoutBackend backend;
        backend.rejectStart = true;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);

        QVERIFY(!manager.startWorkout(QStringLiteral("hike")));
        QVERIFY(!manager.active());
        QCOMPARE(backend.startCalls, 1);
        QVERIFY(manager.lastError().contains(
            QStringLiteral("profile activation")));
    }

    void ambiguousStartReconcilesSideEffectWithoutRetry()
    {
        FakeWorkoutBackend backend;
        backend.ambiguousStart = true;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);

        QVERIFY(manager.startWorkout(QStringLiteral("hike")));
        QVERIFY(manager.active());
        QVERIFY(!manager.reconciling());
        QCOMPARE(backend.startCalls, 1);
        QVERIFY(!manager.startWorkout(QStringLiteral("hike")));
        QCOMPARE(backend.startCalls, 1);
    }

    void ambiguousPauseAndStopReconcileSideEffects()
    {
        FakeWorkoutBackend backend;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);
        QVERIFY(manager.startWorkout(QStringLiteral("hike")));
        QSignalSpy completionSpy(
            &manager,
            &WorkoutManager::authoritativeWorkoutCompleted);

        backend.ambiguousPause = true;
        QVERIFY(manager.pauseWorkout());
        QVERIFY(manager.paused());
        QVERIFY(!manager.reconciling());
        QCOMPARE(backend.pauseCalls, 1);

        backend.ambiguousResume = true;
        QVERIFY(manager.resumeWorkout());
        QVERIFY(!manager.paused());
        QCOMPARE(backend.resumeCalls, 1);

        backend.ambiguousStop = true;
        QVERIFY(manager.stopWorkout());
        QVERIFY(!manager.active());
        QVERIFY(!manager.reconciling());
        QCOMPARE(backend.stopCalls, 1);
        QCOMPARE(completionSpy.count(), 1);
        QCOMPARE(completionSpy.first().at(0).toString(),
                 QStringLiteral("session-42"));
    }

    void ambiguousProfileReconcilesMapping()
    {
        FakeWorkoutBackend backend;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);
        backend.ambiguousProfile = true;

        QVERIFY(manager.setProfileForWorkout(
            QStringLiteral("hike"), QStringLiteral("balanced")));
        QCOMPARE(backend.profileCalls, 1);
        QCOMPARE(manager.profileForWorkout(QStringLiteral("hike")),
                 QStringLiteral("balanced"));
        QVERIFY(!manager.reconciling());
    }

    void lateAuthoritativeCompletionUsesStableSession()
    {
        FakeWorkoutBackend backend;
        backend.deferCompletionHistory = true;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);
        QVERIFY(manager.startWorkout(QStringLiteral("hike")));
        QSignalSpy completionSpy(
            &manager,
            &WorkoutManager::authoritativeWorkoutCompleted);

        QVERIFY(manager.stopWorkout());
        QCOMPARE(completionSpy.count(), 0);
        backend.publishCompletionHistory();
        QVERIFY(manager.refreshWorkoutState());
        QCOMPARE(completionSpy.count(), 1);
        QCOMPARE(completionSpy.first().at(0).toString(),
                 QStringLiteral("session-42"));
    }

    void unresolvedAmbiguitySuppressesDuplicateMutation()
    {
        FakeWorkoutBackend backend;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);
        manager.setDisplayVisible(true);
        backend.ambiguousStart = true;
        backend.stateReadFails = true;

        QVERIFY(!manager.startWorkout(QStringLiteral("hike")));
        QVERIFY(manager.reconciling());
        QVERIFY(!manager.canMutate());
        QCOMPARE(backend.startCalls, 1);

        QVERIFY(!manager.startWorkout(QStringLiteral("hike")));
        QCOMPARE(backend.startCalls, 1);

        backend.stateReadFails = false;
        QVERIFY(manager.refreshWorkoutState());
        QVERIFY(manager.active());
        QVERIFY(!manager.reconciling());
        QVERIFY(manager.canMutate());
        QCOMPARE(backend.startCalls, 1);
    }

    void reconciledNoSideEffectAllowsOneSafeRetry()
    {
        FakeWorkoutBackend backend;
        backend.ambiguousStart = true;
        backend.suppressStartSideEffect = true;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);

        QVERIFY(!manager.startWorkout(QStringLiteral("hike")));
        QVERIFY(!manager.reconciling());
        QVERIFY(manager.canMutate());
        QCOMPARE(backend.startCalls, 1);

        backend.suppressStartSideEffect = false;
        QVERIFY(manager.startWorkout(QStringLiteral("hike")));
        QCOMPARE(backend.startCalls, 2);
        QVERIFY(manager.active());
    }

    void companionImportQueueReplaysAndRemainsReadable()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        FakeWorkoutBackend backend;
        WorkoutImportSpool spool(
            temp.filePath(QStringLiteral("pending-imports")));
        WorkoutImportManager imports;
        imports.setSpool(&spool);
        imports.setWorkoutBackend(&backend);

        QVariantMap workout;
        workout[QStringLiteral("type")] =
            QStringLiteral("hike");
        workout[QStringLiteral("startTime")] =
            QDateTime::currentSecsSinceEpoch() - 600;
        workout[QStringLiteral("duration")] = 600;
        workout[QStringLiteral("distance")] = 1200.0;
        workout[QStringLiteral("avgHR")] = 120;
        workout[QStringLiteral("maxHR")] = 145;
        workout[QStringLiteral("calories")] = 80;

        QVariantList samples;
        QVariantMap point;
        point[QStringLiteral("timestamp")] =
            workout.value(QStringLiteral("startTime"));
        point[QStringLiteral("latitude")] = 48.8;
        point[QStringLiteral("longitude")] = 2.35;
        point[QStringLiteral("altitude")] = 42.0;
        point[QStringLiteral("speed")] = 2.0;
        point[QStringLiteral("heartRate")] = 122;
        samples.append(point);

        const QVariantMap accepted =
            imports.enqueueWorkout(workout, samples);
        QVERIFY(accepted.value(QStringLiteral("accepted")).toBool());
        QVERIFY(accepted.value(QStringLiteral("authoritative")).toBool());
        QCOMPARE(backend.importCalls, 1);
        QCOMPARE(spool.count(), 0);
        QVERIFY(!accepted.contains(QStringLiteral("record_id")));

        QVariantMap authoritativeReply;
        QVERIFY(backend.getAuthoritativeWorkout(
            accepted.value(QStringLiteral("session_id")).toString(),
            authoritativeReply));
        QVERIFY(authoritativeReply.value(
            QStringLiteral("found")).toBool());
        const QVariantMap readable =
            WorkoutBackend::normalizedWorkout(
                authoritativeReply.value(
                    QStringLiteral("workout")).toMap());
        QVERIFY(readable.value(QStringLiteral("authoritative")).toBool());
        const QVariantList authoritativeSamples =
            authoritativeReply.value(
                QStringLiteral("samples")).toList();
        QCOMPARE(authoritativeSamples.size(), 1);

        QVariantList exportTrack;
        exportTrack = authoritativeSamples;
        FitExporter exporter;
        QVERIFY(!exporter.exportWorkout(
            readable, exportTrack, QVariantMap()).isEmpty());

        const QVariantMap duplicate =
            imports.enqueueWorkout(workout, samples);
        QVERIFY(duplicate.value(QStringLiteral("duplicate")).toBool());
        QVERIFY(duplicate.value(QStringLiteral("authoritative")).toBool());
        QCOMPARE(backend.importCalls, 2);
        QCOMPARE(spool.count(), 0);

        QVariantMap collision = workout;
        collision[QStringLiteral("idempotency_key")] =
            accepted.value(QStringLiteral("idempotency_key"));
        collision[QStringLiteral("duration")] = 601;
        const QVariantMap collisionResult =
            imports.enqueueWorkout(collision, samples);
        QCOMPARE(collisionResult.value(QStringLiteral("status")).toString(),
                 QStringLiteral("failure"));
        QCOMPARE(spool.count(), 1);
    }

    // libdbus aborts the process on an empty value in a published map.
    void normalizedWorkoutLeavesOutWhatWasNotMeasured()
    {
        const QVariantMap workout = WorkoutBackend::normalizedWorkout(
            QVariantMap{
                {QStringLiteral("workout_type"), QStringLiteral("yoga")},
                {QStringLiteral("metrics"), QVariantMap{
                    {QStringLiteral("elapsed_seconds"), 60},
                    {QStringLiteral("hr_avg"),
                     QVariant::fromValue(nullptr)}}},
                {QStringLiteral("laps"), QVariantList{
                    QVariant(), QVariantMap{
                        {QStringLiteral("distance"), QVariant()},
                        {QStringLiteral("seconds"), 5}}}}});
        QCOMPARE(workout.value(QStringLiteral("duration")).toInt(), 60);
        QVERIFY(!workout.contains(QStringLiteral("calories")));
        QVERIFY(!workout.contains(QStringLiteral("avgHR")));
        QVERIFY(!workout.value(QStringLiteral("metrics")).toMap()
                     .contains(QStringLiteral("hr_avg")));
        QCOMPARE(workout.value(QStringLiteral("laps")).toList(),
                 QVariantList{QVariant(QVariantMap{
                     {QStringLiteral("seconds"), 5}})});
    }

    void ambiguousImportRemainsQueuedAndReplaysAfterRestart()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString spoolPath = temp.filePath(
            QStringLiteral("pending-imports"));
        QString firstImportPayload;

        FakeWorkoutBackend backend;
        {
            backend.ambiguousImport = true;
            WorkoutImportSpool spool(spoolPath);
            WorkoutImportManager imports;
            imports.setSpool(&spool);
            imports.setWorkoutBackend(&backend);

            QVariantMap workout;
            workout[QStringLiteral("type")] =
                QStringLiteral("outdoor_run");
            workout[QStringLiteral("startTime")] =
                QDateTime::currentSecsSinceEpoch() - 60;
            workout[QStringLiteral("duration")] = 60;
            const QVariantMap accepted =
                imports.enqueueWorkout(workout, QVariantList());
            QVERIFY(accepted.value(QStringLiteral("accepted")).toBool());
            QVERIFY(!accepted.value(
                QStringLiteral("authoritative")).toBool());
            QVERIFY(accepted.value(QStringLiteral("retryable")).toBool());
            QCOMPARE(spool.count(), 1);
            firstImportPayload = backend.lastImportPayload;
        }

        WorkoutImportSpool reopenedSpool(spoolPath);
        backend.ambiguousImport = false;
        WorkoutImportManager imports;
        imports.setSpool(&reopenedSpool);
        imports.setWorkoutBackend(&backend);

        const QVariantMap replayed =
            imports.replayPendingImports(10);
        QCOMPARE(replayed.value(QStringLiteral("replayed")).toInt(), 1);
        QCOMPARE(backend.importCalls, 2);
        QCOMPARE(backend.lastImportPayload, firstImportPayload);
        QCOMPARE(reopenedSpool.count(), 0);
        QVariantList authoritative;
        QVERIFY(backend.getAuthoritativeRecentWorkouts(
            10, authoritative));
        QCOMPARE(authoritative.size(), 1);
    }

    void unavailableImportQueuesThenReplaysOnPowerdAvailability()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        WorkoutImportSpool spool(
            temp.filePath(QStringLiteral("pending-imports")));
        WorkoutImportManager imports;
        imports.setSpool(&spool);

        QVariantMap workout;
        workout[QStringLiteral("type")] =
            QStringLiteral("hike");
        workout[QStringLiteral("startTime")] =
            QDateTime::currentSecsSinceEpoch() - 300;
        workout[QStringLiteral("duration")] = 300;

        const QVariantMap queued =
            imports.enqueueWorkout(workout, QVariantList());
        QVERIFY(queued.value(QStringLiteral("accepted")).toBool());
        QVERIFY(queued.value(QStringLiteral("retryable")).toBool());
        QVERIFY(queued.contains(QStringLiteral("record_id")));
        QCOMPARE(spool.count(), 1);

        FakeWorkoutBackend backend;
        imports.setWorkoutBackend(&backend);
        const QVariantMap replayed =
            imports.replayPendingImports(10);
        QCOMPARE(replayed.value(QStringLiteral("replayed")).toInt(), 1);
        QCOMPARE(spool.count(), 0);
        QVariantList authoritative;
        QVERIFY(backend.getAuthoritativeRecentWorkouts(
            10, authoritative));
        QCOMPARE(authoritative.size(), 1);
    }

    void companionImportQueueIsBoundedAndRetryable()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        WorkoutImportSpool spool(
            temp.filePath(QStringLiteral("pending-imports")));
        WorkoutImportManager imports;
        imports.setSpool(&spool);
        const qint64 baseStart =
            QDateTime::currentSecsSinceEpoch() - 1000;

        for (int i = 0; i < 100; ++i) {
            QVariantMap workout;
            workout[QStringLiteral("type")] =
                QStringLiteral("other");
            workout[QStringLiteral("startTime")] =
                baseStart - i - 1;
            workout[QStringLiteral("duration")] = 1;
            const QVariantMap result =
                imports.enqueueWorkout(workout, QVariantList());
            QVERIFY(result.value(QStringLiteral("accepted")).toBool());
        }

        QVariantMap overflow;
        overflow[QStringLiteral("type")] = QStringLiteral("other");
        overflow[QStringLiteral("startTime")] =
            baseStart - 2000;
        overflow[QStringLiteral("duration")] = 1;
        const QVariantMap retry =
            imports.enqueueWorkout(overflow, QVariantList());
        QCOMPARE(retry.value(QStringLiteral("status")).toString(),
                 QStringLiteral("retryable"));
        QVERIFY(!retry.value(QStringLiteral("accepted")).toBool());
        QCOMPARE(spool.count(), 100);
    }

    void simulatedReadinessPolicyDoesNotPersist()
    {
        Database database;
        ReadinessScore readiness;
        readiness.setDatabase(&database);
        readiness.setPersistencePolicy(
            ReadinessScore::ReadOnlyPersistence);
        readiness.recompute();
        QVERIFY(!database.storeDailyMetric(
            QDate::currentDate(),
            QStringLiteral("readiness_score"), 90.0));
        QCOMPARE(readiness.score(), 0);
    }

    void legacyDatabaseUsesNestedSourceOnlyWhenCanonicalIsAbsent()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        QVERIFY(QDir(temp.path()).mkdir(QStringLiteral("bolide-fitness")));
        const QString nested = temp.filePath(QStringLiteral("bolide-fitness/fitness.db"));
        sqlite3 *source = nullptr;
        QCOMPARE(sqlite3_open(nested.toUtf8().constData(), &source), SQLITE_OK);
        const auto closeSource = [](sqlite3 *db) { sqlite3_close(db); };
        std::unique_ptr<sqlite3, decltype(closeSource)> writer(source, closeSource);
        QCOMPARE(sqlite3_exec(writer.get(),
                             "PRAGMA journal_mode=WAL;"
                             "CREATE TABLE workouts (id INTEGER PRIMARY KEY);"
                             "INSERT INTO workouts VALUES (1);",
                             nullptr, nullptr, nullptr), SQLITE_OK);
        const auto walPath = nested + QStringLiteral("-wal");
        const auto readWal = [&] {
            QFile wal(walPath);
            return wal.open(QIODevice::ReadOnly) ? wal.readAll() : QByteArray();
        };
        const auto walBefore = readWal();
        QVERIFY(!walBefore.isEmpty());

        Database database;
        QVERIFY(database.openLegacySource(temp.path()));
        QCOMPARE(database.legacySourcePath(), nested);
        QCOMPARE(database.legacyMigrationRowCount(QStringLiteral("workout")), 1);
        const auto nestedHash = database.legacySourceSha256();
        QVERIFY(!nestedHash.isEmpty());
        QVERIFY(!QFileInfo::exists(temp.filePath(QStringLiteral("fitness.db"))));
        QVERIFY(!database.storeDailyMetric(QDate::currentDate(), QStringLiteral("resting_hr"), 60));
        QCOMPARE(database.legacySourceSha256(), nestedHash);
        QCOMPARE(readWal(), walBefore);
        database.close();
        writer.reset();

        const QString canonical = temp.filePath(QStringLiteral("fitness.db"));
        QVERIFY(QFile::copy(nested, canonical));
        QVERIFY(database.openLegacySource(temp.path()));
        QCOMPARE(database.legacySourcePath(), canonical);
    }

    void legacyDatabaseAuditIsReadOnlyStableAndVersioned()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path = temp.filePath(
            QStringLiteral("fitness.db"));
        sqlite3 *source = nullptr;
        QCOMPARE(sqlite3_open(path.toUtf8().constData(), &source),
                 SQLITE_OK);
        const char *fixtureSql = R"SQL(
CREATE TABLE workouts (
 id INTEGER PRIMARY KEY AUTOINCREMENT, type TEXT, start_time INTEGER,
 end_time INTEGER, duration_seconds INTEGER, distance_m REAL,
 elevation_gain_m REAL, calories INTEGER, avg_hr INTEGER, max_hr INTEGER,
 avg_pace REAL, profile_id TEXT, metadata TEXT);
CREATE TABLE workout_samples (
 id INTEGER PRIMARY KEY AUTOINCREMENT, workout_id INTEGER, sensor TEXT,
 timestamp INTEGER, value REAL);
CREATE TABLE workout_metrics (
 id INTEGER PRIMARY KEY AUTOINCREMENT, workout_id INTEGER, metric_id TEXT,
 value REAL, metadata TEXT);
CREATE TABLE gps_tracks (
 id INTEGER PRIMARY KEY AUTOINCREMENT, workout_id INTEGER, timestamp INTEGER,
 latitude REAL, longitude REAL, altitude REAL, speed REAL,
 bearing REAL, accuracy REAL);
CREATE TABLE daily_metrics (
 id INTEGER PRIMARY KEY AUTOINCREMENT, date TEXT, metric_id TEXT,
 value REAL, metadata TEXT);
CREATE TABLE sleep_sessions (
 id INTEGER PRIMARY KEY AUTOINCREMENT, start_time INTEGER, end_time INTEGER,
 duration_minutes INTEGER, quality_score REAL, deep_minutes INTEGER,
 light_minutes INTEGER, rem_minutes INTEGER, awake_minutes INTEGER,
 metadata TEXT);
CREATE TABLE user_profile (key TEXT PRIMARY KEY, value TEXT);
CREATE TABLE workout_import_queue (
 id INTEGER PRIMARY KEY AUTOINCREMENT, idempotency_key TEXT UNIQUE,
 payload_json TEXT, status TEXT, created_at INTEGER, attempts INTEGER,
 last_attempt_at INTEGER, last_error TEXT);
INSERT INTO workouts
 (type,start_time,end_time,duration_seconds,distance_m,elevation_gain_m,
  calories,avg_hr,max_hr,avg_pace,profile_id,metadata)
 VALUES ('hike',1000,1600,600,1200,42,80,122,145,300,'low_power',
  '{"legacy_note":"source-owned","source_format":3}');
INSERT INTO workout_samples (workout_id,sensor,timestamp,value)
 VALUES (1,'hr',1000000,122);
INSERT INTO workout_metrics (workout_id,metric_id,value,metadata)
 VALUES (1,'hill_score',44,'{"plugin":"terrain-v2"}');
INSERT INTO gps_tracks
 (workout_id,timestamp,latitude,longitude,altitude,speed,bearing,accuracy)
 VALUES (1,1000000,48.8,2.35,42,2.0,0,5);
INSERT INTO sleep_sessions
 (start_time,end_time,duration_minutes,quality_score,deep_minutes,
  light_minutes,rem_minutes,awake_minutes)
 VALUES (2000,5600,60,88,20,25,10,5);
INSERT INTO daily_metrics (date,metric_id,value)
 VALUES ('2026-11-18','daily_steps',1234);
INSERT INTO user_profile (key,value) VALUES ('steps_goal','10000');
INSERT INTO workout_import_queue
 (idempotency_key,payload_json,status,created_at,attempts)
 VALUES ('legacy-sync-1','{"workout":{"type":"hike"}}','pending',1700000000,0);
PRAGMA user_version=1;
)SQL";
        char *error = nullptr;
        QCOMPARE(sqlite3_exec(
            source, fixtureSql, nullptr, nullptr, &error), SQLITE_OK);
        sqlite3_free(error);
        sqlite3_stmt *sampleInsert = nullptr;
        QCOMPARE(sqlite3_prepare_v2(
            source,
            "INSERT INTO workout_samples "
            "(workout_id,sensor,timestamp,value) "
            "VALUES(1,?,?,?)",
            -1, &sampleInsert, nullptr), SQLITE_OK);
        const QByteArray largeSensor =
            QByteArray(320, 'x');
        for (int i = 0; i < 1200; ++i) {
            sqlite3_reset(sampleInsert);
            sqlite3_clear_bindings(sampleInsert);
            sqlite3_bind_text(
                sampleInsert, 1,
                largeSensor.constData(), -1,
                SQLITE_TRANSIENT);
            sqlite3_bind_int64(
                sampleInsert, 2, 1000001 + i);
            sqlite3_bind_double(
                sampleInsert, 3, 100 + (i % 80));
            QCOMPARE(sqlite3_step(sampleInsert), SQLITE_DONE);
        }
        QCOMPARE(sqlite3_finalize(sampleInsert), SQLITE_OK);
        QCOMPARE(sqlite3_close(source), SQLITE_OK);

        QFile beforeFile(path);
        QVERIFY(beforeFile.open(QIODevice::ReadOnly));
        const QByteArray beforeBytes = beforeFile.readAll();
        const QString beforeHash = QString::fromLatin1(
            QCryptographicHash::hash(
                beforeBytes, QCryptographicHash::Sha256).toHex());

        Database database;
        QVERIFY(database.open(path));
        QVERIFY(!database.storeDailyMetric(
            QDate(2026, 11, 18),
            QStringLiteral("readiness_score"), 99));
        QVERIFY(!database.setUserProfile(
            QVariantMap{{QStringLiteral("steps_goal"),
                         QStringLiteral("20000")}}));

        const QVariantMap audit = database.legacyMigrationAudit();
        QVERIFY(audit.value(QStringLiteral("source_stable")).toBool());
        QVERIFY(audit.value(QStringLiteral("read_only")).toBool());
        QCOMPARE(audit.value(QStringLiteral(
            "source_sha256_before")).toString(), beforeHash);
        QCOMPARE(audit.value(QStringLiteral(
            "source_sha256_after")).toString(), beforeHash);
        QCOMPARE(audit.value(QStringLiteral(
            "source_files_before")),
            audit.value(QStringLiteral("source_files_after")));
        const QVariantMap counts =
            audit.value(QStringLiteral("row_counts")).toMap();
        QCOMPARE(counts.value(QStringLiteral("workout")).toInt(), 1);
        QCOMPARE(counts.value(
            QStringLiteral("sleep_session")).toInt(), 1);
        QCOMPARE(counts.value(
            QStringLiteral("daily_metric")).toInt(), 1);
        QCOMPARE(counts.value(
            QStringLiteral("user_profile")).toInt(), 1);
        QCOMPARE(counts.value(
            QStringLiteral("sync_import")).toInt(), 1);

        const QVariantList rows = database.legacyMigrationRows(
            QStringLiteral("workout"), 0, 10);
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().toMap().value(
            QStringLiteral("source_id")).toString(),
            QStringLiteral("fitness-db:workout:1"));
        QVERIFY(!rows.first().toMap().value(
            QStringLiteral("source_hash")).toString().isEmpty());
        const QVariantMap migratedPayload =
            rows.first().toMap().value(
                QStringLiteral("payload")).toMap();
        QCOMPARE(migratedPayload.value(
            QStringLiteral("metadata")).toMap().value(
                QStringLiteral("legacy_note")).toString(),
            QStringLiteral("source-owned"));
        QCOMPARE(migratedPayload.value(
            QStringLiteral("metrics")).toList().size(), 1);

        LegacyMigrationManager migration(
            temp.filePath(QStringLiteral("migration-reports")));
        migration.setDatabase(&database);
        FakeWorkoutBackend migrationBackend;
        HealthRecordSpool healthSpool(
            temp.filePath(QStringLiteral("migration-health-spool")));
        HealthRecordManager healthManager;
        healthManager.setSpool(&healthSpool);
        healthManager.setWorkoutBackend(&migrationBackend);
        migration.setWorkoutBackend(&migrationBackend);
        migration.setHealthRecordManager(&healthManager);
        migrationBackend.ambiguousImport = true;
        const QVariantMap migrationAudit =
            migration.auditSource();
        QCOMPARE(migrationAudit.value(
            QStringLiteral("state")).toString(),
            QStringLiteral("ready_for_import"));
        QVERIFY(migrationAudit.value(
            QStringLiteral("contract_available")).toBool());
        const QVariantMap batch =
            migration.prepareBatch(
                QStringLiteral("workout"), 0, 100);
        QCOMPARE(batch.value(
            QStringLiteral("row_count")).toInt(), 1);
        QVERIFY(!batch.value(
            QStringLiteral("batch_sha256")).toString().isEmpty());
        QVERIFY(QFileInfo(
            temp.filePath(QStringLiteral(
                "migration-reports/migration-batch-v1.json"))).isFile());
        QVERIFY(QFileInfo(
            temp.filePath(QStringLiteral(
                "migration-reports/migration-checkpoint-v1.json"))).isFile());
        const QVariantMap ambiguousMigration =
            migration.runNextBatch();
        QCOMPARE(ambiguousMigration.value(
            QStringLiteral("copied_rows")).toInt(), 0);
        QCOMPARE(ambiguousMigration.value(
            QStringLiteral("state")).toString(),
            QStringLiteral("migration_ack_ambiguous"));
        QCOMPARE(migrationBackend.importCalls, 1);

        migrationBackend.ambiguousImport = false;
        migrationBackend.ambiguousAppend = true;
        const QVariantMap ambiguousAppendMigration =
            migration.runNextBatch();
        QCOMPARE(ambiguousAppendMigration.value(
            QStringLiteral("state")).toString(),
            QStringLiteral("migration_ack_ambiguous"));
        QCOMPARE(ambiguousAppendMigration.value(
            QStringLiteral("copied_rows")).toInt(), 0);
        QCOMPARE(migrationBackend.importCalls, 3);
        migrationBackend.ambiguousAppend = false;
        migrationBackend.suppressWorkoutSampleReadback = true;
        const QVariantMap missingSamplePage =
            migration.runNextBatch();
        QCOMPARE(missingSamplePage.value(
            QStringLiteral("state")).toString(),
            QStringLiteral("migration_readback_ambiguous"));
        QCOMPARE(missingSamplePage.value(
            QStringLiteral("copied_rows")).toInt(), 0);
        migrationBackend.suppressWorkoutSampleReadback = false;
        migrationBackend.ambiguousHealthImport = true;
        const QVariantMap ambiguousHealthMigration =
            migration.runNextBatch();
        QCOMPARE(ambiguousHealthMigration.value(
            QStringLiteral("state")).toString(),
            QStringLiteral("migration_readback_ambiguous"));
        QCOMPARE(ambiguousHealthMigration.value(
            QStringLiteral("next_offset")).toInt(), 0);
        QVERIFY(migrationBackend.importCalls > 7);
        const int committedWorkoutCalls =
            migrationBackend.importCalls;
        QVERIFY(ambiguousHealthMigration.value(
            QStringLiteral("sample_count")).toInt() > 1000);
        QVERIFY(ambiguousHealthMigration.value(
            QStringLiteral("chunk_count")).toInt() > 1);
        QVERIFY(ambiguousHealthMigration.value(
            QStringLiteral(
                "initial_readback_truncated")).toBool());
        QCOMPARE(migrationBackend.healthImportCalls, 1);
        migrationBackend.ambiguousHealthImport = false;
        const QVariantMap migrated =
            migration.runNextBatch();
        QCOMPARE(migrated.value(
            QStringLiteral("copied_rows")).toInt(), 1);
        QCOMPARE(migrated.value(
            QStringLiteral("state")).toString(),
            QStringLiteral("health_batch_complete"));
        QCOMPARE(migrated.value(
            QStringLiteral("kind")).toString(),
            QStringLiteral("sleep_session"));
        QCOMPARE(migrationBackend.importCalls,
                 committedWorkoutCalls);
        QCOMPARE(migrationBackend.healthImportCalls, 2);
        QCOMPARE(migrationBackend.healthReadCalls, 1);
        const QString migratedWorkoutPayload =
            migrationBackend.manifestPayloads.value(
                QStringLiteral("legacy-v1-")
                + rows.first().toMap().value(
                    QStringLiteral("source_hash")).toString());
        const QJsonObject migratedEnvelope =
            QJsonDocument::fromJson(
                migratedWorkoutPayload.toUtf8()).object();
        QCOMPARE(migratedEnvelope.value(
            QStringLiteral("source_id")).toString(),
            QStringLiteral("fitness-db:workout:1"));
        QCOMPARE(migratedEnvelope.value(
            QStringLiteral("legacy_source_id")).toString(),
            QStringLiteral("fitness-db:workout:1"));
        QCOMPARE(migratedEnvelope.value(
            QStringLiteral("source_hash")).toString(),
            rows.first().toMap().value(
                QStringLiteral("source_hash")).toString());
        QCOMPARE(migratedEnvelope.value(
            QStringLiteral("workout")).toObject().value(
                QStringLiteral("metadata")).toObject().value(
                    QStringLiteral("legacy_note")).toString(),
            QStringLiteral("source-owned"));
        QCOMPARE(migratedEnvelope.value(
            QStringLiteral("workout_metrics")).toArray().size(), 1);
        QCOMPARE(migratedEnvelope.value(
            QStringLiteral("workout_metrics")).toArray().first()
                .toObject().value(
                    QStringLiteral("metadata")).toObject().value(
                        QStringLiteral("plugin")).toString(),
            QStringLiteral("terrain-v2"));
        const QVariantMap dailyMigrated =
            migration.runNextBatch();
        QCOMPARE(dailyMigrated.value(
            QStringLiteral("kind")).toString(),
            QStringLiteral("daily_metric"));
        const QVariantMap profileMigrated =
            migration.runNextBatch();
        QCOMPARE(profileMigrated.value(
            QStringLiteral("kind")).toString(),
            QStringLiteral("user_profile"));
        const QVariantMap syncMigrated =
            migration.runNextBatch();
        QCOMPARE(syncMigrated.value(
            QStringLiteral("kind")).toString(),
            QStringLiteral("sync_import"));
        const QVariantMap complete =
            migration.runNextBatch();
        QCOMPARE(complete.value(
            QStringLiteral("state")).toString(),
            QStringLiteral("migration_complete"));
        QCOMPARE(complete.value(
            QStringLiteral("next_offsets")).toMap()
                .value(QStringLiteral("workout")).toInt(), 1);
        QCOMPARE(migrationBackend.healthImportCalls, 5);
        QCOMPARE(migrationBackend.healthReadCalls, 4);
        QCOMPARE(healthSpool.count(), 0);
        database.close();

        QFile afterFile(path);
        QVERIFY(afterFile.open(QIODevice::ReadOnly));
        QCOMPARE(QString::fromLatin1(QCryptographicHash::hash(
                     afterFile.readAll(),
                     QCryptographicHash::Sha256).toHex()),
                 beforeHash);

        QVERIFY(database.open(path));
        QCOMPARE(database.recentWorkouts(10).size(), 1);
        LegacyMigrationManager resumedMigration(
            temp.filePath(QStringLiteral("migration-reports")));
        resumedMigration.setDatabase(&database);
        resumedMigration.setWorkoutBackend(&migrationBackend);
        resumedMigration.setHealthRecordManager(&healthManager);
        const QVariantMap resumedAudit =
            resumedMigration.auditSource();
        QCOMPARE(resumedAudit.value(
            QStringLiteral("state")).toString(),
            QStringLiteral("ready_for_import"));
        const QVariantMap resumedBatch =
            resumedMigration.prepareBatch(
                QStringLiteral("workout"), 0, 100);
        QCOMPARE(resumedBatch.value(
            QStringLiteral("batch_sha256")).toString(),
            batch.value(QStringLiteral("batch_sha256")).toString());
        QCOMPARE(resumedBatch.value(
            QStringLiteral("rows")).toList().first().toMap()
                .value(QStringLiteral("source_hash")).toString(),
            rows.first().toMap().value(
                QStringLiteral("source_hash")).toString());
        const QVariantMap resumedRun =
            resumedMigration.runNextBatch();
        QCOMPARE(resumedRun.value(
            QStringLiteral("copied_rows")).toInt(), 0);
        QCOMPARE(resumedRun.value(
            QStringLiteral("state")).toString(),
            QStringLiteral("migration_complete"));
        QCOMPARE(migrationBackend.importCalls,
                 committedWorkoutCalls);
        QCOMPARE(migrationBackend.healthImportCalls, 5);
        database.close();
    }

    void reopenedManagerReconstructsAuthoritativeState()
    {
        FakeWorkoutBackend backend;
        backend.setActiveState(true, false, QStringLiteral("hike"),
                               QStringLiteral("low_power"));

        {
            WorkoutManager closingManager;
            closingManager.setWorkoutBackend(&backend);
            QVERIFY(closingManager.active());
            QCOMPARE(closingManager.workoutType(),
                     QStringLiteral("hike"));
        }
        QCOMPARE(backend.stopCalls, 0);
        QCOMPARE(backend.startCalls, 0);

        WorkoutManager reopenedManager;
        reopenedManager.setWorkoutBackend(&backend);
        QVERIFY(reopenedManager.active());
        QVERIFY(!reopenedManager.paused());
        QCOMPARE(reopenedManager.elapsedSeconds(), 123);
        QCOMPARE(reopenedManager.heartRate(), 126);
        QCOMPARE(reopenedManager.sessionId(),
                 QStringLiteral("session-42"));
        QCOMPARE(backend.getStateCalls, 2);
        QCOMPARE(backend.stopCalls, 0);
        QCOMPARE(backend.startCalls, 0);
    }

    void dbusReopenAndReconnectPreservePowerdWorkout()
    {
        if (qgetenv(
                "DBUS_SYSTEM_BUS_ADDRESS")
                != qgetenv(
                    "DBUS_SESSION_BUS_ADDRESS"))
            QSKIP(
                "run this transport test through "
                "the test_workoutmanager CTest "
                "entry point");

        ReopenPowerdFixture service;
        QVERIFY(service.ready());
        service.setState(123, 126, 456.0, 640);

        {
            PowerdWorkoutBackend backend;
            WorkoutManager manager;
            manager.setWorkoutBackend(&backend);
            QVERIFY(manager.active());
            QVERIFY(manager.powerdAvailable());
            QCOMPARE(manager.sessionId(),
                     QStringLiteral("powerd-session-42"));
            QCOMPARE(manager.workoutType(),
                     QStringLiteral("hike"));
            QCOMPARE(manager.dataSource(),
                     QStringLiteral("powerd"));
            QVERIFY(manager.persistenceAuthoritative());
            QCOMPARE(manager.elapsedSeconds(), 123);
            QCOMPARE(manager.heartRate(), 126);
            QCOMPARE(manager.distance(), 456.0);
            QCOMPARE(manager.steps(), 640);
            QCOMPARE(service.startCalls(), 0);
            QCOMPARE(service.stopCalls(), 0);
            QCOMPARE(service.stateReads(), 1);

            manager.setDisplayVisible(true);
            QVERIFY(manager.statePollingActive());
            QCOMPARE(service.stateReads(), 2);
            manager.setDisplayVisible(false);
            QVERIFY(!manager.statePollingActive());
            QCOMPARE(service.stateReads(), 2);
            QVERIFY(!manager.heartRateFromStrap());
            service.setState(184, 129, 789.0, 901, QStringLiteral("strap"));
            manager.setDisplayVisible(true);
            QVERIFY(manager.statePollingActive());
            QCOMPARE(manager.sessionId(),
                     QStringLiteral("powerd-session-42"));
            QCOMPARE(manager.elapsedSeconds(), 184);
            QCOMPARE(manager.heartRate(), 129);
            QVERIFY(manager.heartRateFromStrap());
            QCOMPARE(manager.distance(), 789.0);
            QCOMPARE(manager.steps(), 901);
            QCOMPARE(service.startCalls(), 0);
            QCOMPARE(service.stopCalls(), 0);
            QCOMPARE(service.stateReads(), 3);

            QVERIFY(service.setOnline(false));
            QTRY_VERIFY(!manager.powerdAvailable());
            QVERIFY(!manager.canMutate());
            QVERIFY(!manager.statePollingActive());
            QCOMPARE(manager.sessionId(),
                     QStringLiteral("powerd-session-42"));
            QCOMPARE(manager.elapsedSeconds(), 184);
            QCOMPARE(manager.heartRate(), 129);
            QVERIFY(manager.lastError().contains(
                QStringLiteral("last-known")));

            service.setState(
                247, 132, 1024.0, 1120);
            QVERIFY(service.setOnline(true));
            QTRY_COMPARE(
                manager.elapsedSeconds(), 247);
            QVERIFY(manager.powerdAvailable());
            QVERIFY(manager.canMutate());
            QVERIFY(manager.statePollingActive());
            QCOMPARE(manager.sessionId(),
                     QStringLiteral("powerd-session-42"));
            QCOMPARE(manager.workoutType(),
                     QStringLiteral("hike"));
            QCOMPARE(manager.heartRate(), 132);
            QCOMPARE(manager.distance(), 1024.0);
            QCOMPARE(manager.steps(), 1120);
            QVERIFY(manager.lastError().isEmpty());
            QCOMPARE(service.startCalls(), 0);
            QCOMPARE(service.stopCalls(), 0);
            QCOMPARE(service.stateReads(), 4);
        }

        QCOMPARE(service.startCalls(), 0);
        QCOMPARE(service.stopCalls(), 0);
    }

    void genericHealthContractCoversAllKindsAndReads()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        FakeWorkoutBackend backend;
        HealthRecordSpool spool(
            temp.filePath(QStringLiteral("health-spool")));
        HealthRecordManager manager;
        manager.setSpool(&spool);
        manager.setWorkoutBackend(&backend);

        const QMap<QString, QVariantMap> payloads = {
            {QStringLiteral("sleep_session"), {
                {QStringLiteral("id"), 7},
                {QStringLiteral("duration_minutes"), 480}}},
            {QStringLiteral("daily_metric"), {
                {QStringLiteral("date"),
                 QStringLiteral("2026-11-19")},
                {QStringLiteral("metric_id"),
                 QStringLiteral("daily_steps")},
                {QStringLiteral("value"), 12345}}},
            {QStringLiteral("user_profile"), {
                {QStringLiteral("key"),
                 QStringLiteral("steps_goal")},
                {QStringLiteral("value"),
                 QStringLiteral("10000")}}},
            {QStringLiteral("sync_import"), {
                {QStringLiteral("source"),
                 QStringLiteral("companion")},
                {QStringLiteral("metrics"),
                 QVariantMap{{QStringLiteral("dailySteps"),
                             12345}}}}}
        };
        int expectedReads = 0;
        for (auto it = payloads.constBegin();
             it != payloads.constEnd(); ++it) {
            const QVariantMap result =
                manager.enqueueRecord(
                    it.key(), QStringLiteral("live:") + it.key(),
                    it.value());
            QVERIFY2(result.value(
                QStringLiteral("authoritative")).toBool(),
                qPrintable(result.value(
                    QStringLiteral("error")).toString()));
            QVERIFY(!result.value(
                QStringLiteral("retryable")).toBool());
            QCOMPARE(spool.count(), 0);
            expectedReads += 1;

            const QJsonObject batch =
                QJsonDocument::fromJson(
                    backend.lastImportPayload.toUtf8()).object();
            QCOMPARE(batch.value(
                QStringLiteral("kind")).toString(), it.key());
            QCOMPARE(batch.value(
                QStringLiteral("migration_version")).toInt(), 1);
            QCOMPARE(batch.value(
                QStringLiteral("row_count")).toInt(), 1);
            QVERIFY(batch.value(
                QStringLiteral("limit")).toInt() <= 100);
            QVERIFY(batch.value(
                QStringLiteral("contract_available")).toBool());
            QCOMPARE(
                batch.value(
                    QStringLiteral("source_sha256")).toString(),
                batch.value(
                    QStringLiteral("source_sha256_after")).toString());
            QJsonObject canonical = batch;
            canonical.remove(QStringLiteral("batch_sha256"));
            const QString expectedBatchHash = QString::fromLatin1(
                QCryptographicHash::hash(
                    QJsonDocument(canonical).toJson(
                        QJsonDocument::Compact),
                    QCryptographicHash::Sha256).toHex());
            QCOMPARE(batch.value(
                QStringLiteral("batch_sha256")).toString(),
                expectedBatchHash);
            const QJsonObject row =
                batch.value(QStringLiteral("rows")).toArray()
                    .first().toObject();
            const QString expectedRowHash = QString::fromLatin1(
                QCryptographicHash::hash(
                    QJsonDocument(row.value(
                        QStringLiteral("payload")).toObject())
                        .toJson(QJsonDocument::Compact),
                    QCryptographicHash::Sha256).toHex());
            QCOMPARE(row.value(
                QStringLiteral("source_hash")).toString(),
                expectedRowHash);

            QVariantList records;
            QVERIFY(!manager.getImportedHealthRecords(
                it.key(), records));
            QTRY_VERIFY(manager.getImportedHealthRecords(
                it.key(), records));
            QCOMPARE(records.size(), 1);
            const int reads =
                backend.healthListCalls;
            QVariantList cachedRecords;
            QVERIFY(manager.getImportedHealthRecords(
                it.key(), cachedRecords));
            QCOMPARE(cachedRecords, records);
            QCOMPARE(backend.healthListCalls, reads);
            QCOMPARE(records.first().toMap().value(
                QStringLiteral("payload")).toMap(),
                it.value());
            const QStringList queries = {
                QStringLiteral("found"),
                QStringLiteral("destination_id"),
                QStringLiteral("source_id")};
            for (const QString &field : queries) {
                QVERIFY(records.first().toMap().contains(field)
                        || (field == QStringLiteral("found")
                            && records.first().toMap().value(
                                QStringLiteral("status")).toString()
                                    == QStringLiteral("accepted")));
            }
        }
        QCOMPARE(backend.healthReadCalls, expectedReads);

        const QVariantMap duplicate =
            manager.enqueueRecord(
                QStringLiteral("daily_metric"),
                QStringLiteral("live:daily_metric"),
                payloads.value(QStringLiteral("daily_metric")));
        QVERIFY(duplicate.value(
            QStringLiteral("authoritative")).toBool());
        QCOMPARE(duplicate.value(
            QStringLiteral("skipped_count")).toInt(), 1);
        QCOMPARE(duplicate.value(
            QStringLiteral("copied_count")).toInt(), 0);
        QCOMPARE(spool.count(), 0);
    }

    void importedHealthCacheFillIsAsynchronousAndBounded()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        FakeWorkoutBackend backend;
        HealthRecordSpool spool(
            temp.filePath(QStringLiteral("async-health-spool")));
        HealthRecordManager manager;
        manager.setSpool(&spool);
        manager.setWorkoutBackend(&backend);

        const QVariantMap accepted =
            manager.enqueueRecord(
                QStringLiteral("sleep_session"),
                QStringLiteral("async:last-night"),
                QVariantMap{
                    {QStringLiteral("id"), 42},
                    {QStringLiteral("start_time"), 1700000000},
                    {QStringLiteral("end_time"), 1700028800}});
        QVERIFY(accepted.value(
            QStringLiteral("authoritative")).toBool());

        QSignalSpy completed(
            &manager,
            &HealthRecordManager::
                importedHealthPrefetchFinished);
        QVariantList records;
        QVERIFY(!manager.getImportedHealthRecords(
            QStringLiteral("sleep_session"), records));
        QCOMPARE(backend.healthListCalls, 1);
        QVERIFY(records.isEmpty());
        QTRY_COMPARE(completed.count(), 1);
        QVERIFY(completed.at(0).at(1).toBool());
        QVERIFY(manager.getImportedHealthRecords(
            QStringLiteral("sleep_session"), records));
        QCOMPARE(records.size(), 1);
        QCOMPARE(backend.healthListCalls, 1);

        manager.prefetchImportedHealthRecords(
            QStringList{QStringLiteral("sleep_session")});
        QTRY_COMPARE(completed.count(), 2);
        QCOMPARE(backend.healthListCalls, 1);

        FakeWorkoutBackend unavailable;
        unavailable.available = false;
        HealthRecordManager unavailableManager;
        unavailableManager.setWorkoutBackend(&unavailable);
        QSignalSpy unavailableCompleted(
            &unavailableManager,
            &HealthRecordManager::
                importedHealthPrefetchFinished);
        unavailableManager.prefetchImportedHealthRecords(
            QStringList{QStringLiteral("daily_metric")});
        QTRY_COMPARE(unavailableCompleted.count(), 1);
        QVERIFY(!unavailableCompleted.at(0).at(1).toBool());
        QCOMPARE(unavailable.healthListCalls, 0);
        QVERIFY(!unavailableManager.getImportedHealthRecords(
            QStringLiteral("daily_metric"), records));
    }

    void ambiguousHealthReplyAndReadbackKeepExactSpoolEntry()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString directory =
            temp.filePath(QStringLiteral("health-spool"));
        FakeWorkoutBackend backend;
        backend.ambiguousHealthImport = true;
        HealthRecordSpool firstSpool(directory);
        HealthRecordManager firstManager;
        firstManager.setSpool(&firstSpool);
        firstManager.setWorkoutBackend(&backend);
        const QVariantMap payload{
            {QStringLiteral("date"), QStringLiteral("2026-11-19")},
            {QStringLiteral("metric_id"), QStringLiteral("steps")},
            {QStringLiteral("value"), 1234}};
        const QVariantMap queued =
            firstManager.enqueueRecord(
                QStringLiteral("daily_metric"),
                QStringLiteral("daily:steps"), payload);
        QVERIFY(queued.value(QStringLiteral("accepted")).toBool());
        QVERIFY(queued.value(QStringLiteral("queued")).toBool());
        QVERIFY(queued.value(QStringLiteral("retryable")).toBool());
        QCOMPARE(firstSpool.count(), 1);
        const QString originalBatch =
            firstSpool.allEntries().first().toMap().value(
                QStringLiteral("payload_json")).toString();

        backend.ambiguousHealthImport = false;
        backend.suppressHealthReadback = true;
        const QVariantMap readbackPending =
            firstManager.replayPendingImports(100);
        QCOMPARE(readbackPending.value(
            QStringLiteral("ambiguous")).toInt(), 1);
        QCOMPARE(firstSpool.count(), 1);

        HealthRecordSpool reopenedSpool(directory);
        HealthRecordManager reopenedManager;
        reopenedManager.setSpool(&reopenedSpool);
        reopenedManager.setWorkoutBackend(&backend);
        backend.suppressHealthReadback = false;
        const QVariantMap replayed =
            reopenedManager.replayPendingImports(100);
        QCOMPARE(replayed.value(
            QStringLiteral("replayed")).toInt(), 1);
        QCOMPARE(reopenedSpool.count(), 0);
        QCOMPARE(backend.lastImportPayload, originalBatch);
        QCOMPARE(backend.healthImportCalls, 3);
    }

    void healthHistoryIsDemandGatedAndPreservesStepDeltas()
    {
        FakeWorkoutBackend backend;
        backend.healthLatestResponses.insert(
            QStringLiteral("hr"),
            QJsonArray{
                QJsonObject{
                    {QStringLiteral("ts"), 100000},
                    {QStringLiteral("value"), 60.0},
                    {QStringLiteral("quality"), 0},
                    {QStringLiteral("source"),
                     QStringLiteral("sensorfw")},
                    {QStringLiteral("metadata"),
                     QJsonObject{
                         {QStringLiteral("cadence_ms"),
                          60000}}}},
                QJsonObject{
                    {QStringLiteral("ts"), 500000},
                    {QStringLiteral("value"), 70.0},
                    {QStringLiteral("quality"), 0},
                    {QStringLiteral("source"),
                     QStringLiteral("sensorfw")},
                    {QStringLiteral("metadata"),
                     QJsonObject{
                         {QStringLiteral("cadence_ms"),
                          60000}}}}});
        backend.healthLatestResponses.insert(
            QStringLiteral("hr_miss"),
            QJsonArray{
                QJsonObject{
                    {QStringLiteral("ts"), 180000},
                    {QStringLiteral("value"), 0.0},
                    {QStringLiteral("quality"), 2},
                    {QStringLiteral("metadata"),
                     QJsonObject{
                         {QStringLiteral("reason"),
                          QStringLiteral("no_contact")}}}}});
        backend.healthAggregatedResponses.insert(
            QStringLiteral("steps"),
            QStringLiteral(
                "[{\"ts\":400000,\"min\":7,\"max\":7,"
                "\"avg\":7,\"count\":1},"
                "{\"ts\":100000,\"min\":1,\"max\":5,"
                "\"avg\":4,\"count\":3}]"));
        // The latest-records reads have no time range: markers older than
        // the 24 h step window are stale and must not reach the chart.
        const qint64 markerNowMs =
            QDateTime::currentMSecsSinceEpoch();
        const qint64 recentMissMs = markerNowMs - 3600000;
        const qint64 recentResetMs = markerNowMs - 1800000;
        backend.healthLatestResponses.insert(
            QStringLiteral("steps_miss"),
            QJsonArray{
                QJsonObject{
                    {QStringLiteral("ts"), recentMissMs},
                    {QStringLiteral("value"), 0.0},
                    {QStringLiteral("quality"), 2}},
                QJsonObject{
                    {QStringLiteral("ts"),
                     markerNowMs - 20LL * 24 * 3600000},
                    {QStringLiteral("value"), 0.0},
                    {QStringLiteral("quality"), 2}}});
        backend.healthLatestResponses.insert(
            QStringLiteral("steps_reset"),
            QJsonArray{
                QJsonObject{
                    {QStringLiteral("ts"), recentResetMs},
                    {QStringLiteral("value"), 0.0},
                    {QStringLiteral("quality"), 2},
                    {QStringLiteral("metadata"),
                     QJsonObject{
                         {QStringLiteral("previous_counter"),
                          999},
                         {QStringLiteral("new_counter"),
                          10}}}},
                QJsonObject{
                    {QStringLiteral("ts"), 350000},
                    {QStringLiteral("value"), 0.0},
                    {QStringLiteral("quality"), 2}}});

        HealthHistoryManager history;
        history.setWorkoutBackend(&backend);
        QCOMPARE(backend.healthLatestCalls, 0);
        history.setActive(true);
        QTRY_COMPARE(
            history.status(),
            QStringLiteral("ready"));
        QCOMPARE(history.metric(),
                 QStringLiteral("hr"));
        QCOMPARE(backend.healthLatestCalls, 2);
        QCOMPARE(history.readingCount(), 2);
        QCOMPARE(history.missCount(), 1);
        QCOMPARE(history.gaps().size(), 1);
        QCOMPARE(history.latestValue(), 70.0);
        QCOMPARE(history.averageValue(), 65.0);
        QCOMPARE(history.totalValue(), 130.0);

        history.setMetric(QStringLiteral("steps"));
        QTRY_COMPARE(
            history.status(),
            QStringLiteral("ready"));
        QCOMPARE(backend.healthLatestCalls, 4);
        QCOMPARE(backend.healthAggregatedCalls, 1);
        QCOMPARE(backend.lastAggregatedBucketMinutes, 10);
        QCOMPARE(
            backend.lastAggregatedToMs
                - backend.lastAggregatedFromMs,
            24LL * 60 * 60 * 1000);
        QCOMPARE(history.readingCount(), 2);
        QCOMPARE(history.missCount(), 1);
        QCOMPARE(history.resetCount(), 1);
        QCOMPARE(history.events().size(), 2);
        for (const QVariant &event : history.events()) {
            const qint64 ts =
                event.toMap()
                    .value(QStringLiteral("ts"))
                    .toLongLong();
            QVERIFY(ts >= backend.lastAggregatedFromMs);
            QVERIFY(ts <= backend.lastAggregatedToMs);
        }
        QCOMPARE(history.gaps().size(), 0);
        QCOMPARE(history.totalValue(), 19.0);
        QCOMPARE(history.latestValue(), 7.0);
        QVERIFY(history.samples().first().toMap()
                    .value(QStringLiteral("value"))
                    .toDouble() == 12.0);

        const int calls = backend.healthLatestCalls;
        history.setActive(false);
        history.setMetric(QStringLiteral("hr"));
        history.refresh();
        QCoreApplication::processEvents();
        QCOMPARE(backend.healthLatestCalls, calls);
        history.setActive(true);
        QTRY_COMPARE(
            history.status(),
            QStringLiteral("ready"));
        QCOMPARE(backend.healthLatestCalls, calls);

        FakeWorkoutBackend badBuckets;
        badBuckets.healthAggregatedResponses.insert(
            QStringLiteral("steps"),
            QStringLiteral(
                "[{\"ts\":1000,\"avg\":2,\"count\":0}]"));
        HealthHistoryManager badBucketHistory;
        badBucketHistory.setWorkoutBackend(&badBuckets);
        badBucketHistory.setMetric(QStringLiteral("steps"));
        badBucketHistory.setActive(true);
        QTRY_COMPARE(
            badBucketHistory.status(),
            QStringLiteral("invalid"));

        FakeWorkoutBackend malformed;
        malformed.malformedHealthLatest = true;
        HealthHistoryManager malformedHistory;
        malformedHistory.setWorkoutBackend(&malformed);
        malformedHistory.setActive(true);
        QTRY_COMPARE(
            malformedHistory.status(),
            QStringLiteral("invalid"));

        FakeWorkoutBackend unavailable;
        unavailable.available = false;
        HealthHistoryManager unavailableHistory;
        unavailableHistory.setWorkoutBackend(&unavailable);
        unavailableHistory.setActive(true);
        QCOMPARE(unavailableHistory.status(),
                 QStringLiteral("unavailable"));
        QCOMPARE(unavailable.healthLatestCalls, 0);
    }

    void simulationRejectsHealthWritesAndSpoolIsBounded()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        SimulatedWorkoutBackend simulation;
        HealthRecordSpool spool(
            temp.filePath(QStringLiteral("health-spool")));
        HealthRecordManager manager;
        manager.setSpool(&spool);
        manager.setWorkoutBackend(&simulation);
        const QVariantMap rejected =
            manager.enqueueRecord(
                QStringLiteral("daily_metric"),
                QStringLiteral("simulation:steps"),
                QVariantMap{
                    {QStringLiteral("date"),
                     QStringLiteral("2026-11-19")},
                    {QStringLiteral("metric_id"),
                     QStringLiteral("daily_steps")},
                    {QStringLiteral("value"), 12}});
        QVERIFY(!rejected.value(
            QStringLiteral("accepted")).toBool());
        QVERIFY(rejected.value(
            QStringLiteral("definitive_failure")).toBool());
        QCOMPARE(spool.count(), 0);

        FakeWorkoutBackend rejecting;
        rejecting.rejectHealthImport = true;
        HealthRecordSpool rejectedSpool(
            temp.filePath(QStringLiteral("rejected-spool")));
        HealthRecordManager rejectedManager;
        rejectedManager.setSpool(&rejectedSpool);
        rejectedManager.setWorkoutBackend(&rejecting);
        const QVariantMap conflict =
            rejectedManager.enqueueRecord(
                QStringLiteral("sync_import"),
                QStringLiteral("conflict"),
                QVariantMap{{QStringLiteral("value"), 1}});
        QVERIFY(conflict.value(
            QStringLiteral("definitive_failure")).toBool());
        QVERIFY(!conflict.value(
            QStringLiteral("retryable")).toBool());
        QCOMPARE(rejectedSpool.failedCount(), 1);

        const QString huge(256 * 1024 + 1, QLatin1Char('x'));
        QCOMPARE(spool.enqueue(QStringLiteral("too-large"), huge)
                     .status,
                 HealthRecordSpool::Failed);
        for (int i = 0; i < 100; ++i) {
            QCOMPARE(spool.enqueue(
                QStringLiteral("bounded-%1").arg(i),
                QStringLiteral("{\"value\":%1}").arg(i)).status,
                HealthRecordSpool::Queued);
        }
        QCOMPARE(spool.enqueue(QStringLiteral("overflow"),
                               QStringLiteral("{}")).status,
                 HealthRecordSpool::QueueFull);
    }

    void pauseAndResumePropagateToPowerd()
    {
        FakeWorkoutBackend backend;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);

        QVERIFY(manager.startWorkout(QStringLiteral("hike")));
        QVERIFY(manager.pauseWorkout());
        QVERIFY(manager.paused());
        QCOMPARE(backend.pauseCalls, 1);

        QVERIFY(manager.resumeWorkout());
        QVERIFY(!manager.paused());
        QCOMPARE(backend.resumeCalls, 1);
    }

    void livePollLeavesThePastWorkoutsAlone()
    {
        FakeWorkoutBackend backend;
        WorkoutManager manager;
        QJsonObject past;
        past[QStringLiteral("session_id")] = QStringLiteral("past");
        past[QStringLiteral("type")] = QStringLiteral("yoga");
        backend.setActiveState(true);
        QJsonObject state =
            QJsonDocument::fromJson(backend.state.toUtf8()).object();
        state[QStringLiteral("recent_workouts")] = QJsonArray{past};
        backend.state = QString::fromUtf8(QJsonDocument(state).toJson());
        manager.setWorkoutBackend(&backend);
        manager.setDisplayVisible(true);
        QVERIFY(manager.active());
        QCOMPARE(manager.recentWorkouts().size(), 1);

        QSignalSpy historySpy(
            &manager, &WorkoutManager::recentWorkoutsChanged);
        const int fullReads = backend.getStateCalls;
        QTRY_VERIFY_WITH_TIMEOUT(backend.getLiveStateCalls >= 1, 4000);
        QCOMPARE(backend.getStateCalls, fullReads);
        QVERIFY(manager.refreshWorkoutState());
        QCOMPARE(historySpy.count(), 0);
        QCOMPARE(manager.recentWorkouts().size(), 1);

        // Ended by powerd itself: the finished workout must appear.
        past[QStringLiteral("session_id")] = QStringLiteral("just-ended");
        backend.setActiveState(false);
        state = QJsonDocument::fromJson(backend.state.toUtf8()).object();
        state[QStringLiteral("recent_workouts")] = QJsonArray{past};
        backend.state = QString::fromUtf8(QJsonDocument(state).toJson());
        QTRY_VERIFY_WITH_TIMEOUT(!manager.active(), 4000);
        QTRY_COMPARE_WITH_TIMEOUT(historySpy.count(), 1, 7000);
    }

    void displayOffStopsPollingAndSignals()
    {
        FakeWorkoutBackend backend;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);

        manager.setDisplayVisible(true);
        QVERIFY(manager.statePollingActive());
        QVERIFY(backend.updatesEnabled);

        backend.setActiveState(true);
        backend.forceStateSignal(backend.state);
        QVERIFY(!manager.active());

        manager.setDisplayVisible(false);
        QVERIFY(!manager.statePollingActive());
        QVERIFY(!backend.updatesEnabled);
        QVERIFY(!manager.active());

        QString hiddenActiveState;
        hiddenActiveState = backend.state;
        backend.forceStateSignal(hiddenActiveState);
        QVERIFY(!manager.active());

        manager.setDisplayVisible(true);
        QVERIFY(manager.active());
    }

    void hikePolicyIsNotRenamed()
    {
        FakeWorkoutBackend backend;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);
        QVERIFY(manager.refreshProfileData());

        QCOMPARE(manager.profileForWorkout(QStringLiteral("hike")),
                 QStringLiteral("low_power"));
        QVERIFY(manager.startWorkout(QStringLiteral("hike")));
        QCOMPARE(backend.startedType, QStringLiteral("hike"));
        QCOMPARE(backend.startedPolicy, QStringLiteral("low_power"));

        const QString config = sourceFile(
            QStringLiteral("configs/workouts/hike.json"));
        QVERIFY(config.contains(QStringLiteral("\"id\": \"hike\"")));
        QVERIFY(!config.contains(QStringLiteral("\"id\": \"hiking\"")));
    }

    void startIsShownUntilTheSensorsAnswer()
    {
        FakeWorkoutBackend backend;
        backend.suppressStartSideEffect = true;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);
        manager.setDisplayVisible(true);

        backend.state = QStringLiteral(
            "{\"active\":false,\"status\":\"starting\","
            "\"session_id\":\"s1\",\"workout_type\":\"hike\","
            "\"sampling_policy\":{\"gps_required\":true}}");
        QVERIFY(manager.startWorkout(QStringLiteral("hike")));
        QVERIFY(manager.active());
        QVERIFY(manager.starting());
        QCOMPARE(manager.gpsState(), QStringLiteral("searching"));

        emit backend.workoutStateChanged(QStringLiteral(
            "{\"active\":true,\"status\":\"active\","
            "\"session_id\":\"s1\",\"workout_type\":\"hike\","
            "\"sampling_policy\":{\"gps_required\":true},"
            "\"faults\":{\"gps\":\"gps_no_signal\"},"
            "\"elapsed_ms\":3900,\"elapsed_seconds\":3}"));
        QVERIFY(manager.active());
        QVERIFY(!manager.starting());
        QCOMPARE(manager.gpsState(), QStringLiteral("no_signal"));
        QCOMPARE(manager.elapsedSeconds(), 3);
        QTRY_COMPARE_WITH_TIMEOUT(manager.elapsedSeconds(), 4, 1500);
    }

    void elevationHistoryFollowsTheWorkout()
    {
        FakeWorkoutBackend backend;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);
        manager.setDisplayVisible(true);
        backend.state = QStringLiteral(
            "{\"active\":true,\"status\":\"active\","
            "\"session_id\":\"s1\",\"workout_type\":\"hike\","
            "\"elevation_history\":[512.5,514,519.2]}");
        manager.refreshWorkoutState();
        QCOMPARE(manager.elevationHistory(),
                 QVariantList({512.5, 514.0, 519.2}));
    }

    void failedStartIsAnErrorNotAWorkout()
    {
        FakeWorkoutBackend backend;
        backend.suppressStartSideEffect = true;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);
        manager.setDisplayVisible(true);
        QSignalSpy completed(
            &manager, &WorkoutManager::authoritativeWorkoutCompleted);

        backend.state = QStringLiteral(
            "{\"active\":false,\"status\":\"starting\","
            "\"session_id\":\"s1\",\"workout_type\":\"hike\"}");
        QVERIFY(manager.startWorkout(QStringLiteral("hike")));
        emit backend.workoutStateChanged(QStringLiteral(
            "{\"active\":false,\"status\":\"failed\","
            "\"session_id\":\"s1\",\"workout_type\":\"hike\","
            "\"persistence_authoritative\":true}"));
        QVERIFY(!manager.active());
        QVERIFY(!manager.starting());
        QVERIFY(!manager.lastError().isEmpty());
        QCOMPARE(completed.count(), 0);
    }

    void stopLeavesTheWorkoutAtOnce()
    {
        FakeWorkoutBackend backend;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);
        manager.setDisplayVisible(true);
        QSignalSpy completed(
            &manager, &WorkoutManager::authoritativeWorkoutCompleted);
        QVERIFY(manager.startWorkout(QStringLiteral("hike")));
        const QString session = manager.sessionId();
        QVERIFY(!session.isEmpty());

        backend.deferCompletionHistory = true;
        QVERIFY(manager.stopWorkout());
        QVERIFY(!manager.active());
        QCOMPARE(completed.count(), 0);

        QJsonObject state =
            QJsonDocument::fromJson(backend.state.toUtf8()).object();
        state[QStringLiteral("active")] = false;
        state[QStringLiteral("status")] = QStringLiteral("completed");
        emit backend.workoutStateChanged(QString::fromUtf8(
            QJsonDocument(state).toJson(QJsonDocument::Compact)));
        QCOMPARE(completed.count(), 1);
        QCOMPARE(completed.at(0).at(0).toString(), session);
        QVERIFY(!manager.active());
    }

    void profileCacheKeepsSettingsOutOfDbus()
    {
        FakeWorkoutBackend backend;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);

        QVERIFY(manager.profileForWorkout(
            QStringLiteral("hike")).isEmpty());
        QVERIFY(manager.availableProfiles().isEmpty());
        QCOMPARE(backend.getWorkoutProfilesCalls, 0);
        QCOMPARE(backend.getProfilesCalls, 0);

        QVERIFY(manager.refreshProfileData());
        QVERIFY(manager.profileDataReady());
        QCOMPARE(backend.getWorkoutProfilesCalls, 1);
        QCOMPARE(backend.getProfilesCalls, 1);
        QCOMPARE(manager.profileForWorkout(
            QStringLiteral("hike")),
            QStringLiteral("low_power"));
        QCOMPARE(manager.availableProfiles().size(), 2);

        for (int i = 0; i < 5; ++i) {
            manager.profileForWorkout(QStringLiteral("hike"));
            manager.availableProfiles();
        }
        QCOMPARE(backend.getWorkoutProfilesCalls, 1);
        QCOMPARE(backend.getProfilesCalls, 1);

        QVERIFY(manager.startWorkout(QStringLiteral("hike")));
        QCOMPARE(backend.getWorkoutProfilesCalls, 1);
        QCOMPARE(backend.getProfilesCalls, 1);
    }

    void layoutRestoreDoesNotRewriteUserFile()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString configDir =
            temp.filePath(QStringLiteral("config"));
        const QString dataDir =
            temp.filePath(QStringLiteral("data"));
        QVERIFY(QDir().mkpath(
            QDir(configDir).absoluteFilePath(
                QStringLiteral("navigation"))));
        QVERIFY(QDir().mkpath(dataDir));

        const QByteArray defaultLayout =
            R"({"folders":[
                {"id":"workouts","name":"Workouts","type":"workout","screens":[]},
                {"id":"settings","name":"Settings","type":"screen","fixedLast":true,
                 "screens":[{"id":"settings","name":"Settings","qmlSource":"SettingsPage.qml"}]}
            ]})";
        QFile defaultFile(QDir(configDir).absoluteFilePath(
            QStringLiteral("navigation/default_layout.json")));
        QVERIFY(defaultFile.open(
            QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(defaultFile.write(defaultLayout),
                 defaultLayout.size());
        defaultFile.close();

        const QByteArray overrides =
            R"({"folderOrder":["workouts","settings"],
                "screenAssignments":{},
                "pinnedWorkouts":["hike"]})";
        const QString overridePath =
            QDir(dataDir).absoluteFilePath(
                QStringLiteral("navigation_layout.json"));
        QFile overrideFile(overridePath);
        QVERIFY(overrideFile.open(
            QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(overrideFile.write(overrides),
                 overrides.size());
        overrideFile.close();

        ScreenRegistry registry;
        QVERIFY(registry.loadLayout(configDir, dataDir));
        QCOMPARE(registry.folderCount(), 2);
        QCOMPARE(registry.pinnedWorkouts(),
                 QStringList(QStringLiteral("hike")));

        QFile after(overridePath);
        QVERIFY(after.open(QIODevice::ReadOnly));
        QCOMPARE(after.readAll(), overrides);
    }

    void profileRejectionIsSurfaced()
    {
        FakeWorkoutBackend backend;
        backend.rejectProfile = true;
        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);

        QVERIFY(!manager.setProfileForWorkout(
            QStringLiteral("hike"), QStringLiteral("balanced")));
        QVERIFY(!manager.lastError().isEmpty());
    }

    void authoritativeHistoryRemainsVisibleWithoutLocalWrite()
    {
        FakeWorkoutBackend backend;
        QJsonObject state =
            QJsonDocument::fromJson(backend.state.toUtf8()).object();
        QJsonObject workout;
        workout[QStringLiteral("session_id")] =
            QStringLiteral("powerd-completed-1");
        workout[QStringLiteral("type")] = QStringLiteral("hike");
        workout[QStringLiteral("duration_seconds")] = 3661;
        workout[QStringLiteral("start_time")] = 100;
        QJsonArray history;
        history.append(workout);
        state[QStringLiteral("recent_workouts")] = history;
        backend.state = QString::fromUtf8(
            QJsonDocument(state).toJson(QJsonDocument::Compact));

        WorkoutManager manager;
        manager.setWorkoutBackend(&backend);
        const QVariantList recent = manager.recentWorkouts();
        QCOMPARE(recent.size(), 1);
        const QVariantMap displayed = recent.first().toMap();
        QCOMPARE(displayed.value(QStringLiteral("name")).toString(),
                 QStringLiteral("hike"));
        QCOMPARE(displayed.value(QStringLiteral("duration")).toString(),
                 QStringLiteral("61:01"));
    }

    void newerAuthoritativeHistorySurvivesLegacyCap()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path =
            temp.filePath(QStringLiteral("fitness.db"));
        sqlite3 *source = nullptr;
        QCOMPARE(sqlite3_open(
                     path.toUtf8().constData(), &source),
                 SQLITE_OK);
        const char *schema = R"SQL(
CREATE TABLE workouts (
 id INTEGER PRIMARY KEY AUTOINCREMENT,
 type TEXT, start_time INTEGER, end_time INTEGER,
 duration_seconds INTEGER, distance_m REAL, elevation_gain_m REAL,
 calories INTEGER, avg_hr INTEGER, max_hr INTEGER, avg_pace REAL,
 profile_id TEXT, metadata TEXT);
)SQL";
        char *error = nullptr;
        QCOMPARE(sqlite3_exec(
                     source, schema, nullptr, nullptr, &error),
                 SQLITE_OK);
        sqlite3_free(error);
        sqlite3_stmt *insert = nullptr;
        QCOMPARE(sqlite3_prepare_v2(
            source,
            "INSERT INTO workouts "
            "(type,start_time,end_time,duration_seconds,distance_m,"
            "elevation_gain_m,calories,avg_hr,max_hr,avg_pace,"
            "profile_id,metadata) "
            "VALUES('hike',?,?,600,1200,42,80,122,145,300,"
            "'low_power','{}')",
            -1, &insert, nullptr), SQLITE_OK);
        for (int i = 0; i < 20; ++i) {
            sqlite3_reset(insert);
            sqlite3_clear_bindings(insert);
            sqlite3_bind_int64(insert, 1, 100 + i);
            sqlite3_bind_int64(insert, 2, 700 + i);
            QCOMPARE(sqlite3_step(insert), SQLITE_DONE);
        }
        QCOMPARE(sqlite3_finalize(insert), SQLITE_OK);
        QCOMPARE(sqlite3_close(source), SQLITE_OK);

        Database database;
        QVERIFY(database.open(path));
        const QList<QPair<QString, qint64>> timestampCases = {
            {QStringLiteral("startTime"), 2000000000LL},
            {QStringLiteral("startTime"), 2000000000000LL},
            {QStringLiteral("start_timestamp_ms"), 2000000000000LL}
        };
        for (const auto &timestampCase : timestampCases) {
            FakeWorkoutBackend backend;
            QJsonObject state =
                QJsonDocument::fromJson(
                    backend.state.toUtf8()).object();
            QJsonObject authoritative;
            authoritative[QStringLiteral("session_id")] =
                QStringLiteral("powerd-newest-")
                + timestampCase.first
                + QStringLiteral("-")
                + QString::number(timestampCase.second);
            authoritative[QStringLiteral("workout_type")] =
                QStringLiteral("hike");
            authoritative[QStringLiteral("duration_seconds")] =
                600;
            authoritative[QStringLiteral(
                "persistence_authoritative")] = true;
            authoritative[QStringLiteral("source")] =
                QStringLiteral("powerd");
            authoritative[timestampCase.first] =
                static_cast<double>(timestampCase.second);
            state[QStringLiteral("recent_workouts")] =
                QJsonArray{authoritative};
            backend.state = QString::fromUtf8(
                QJsonDocument(state).toJson(
                    QJsonDocument::Compact));

            WorkoutManager manager;
            manager.setWorkoutBackend(&backend);
            manager.setDatabase(&database);
            const QVariantList recent =
                manager.recentWorkouts();
            QCOMPARE(recent.size(), 20);
            const QVariantMap first =
                recent.first().toMap();
            QCOMPARE(first.value(
                QStringLiteral("session_id")).toString(),
                authoritative.value(
                    QStringLiteral("session_id")).toString());
            QCOMPARE(first.value(
                QStringLiteral("startTime")).toLongLong(),
                2000000000LL);
            int authorityCount = 0;
            for (const QVariant &value : recent) {
                if (value.toMap().value(
                        QStringLiteral("session_id")).toString()
                            == authoritative.value(
                                QStringLiteral(
                                    "session_id")).toString())
                    ++authorityCount;
            }
            QCOMPARE(authorityCount, 1);
        }
    }

    void stableLegacyIdentityDeduplicatesAcrossAuthoritativeIds()
    {
        QVariantMap authoritative;
        authoritative[QStringLiteral("session_id")] =
            QStringLiteral("powerd-session");
        authoritative[QStringLiteral("legacy_source_id")] =
            QStringLiteral("fitness-db:workout:17");
        QVariantMap legacy;
        legacy[QStringLiteral("id")] = 17;
        legacy[QStringLiteral("legacy_source_id")] =
            QStringLiteral("fitness-db:workout:17");
        QCOMPARE(
            WorkoutBackend::stableWorkoutIdentity(authoritative),
            WorkoutBackend::stableWorkoutIdentity(legacy));
        QCOMPARE(
            WorkoutBackend::stableWorkoutIdentity(authoritative),
            QStringLiteral("legacy:fitness-db:workout:17"));
    }

    void workoutBatchPreparationIsNotCappedLikeHealthBatches()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString path =
            temp.filePath(QStringLiteral("fitness.db"));
        sqlite3 *source = nullptr;
        QCOMPARE(sqlite3_open(
                     path.toUtf8().constData(), &source),
                 SQLITE_OK);
        const char *sql = R"SQL(
CREATE TABLE workouts (
 id INTEGER PRIMARY KEY, type TEXT, start_time INTEGER, end_time INTEGER,
 duration_seconds INTEGER, distance_m REAL, elevation_gain_m REAL,
 calories INTEGER, avg_hr INTEGER, max_hr INTEGER, avg_pace REAL,
 profile_id TEXT, metadata TEXT);
CREATE TABLE workout_samples (
 id INTEGER PRIMARY KEY AUTOINCREMENT, workout_id INTEGER, sensor TEXT,
 timestamp INTEGER, value REAL);
CREATE TABLE workout_metrics (
 id INTEGER PRIMARY KEY, workout_id INTEGER, metric_id TEXT,
 value REAL, metadata TEXT);
CREATE TABLE gps_tracks (
 id INTEGER PRIMARY KEY AUTOINCREMENT, workout_id INTEGER,
 timestamp INTEGER, latitude REAL, longitude REAL, altitude REAL,
 speed REAL, bearing REAL, accuracy REAL);
INSERT INTO workouts
 (id,type,start_time,end_time,duration_seconds,metadata)
 VALUES (1,'hike',1000,1600,600,'{"source":"large"}');
)SQL";
        char *error = nullptr;
        QCOMPARE(sqlite3_exec(
                     source, sql, nullptr, nullptr, &error),
                 SQLITE_OK);
        sqlite3_free(error);
        const QString largeValue(256, QLatin1Char('x'));
        sqlite3_stmt *insert = nullptr;
        QCOMPARE(sqlite3_prepare_v2(
            source,
            "INSERT INTO workout_metrics "
            "(workout_id,metric_id,value,metadata) VALUES(1,?,1,?)",
            -1, &insert, nullptr), SQLITE_OK);
        for (int i = 0; i < 5000; ++i) {
            const QString metricId =
                QStringLiteral("large-%1").arg(i);
            const QByteArray metric = metricId.toUtf8();
            const QByteArray metadata =
                QStringLiteral("{\"padding\":\"%1\"}")
                    .arg(largeValue).toUtf8();
            sqlite3_reset(insert);
            sqlite3_clear_bindings(insert);
            sqlite3_bind_text(
                insert, 1, metric.constData(), -1,
                SQLITE_TRANSIENT);
            sqlite3_bind_text(
                insert, 2, metadata.constData(), -1,
                SQLITE_TRANSIENT);
            QCOMPARE(sqlite3_step(insert), SQLITE_DONE);
        }
        QCOMPARE(sqlite3_finalize(insert), SQLITE_OK);
        QCOMPARE(sqlite3_close(source), SQLITE_OK);

        Database database;
        QVERIFY(database.open(path));
        LegacyMigrationManager migration(
            temp.filePath(QStringLiteral("migration")));
        migration.setDatabase(&database);
        const QVariantMap batch =
            migration.prepareBatch(QStringLiteral("workout"), 0, 1);
        QCOMPARE(batch.value(
            QStringLiteral("state")).toString(),
            QStringLiteral("ready_for_import"));
        QCOMPARE(batch.value(
            QStringLiteral("row_count")).toInt(), 1);
        QVERIFY(QJsonDocument(
            QJsonObject::fromVariantMap(
                batch.value(QStringLiteral("rows"))
                    .toList().first().toMap()))
                .toJson(QJsonDocument::Compact).size()
                    > 1024 * 1024);
    }

    void physicalDeviceWithoutBackendIsNotSimulated()
    {
        SensorService physical(false);
        physical.initialize();
        QVERIFY(!physical.isSimulated());
        QVERIFY(physical.availableSensors().isEmpty());
        QVERIFY(!physical.subscribe(
            SensorService::HeartRate, 5000));

        SensorService simulation(true);
        simulation.initialize();
        QVERIFY(simulation.isSimulated());
        QVERIFY(simulation.isAvailable(SensorService::HeartRate));
    }

    void productionPathHasNoDuplicateRecorderOrOneSecondSensorLoop()
    {
        const QString main = sourceFile(QStringLiteral("src/main.cpp"));
        const QString runtime = sourceFile(
            QStringLiteral("src/fitnessruntime.cpp"));
        const QString manager = sourceFile(
            QStringLiteral("src/domain/workoutmanager.cpp"));
        const QString launcher = sourceFile(
            QStringLiteral("bolide-fitness.in"));
        const QString pipeline = sourceFile(
            QStringLiteral("src/core/datapipeline.cpp"));
        const QString sensor = sourceFile(
            QStringLiteral("src/core/sensorservice.cpp"));
        const QString companion = sourceFile(
            QStringLiteral("src/companion/companionservice.cpp"));
        const QString gadgetbridge = sourceFile(
            QStringLiteral("src/companion/gadgetbridgesync.cpp"));
        const QString databaseSource = sourceFile(
            QStringLiteral("src/core/database.cpp"));
        const QString spoolSource = sourceFile(
            QStringLiteral("src/core/workoutimportspool.cpp"));
        const QString healthSpoolSource = sourceFile(
            QStringLiteral(
                "src/core/healthrecordspool.cpp"));
        const QString healthManagerSource = sourceFile(
            QStringLiteral(
                "src/core/healthrecordmanager.cpp"));
        const QString sleepSource = sourceFile(
            QStringLiteral("src/domain/sleeptracker.cpp"));
        const QString bodySource = sourceFile(
            QStringLiteral("src/domain/bodymetrics.cpp"));
        const QString metricsSource = sourceFile(
            QStringLiteral(
                "src/companion/metricsbroadcaster.cpp"));
        const QString migrationSource = sourceFile(
            QStringLiteral(
                "src/domain/legacymigrationmanager.cpp"));
        const QString workoutBackendSource = sourceFile(
            QStringLiteral("src/core/workoutbackend.cpp"));
        const QString detailView = sourceFile(
            QStringLiteral("src/qml/DetailView.qml"));
        const QString workoutSettings = sourceFile(
            QStringLiteral(
                "src/qml/WorkoutSettingsPage.qml"));
        const QString screenRegistrySource = sourceFile(
            QStringLiteral(
                "src/core/screenregistry.cpp"));
        const QString screenRegistryHeader = sourceFile(
            QStringLiteral(
                "src/core/screenregistry.h"));
        const QString sourceCMake = sourceFile(
            QStringLiteral("src/CMakeLists.txt"));
        const QString standaloneQml = sourceFile(
            QStringLiteral("src/qml/main.qml"));
        const QString fitnessView = sourceFile(
            QStringLiteral("src/qml/FitnessView.qml"));
        const QString activeWorkoutPage = sourceFile(
            QStringLiteral("src/qml/WorkoutActivePage.qml"));
        const QString workoutSettingsPage = sourceFile(
            QStringLiteral("src/qml/WorkoutSettingsPage.qml"));
        const QString dataScreenHr = sourceFile(
            QStringLiteral("src/qml/DataScreenHR.qml"));
        const QString fitnessGlanceCard = sourceFile(
            QStringLiteral(
                "src/qml/components/FitnessGlanceCard.qml"));
        const QString folderGlance = sourceFile(
            QStringLiteral(
                "src/qml/components/ScreenGlance.qml"));
        const QString resources = sourceFile(
            QStringLiteral("src/fitness_resources.qrc"));
        const QString trendsManagerSource = sourceFile(
            QStringLiteral("src/domain/trendsmanager.cpp"));
        const QString glanceProviderSource = sourceFile(
            QStringLiteral("src/core/glanceprovider.cpp"));
        const QString healthHistoryManagerSource =
            sourceFile(QStringLiteral(
                "src/domain/healthhistorymanager.cpp"));
        const QString healthHistoryPageSource =
            sourceFile(QStringLiteral(
                "src/qml/HealthHistoryPage.qml"));
        const QString healthHistoryChartSource =
            sourceFile(QStringLiteral(
                "src/qml/components/"
                "HealthHistoryChart.qml"));
        const QString navigationSource =
            sourceFile(QStringLiteral(
                "configs/navigation/"
                "default_layout.json"));

        QVERIFY(!main.contains(QStringLiteral("DataPipeline")));
        QVERIFY(!main.contains(QStringLiteral("wm->setSensorService")));
        QVERIFY(!main.contains(QStringLiteral("frameSwapped")));
        QVERIFY(main.contains(
            QStringLiteral("BolideFitness::FitnessRuntime")));
        QVERIFY(main.contains(
            QStringLiteral("standaloneQmlEntryUrl")));
        QVERIFY(runtime.contains(
            QStringLiteral("frameSwapped")));
        QVERIFY(runtime.contains(
            QStringLiteral("deferred_complete")));
        QVERIFY(runtime.contains(
            QStringLiteral("idle_legacy_audit")));
        const int deferredTaskStart =
            runtime.indexOf(
                QStringLiteral(
                    "d->deferredTasks.append({"));
        const int serialStartupStart =
            runtime.indexOf(
                QStringLiteral(
                    "if (d->options.serialStartup)"),
                deferredTaskStart);
        QVERIFY(deferredTaskStart >= 0);
        QVERIFY(serialStartupStart > deferredTaskStart);
        const QString firstFrameDeferredTasks =
            runtime.mid(
                deferredTaskStart,
                serialStartupStart - deferredTaskStart);
        QVERIFY(!firstFrameDeferredTasks.contains(
            QStringLiteral(
                "QStringLiteral(\"gadgetbridge\")")));
        const int idleInitialization =
            runtime.indexOf(
                QStringLiteral(
                    "void FitnessRuntime::initializeDeferredAudit()"));
        QVERIFY(idleInitialization >= 0);
        const QString idlePath =
            runtime.mid(
                idleInitialization,
                runtime.indexOf(
                    QStringLiteral(
                        "void FitnessRuntime::updateDisplayVisibility"),
                    idleInitialization)
                    - idleInitialization);
        QVERIFY(idlePath.contains(
            QStringLiteral(
                "idleGadgetbridgeInitialization")));
        QVERIFY(idlePath.contains(
            QStringLiteral("idle_gadgetbridge")));
        QVERIFY(runtime.contains(
            QStringLiteral(
                "BOLIDE_FITNESS_STARTUP_SERIAL_MODE")));
        QVERIFY(runtime.contains(
            QStringLiteral("initializeGlanceModels")));
        QVERIFY(runtime.contains(
            QStringLiteral("publishGlanceModels")));
        QVERIFY(runtime.contains(
            QStringLiteral("training-readiness")));
        QVERIFY(runtime.contains(
            QStringLiteral("training-status")));
        QVERIFY(runtime.contains(
            QStringLiteral("recent-activity")));
        QVERIFY(runtime.contains(
            QStringLiteral("recovery-time")));
        QVERIFY(runtime.contains(
            QStringLiteral("endurance")));
        QVERIFY(runtime.contains(
            QStringLiteral("calories")));
        QVERIFY(runtime.contains(
            QStringLiteral("distance")));
        QVERIFY(runtime.contains(
            QStringLiteral(
                "heart-rate-history")));
        QVERIFY(runtime.contains(
            QStringLiteral("steps-history")));
        QVERIFY(runtime.contains(
            QStringLiteral(
                "heartRateHistoryRoute")));
        QVERIFY(runtime.contains(
            QStringLiteral(
                "stepHistoryRoute")));
        QVERIFY(sourceCMake.contains(
            QStringLiteral(
                "add_library(bolide-fitness SHARED")));
        QVERIFY(sourceCMake.contains(
            QStringLiteral(
                "add_library(bolide-fitness-main MODULE main.cpp)")));
        QVERIFY(sourceCMake.contains(
            QStringLiteral("-Wl,--no-undefined")));
        QCOMPARE(sourceCMake.count(
                     QStringLiteral(
                         "RESOURCES fitness_resources.qrc")),
                 2);
        QVERIFY(!sourceCMake.contains(
            QStringLiteral("RESOURCES resources.qrc")));
        QVERIFY(sourceCMake.contains(
            QStringLiteral("install(FILES fitnessruntime.h")));
        QVERIFY(sourceCMake.contains(
            QStringLiteral(
                "BolideFitness::FitnessRuntime ALIAS bolide-fitness")));
        QVERIFY(standaloneQml.contains(
            QStringLiteral("FitnessView")));
        QVERIFY(!standaloneQml.contains(
            QStringLiteral("WorkoutManager")));
        QVERIFY(fitnessView.contains(
            QStringLiteral("Item {")));
        QVERIFY(fitnessView.contains(
            QStringLiteral("WorkoutManager")));
        QVERIFY(fitnessView.contains(
            QStringLiteral(
                "FitnessRuntime.setDisplayVisible")));
        QVERIFY(activeWorkoutPage.contains(
            QStringLiteral(
                "dataScreensForWorkout")));
        QVERIFY(activeWorkoutPage.contains(
            QStringLiteral("dataScreenDefinition")));
        QVERIFY(!activeWorkoutPage.contains(
            QStringLiteral("ListModel")));
        QVERIFY(!workoutSettingsPage.contains(
            QStringLiteral("Nemo.Configuration")));
        QVERIFY(!dataScreenHr.contains(
            QStringLiteral("Nemo.Configuration")));
        QVERIFY(!folderGlance.contains(
            QStringLiteral("interval: 5000")));
        QVERIFY(!folderGlance.contains(
            QStringLiteral("updateGlanceData")));
        QVERIFY(trendsManagerSource.contains(
            QStringLiteral(
                "if (m_displayVisible)")));
        QVERIFY(trendsManagerSource.contains(
            QStringLiteral(
                "m_recomputeTimer->stop()")));
        QVERIFY(glanceProviderSource.contains(
            QStringLiteral(
                "QDBusInterface *shell = shellInterface()")));
        QVERIFY(!glanceProviderSource.contains(
            QStringLiteral(
                "QDBusInterface shell(")));
        QVERIFY(fitnessGlanceCard.contains(
            QStringLiteral("objectName: \"fitnessGlanceCard\"")));
        QVERIFY(fitnessGlanceCard.contains(
            QStringLiteral("scaleMarker")));
        QVERIFY(resources.contains(
            QStringLiteral(
                "qml/components/FitnessGlanceCard.qml")));
        QVERIFY(!resources.contains(
            QStringLiteral("WorkoutListPage.qml")));
        QVERIFY(!manager.contains(QStringLiteral(".subscribe(")));
        QVERIFY(manager.contains(
            QStringLiteral("m_profileDataReady")));
        QVERIFY(manager.contains(
            QStringLiteral("m_recentWorkoutsCache")));
        QVERIFY(manager.contains(
            QStringLiteral(
                "WorkoutBackend::stableWorkoutIdentity")));
        QVERIFY(!manager.contains(QStringLiteral("setInterval(1000)")));
        QVERIFY(!pipeline.contains(QStringLiteral("storeSensorBatch")));
        QVERIFY(!pipeline.contains(QStringLiteral("storeGpsTrack")));
        QVERIFY(!sensor.contains(QStringLiteral("/sys/bus/iio")));
        QVERIFY(!sensor.contains(
            QStringLiteral("com.nokia.SensorService")));
        QVERIFY(!sensor.contains(QStringLiteral("ASTEROID_EMULATOR")));
        QVERIFY(companion.contains(
            QStringLiteral("QVariantMap CompanionService::PushWorkout")));
        QVERIFY(!companion.contains(
            QStringLiteral("m_database->createWorkout")));
        QVERIFY(!companion.contains(
            QStringLiteral("m_database->storeDailyMetric")));
        QVERIFY(!companion.contains(
            QStringLiteral("m_database->setUserProfile")));
        QVERIFY(!sleepSource.contains(
            QStringLiteral("m_database->storeSensorBatch")));
        QVERIFY(!sleepSource.contains(
            QStringLiteral("m_database->createSleepSession")));
        QVERIFY(!sleepSource.contains(
            QStringLiteral("m_database->storeDailyMetric")));
        QVERIFY(!bodySource.contains(
            QStringLiteral("m_database->storeDailyMetric")));
        QVERIFY(sleepSource.contains(
            QStringLiteral(
                "m_healthRecords->enqueueRecord(")));
        QVERIFY(sleepSource.contains(
            QStringLiteral(
                "QStringLiteral(\"sleep_session\")")));
        QVERIFY(bodySource.contains(
            QStringLiteral(
                "QStringLiteral(\"daily_metric\")")));
        QVERIFY(metricsSource.contains(
            QStringLiteral(
                "QStringLiteral(\"sync_import\")")));
        QVERIFY(companion.contains(
            QStringLiteral("m_workoutImportManager->enqueueWorkout")));
        QVERIFY(companion.contains(
            QStringLiteral(
                "m_workoutBackend->getAuthoritativeRecentWorkouts")));
        QVERIFY(companion.contains(
            QStringLiteral(
                "WorkoutBackend::stableWorkoutIdentity")));
        QVERIFY(companion.contains(
            QStringLiteral(
                "getAuthoritativeWorkout(sessionId")));
        QVERIFY(gadgetbridge.contains(
            QStringLiteral("syncWorkouts();")));
        QVERIFY(gadgetbridge.contains(
            QStringLiteral("m_workoutSyncFailed")));
        QVERIFY(gadgetbridge.contains(
            QStringLiteral(
                "m_workoutBackend->getAuthoritativeRecentWorkouts")));
        const int gadgetbridgeInitialize =
            gadgetbridge.indexOf(
                QStringLiteral(
                    "bool GadgetbridgeSync::initialize()"));
        const int gadgetbridgeManualSync =
            gadgetbridge.indexOf(
                QStringLiteral(
                    "// ── Manual sync"),
                gadgetbridgeInitialize);
        QVERIFY(gadgetbridgeInitialize >= 0);
        QVERIFY(gadgetbridgeManualSync > gadgetbridgeInitialize);
        const QString gadgetbridgeInitialization =
            gadgetbridge.mid(
                gadgetbridgeInitialize,
                gadgetbridgeManualSync
                    - gadgetbridgeInitialize);
        QVERIFY(!gadgetbridgeInitialization.contains(
            QStringLiteral("QDBusInterface")));
        QVERIFY(!gadgetbridgeInitialization.contains(
            QStringLiteral(".call(")));
        QVERIFY(gadgetbridgeInitialization.contains(
            QStringLiteral("m_sessionBus.connect")));
        QVERIFY(!gadgetbridge.contains(
            QStringLiteral("new QDBusInterface")));
        QVERIFY(gadgetbridge.contains(
            QStringLiteral("m_sessionBus.call(")));
        QVERIFY(!databaseSource.contains(QStringLiteral(
            "CREATE TABLE IF NOT EXISTS workout_import_queue")));
        QVERIFY(!databaseSource.contains(QStringLiteral("\"INSERT ")));
        QVERIFY(!databaseSource.contains(QStringLiteral("\"UPDATE ")));
        QVERIFY(!databaseSource.contains(QStringLiteral("\"DELETE ")));
        QVERIFY(spoolSource.contains(
            QStringLiteral("QFile::remove(path)")));
        QVERIFY(healthSpoolSource.contains(
            QStringLiteral("MAX_QUEUE_ENTRIES = 100")));
        QVERIFY(healthSpoolSource.contains(
            QStringLiteral("MAX_PAYLOAD_BYTES = 256 * 1024")));
        QVERIFY(!healthSpoolSource.contains(
            QStringLiteral("sqlite3_")));
        QVERIFY(healthManagerSource.contains(
            QStringLiteral("importLegacyHealthBatch")));
        QVERIFY(healthManagerSource.contains(
            QStringLiteral("getImportedHealthRecord")));
        QVERIFY(healthManagerSource.contains(
            QStringLiteral("m_importedHealthCache")));
        QVERIFY(healthManagerSource.contains(
            QStringLiteral(
                "prefetchImportedHealthRecords")));
        QVERIFY(!healthManagerSource.contains(
            QStringLiteral(
                "m_backend->getImportedHealthRecords")));
        QVERIFY(workoutBackendSource.contains(
            QStringLiteral(
                "m_bus.asyncCall(message, DBUS_TIMEOUT_MS)")));
        QVERIFY(runtime.contains(
            QStringLiteral(
                "importedHealthPrefetchFinished")));
        QVERIFY(runtime.contains(
            QStringLiteral(
                "prefetchImportedHealthRecords")));
        QVERIFY(screenRegistrySource.contains(
            QStringLiteral("m_loadingLayout")));
        QVERIFY(screenRegistryHeader.contains(
            QStringLiteral(
                "Q_PROPERTY(QStringList pinnedWorkouts "
                "READ pinnedWorkouts")));
        QVERIFY(screenRegistrySource.contains(
            QStringLiteral("if (m_loadingLayout)")));
        QVERIFY(detailView.contains(
            QStringLiteral(
                "readonly property bool routeActive:")));
        QVERIFY(detailView.contains(
            QStringLiteral(
                "screenDelegate.currentScreen")));
        QVERIFY(navigationSource.contains(
            QStringLiteral(
                "\"id\": \"heart-rate-history\"")));
        QVERIFY(navigationSource.contains(
            QStringLiteral(
                "\"id\": \"steps-history\"")));
        QVERIFY(navigationSource.contains(
            QStringLiteral(
                "\"metric\": \"hr\"")));
        QVERIFY(navigationSource.contains(
            QStringLiteral(
                "\"metric\": \"steps\"")));
        QCOMPARE(
            navigationSource.count(
                QStringLiteral(
                    "\"qmlSource\": "
                    "\"HealthHistoryPage.qml\"")),
            2);
        QVERIFY(healthHistoryManagerSource.contains(
            QStringLiteral(
                "requestHealthLatest(")));
        QVERIFY(healthHistoryManagerSource.contains(
            QStringLiteral("setDemanded(")));
        QVERIFY(healthHistoryManagerSource.contains(
            QStringLiteral(
                "CACHE_MS = 30000")));
        QVERIFY(!healthHistoryManagerSource.contains(
            QStringLiteral("SensorService")));
        QVERIFY(!healthHistoryManagerSource.contains(
            QStringLiteral("QDBus")));
        QVERIFY(!healthHistoryManagerSource.contains(
            QStringLiteral("block(")));
        QVERIFY(workoutBackendSource.contains(
            QStringLiteral(
                "QStringLiteral(\"GetHealthLatest\")")));
        QVERIFY(workoutBackendSource.contains(
            QStringLiteral(
                "qBound(1, count, 100)")));
        QVERIFY(healthHistoryPageSource.contains(
            QStringLiteral(
                "if (routeActive)")));
        QVERIFY(healthHistoryPageSource.contains(
            QStringLiteral(
                "HealthHistory.setDemanded(")));
        QVERIFY(healthHistoryPageSource.contains(
            QStringLiteral(
                "no sensor is started.")));
        QVERIFY(healthHistoryChartSource.contains(
            QStringLiteral(
                "geometryValid")));
        QVERIFY(healthHistoryChartSource.contains(
            QStringLiteral(
                "event_type")));
        QVERIFY(healthHistoryChartSource.contains(
            QStringLiteral(
                "chart.gaps")));
        QVERIFY(fitnessView.contains(
            QStringLiteral(
                "glanceBackRequested()")));
        QVERIFY(fitnessView.contains(
            QStringLiteral(
                "openGlance(pageId, returnToHost)")));
        QVERIFY(workoutSettings.contains(
            QStringLiteral(
                "model: WorkoutManager.profileOptions")));
        QVERIFY(workoutSettings.contains(
            QStringLiteral(
                "WorkoutManager.profileDataReady")));
        QVERIFY(migrationSource.contains(
            QStringLiteral("m_healthRecords->submitBatch")));
        QVERIFY(migrationSource.contains(
            QStringLiteral(
                "schema_version\")] = 2")));
        QVERIFY(migrationSource.contains(
            QStringLiteral(
                "operation\")] =")));
        QVERIFY(migrationSource.contains(
            QStringLiteral(
                "getWorkoutSamplesJson")));
        QVERIFY(migrationSource.contains(
            QStringLiteral(
                "initial_readback_truncated")));
        QVERIFY(workoutBackendSource.contains(
            QStringLiteral("GetWorkoutSamples")));
        QVERIFY(migrationSource.contains(
            QStringLiteral(
                "QStringLiteral(\"contract_available\")] = true")));
        QVERIFY(runtime.contains(
            QStringLiteral("ReadinessScore::ReadOnlyPersistence")));
        QVERIFY(launcher.contains(QStringLiteral("\"$@\"")));
    }

    void fitnessUiHasCompleteEnglishAndWatchReadableContract()
    {
        const QString sourceRoot =
            QStringLiteral(BOLIDE_FITNESS_SOURCE_DIR);
        const QString catalog = sourceFile(
            QStringLiteral(
                "i18n/bolide-fitness.en_GB.ts"));
        QVERIFY2(
            !catalog.isEmpty(),
            "English Fitness translation catalog is missing");
        QVERIFY2(
            !catalog.contains(
                QStringLiteral(
                    "translation type=\"unfinished\"")),
            "English Fitness translation is incomplete");
        QVERIFY2(
            !catalog.contains(
                QStringLiteral("<source></source>"))
                && !catalog.contains(
                    QStringLiteral("<source/>")),
            "Every translated message needs English source text");

        const QRegularExpression catalogIdExpression(
            QStringLiteral(
                "<message id=\"(id-[a-z0-9-]+)\""));
        QSet<QString> catalogIds;
        auto catalogMatches =
            catalogIdExpression.globalMatch(catalog);
        while (catalogMatches.hasNext())
            catalogIds.insert(
                catalogMatches.next().captured(1));

        const QRegularExpression usedIdExpression(
            QStringLiteral("id-[a-z0-9-]+"));
        QSet<QString> usedIds;
        const QStringList sourceDirectories = {
            sourceRoot + QStringLiteral("/src/qml"),
            sourceRoot + QStringLiteral("/configs")
        };
        for (const QString &directory :
             sourceDirectories) {
            QDirIterator iterator(
                directory,
                QDir::Files,
                QDirIterator::Subdirectories);
            while (iterator.hasNext()) {
                QFile file(iterator.next());
                QVERIFY(file.open(QIODevice::ReadOnly));
                const QString contents =
                    QString::fromUtf8(file.readAll());
                auto matches =
                    usedIdExpression.globalMatch(contents);
                while (matches.hasNext())
                    usedIds.insert(
                        matches.next().captured(0));
            }
        }
        for (const QString &id : qAsConst(usedIds)) {
            QVERIFY2(
                catalogIds.contains(id),
                qPrintable(
                    QStringLiteral(
                        "English catalog is missing %1")
                        .arg(id)));
        }

        QDirIterator qmlIterator(
            sourceRoot + QStringLiteral("/src/qml"),
            QStringList()
                << QStringLiteral("*.qml"),
            QDir::Files,
            QDirIterator::Subdirectories);
        while (qmlIterator.hasNext()) {
            const QString path = qmlIterator.next();
            if (path.endsWith(
                    QStringLiteral("/FitnessUiScale.qml"))) {
                continue;
            }
            QFile file(path);
            QVERIFY(file.open(QIODevice::ReadOnly));
            const QString qml =
                QString::fromUtf8(file.readAll());
            QVERIFY2(
                !qml.contains(
                    QStringLiteral(
                        "font.pixelSize: Dims.l")),
                qPrintable(
                    QStringLiteral(
                        "%1 bypasses UiScale typography")
                        .arg(path)));
            if (qml.contains(
                    QStringLiteral("AdaptiveLabel"))
                    || qml.contains(
                        QStringLiteral(
                            "UiScale.controlPx"))
                    || qml.contains(
                        QStringLiteral(
                            "UiScale.textPx"))) {
                QVERIFY2(
                    qml.contains(
                        QStringLiteral(
                            "import org.bolide.fitnessui 1.0")),
                    qPrintable(
                        QStringLiteral(
                            "%1 uses UiScale without its import")
                            .arg(path)));
            }
            const QRegularExpression baseTextSizeExpression(
                QStringLiteral(
                    "basePixelSize\\s*:\\s*"
                    "([0-9]+(?:\\.[0-9]+)?)"));
            auto baseTextMatches =
                baseTextSizeExpression.globalMatch(
                    qml);
            while (baseTextMatches.hasNext()) {
                const QString value =
                    baseTextMatches.next()
                        .captured(1);
                QVERIFY2(
                    value.toDouble() >= 14.0,
                    qPrintable(
                        QStringLiteral(
                            "%1 uses undersized text base %2")
                            .arg(path, value)));
            }
            const QRegularExpression canvasTextSizeExpression(
                QStringLiteral(
                    "UiScale\\.textPx\\("
                    "([0-9]+(?:\\.[0-9]+)?)\\)"));
            auto canvasTextMatches =
                canvasTextSizeExpression.globalMatch(
                    qml);
            while (canvasTextMatches.hasNext()) {
                const QString value =
                    canvasTextMatches.next()
                        .captured(1);
                QVERIFY2(
                    value.toDouble() >= 14.0,
                    qPrintable(
                        QStringLiteral(
                            "%1 draws undersized canvas text %2")
                            .arg(path, value)));
            }
        }

        const QString fitnessView = sourceFile(
            QStringLiteral("src/qml/FitnessView.qml"));
        const QString detailView = sourceFile(
            QStringLiteral("src/qml/DetailView.qml"));
        const QString workoutStart = sourceFile(
            QStringLiteral(
                "src/qml/WorkoutStartPage.qml"));
        const QString runtime = sourceFile(
            QStringLiteral("src/fitnessruntime.cpp"));
        QVERIFY(fitnessView.contains(
            QStringLiteral("selectedFolderIndex")));
        QVERIFY(fitnessView.contains(
            QStringLiteral("currentFolder.type")));
        QVERIFY(fitnessView.contains(
            QStringLiteral("!== \"workout\"")));
        QVERIFY(fitnessView.contains(
            QStringLiteral("restoreFolderPosition()")));
        QVERIFY(fitnessView.contains(
            QStringLiteral(
                "workout values are last-known")));
        QVERIFY(detailView.contains(
            QStringLiteral(
                "width: UiScale.controlPx(52)")));
        QVERIFY(detailView.contains(
            QStringLiteral("root.requestBack()")));
        QVERIFY(workoutStart.contains(
            QStringLiteral("function requestBack()")));
        QVERIFY(workoutStart.contains(
            QStringLiteral(
                "UiScale.controlPx(84)")));
        QVERIFY(runtime.contains(
            QStringLiteral(
                "BOLIDE_FITNESS_TRANSLATION_DIR")));
        QVERIFY(runtime.contains(
            QStringLiteral(
                "bolide-fitness.en_GB.qm")));

        const QString scaleWrapper = sourceFile(
            QStringLiteral("src/qml/FitnessUiScale.qml"));
        const QString resources = sourceFile(
            QStringLiteral("src/fitness_resources.qrc"));
        QVERIFY(scaleWrapper.contains(
            QStringLiteral("import org.bolide.ui 1.0 as Base")));
        QVERIFY(resources.contains(
            QStringLiteral("qml/FitnessUiScale.qml")));
        QVERIFY(runtime.contains(
            QStringLiteral("org.bolide.fitnessui")));
    }
};

QTEST_GUILESS_MAIN(TestWorkoutManager)
#include "test_workoutmanager.moc"
