/*
 * Copyright (C) 2026 BolideOS Contributors
 * License: GPLv3
 *
 * Unit tests for CompanionService.
 */

#include <QtTest/QtTest>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QTemporaryDir>
#include <QTimer>
#include "core/healthrecordmanager.h"
#include "core/healthrecordspool.h"
#include "core/workoutbackend.h"
#include "core/database.h"
#include "domain/wellnesscheck.h"
#include "export/exportmanager.h"
#include "companion/gadgetbridgesync.h"
#include "companion/metricsbroadcaster.h"
#include "companion/companionservice.h"
#include "sensors/sensorlabmodel.h"
#include "wellness/quietbackend.h"
#include <sqlite3.h>

class AuthoritativeTestBackend : public WorkoutBackend
{
    Q_OBJECT

public:
    AuthoritativeTestBackend(QObject *parent = nullptr)
        : WorkoutBackend(parent)
        , lastRecentLimit(0)
        , detailRetryable(false)
        , truncated(false)
    {
        QJsonObject workout;
        workout[QStringLiteral("session_id")] =
            QStringLiteral("workout-server-1");
        workout[QStringLiteral("active")] = false;
        workout[QStringLiteral("status")] = QStringLiteral("completed");
        workout[QStringLiteral("workout_type")] = QStringLiteral("hike");
        workout[QStringLiteral("start_timestamp_ms")] =
            static_cast<double>(
                QDateTime::currentMSecsSinceEpoch() - 600000);
        workout[QStringLiteral("elapsed_seconds")] = 600;
        workout[QStringLiteral("source")] = QStringLiteral("powerd");
        workout[QStringLiteral("persistence_authoritative")] = true;
        workout[QStringLiteral("metrics")] = QJsonObject{
            { QStringLiteral("distance_m"), 1200.0 },
            { QStringLiteral("calories"), 80 },
            { QStringLiteral("heart_rate"), 122 }
        };
        m_history.append(workout);

        QJsonObject original;
        original[QStringLiteral("timestamp")] =
            static_cast<double>(QDateTime::currentSecsSinceEpoch() - 300000);
        original[QStringLiteral("latitude")] = 48.8;
        original[QStringLiteral("longitude")] = 2.35;
        original[QStringLiteral("altitude")] = 42.0;
        original[QStringLiteral("speed")] = 2.0;
        original[QStringLiteral("heartRate")] = 122;

        QJsonObject rawSample;
        rawSample[QStringLiteral("ts")] =
            original.value(QStringLiteral("timestamp")).toDouble() * 1000;
        rawSample[QStringLiteral("value")] = 2.0;
        rawSample[QStringLiteral("quality")] = 0;
        rawSample[QStringLiteral("source")] =
            QStringLiteral("companion_import");
        rawSample[QStringLiteral("source_ts")] =
            rawSample.value(QStringLiteral("ts"));
        rawSample[QStringLiteral("metadata")] = original;
        m_samples.append(rawSample);
    }

