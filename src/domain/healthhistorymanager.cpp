/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "healthhistorymanager.h"

#include "core/workoutbackend.h"

#include <QDateTime>
#include <QDebug>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace {

const qint64 CACHE_MS = 30000;
const qint64 HR_DEFAULT_INTERVAL_MS = 10 * 60 * 1000;
// Step history is bucketed: the raw deltas are 1-5 steps each, so the
// latest 100 of them cover only minutes of a walk.
const int STEP_BUCKET_MINUTES = 10;
const qint64 STEP_DEFAULT_INTERVAL_MS =
    static_cast<qint64>(STEP_BUCKET_MINUTES) * 60 * 1000;
const qint64 STEP_WINDOW_MS = 24LL * 60 * 60 * 1000;

} // namespace

HealthHistoryManager::HealthHistoryManager(QObject *parent)
    : QObject(parent)
    , m_backend(nullptr)
    , m_metric(QStringLiteral("hr"))
    , m_active(false)
    , m_loading(false)
    , m_backendAvailable(false)
    , m_status(QStringLiteral("idle"))
    , m_missCount(0)
    , m_resetCount(0)
    , m_latestValue(0.0)
    , m_minimumValue(0.0)
    , m_maximumValue(0.0)
    , m_averageValue(0.0)
    , m_totalValue(0.0)
    , m_firstTimestampMs(0)
    , m_lastTimestampMs(0)
    , m_expectedIntervalMs(HR_DEFAULT_INTERVAL_MS)
    , m_nextRequestId(0)
    , m_generation(0)
    , m_pendingCount(0)
    , m_primaryFailed(false)
    , m_primaryMalformed(false)
    , m_secondaryFailed(false)
{
}

void HealthHistoryManager::setWorkoutBackend(WorkoutBackend *backend)
{
    if (m_backend == backend)
        return;
    if (m_backend)
        disconnect(m_backend, nullptr, this, nullptr);
    m_backend = backend;
    m_cache.clear();
    ++m_generation;
    m_pendingRequests.clear();
    m_pendingCount = 0;
    const bool available =
        m_backend
        && m_backend->isAvailable()
        && !m_backend->isSimulated();
    if (m_backendAvailable != available) {
        m_backendAvailable = available;
        emit backendAvailableChanged();
    }
    if (!m_backend)
        return;
    connect(
        m_backend, &WorkoutBackend::availabilityChanged,
        this,
        &HealthHistoryManager::onBackendAvailabilityChanged);
    connect(
        m_backend, &WorkoutBackend::healthDataReply,
        this,
        &HealthHistoryManager::onHealthDataReply);
    if (m_active)
        refresh();
}

void HealthHistoryManager::setMetric(const QString &metric)
{
    const QString normalized = normalizedMetric(metric);
    if (normalized.isEmpty()
            || normalized == m_metric)
        return;
    m_metric = normalized;
    emit metricChanged();
    if (m_active)
        refresh();
}

void HealthHistoryManager::setActive(bool active)
{
    setDemanded(QStringLiteral("__direct"), active);
}

void HealthHistoryManager::setDemanded(
    const QString &demandId, bool demanded)
{
    if (demandId.isEmpty())
        return;
    if (demanded)
        m_demands.insert(demandId);
    else
        m_demands.remove(demandId);
    const bool active = !m_demands.isEmpty();
    if (m_active == active)
        return;
    m_active = active;
    emit activeChanged();
    if (!m_active) {
        if (m_loading) {
            m_loading = false;
            emit loadingChanged();
        }
        return;
    }
    refresh();
}

