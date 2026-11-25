/*
 * Copyright (C) 2026 BolideOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "companionservice.h"
#include "metricsbroadcaster.h"
#include "core/database.h"
#include "core/healthrecordmanager.h"
#include "export/exportmanager.h"
#include "domain/trendsmanager.h"
#include "core/workoutimportmanager.h"
#include "core/workoutbackend.h"
#include "domain/legacymigrationmanager.h"

#include <QDBusConnection>
#include <QDate>
#include <QDateTime>
#include <QDebug>
#include <QSet>
#include <algorithm>

static const char *SERVICE_NAME = "org.bolide.fitness.Companion";
static const char *OBJECT_PATH  = "/org/bolide/fitness/Companion";

namespace {

QVariantList mergeWorkoutHistory(const QVariantList &authoritative,
                                 const QVariantList &legacy,
                                 int limit)
{
    QVariantList result;
    QSet<QString> identities;

    for (const QVariant &value : authoritative) {
        QVariantMap workout =
            WorkoutBackend::normalizedWorkout(value.toMap());
        if (!workout.value(
                QStringLiteral("authoritative")).toBool())
            continue;
        const QString identity =
            WorkoutBackend::stableWorkoutIdentity(workout);
        if (identities.contains(identity))
            continue;
        identities.insert(identity);
        result.append(workout);
    }

    for (const QVariant &value : legacy) {
        QVariantMap workout = value.toMap();
        const QString identity =
            WorkoutBackend::stableWorkoutIdentity(workout);
        if (identities.contains(identity))
            continue;
        identities.insert(identity);
        if (!workout.contains(QStringLiteral("authoritative")))
            workout[QStringLiteral("authoritative")] = false;
        if (!workout.contains(QStringLiteral("source")))
            workout[QStringLiteral("source")] =
                QStringLiteral("fitness_legacy_cache");
        result.append(workout);
    }

    std::sort(result.begin(), result.end(),
              [](const QVariant &leftValue, const QVariant &rightValue) {
        const QVariantMap left = leftValue.toMap();
        const QVariantMap right = rightValue.toMap();
        qint64 leftTime = left.value(QStringLiteral("startTime"),
            left.value(QStringLiteral("start_time"))).toLongLong();
        qint64 rightTime = right.value(QStringLiteral("startTime"),
            right.value(QStringLiteral("start_time"))).toLongLong();
        return leftTime > rightTime;
    });
    while (limit >= 0 && result.size() > limit)
        result.removeLast();
    return result;
}

QVariantMap authoritativeReplyWorkout(const QVariantMap &reply)
{
    QVariantMap workout =
        WorkoutBackend::normalizedWorkout(
            reply.value(QStringLiteral("workout")).toMap());
    return workout;
}

} // namespace

CompanionService::CompanionService(QObject *parent)
    : QObject(parent)
    , m_database(nullptr)
    , m_exportManager(nullptr)
    , m_healthRecords(nullptr)
    , m_trendsManager(nullptr)
    , m_metricsBroadcaster(nullptr)
    , m_workoutImportManager(nullptr)
    , m_workoutBackend(nullptr)
    , m_legacyMigrationManager(nullptr)
    , m_registered(false)
{
}

CompanionService::~CompanionService()
{
    unregisterService();
}

void CompanionService::setDatabase(Database *db)
{
    m_database = db;
}

void CompanionService::setExportManager(ExportManager *em)
{
    m_exportManager = em;
}

void CompanionService::setHealthRecordManager(
    HealthRecordManager *manager)
{
    m_healthRecords = manager;
}

void CompanionService::setTrendsManager(TrendsManager *tm)
{
    m_trendsManager = tm;
}

void CompanionService::setMetricsBroadcaster(MetricsBroadcaster *mb)
{
    m_metricsBroadcaster = mb;
}

void CompanionService::setWorkoutImportManager(WorkoutImportManager *manager)
{
    if (m_workoutImportManager)
        disconnect(m_workoutImportManager, nullptr, this, nullptr);
    m_workoutImportManager = manager;
    if (m_workoutImportManager) {
        connect(m_workoutImportManager,
                &WorkoutImportManager::workoutImported,
                this, &CompanionService::notifyAuthoritativeWorkoutCompleted);
    }
}

void CompanionService::setWorkoutBackend(WorkoutBackend *backend)
{
    m_workoutBackend = backend;
}

void CompanionService::setLegacyMigrationManager(
    LegacyMigrationManager *manager)
{
    m_legacyMigrationManager = manager;
}

void CompanionService::notifyAuthoritativeWorkoutCompleted(
    const QString &sessionId, const QVariantMap &summary)
{
    if (sessionId.isEmpty())
        return;
    QVariantMap authoritative =
        WorkoutBackend::normalizedWorkout(summary);
    if (!authoritative.value(
            QStringLiteral("authoritative")).toBool()
            && !summary.value(
                QStringLiteral("authoritative")).toBool())
        return;
    authoritative[QStringLiteral("session_id")] = sessionId;
    authoritative[QStringLiteral("authoritative")] = true;
    emit WorkoutCompleted(sessionId, authoritative);
}

bool CompanionService::registerService()
{
    if (m_registered)
        return true;

    QDBusConnection bus = QDBusConnection::sessionBus();

    if (!bus.registerService(QLatin1String(SERVICE_NAME))) {
        qWarning("CompanionService: Failed to register D-Bus service '%s'", SERVICE_NAME);
        return false;
    }

    if (!bus.registerObject(QLatin1String(OBJECT_PATH), this,
                            QDBusConnection::ExportAllSlots |
                            QDBusConnection::ExportAllSignals)) {
        qWarning("CompanionService: Failed to register D-Bus object '%s'", OBJECT_PATH);
        bus.unregisterService(QLatin1String(SERVICE_NAME));
        return false;
    }

    m_registered = true;
    return true;
}

void CompanionService::unregisterService()
{
    if (!m_registered)
        return;

    QDBusConnection bus = QDBusConnection::sessionBus();
    bus.unregisterObject(QLatin1String(OBJECT_PATH));
    bus.unregisterService(QLatin1String(SERVICE_NAME));
    m_registered = false;
}

// ── D-Bus method implementations ────────────────────────────────────────────

QVariantMap CompanionService::GetInfo()
{
    QVariantMap info;
    info[QStringLiteral("name")]    = QStringLiteral("Bolide Fitness");
    info[QStringLiteral("version")] = QStringLiteral("1.0.0");
    info[QStringLiteral("api")]     = QStringLiteral("3");

    QVariantList caps;
    caps << QStringLiteral("workouts")
         << QStringLiteral("sleep")
         << QStringLiteral("readiness")
         << QStringLiteral("trends")
         << QStringLiteral("export_fit")
         << QStringLiteral("export_tcx")
         << QStringLiteral("export_gpx")
         << QStringLiteral("workout_import_queue")
         << QStringLiteral("generic_health_import_queue")
         << QStringLiteral("authoritative_health_readback")
         << QStringLiteral("authoritative_workout_session_read")
         << QStringLiteral("legacy_health_cache_provenance");
    info[QStringLiteral("capabilities")] = caps;

    return info;
}

QVariantList CompanionService::GetRecentWorkouts(int limit)
{
    const QVariantMap authoritative =
        GetAuthoritativeRecentWorkouts(limit);
    const QVariantList powerd =
        authoritative.value(QStringLiteral("workouts")).toList();

    QVariantList legacy = m_database
        ? m_database->recentWorkouts(limit)
        : QVariantList();
    if (m_workoutImportManager) {
        const QVariantList pending =
            m_workoutImportManager->pendingWorkouts(limit);
        for (const QVariant &value : pending)
            legacy.append(value);
    }
    return mergeWorkoutHistory(powerd, legacy, limit);
}

QVariantMap CompanionService::GetAuthoritativeRecentWorkouts(int limit)
{
    QVariantMap result;
    result[QStringLiteral("available")] = false;
    result[QStringLiteral("retryable")] = true;
    result[QStringLiteral("workouts")] = QVariantList();
    if (!m_workoutBackend) {
        result[QStringLiteral("error")] =
            QStringLiteral("powerd_unavailable");
        return result;
    }

    QVariantList workouts;
    if (!m_workoutBackend->getAuthoritativeRecentWorkouts(
            limit, workouts)) {
        result[QStringLiteral("error")] =
            QStringLiteral("workout_query_failed");
        return result;
    }
    result[QStringLiteral("available")] = true;
    result[QStringLiteral("retryable")] = false;
    result.remove(QStringLiteral("error"));
    QVariantList normalized;
    for (const QVariant &value : workouts)
        normalized.append(
            WorkoutBackend::normalizedWorkout(value.toMap()));
    result[QStringLiteral("workouts")] = normalized;
    return result;
}

QVariantMap CompanionService::GetWorkout(qlonglong workoutId)
{
    if (workoutId < 0 && m_workoutImportManager)
        return m_workoutImportManager->queuedWorkout(
            -static_cast<qint64>(workoutId));
    if (!m_database)
        return QVariantMap();

    QVariantMap workout =
        m_database->getWorkout(static_cast<qint64>(workoutId));
    if (!workout.isEmpty()
            && !workout.contains(QStringLiteral("source")))
        workout[QStringLiteral("source")] =
            QStringLiteral("fitness_legacy");
    if (!workout.contains(QStringLiteral("authoritative")))
        workout[QStringLiteral("authoritative")] = false;
    return workout;
}

QVariantMap CompanionService::GetWorkoutBySession(const QString &sessionId)
{
    QVariantMap reply;
    if (!m_workoutBackend) {
        reply[QStringLiteral("found")] = false;
        reply[QStringLiteral("error")] =
            QStringLiteral("powerd_unavailable");
        reply[QStringLiteral("retryable")] = true;
        reply[QStringLiteral("truncated")] = false;
        reply[QStringLiteral("max_results")] = 1000;
        return reply;
    }
    if (!m_workoutBackend->getAuthoritativeWorkout(sessionId, reply)) {
        reply[QStringLiteral("found")] = false;
        reply[QStringLiteral("error")] =
            QStringLiteral("workout_query_failed");
        reply[QStringLiteral("retryable")] = true;
        reply[QStringLiteral("truncated")] = false;
        reply[QStringLiteral("max_results")] = 1000;
        return reply;
    }
    reply[QStringLiteral("workout")] =
        authoritativeReplyWorkout(reply);
    return reply;
}

QVariantList CompanionService::GetGpsTrack(qlonglong workoutId)
{
    if (workoutId < 0 && m_workoutImportManager) {
        QVariantList result;
        for (const QVariant &value :
             m_workoutImportManager->queuedWorkoutSamples(
                 -static_cast<qint64>(workoutId))) {
            const QVariantMap sample = value.toMap();
            if (sample.contains(QStringLiteral("latitude"))
                    || sample.contains(QStringLiteral("lat"))) {
                result.append(sample);
            }
        }
        return result;
    }
    if (!m_database)
        return QVariantList();

    QVector<Database::GpsPoint> points = m_database->getGpsTrack(static_cast<qint64>(workoutId));
    QVariantList result;
    result.reserve(points.size());

    for (const auto &pt : points) {
        QVariantMap p;
        p[QStringLiteral("timestamp")] = pt.timestamp;
        p[QStringLiteral("latitude")]  = pt.latitude;
        p[QStringLiteral("longitude")] = pt.longitude;
        p[QStringLiteral("altitude")]  = pt.altitude;
        p[QStringLiteral("speed")]     = pt.speed;
        p[QStringLiteral("bearing")]   = pt.bearing;
        p[QStringLiteral("accuracy")]  = pt.accuracy;
        result.append(p);
    }

    return result;
}

QVariantList CompanionService::GetGpsTrackBySession(
    const QString &sessionId)
{
    QVariantMap reply;
    if (!m_workoutBackend
            || !m_workoutBackend->getAuthoritativeWorkout(sessionId, reply))
        return QVariantList();
    return WorkoutBackend::decodedGpsSamples(reply);
}

QVariantList CompanionService::GetWorkoutMetrics(qlonglong workoutId)
{
    if (workoutId < 0 && m_workoutImportManager) {
        QVariantList result;
        const QVariantMap metrics =
            m_workoutImportManager->queuedWorkout(
                -static_cast<qint64>(workoutId))
                .value(QStringLiteral("metrics")).toMap();
        for (auto it = metrics.constBegin();
             it != metrics.constEnd(); ++it) {
            QVariantMap metric;
            metric[QStringLiteral("metric_id")] = it.key();
            metric[QStringLiteral("value")] = it.value();
            result.append(metric);
        }
        return result;
    }
    if (!m_database)
        return QVariantList();

    return m_database->getWorkoutMetrics(static_cast<qint64>(workoutId));
}

QVariantList CompanionService::GetWorkoutMetricsBySession(
    const QString &sessionId)
{
    QVariantMap reply;
    if (!m_workoutBackend
            || !m_workoutBackend->getAuthoritativeWorkout(sessionId, reply))
        return QVariantList();
    const QVariantMap metrics =
        authoritativeReplyWorkout(reply)
            .value(QStringLiteral("metrics")).toMap();
    QVariantList result;
    for (auto it = metrics.constBegin(); it != metrics.constEnd(); ++it) {
        QVariantMap metric;
        metric[QStringLiteral("metric_id")] = it.key();
        metric[QStringLiteral("value")] = it.value();
        result.append(metric);
    }
    return result;
}

QByteArray CompanionService::ExportWorkout(qlonglong workoutId, const QString &format)
{
    if (!m_exportManager)
        return QByteArray();

    if (workoutId < 0 && m_workoutImportManager) {
        const QVariantMap queued =
            m_workoutImportManager->queuedWorkout(
                -static_cast<qint64>(workoutId));
        if (queued.isEmpty())
            return QByteArray();
        return m_exportManager->exportBytesFromData(
            WorkoutBackend::normalizedWorkout(queued),
            m_workoutImportManager->queuedWorkoutSamples(
                -static_cast<qint64>(workoutId)),
            queued.value(QStringLiteral("metrics")).toMap(),
            format);
    }

    return m_exportManager->exportBytes(static_cast<qint64>(workoutId), format);
}

QByteArray CompanionService::ExportWorkoutBySession(
    const QString &sessionId, const QString &format)
{
    if (!m_exportManager || !m_workoutBackend)
        return QByteArray();
    QVariantMap reply;
    if (!m_workoutBackend->getAuthoritativeWorkout(sessionId, reply)
            || !reply.value(QStringLiteral("found")).toBool())
        return QByteArray();
    if (reply.value(QStringLiteral("truncated")).toBool())
        return QByteArray();
    const QVariantMap workout =
        authoritativeReplyWorkout(reply);
    if (!workout.value(
            QStringLiteral("authoritative")).toBool())
        return QByteArray();
    return m_exportManager->exportBytesFromData(
        workout,
        WorkoutBackend::decodedWorkoutSamples(reply),
        workout.value(QStringLiteral("metrics")).toMap(),
        format);
}

QVariantMap CompanionService::GetTodaySummary()
{
    if (!m_database && !m_healthRecords)
        return QVariantMap();

    QVariantMap summary;
    const QDate today = QDate::currentDate();
    const auto metric = [this, &today](
        const QString &id, QVariantMap &provenance) {
        provenance = dailyMetricProvenance(today, id);
        return provenance.value(QStringLiteral("value"), 0.0)
            .toDouble();
    };
    QVariantMap provenance;

    summary[QStringLiteral("date")]           = today.toString(Qt::ISODate);
    summary[QStringLiteral("steps")] =
        metric(QStringLiteral("daily_steps"), provenance);
    QVariantMap metricSources;
    metricSources[QStringLiteral("steps")] =
        provenance.value(QStringLiteral("source"));
    summary[QStringLiteral("calories")] =
        metric(QStringLiteral("calories"), provenance);
    metricSources[QStringLiteral("calories")] =
        provenance.value(QStringLiteral("source"));
    summary[QStringLiteral("resting_hr")] =
        metric(QStringLiteral("resting_hr"), provenance);
    metricSources[QStringLiteral("resting_hr")] =
        provenance.value(QStringLiteral("source"));
    summary[QStringLiteral("hrv")] =
        metric(QStringLiteral("overnight_hrv"), provenance);
    metricSources[QStringLiteral("hrv")] =
        provenance.value(QStringLiteral("source"));
    summary[QStringLiteral("sleep_quality")] =
        metric(QStringLiteral("sleep_quality"), provenance);
    metricSources[QStringLiteral("sleep_quality")] =
        provenance.value(QStringLiteral("source"));
    summary[QStringLiteral("sleep_duration")] =
        metric(QStringLiteral("sleep_duration"), provenance);
    metricSources[QStringLiteral("sleep_duration")] =
        provenance.value(QStringLiteral("source"));
    summary[QStringLiteral("readiness")] =
        metric(QStringLiteral("readiness_score"), provenance);
    metricSources[QStringLiteral("readiness")] =
        provenance.value(QStringLiteral("source"));
    summary[QStringLiteral("stress")] =
        metric(QStringLiteral("stress_index"), provenance);
    metricSources[QStringLiteral("stress")] =
        provenance.value(QStringLiteral("source"));
    summary[QStringLiteral("spo2")] =
        metric(QStringLiteral("spo2"), provenance);
    metricSources[QStringLiteral("spo2")] =
        provenance.value(QStringLiteral("source"));
    summary[QStringLiteral("metric_sources")] = metricSources;
    summary[QStringLiteral("source")] =
        metricSources.values().contains(QStringLiteral("powerd"))
            ? QStringLiteral("powerd_and_legacy_cache")
            : QStringLiteral("fitness_legacy_cache");
    QSet<QString> sources;
    for (const QVariant &value : metricSources.values())
        sources.insert(value.toString());
    summary[QStringLiteral("authoritative")] =
        !sources.isEmpty()
        && sources == QSet<QString>{QStringLiteral("powerd")};
    summary[QStringLiteral("migration_state")] =
        m_legacyMigrationManager
            ? m_legacyMigrationManager->status().value(
                QStringLiteral("state")).toString()
            : QStringLiteral("unknown");

    return summary;
}

QVariantList CompanionService::GetTrendData(const QString &metricId, int days)
{
    if (!m_trendsManager)
        return QVariantList();

    QVariantList data = m_trendsManager->trendData(metricId, days);
    for (QVariant &value : data) {
        QVariantMap row = value.toMap();
        if (!row.contains(QStringLiteral("source"))) {
            row[QStringLiteral("source")] =
                QStringLiteral("fitness_legacy_cache");
            row[QStringLiteral("authoritative")] = false;
        }
        value = row;
    }
    return data;
}

QVariantMap CompanionService::GetBaselines()
{
    if (!m_trendsManager)
        return QVariantMap();

    QVariantMap baselines = m_trendsManager->baselines();
    QVariantList authoritative;
    const bool hasAuthority = m_healthRecords
        && m_healthRecords->getDailyMetrics(
            QString(), QDate::currentDate().addDays(-30),
            QDate::currentDate(), authoritative)
        && !authoritative.isEmpty();
    baselines[QStringLiteral("source")] =
        hasAuthority
            ? QStringLiteral("powerd_with_legacy_cache")
            : QStringLiteral("fitness_legacy_cache");
    baselines[QStringLiteral("authoritative")] = false;
    return baselines;
}

QVariantMap CompanionService::GetUserProfile()
{
    QVariantMap legacy = m_database
        ? m_database->getUserProfile()
        : QVariantMap();
    QVariantMap authoritative;
    const bool available = m_healthRecords
        && m_healthRecords->getUserProfile(authoritative);
    for (auto it = authoritative.constBegin();
         it != authoritative.constEnd(); ++it)
        legacy.insert(it.key(), it.value());
    legacy[QStringLiteral("source")] =
        !authoritative.isEmpty()
        ? QStringLiteral("powerd_with_legacy_cache")
        : QStringLiteral("fitness_legacy_cache");
    legacy[QStringLiteral("authoritative")] =
        available && !authoritative.isEmpty();
    return legacy;
}

bool CompanionService::SetUserProfile(const QVariantMap &profile)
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
            QStringLiteral("profile:") + it.key(),
            payload));
    }
    if (rows.isEmpty())
        return false;
    const QVariantMap result = m_healthRecords->enqueueRows(
        QStringLiteral("user_profile"), rows);
    return result.value(QStringLiteral("accepted")).toBool();
}

QVariantList CompanionService::GetSleepHistory(int days)
{
    QVariantList authoritative;
    if (m_healthRecords)
        m_healthRecords->getSleepHistory(days, authoritative);
    const QVariantList legacy = m_database
        ? m_database->getSleepHistory(days)
        : QVariantList();
    return HealthRecordManager::mergeSleepHistory(
        authoritative, legacy);
}

double CompanionService::GetDailyMetric(const QString &date, const QString &metricId)
{
    const QDate d = QDate::fromString(date, Qt::ISODate);
    if (!d.isValid())
        return 0.0;
    return dailyMetricProvenance(d, metricId).value(
        QStringLiteral("value")).toDouble();
}

QVariantMap CompanionService::GetDailyMetricWithProvenance(
    const QString &date, const QString &metricId)
{
    const QDate parsed = QDate::fromString(date, Qt::ISODate);
    if (!parsed.isValid()) {
        QVariantMap invalid;
        invalid[QStringLiteral("date")] = date;
        invalid[QStringLiteral("metric_id")] = metricId;
        invalid[QStringLiteral("source")] =
            QStringLiteral("invalid_request");
        invalid[QStringLiteral("authoritative")] = false;
        invalid[QStringLiteral("value")] = 0.0;
        return invalid;
    }
    return dailyMetricProvenance(parsed, metricId);
}

void CompanionService::TriggerSync()
{
    const QVariantMap workoutReplay =
        ReplayPendingWorkoutImports(100);
    const QVariantMap healthReplay =
        ReplayPendingHealthImports(100);
    if (m_trendsManager)
        m_trendsManager->recomputeBaselines();

    if (workoutReplay.value(QStringLiteral("status")).toString()
                == QStringLiteral("complete")
            && healthReplay.value(
                QStringLiteral("status")).toString()
                    == QStringLiteral("complete")) {
        emit SyncComplete();
    } else {
        QString error =
            healthReplay.value(
                QStringLiteral("error")).toString();
        if (error.isEmpty())
            error = workoutReplay.value(
                QStringLiteral("error")).toString();
        if (error.isEmpty())
            error = QStringLiteral(
                "Workout or health imports remain pending/retryable");
        emit SyncError(error);
    }
}

QString CompanionService::Ping()
{
    return QStringLiteral("pong");
}

// ── Inbound sync methods (companion → watch) ───────────────────────────────

int CompanionService::PushMetrics(const QVariantMap &metrics)
{
    if (!m_metricsBroadcaster)
        return 0;

    int updated = m_metricsBroadcaster->PushMetrics(metrics);
    if (updated > 0)
        emit MetricsUpdated(metrics);

    return updated;
}

bool CompanionService::PushDailyMetrics(const QString &date, const QVariantMap &metrics)
{
    if (!m_healthRecords || metrics.isEmpty())
        return false;

    QDate d = QDate::fromString(date, Qt::ISODate);
    if (!d.isValid())
        return false;

    QVariantList rows;
    for (auto it = metrics.constBegin(); it != metrics.constEnd(); ++it) {
        QVariantMap payload;
        payload[QStringLiteral("date")] =
            d.toString(Qt::ISODate);
        payload[QStringLiteral("metric_id")] = it.key();
        payload[QStringLiteral("value")] = it.value().toDouble();
        rows.append(HealthRecordManager::makeRow(
            QStringLiteral("daily_metric"),
            d.toString(Qt::ISODate)
                + QLatin1Char(':') + it.key(),
            payload));
    }
    const QVariantMap queued = m_healthRecords->enqueueRows(
        QStringLiteral("daily_metric"), rows);
    if (!queued.value(QStringLiteral("accepted")).toBool())
        return false;

    // If this is today, also push to the live broadcaster
    if (d == QDate::currentDate() && m_metricsBroadcaster) {
        QVariantMap liveMetrics = metrics;
        auto move = [&liveMetrics](
            const QString &from, const QString &to) {
            if (liveMetrics.contains(from))
                liveMetrics[to] = liveMetrics.take(from);
        };
        move(QStringLiteral("daily_steps"),
             QStringLiteral("dailySteps"));
        move(QStringLiteral("calories"),
             QStringLiteral("dailyCalories"));
        move(QStringLiteral("resting_hr"),
             QStringLiteral("restingHr"));
        move(QStringLiteral("body_hrv"),
             QStringLiteral("hrvRmssd"));
        move(QStringLiteral("overnight_hrv"),
             QStringLiteral("hrvRmssd"));
        move(QStringLiteral("stress_index"),
             QStringLiteral("stressIndex"));
        move(QStringLiteral("sleep_quality"),
             QStringLiteral("sleepQuality"));
        move(QStringLiteral("sleep_duration"),
             QStringLiteral("sleepDuration"));
        move(QStringLiteral("breathing_rate"),
             QStringLiteral("breathingRate"));
        m_metricsBroadcaster->ApplyMetrics(liveMetrics);
    }

    emit MetricsUpdated(metrics);
    return true;
}

QVariantMap CompanionService::PushWorkout(
    const QVariantMap &workout, const QVariantList &samples)
{
    if (!m_workoutImportManager) {
        QVariantMap failure;
        failure[QStringLiteral("status")] = QStringLiteral("failure");
        failure[QStringLiteral("accepted")] = false;
        failure[QStringLiteral("authoritative")] = false;
        failure[QStringLiteral("retryable")] = false;
        failure[QStringLiteral("error")] =
            QStringLiteral("Workout import queue is unavailable");
        return failure;
    }
    return m_workoutImportManager->enqueueWorkout(workout, samples);
}

QVariantMap CompanionService::ReplayPendingWorkoutImports(int limit)
{
    if (!m_workoutImportManager) {
        QVariantMap result;
        result[QStringLiteral("status")] = QStringLiteral("retryable");
        result[QStringLiteral("remaining")] = 0;
        result[QStringLiteral("error")] =
            QStringLiteral("Workout import queue is unavailable");
        return result;
    }
    return m_workoutImportManager->replayPendingImports(limit);
}

QVariantMap CompanionService::ReplayPendingHealthImports(int limit)
{
    if (!m_healthRecords) {
        QVariantMap result;
        result[QStringLiteral("status")] =
            QStringLiteral("retryable");
        result[QStringLiteral("remaining")] = 0;
        result[QStringLiteral("error")] =
            QStringLiteral(
                "Health record queue is unavailable");
        return result;
    }
    return m_healthRecords->replayPendingImports(limit);
}

QVariantMap CompanionService::GetLegacyMigrationStatus()
{
    return m_legacyMigrationManager
        ? m_legacyMigrationManager->status()
        : QVariantMap{
            { QStringLiteral("state"),
              QStringLiteral("migration_manager_unavailable") },
            { QStringLiteral("retryable"), false }
        };
}

QVariantMap CompanionService::AuditLegacyMigration()
{
    return m_legacyMigrationManager
        ? m_legacyMigrationManager->auditSource()
        : GetLegacyMigrationStatus();
}

QVariantMap CompanionService::RunLegacyMigrationNextBatch()
{
    return m_legacyMigrationManager
        ? m_legacyMigrationManager->runNextBatch()
        : GetLegacyMigrationStatus();
}

QVariantMap CompanionService::dailyMetricProvenance(
    const QDate &date, const QString &metricId) const
{
    QVariantMap authoritative;
    if (m_healthRecords
            && m_healthRecords->getDailyMetric(
                date, metricId, authoritative)
            && !authoritative.isEmpty())
        return authoritative;
    QVariantMap result;
    result[QStringLiteral("date")] =
        date.toString(Qt::ISODate);
    result[QStringLiteral("metric_id")] = metricId;
    result[QStringLiteral("value")] =
        m_database
            ? m_database->getDailyMetricValue(date, metricId)
            : 0.0;
    result[QStringLiteral("source")] =
        QStringLiteral("fitness_legacy_cache");
    result[QStringLiteral("authoritative")] = false;
    return result;
}