    bool isAvailable() const override { return true; }
    bool isSimulated() const override { return false; }
    QString lastError() const override { return QString(); }
    CallResult startWorkout(const QString &, const QString &) override
    {
        return CallResult::result(CallResult::Succeeded);
    }
    CallResult pauseWorkout() override
    {
        return CallResult::result(CallResult::Succeeded);
    }
    CallResult resumeWorkout() override
    {
        return CallResult::result(CallResult::Succeeded);
    }
    CallResult stopWorkout() override
    {
        return CallResult::result(CallResult::Succeeded);
    }
    bool getWorkoutState(QString &json) override
    {
        QJsonObject state;
        state[QStringLiteral("active")] = false;
        state[QStringLiteral("recent_workouts")] = m_history;
        json = QString::fromUtf8(
            QJsonDocument(state).toJson(QJsonDocument::Compact));
        return true;
    }
    bool getWorkoutProfiles(QString &json) override
    {
        json = QStringLiteral("{}");
        return true;
    }
    CallResult setWorkoutProfile(const QString &, const QString &) override
    {
        return CallResult::result(CallResult::Succeeded);
    }
    bool getProfiles(QString &json) override
    {
        json = QStringLiteral("[]");
        return true;
    }
    CallResult importWorkout(const QString &) override
    {
        return CallResult::result(CallResult::Rejected,
            QStringLiteral("unused"));
    }
    bool getRecentWorkoutJson(int limit, QString &json) override
    {
        lastRecentLimit = limit;
        QJsonArray result;
        const int count = qMin(limit, m_history.size());
        for (int i = 0; i < count; ++i)
            result.append(m_history.at(i));
        json = QString::fromUtf8(
            QJsonDocument(result).toJson(QJsonDocument::Compact));
        return true;
    }
    bool getWorkoutJson(const QString &sessionId, QString &json) override
    {
        QJsonObject reply;
        if (!detailError.isEmpty()) {
            reply[QStringLiteral("found")] = false;
            reply[QStringLiteral("error")] = detailError;
            reply[QStringLiteral("retryable")] = detailRetryable;
            reply[QStringLiteral("truncated")] = false;
            reply[QStringLiteral("max_results")] = 1000;
            json = QString::fromUtf8(
                QJsonDocument(reply).toJson(
                    QJsonDocument::Compact));
            return true;
        }
        reply[QStringLiteral("found")] =
            sessionId == QStringLiteral("workout-server-1");
        reply[QStringLiteral("workout")] = m_history.first();
        QJsonObject groups;
        groups[QStringLiteral("heart_rate")] = QJsonArray();
        groups[QStringLiteral("steps")] = QJsonArray();
        groups[QStringLiteral("raw")] = m_samples;
        reply[QStringLiteral("samples")] = groups;
        reply[QStringLiteral("truncated")] = truncated;
        reply[QStringLiteral("max_results")] = 1000;
        json = QString::fromUtf8(
            QJsonDocument(reply).toJson(QJsonDocument::Compact));
        return true;
    }
    void setStateUpdatesEnabled(bool) override {}

    void setDetailFailure(const QString &error, bool retryable)
    {
        detailError = error;
        detailRetryable = retryable;
    }
    void setTruncated(bool value) { truncated = value; }
    void setLegacySourceIdentity(const QString &sourceId)
    {
        QJsonObject workout =
            m_history.first().toObject();
        workout[QStringLiteral("legacy_source_id")] = sourceId;
        workout[QStringLiteral("source_id")] = sourceId;
        workout[QStringLiteral("source_hash")] =
            QString(64, QLatin1Char('a'));
        m_history[0] = workout;
    }

    int lastRecentLimit;

private:
    QJsonArray m_history;
    QJsonArray m_samples;
    QString detailError;
    bool detailRetryable;
    bool truncated;
};

class AuthoritativeHealthBackend : public AuthoritativeTestBackend
{
    Q_OBJECT

public:
    AuthoritativeHealthBackend(QObject *parent = nullptr)
        : AuthoritativeTestBackend(parent)
    {
    }