void HealthHistoryManager::refresh()
{
    if (!m_active)
        return;
    const qint64 now =
        QDateTime::currentMSecsSinceEpoch();
    if (cacheIsFresh(m_metric, now)) {
        publishSnapshot(
            m_cache.value(m_metric));
        return;
    }
    if (!m_backend || !m_backendAvailable) {
        publishStatus(
            QStringLiteral("unavailable"),
            unavailableMessage(m_metric));
        return;
    }

    ++m_generation;
    m_pendingRequests.clear();
    m_pendingCount = 0;
    m_primaryFailed = false;
    m_primaryMalformed = false;
    m_secondaryFailed = false;
    m_samples.clear();
    m_events.clear();
    m_gaps.clear();
    m_loading = true;
    emit loadingChanged();
    publishStatus(
        QStringLiteral("loading"),
        QStringLiteral(
            "Loading persisted history..."));
    emit historyChanged();

    // Powerd's latest-records reads take no time range, so the markers are
    // cut to the step window here: an older one would stretch the chart.
    const qint64 windowFrom = now - STEP_WINDOW_MS;
    if (m_metric == QLatin1String("steps"))
        requestStepBuckets(windowFrom, now);
    else
        requestKind(m_metric, m_metric, true, 100);
    if (m_metric == QLatin1String("hr")) {
        requestKind(
            m_metric, QStringLiteral("hr_miss"),
            false, 24);
    } else {
        requestKind(
            m_metric, QStringLiteral("steps_miss"),
            false, 24, windowFrom, now);
        requestKind(
            m_metric, QStringLiteral("steps_reset"),
            false, 24, windowFrom, now);
    }
    if (m_pendingCount == 0)
        completeRefresh();
}

void HealthHistoryManager::onBackendAvailabilityChanged(
    bool available)
{
    const bool effective =
        available
        && m_backend
        && !m_backend->isSimulated();
    if (m_backendAvailable != effective) {
        m_backendAvailable = effective;
        emit backendAvailableChanged();
    }
    if (!effective) {
        ++m_generation;
        m_pendingRequests.clear();
        m_pendingCount = 0;
        m_cache.clear();
        if (m_loading) {
            m_loading = false;
            emit loadingChanged();
        }
        if (m_active)
            publishStatus(
                QStringLiteral("unavailable"),
                unavailableMessage(m_metric));
        return;
    }
    if (m_active)
        refresh();
}

void HealthHistoryManager::onHealthDataReply(
    quint64 requestId, bool succeeded,
    const QString &json, const QString &error)
{
    const PendingRequest pending =
        m_pendingRequests.take(requestId);
    if (pending.generation == 0
            || pending.generation != m_generation)
        return;
    if (m_pendingCount > 0)
        --m_pendingCount;

    QVariantList result;
    QString parseError;
    const bool parsed = succeeded
        && (pending.aggregated
                ? parseStepBuckets(json, result, parseError)
                : parseReply(
                    pending.dataKind,
                    json, result, parseError));
    if (parsed) {
        if (pending.primary) {
            m_samples = result;
        } else if (pending.windowToMs > 0) {
            for (const QVariant &row : result) {
                const qint64 timestamp =
                    row.toMap()
                        .value(QStringLiteral("ts"))
                        .toLongLong();
                if (timestamp >= pending.windowFromMs
                        && timestamp <= pending.windowToMs)
                    m_events.append(row);
            }
        } else {
            m_events.append(result);
        }
    } else if (pending.primary) {
        m_primaryFailed = !succeeded;
        m_primaryMalformed =
            succeeded
            || !parseError.isEmpty();
        m_statusMessage =
            !error.isEmpty() ? error : parseError;
    } else {
        m_secondaryFailed = true;
    }

    if (m_pendingCount == 0)
        completeRefresh();
}

QString HealthHistoryManager::normalizedMetric(
    const QString &metric)
{
    const QString value =
        metric.trimmed().toLower();
    if (value == QLatin1String("hr")
            || value == QLatin1String("heart-rate")
            || value == QLatin1String("heart_rate"))
        return QStringLiteral("hr");
    if (value == QLatin1String("steps")
            || value == QLatin1String("step")
            || value == QLatin1String("daily_steps"))
        return QStringLiteral("steps");
    return QString();
}

QString HealthHistoryManager::emptyMessage(
    const QString &metric)
{
    return metric == QLatin1String("hr")
        ? QStringLiteral(
            "No persisted heart-rate readings yet")
        : QStringLiteral(
            "No persisted steps in the last 24 hours");
}

QString HealthHistoryManager::unavailableMessage(
    const QString &metric)
{
    return metric == QLatin1String("hr")
        ? QStringLiteral(
            "Heart-rate history is unavailable")
        : QStringLiteral(
            "Step history is unavailable");
}

bool HealthHistoryManager::cacheIsFresh(
    const QString &metric, qint64 now) const
{
    const auto it = m_cache.constFind(metric);
    return it != m_cache.constEnd()
        && it.value().fetchedMs > 0
        && now >= it.value().fetchedMs
        && now - it.value().fetchedMs < CACHE_MS;
}

void HealthHistoryManager::publishSnapshot(
    const Snapshot &snapshot)
{
    m_samples = snapshot.samples;
    m_events = snapshot.events;
    m_gaps = snapshot.gaps;
    m_missCount = snapshot.missCount;
    m_resetCount = snapshot.resetCount;
    m_latestValue = snapshot.latestValue;
    m_minimumValue = snapshot.minimumValue;
    m_maximumValue = snapshot.maximumValue;
    m_averageValue = snapshot.averageValue;
    m_totalValue = snapshot.totalValue;
    m_firstTimestampMs = snapshot.firstTimestampMs;
    m_lastTimestampMs = snapshot.lastTimestampMs;
    m_expectedIntervalMs =
        snapshot.expectedIntervalMs;
    if (m_loading) {
        m_loading = false;
        emit loadingChanged();
    }
    publishStatus(
        snapshot.status, snapshot.statusMessage);
    emit historyChanged();
}

void HealthHistoryManager::publishStatus(
    const QString &status, const QString &message)
{
    if (m_status != status) {
        m_status = status;
        emit statusChanged();
    }
    if (m_statusMessage != message) {
        m_statusMessage = message;
        emit statusMessageChanged();
    }
}

void HealthHistoryManager::requestKind(
    const QString &metric,
    const QString &kind,
    bool primary,
    int count,
    qint64 windowFromMs,
    qint64 windowToMs)
{
    const quint64 requestId =
        ++m_nextRequestId;
    PendingRequest request;
    request.generation = m_generation;
    request.metric = metric;
    request.dataKind = kind;
    request.primary = primary;
    request.windowFromMs = windowFromMs;
    request.windowToMs = windowToMs;
    m_pendingRequests.insert(requestId, request);
    ++m_pendingCount;
    if (!m_backend->requestHealthLatest(
            requestId, kind, count)) {
        m_pendingRequests.remove(requestId);
        --m_pendingCount;
        if (primary)
            m_primaryFailed = true;
        else
            m_secondaryFailed = true;
    }
    if (m_pendingCount == 0)
        completeRefresh();
}

void HealthHistoryManager::requestStepBuckets(
    qint64 windowFromMs, qint64 windowToMs)
{
    const quint64 requestId =
        ++m_nextRequestId;
    PendingRequest request;
    request.generation = m_generation;
    request.metric = QStringLiteral("steps");
    request.dataKind = QStringLiteral("steps");
    request.primary = true;
    request.aggregated = true;
    m_pendingRequests.insert(requestId, request);
    ++m_pendingCount;
    if (!m_backend->requestHealthAggregated(
            requestId, request.dataKind,
            windowFromMs, windowToMs,
            STEP_BUCKET_MINUTES)) {
        m_pendingRequests.remove(requestId);
        --m_pendingCount;
        m_primaryFailed = true;
    }
    if (m_pendingCount == 0)
        completeRefresh();
}

// Rows are powerd's {ts,min,max,avg,count} buckets; the step total of a
// bucket is avg * count.
bool HealthHistoryManager::parseStepBuckets(
    const QString &json,
    QVariantList &result,
    QString &error)
{
    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(
            json.toUtf8(), &parseError);
    if (parseError.error
            != QJsonParseError::NoError
        || !document.isArray()) {
        error = QStringLiteral(
            "Powerd returned malformed health history");
        return false;
    }

    QVariantList buckets;
    for (const QJsonValue &value :
         document.array()) {
        if (!value.isObject()) {
            error = QStringLiteral(
                "Powerd returned a malformed history row");
            return false;
        }
        const QJsonObject row = value.toObject();
        const qint64 timestamp =
            row.value(QStringLiteral("ts"))
                .toVariant().toLongLong();
        const double average =
            row.value(QStringLiteral("avg"))
                .toDouble();
        const int count =
            row.value(QStringLiteral("count"))
                .toInt();
        if (timestamp <= 0 || count <= 0
                || !std::isfinite(average)
                || average < 0.0) {
            error = QStringLiteral(
                "Powerd returned an invalid history row");
            return false;
        }
        QVariantMap bucket;
        bucket[QStringLiteral("ts")] = timestamp;
        bucket[QStringLiteral("value")] =
            std::round(average * count);
        bucket[QStringLiteral("count")] = count;
        bucket[QStringLiteral("kind")] =
            QStringLiteral("steps");
        bucket[QStringLiteral("event_type")] =
            QStringLiteral("reading");
        buckets.append(bucket);
    }
    std::sort(
        buckets.begin(), buckets.end(),
        [](const QVariant &left,
           const QVariant &right) {
            return left.toMap()
                       .value(QStringLiteral("ts"))
                       .toLongLong()
                < right.toMap()
                       .value(QStringLiteral("ts"))
                       .toLongLong();
        });
    result = buckets;
    return true;
}