    CallResult importLegacyHealthBatch(
        const QString &payloadJson) override
    {
        const QJsonObject batch =
            QJsonDocument::fromJson(payloadJson.toUtf8()).object();
        lastBatch = batch;
        ++importCalls[batch.value(QStringLiteral("kind")).toString()];
        QJsonArray accepted;
        QJsonArray destinations;
        int copied = 0;
        int skipped = 0;
        const QJsonArray rows =
            batch.value(QStringLiteral("rows")).toArray();
        for (const QJsonValue &value : rows) {
            const QJsonObject row = value.toObject();
            const QString sourceId =
                row.value(QStringLiteral("source_id")).toString();
            const QString key =
                row.value(QStringLiteral("kind")).toString()
                + QLatin1Char('\n') + sourceId;
            QString destinationId =
                destinationBySource.value(key);
            const bool duplicate = !destinationId.isEmpty();
            if (duplicate) {
                ++skipped;
            } else {
                destinationId = QStringLiteral("health-")
                    + QString::fromLatin1(QCryptographicHash::hash(
                        key.toUtf8(),
                        QCryptographicHash::Sha256).toHex());
                destinationBySource.insert(key, destinationId);
                ++copied;
            }
            QJsonObject record;
            record[QStringLiteral("found")] = true;
            record[QStringLiteral("migration_version")] = 1;
            record[QStringLiteral("kind")] =
                row.value(QStringLiteral("kind"));
            record[QStringLiteral("source_id")] = sourceId;
            record[QStringLiteral("source_hash")] =
                row.value(QStringLiteral("source_hash"));
            record[QStringLiteral("payload_hash")] =
                row.value(QStringLiteral("source_hash"));
            record[QStringLiteral("payload")] =
                row.value(QStringLiteral("payload"));
            record[QStringLiteral("destination_type")] =
                row.value(QStringLiteral("kind"));
            record[QStringLiteral("destination_id")] =
                destinationId;
            record[QStringLiteral("status")] =
                QStringLiteral("accepted");
            record[QStringLiteral("source_path")] =
                batch.value(QStringLiteral("source_path"));
            record[QStringLiteral("source_sha256")] =
                batch.value(QStringLiteral("source_sha256"));
            record[QStringLiteral("batch_sha256")] =
                batch.value(QStringLiteral("batch_sha256"));
            record[QStringLiteral("created_at_ms")] =
                static_cast<double>(
                    QDateTime::currentMSecsSinceEpoch());
            record[QStringLiteral("updated_at_ms")] =
                record.value(QStringLiteral("created_at_ms"));
            record[QStringLiteral("retryable")] = false;
            records.insert(destinationId, record);
            accepted.append(sourceId);
            destinations.append(QJsonObject{
                {QStringLiteral("source_id"), sourceId},
                {QStringLiteral("destination_id"), destinationId},
                {QStringLiteral("destination_type"),
                 row.value(QStringLiteral("kind")).toString()},
                {QStringLiteral("status"),
                 duplicate ? QStringLiteral("skipped")
                           : QStringLiteral("copied")}
            });
        }
        QJsonObject reply;
        reply[QStringLiteral("accepted")] = true;
        reply[QStringLiteral("persistence_authoritative")] = true;
        reply[QStringLiteral("migration_version")] = 1;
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
        reply[QStringLiteral("next_offset")] = rows.size();
        reply[QStringLiteral("retryable")] = false;
        reply[QStringLiteral("accepted_source_ids")] = accepted;
        reply[QStringLiteral("destinations")] = destinations;
        reply[QStringLiteral("failed")] = QJsonArray();
        CallResult result = CallResult::result(CallResult::Succeeded);
        result.response = QString::fromUtf8(
            QJsonDocument(reply).toJson(QJsonDocument::Compact));
        return result;
    }

    bool getImportedHealthRecord(
        const QString &destinationId, QString &json) override
    {
        const QJsonObject reply =
            records.value(destinationId);
        json = QString::fromUtf8(
            QJsonDocument(reply).toJson(QJsonDocument::Compact));
        return true;
    }

    bool getImportedHealthRecords(
        const QString &kind, int offset, int limit,
        QString &json) override
    {
        QJsonArray matches;
        for (const QJsonObject &record : records) {
            if (record.value(QStringLiteral("kind")).toString()
                    == kind)
                matches.append(record);
        }
        QJsonArray page;
        for (int i = qMax(0, offset);
             i < matches.size()
                 && page.size() < qBound(1, limit, 500);
             ++i)
            page.append(matches.at(i));
        QJsonObject reply;
        reply[QStringLiteral("found")] = true;
        reply[QStringLiteral("kind")] = kind;
        reply[QStringLiteral("offset")] = qMax(0, offset);
        reply[QStringLiteral("limit")] =
            qBound(1, limit, 500);
        reply[QStringLiteral("records")] = page;
        reply[QStringLiteral("next_offset")] =
            qMax(0, offset) + page.size();
        reply[QStringLiteral("truncated")] =
            qMax(0, offset) + page.size() < matches.size();
        reply[QStringLiteral("retryable")] = false;
        json = QString::fromUtf8(
            QJsonDocument(reply).toJson(QJsonDocument::Compact));
        return true;
    }

    bool requestImportedHealthRecords(
        quint64 requestId,
        const QString &kind, int offset, int limit) override
    {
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
                            "health read failed"));
            });
        return true;
    }

    QJsonObject lastBatch;
    QMap<QString, int> importCalls;
    QMap<QString, QString> destinationBySource;
    QMap<QString, QJsonObject> records;
};

class RecordingGadgetbridgeSync : public GadgetbridgeSync
{
public:
    int sends;

    RecordingGadgetbridgeSync()
        : sends(0)
    {
    }

protected:
    bool sendViaBle(const QByteArray &data,
                    const QString &characteristicUuid) override
    {
        Q_UNUSED(characteristicUuid);
        ++sends;
        lastPayload = data;
        return true;
    }

public:
    QByteArray lastPayload;
};

class TestCompanion : public QObject
{
    Q_OBJECT

private slots:
    void testGetInfo()
    {
        CompanionService svc;
        QVariantMap info = svc.GetInfo();

        QCOMPARE(info.value("name").toString(), QString("Bolide Fitness"));
        QVERIFY(!info.value("version").toString().isEmpty());
        QVERIFY(info.value("capabilities").toList().size() >= 5);
    }

    void testPing()
    {
        CompanionService svc;
        QCOMPARE(svc.Ping(), QString("pong"));
    }

    void testGetRecentWorkoutsWithoutDb()
    {
        CompanionService svc;
        QVariantList workouts = svc.GetRecentWorkouts(10);
        QVERIFY(workouts.isEmpty());
    }

    void testGetTodaySummaryWithoutDb()
    {
        CompanionService svc;
        QVariantMap summary = svc.GetTodaySummary();
        QVERIFY(summary.isEmpty());
    }

    void testGetBaselinesWithoutTrends()
    {
        CompanionService svc;
        QVariantMap baselines = svc.GetBaselines();
        QVERIFY(baselines.isEmpty());
    }

    void testExportWithoutManager()
    {
        CompanionService svc;
        QByteArray data = svc.ExportWorkout(1, "gpx");
        QVERIFY(data.isEmpty());
    }

    void testPushWorkoutWithoutQueueReturnsExplicitFailure()
    {
        CompanionService svc;
        QVariantMap workout;
        workout[QStringLiteral("type")] = QStringLiteral("hike");
        workout[QStringLiteral("startTime")] =
            QDateTime::currentSecsSinceEpoch();
        const QVariantMap result =
            svc.PushWorkout(workout, QVariantList());
        QCOMPARE(result.value(QStringLiteral("status")).toString(),
                 QStringLiteral("failure"));
        QVERIFY(!result.value(QStringLiteral("accepted")).toBool());
        QVERIFY(!result.value(QStringLiteral("retryable")).toBool());
    }

    void testMigrationStatusIsExplicitWithoutManager()
    {
        CompanionService svc;
        const QVariantMap status =
            svc.GetLegacyMigrationStatus();
        QCOMPARE(status.value(QStringLiteral("state")).toString(),
                 QStringLiteral("migration_manager_unavailable"));
        QVERIFY(!status.value(QStringLiteral("retryable")).toBool());
    }

    void testAuthoritativeHistoryReadAndExport()
    {
        AuthoritativeTestBackend backend;
        ExportManager exports;
        exports.registerBuiltins();
        CompanionService svc;
        svc.setWorkoutBackend(&backend);
        svc.setExportManager(&exports);

        const QVariantList history = svc.GetRecentWorkouts(10);
        QCOMPARE(history.size(), 1);
        const QVariantMap workout = history.first().toMap();
        QCOMPARE(workout.value(QStringLiteral("session_id")).toString(),
                 QStringLiteral("workout-server-1"));
        QVERIFY(workout.value(QStringLiteral("authoritative")).toBool());
        QVERIFY(svc.GetWorkoutBySession(
            QStringLiteral("workout-server-1"))
                .value(QStringLiteral("found")).toBool());
        QVERIFY(!svc.ExportWorkoutBySession(
            QStringLiteral("workout-server-1"),
            QStringLiteral("gpx")).isEmpty());
    }