bool HealthHistoryManager::parseReply(
    const QString &kind,
    const QString &json,
    QVariantList &result,
    QString &error)
{
    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(
            json.toUtf8(), &parseError);
    if (parseError.error
            != QJsonParseError::NoError
        || !document.isArray()) {
        error = QStringLiteral(
            "Powerd returned malformed health history");
        return false;
    }

    QSet<QString> identities;
    for (const QJsonValue &value :
         document.array()) {
        if (!value.isObject()) {
            error = QStringLiteral(
                "Powerd returned a malformed history row");
            return false;
        }
        const QJsonObject row = value.toObject();
        const qint64 timestamp =
            row.value(QStringLiteral("ts"))
                .toVariant().toLongLong();
        const double number =
            row.value(QStringLiteral("value"))
                .toDouble();
        if (timestamp <= 0
                || !std::isfinite(number)) {
            error = QStringLiteral(
                "Powerd returned an invalid history row");
            return false;
        }
        QVariantMap normalized = row.toVariantMap();
        normalized[QStringLiteral("ts")] = timestamp;
        normalized[QStringLiteral("value")] = number;
        normalized[QStringLiteral("kind")] = kind;
        if (kind.endsWith(
                QStringLiteral("_miss")))
            normalized[QStringLiteral(
                "event_type")] =
                    QStringLiteral("miss");
        else if (kind.endsWith(
                     QStringLiteral("_reset")))
            normalized[QStringLiteral(
                "event_type")] =
                    QStringLiteral("reset");
        else
            normalized[QStringLiteral(
                "event_type")] =
                    QStringLiteral("reading");
        const QString identity =
            kind + QLatin1Char(':')
            + QString::number(timestamp);
        if (identities.contains(identity))
            continue;
        identities.insert(identity);
        result.append(normalized);
    }
    std::sort(
        result.begin(), result.end(),
        [](const QVariant &left,
           const QVariant &right) {
            return left.toMap()
                       .value(QStringLiteral("ts"))
                       .toLongLong()
                < right.toMap()
                       .value(QStringLiteral("ts"))
                       .toLongLong();
        });
    return true;
}

void HealthHistoryManager::completeRefresh()
{
    if (m_loading) {
        m_loading = false;
        emit loadingChanged();
    }
    if (m_primaryFailed || m_primaryMalformed) {
        Snapshot failed;
        failed.fetchedMs =
            QDateTime::currentMSecsSinceEpoch();
        failed.status =
            m_primaryMalformed
                ? QStringLiteral("invalid")
                : QStringLiteral("unavailable");
        failed.statusMessage =
            m_statusMessage.isEmpty()
                ? unavailableMessage(m_metric)
                : m_statusMessage;
        publishSnapshot(failed);
        return;
    }

    rebuildDerivedData();
    Snapshot snapshot;
    snapshot.samples = m_samples;
    snapshot.events = m_events;
    snapshot.gaps = m_gaps;
    snapshot.missCount = m_missCount;
    snapshot.resetCount = m_resetCount;
    snapshot.latestValue = m_latestValue;
    snapshot.minimumValue = m_minimumValue;
    snapshot.maximumValue = m_maximumValue;
    snapshot.averageValue = m_averageValue;
    snapshot.totalValue = m_totalValue;
    snapshot.firstTimestampMs =
        m_firstTimestampMs;
    snapshot.lastTimestampMs =
        m_lastTimestampMs;
    snapshot.expectedIntervalMs =
        m_expectedIntervalMs;
    snapshot.fetchedMs =
        QDateTime::currentMSecsSinceEpoch();
    if (m_samples.isEmpty()) {
        snapshot.status =
            QStringLiteral("empty");
        snapshot.statusMessage =
            emptyMessage(m_metric);
    } else if (m_secondaryFailed) {
        snapshot.status =
            QStringLiteral("partial");
        snapshot.statusMessage =
            QStringLiteral(
                "History loaded; missed-reading "
                "markers are unavailable");
    } else {
        snapshot.status =
            QStringLiteral("ready");
        snapshot.statusMessage.clear();
    }
    m_cache.insert(m_metric, snapshot);
    publishSnapshot(snapshot);
}