    void testAuthoritativeCompletionSignalUsesSessionId()
    {
        CompanionService svc;
        QSignalSpy spy(&svc, &CompanionService::WorkoutCompleted);
        QVariantMap summary;
        summary[QStringLiteral("persistence_authoritative")] = true;
        summary[QStringLiteral("workout_type")] = QStringLiteral("hike");
        svc.notifyAuthoritativeWorkoutCompleted(
            QStringLiteral("workout-server-2"), summary);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().at(0).toString(),
                 QStringLiteral("workout-server-2"));
    }

    void testAuthoritativeFailureClassesBoundsAndTruncation()
    {
        AuthoritativeTestBackend backend;
        ExportManager exports;
        exports.registerBuiltins();
        CompanionService svc;
        svc.setWorkoutBackend(&backend);
        svc.setExportManager(&exports);

        struct FailureCase {
            QString error;
            bool retryable;
        };
        const FailureCase failures[] = {
            { QStringLiteral("not_found"), false },
            { QStringLiteral("invalid_session_id"), false },
            { QStringLiteral("health_store_unavailable"), true },
            { QStringLiteral("workout_query_failed"), true },
            { QStringLiteral("workout_state_invalid"), false },
            { QStringLiteral("workout_samples_query_failed"), true }
        };
        for (const FailureCase &failure : failures) {
            backend.setDetailFailure(
                failure.error, failure.retryable);
            const QVariantMap reply =
                svc.GetWorkoutBySession(
                    QStringLiteral("requested-session"));
            QCOMPARE(reply.value(QStringLiteral("error")).toString(),
                     failure.error);
            QCOMPARE(reply.value(QStringLiteral("retryable")).toBool(),
                     failure.retryable);
            QVERIFY(!reply.value(QStringLiteral("found")).toBool());
        }

        backend.setDetailFailure(QString(), false);
        const QVariantMap recent =
            svc.GetAuthoritativeRecentWorkouts(999);
        QVERIFY(recent.value(QStringLiteral("available")).toBool());
        QCOMPARE(backend.lastRecentLimit, 500);

        backend.setTruncated(true);
        QVERIFY(svc.ExportWorkoutBySession(
            QStringLiteral("workout-server-1"),
            QStringLiteral("gpx")).isEmpty());
        const QVariantMap truncated =
            svc.GetWorkoutBySession(
                QStringLiteral("workout-server-1"));
        QVERIFY(truncated.value(QStringLiteral("truncated")).toBool());
        QCOMPARE(truncated.value(
            QStringLiteral("max_results")).toInt(), 1000);
    }

    void testGadgetbridgeInitializationIsExplicit()
    {
        GadgetbridgeSync gadgetbridge;
        QVERIFY(!gadgetbridge.isInitialized());
    }

    void testGadgetbridgeAutoSyncTimerRequiresBleConnection()
    {
        GadgetbridgeSync gadgetbridge;
        QTimer *timer = gadgetbridge.findChild<QTimer *>();
        QVERIFY(timer);
        QVERIFY(!timer->isActive());

        QVERIFY(gadgetbridge.initialize());
        QVERIFY(!timer->isActive());
        QVERIFY(QMetaObject::invokeMethod(
            &gadgetbridge, "onBleConnectionChanged",
            Qt::DirectConnection, Q_ARG(bool, true)));
        QVERIFY(timer->isActive());

        QVERIFY(QMetaObject::invokeMethod(
            &gadgetbridge, "onBleConnectionChanged",
            Qt::DirectConnection, Q_ARG(bool, false)));
        QVERIFY(!timer->isActive());
    }

    void testGadgetbridgeReadsAuthoritativeSession()
    {
        AuthoritativeTestBackend backend;
        ExportManager exports;
        exports.registerBuiltins();
        RecordingGadgetbridgeSync gadget;
        gadget.setExportManager(&exports);
        gadget.setWorkoutBackend(&backend);

        gadget.syncWorkouts();
        QCOMPARE(gadget.sends, 1);
        QVERIFY(!gadget.lastPayload.isEmpty());

        RecordingGadgetbridgeSync truncatedGadget;
        AuthoritativeTestBackend truncatedBackend;
        truncatedBackend.setTruncated(true);
        truncatedGadget.setExportManager(&exports);
        truncatedGadget.setWorkoutBackend(&truncatedBackend);
        truncatedGadget.syncWorkouts();
        QCOMPARE(truncatedGadget.sends, 0);
    }

    void testWorkoutHistoryDeduplicatesLegacySourceIdentity()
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
INSERT INTO workouts
 (id,type,start_time,end_time,duration_seconds,profile_id)
 VALUES (17,'hike',1000,1600,600,'low_power');
)SQL";
        char *error = nullptr;
        QCOMPARE(sqlite3_exec(
                     source, sql, nullptr, nullptr, &error),
                 SQLITE_OK);
        sqlite3_free(error);
        QCOMPARE(sqlite3_close(source), SQLITE_OK);

        Database legacy;
        QVERIFY(legacy.open(path));
        AuthoritativeTestBackend backend;
        backend.setLegacySourceIdentity(
            QStringLiteral("fitness-db:workout:17"));
        CompanionService service;
        service.setDatabase(&legacy);
        service.setWorkoutBackend(&backend);

        const QVariantList history =
            service.GetRecentWorkouts(20);
        QCOMPARE(history.size(), 1);
        QCOMPARE(history.first().toMap().value(
            QStringLiteral("session_id")).toString(),
            QStringLiteral("workout-server-1"));
        QCOMPARE(history.first().toMap().value(
            QStringLiteral("legacy_source_id")).toString(),
            QStringLiteral("fitness-db:workout:17"));
    }

    void testWellnessChecksAreKeptAndCompared()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        AuthoritativeHealthBackend backend;
        HealthRecordSpool spool(
            temp.filePath(QStringLiteral("health-spool")));
        HealthRecordManager manager;
        manager.setSpool(&spool);
        manager.setWorkoutBackend(&backend);

        QuietBackend sensors;
        const auto measure = [&sensors](WellnessCheck *check, double bpm) {
            check->setBackend(&sensors);
            check->setDurations(1000, 100);
            QSignalSpy done(check, &WellnessCheck::resultChanged);
            check->start();
            for (int i = 0; i < 20; ++i)
                sensors.injectReading(SensorLab::Id::HeartRate, i,
                                      {bpm, 3.0});
            return done.wait(2000);
        };
        // Three earlier days and one that is too long ago to count.
        for (const auto &day : {qMakePair(1, 60), qMakePair(2, 62),
                                qMakePair(3, 61), qMakePair(40, 140)}) {
            const QDate date = QDate::currentDate().addDays(-day.first);
            const QString iso = date.toString(Qt::ISODate);
            manager.enqueueRecord(
                QStringLiteral("daily_metric"),
                iso + QStringLiteral(":wellness_check"),
                QVariantMap{
                    {QStringLiteral("date"), iso},
                    {QStringLiteral("metric_id"),
                     QStringLiteral("wellness_check")},
                    {QStringLiteral("value"), day.second},
                    {QStringLiteral("pulse"), day.second},
                    {QStringLiteral("atMs"),
                     date.startOfDay().toMSecsSinceEpoch()}});
        }

        WellnessCheck check;
        check.setHealthRecordManager(&manager);
        check.load();
        QTRY_COMPARE_WITH_TIMEOUT(
            check.result().value(QStringLiteral("pulse")).toInt(), 60, 1000);
        QVERIFY(measure(&check, 90));
        QCOMPARE(check.result().value(QStringLiteral("verdict")).toString(),
                 QStringLiteral("higher"));
        QCOMPARE(check.result().value(QStringLiteral("usualLow")).toInt(), 55);
        QCOMPARE(check.result().value(QStringLiteral("usualHigh")).toInt(),
                 67);

        // After a restart the newest check is read back from the store.
        HealthRecordManager reopened;
        reopened.setSpool(&spool);
        reopened.setWorkoutBackend(&backend);
        WellnessCheck later;
        later.setHealthRecordManager(&reopened);
        later.load();
        QTRY_COMPARE_WITH_TIMEOUT(
            later.result().value(QStringLiteral("pulse")).toInt(), 90, 1000);
        QCOMPARE(later.result(), check.result());
    }

    void testLiveHealthProducersAndReadsUsePowerd()
    {
        const QString recentDay =
            QDate::currentDate().addDays(-2).toString(Qt::ISODate);
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        AuthoritativeHealthBackend backend;
        HealthRecordSpool spool(
            temp.filePath(QStringLiteral("health-spool")));
        HealthRecordManager manager;
        manager.setSpool(&spool);
        manager.setWorkoutBackend(&backend);
        MetricsBroadcaster broadcaster;
        broadcaster.setHealthRecordManager(&manager);
        CompanionService companion;
        companion.setHealthRecordManager(&manager);
        companion.setMetricsBroadcaster(&broadcaster);

        QVERIFY(companion.PushDailyMetrics(
            recentDay,
            QVariantMap{
                {QStringLiteral("daily_steps"), 12345},
                {QStringLiteral("resting_hr"), 58}}));
        QVERIFY(companion.SetUserProfile(QVariantMap{
            {QStringLiteral("steps_goal"), 12000},
            {QStringLiteral("calories_goal"), 2300}}));
        QCOMPARE(companion.PushMetrics(QVariantMap{
            {QStringLiteral("dailySteps"), 12345},
            {QStringLiteral("heartRate"), 61}}), 2);
        QCOMPARE(spool.count(), 0);
        QCOMPARE(backend.importCalls.value(
            QStringLiteral("daily_metric")), 1);
        QCOMPARE(backend.importCalls.value(
            QStringLiteral("user_profile")), 1);
        QCOMPARE(backend.importCalls.value(
            QStringLiteral("sync_import")), 1);

        QTRY_VERIFY_WITH_TIMEOUT(
            companion.GetDailyMetricWithProvenance(
                recentDay,
                QStringLiteral("daily_steps"))
                    .value(QStringLiteral("value")).toInt()
                == 12345,
            1000);
        const QVariantMap daily =
            companion.GetDailyMetricWithProvenance(
                recentDay,
                QStringLiteral("daily_steps"));
        QCOMPARE(daily.value(QStringLiteral("value")).toInt(),
                 12345);
        QVERIFY(daily.value(
            QStringLiteral("authoritative")).toBool());
        QCOMPARE(daily.value(QStringLiteral("source")).toString(),
                 QStringLiteral("powerd"));
        QTRY_VERIFY_WITH_TIMEOUT(
            companion.GetUserProfile()
                .value(QStringLiteral("steps_goal")).toInt()
                == 12000,
            1000);
        const QVariantMap profile = companion.GetUserProfile();
        QCOMPARE(profile.value(
            QStringLiteral("steps_goal")).toInt(), 12000);
        QVERIFY(profile.value(
            QStringLiteral("authoritative")).toBool());

        const QVariantMap sleepResult = manager.enqueueRecord(
            QStringLiteral("sleep_session"),
            QStringLiteral("sleep:2026-11-19"),
            QVariantMap{
                {QStringLiteral("start_time"), 1700000000},
                {QStringLiteral("end_time"), 1700020000},
                {QStringLiteral("duration_minutes"), 333},
                {QStringLiteral("quality_score"), 87}});
        QVERIFY(sleepResult.value(
            QStringLiteral("authoritative")).toBool());
        QTRY_VERIFY_WITH_TIMEOUT(
            companion.GetSleepHistory(50000).size() == 1,
            1000);
        const QVariantList sleep =
            companion.GetSleepHistory(50000);
        QCOMPARE(sleep.size(), 1);
        QVERIFY(sleep.first().toMap().value(
            QStringLiteral("authoritative")).toBool());

        RecordingGadgetbridgeSync gadget;
        gadget.setHealthRecordManager(&manager);
        gadget.syncActivityData();
        QCOMPARE(gadget.sends, 1);
        QVERIFY(!gadget.lastPayload.isEmpty());
    }
};

QTEST_MAIN(TestCompanion)
#include "test_companion.moc"