void HealthHistoryManager::rebuildDerivedData()
{
    m_missCount = 0;
    m_resetCount = 0;
    m_latestValue = 0.0;
    m_minimumValue = 0.0;
    m_maximumValue = 0.0;
    m_averageValue = 0.0;
    m_totalValue = 0.0;
    m_firstTimestampMs = 0;
    m_lastTimestampMs = 0;
    m_expectedIntervalMs =
        m_metric == QLatin1String("hr")
            ? HR_DEFAULT_INTERVAL_MS
            : STEP_DEFAULT_INTERVAL_MS;

    double sum = 0.0;
    int validCount = 0;
    for (const QVariant &entryValue :
         m_samples) {
        const QVariantMap entry =
            entryValue.toMap();
        const qint64 timestamp =
            entry.value(
                QStringLiteral("ts")).toLongLong();
        const double value =
            entry.value(
                QStringLiteral("value")).toDouble();
        if (m_firstTimestampMs == 0
                || timestamp < m_firstTimestampMs)
            m_firstTimestampMs = timestamp;
        if (timestamp > m_lastTimestampMs)
            m_lastTimestampMs = timestamp;
        if (validCount == 0
                || value < m_minimumValue)
            m_minimumValue = value;
        if (value > m_maximumValue)
            m_maximumValue = value;
        sum += value;
        ++validCount;
        const qint64 cadence =
            entry.value(
                QStringLiteral("metadata"))
                .toMap()
                .value(
                    QStringLiteral(
                        "cadence_ms"))
                .toLongLong();
        if (cadence > 0)
            m_expectedIntervalMs =
                cadence;
    }
    if (!m_samples.isEmpty()) {
        m_latestValue =
            m_samples.last().toMap()
                .value(QStringLiteral("value"))
                .toDouble();
        m_averageValue =
            sum / m_samples.size();
    }
    m_totalValue = sum;

    std::sort(
        m_events.begin(), m_events.end(),
        [](const QVariant &left,
           const QVariant &right) {
            return left.toMap()
                       .value(QStringLiteral("ts"))
                       .toLongLong()
                < right.toMap()
                       .value(QStringLiteral("ts"))
                       .toLongLong();
        });
    for (const QVariant &eventValue :
         m_events) {
        const QString eventType =
            eventValue.toMap()
                .value(QStringLiteral(
                    "event_type"))
                .toString();
        if (eventType == QLatin1String("miss"))
            ++m_missCount;
        else if (eventType
                     == QLatin1String("reset"))
            ++m_resetCount;
    }

    // Step rows only exist while steps are counted, so a quiet stretch is
    // not a data gap.
    m_gaps.clear();
    if (m_metric == QLatin1String("steps"))
        return;
    const qint64 gapThreshold =
        qMax<qint64>(
            60000,
            m_expectedIntervalMs * 3);
    for (int index = 1;
         index < m_samples.size(); ++index) {
        const QVariantMap before =
            m_samples.at(index - 1).toMap();
        const QVariantMap after =
            m_samples.at(index).toMap();
        const qint64 from =
            before.value(
                QStringLiteral("ts")).toLongLong();
        const qint64 to =
            after.value(
                QStringLiteral("ts")).toLongLong();
        if (to <= from
                || to - from <= gapThreshold)
            continue;
        QVariantMap gap;
        gap[QStringLiteral("from_ts")] = from;
        gap[QStringLiteral("to_ts")] = to;
        gap[QStringLiteral(
            "duration_ms")] = to - from;
        m_gaps.append(gap);
    }
}
