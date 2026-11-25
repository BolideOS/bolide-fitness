/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "healthrecordmanager.h"

#include "healthrecordspool.h"
#include "workoutbackend.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMap>
#include <QSet>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <climits>

namespace {

const int MIGRATION_VERSION = 1;
const int MAX_BATCH_ROWS = 100;
const int MAX_BATCH_BYTES = 1024 * 1024;
const int MAX_READ_RECORDS = 50000;
const qint64 IMPORTED_HEALTH_CACHE_MS = 30000;
const char LIVE_SOURCE_PATH[] = "bolide-fitness:live-health";

QVariantMap failureResult(
    const QString &error, bool retryable,
    bool definitiveFailure = false)
{
    QVariantMap result;
    result[QStringLiteral("accepted")] = false;
    result[QStringLiteral("authoritative")] = false;
    result[QStringLiteral("retryable")] = retryable;
    result[QStringLiteral("definitive_failure")] =
        definitiveFailure;
    result[QStringLiteral("error")] = error;
    result[QStringLiteral("status")] =
        definitiveFailure ? QStringLiteral("rejected")
                          : QStringLiteral("retryable");
    return result;
}

QJsonObject compactObject(const QVariantMap &value)
{
    return QJsonObject::fromVariantMap(value);
}

QVariantMap withProvenance(
    const QVariantMap &payload, const QVariantMap &record)
{
    QVariantMap result = payload;
    result[QStringLiteral("source")] = QStringLiteral("powerd");
    result[QStringLiteral("authoritative")] = true;
    result[QStringLiteral("source_id")] =
        record.value(QStringLiteral("source_id"));
    result[QStringLiteral("source_hash")] =
        record.value(QStringLiteral("source_hash"));
    result[QStringLiteral("destination_id")] =
        record.value(QStringLiteral("destination_id"));
    result[QStringLiteral("destination_type")] =
        record.value(QStringLiteral("destination_type"));
    result[QStringLiteral("record_created_at_ms")] =
        record.value(QStringLiteral("created_at_ms"));
    return result;
}

} // namespace

HealthRecordManager::HealthRecordManager(QObject *parent)
    : QObject(parent)
    , m_spool(nullptr)
    , m_backend(nullptr)
    , m_nextImportedHealthRequestId(0)
{
}

void HealthRecordManager::setSpool(HealthRecordSpool *spool)
{
    m_spool = spool;
}

void HealthRecordManager::setWorkoutBackend(WorkoutBackend *backend)
{
    if (m_backend == backend)
        return;
    if (m_backend)
        disconnect(m_backend, nullptr, this, nullptr);
    m_backend = backend;
    invalidateReadCache();
    if (!m_backend)
        return;

    connect(m_backend, &WorkoutBackend::availabilityChanged,
            this, &HealthRecordManager::onBackendAvailabilityChanged);
    connect(
        m_backend,
        &WorkoutBackend::importedHealthRecordsReply,
        this,
        &HealthRecordManager::onImportedHealthRecordsReply);
    if (m_backend->isAvailable() && !m_backend->isSimulated()) {
        QTimer::singleShot(
            0, this, [this]() { replayPendingImports(100); });
    }
}

QVariantMap HealthRecordManager::makeRow(
    const QString &kind,
    const QString &logicalId,
    const QVariantMap &payload)
{
    const QString payloadHash = compactPayloadHash(payload);
    const QString logicalHash = QString::fromLatin1(
        QCryptographicHash::hash(
            logicalId.toUtf8(), QCryptographicHash::Sha256).toHex());
    QVariantMap row;
    row[QStringLiteral("kind")] = kind;
    row[QStringLiteral("source_id")] =
        QStringLiteral("bolide-fitness:live:%1:%2:%3")
            .arg(kind, logicalHash, payloadHash);
    row[QStringLiteral("source_hash")] = payloadHash;
    row[QStringLiteral("payload")] = payload;
    return row;
}

QVariantMap HealthRecordManager::enqueueRecord(
    const QString &kind,
    const QString &logicalId,
    const QVariantMap &payload)
{
    if (kind.isEmpty() || logicalId.isEmpty() || payload.isEmpty())
        return failureResult(
            QStringLiteral("Health record is incomplete"), false, true);
    return enqueueRows(
        kind, QVariantList{makeRow(kind, logicalId, payload)});
}

QVariantMap HealthRecordManager::enqueueRows(
    const QString &kind, const QVariantList &rows)
{
    if (!m_spool)
        return failureResult(
            QStringLiteral("Health record spool is unavailable"),
            false, true);
    if (!m_backend || m_backend->isSimulated()) {
        return failureResult(
            QStringLiteral(
                "Simulation does not persist health records"),
            false, true);
    }
    if (rows.isEmpty() || rows.size() > MAX_BATCH_ROWS)
        return failureResult(
            QStringLiteral("Health record row count is invalid"),
            false, true);

    const QVariantMap batch = buildLiveBatch(kind, rows);
    if (batch.isEmpty())
        return failureResult(
            QStringLiteral("Health record batch is invalid"),
            false, true);
    const QString batchHash =
        batch.value(QStringLiteral("batch_sha256")).toString();
    const QString payload = QString::fromUtf8(
        QJsonDocument(compactObject(batch))
            .toJson(QJsonDocument::Compact));
    if (payload.toUtf8().size() > MAX_BATCH_BYTES)
        return failureResult(
            QStringLiteral("Health record batch exceeds 1 MiB"),
            false, true);

    const HealthRecordSpool::EnqueueResult queued =
        m_spool->enqueue(batchHash, payload);
    if (queued.status == HealthRecordSpool::QueueFull)
        return failureResult(queued.error, true);
    if (queued.status == HealthRecordSpool::Failed)
        return failureResult(queued.error, false, true);

    QVariantMap result;
    result[QStringLiteral("accepted")] = true;
    result[QStringLiteral("queued")] = true;
    result[QStringLiteral("authoritative")] = false;
    result[QStringLiteral("retryable")] = true;
    result[QStringLiteral("status")] = QStringLiteral("queued");
    result[QStringLiteral("batch_sha256")] = batchHash;
    result[QStringLiteral("record_id")] = queued.recordId;
    result[QStringLiteral("duplicate")] =
        queued.status == HealthRecordSpool::Duplicate;
    emit importStateChanged(batchHash, QStringLiteral("queued"));

    if (m_backend->isAvailable()) {
        const QVariantMap replay = replayOne(queued.recordId);
        if (replay.value(QStringLiteral("replayed")).toBool()) {
            result[QStringLiteral("queued")] = false;
            result[QStringLiteral("authoritative")] = true;
            result[QStringLiteral("retryable")] = false;
            result[QStringLiteral("status")] =
                QStringLiteral("accepted");
            result[QStringLiteral("destinations")] =
                replay.value(QStringLiteral("destinations"));
            result[QStringLiteral("copied_count")] =
                replay.value(QStringLiteral("copied_count"));
            result[QStringLiteral("skipped_count")] =
                replay.value(QStringLiteral("skipped_count"));
            result[QStringLiteral("next_offset")] =
                replay.value(QStringLiteral("next_offset"));
            result[QStringLiteral("accepted_source_ids")] =
                replay.value(
                    QStringLiteral("accepted_source_ids"));
            result.remove(QStringLiteral("record_id"));
        } else if (replay.value(
                       QStringLiteral("definitive_failure")).toBool()) {
            result = replay;
        } else {
            result[QStringLiteral("replay_state")] =
                replay.value(QStringLiteral("status"));
            result[QStringLiteral("error")] =
                replay.value(QStringLiteral("error"));
        }
    }
    return result;
}

QVariantMap HealthRecordManager::submitBatch(
    const QVariantMap &batch)
{
    if (!m_backend || !m_backend->isAvailable()
            || m_backend->isSimulated())
        return failureResult(
            QStringLiteral(
                "Powerd health authority is unavailable"),
            true);

    const QJsonObject batchObject = compactObject(batch);
    const QSet<QString> requiredFields = {
        QStringLiteral("migration_version"),
        QStringLiteral("kind"),
        QStringLiteral("offset"),
        QStringLiteral("limit"),
        QStringLiteral("source_path"),
        QStringLiteral("source_sha256"),
        QStringLiteral("source_sha256_after"),
        QStringLiteral("rows"),
        QStringLiteral("row_count"),
        QStringLiteral("state"),
        QStringLiteral("contract_available"),
        QStringLiteral("batch_sha256")};
    for (const QString &field : requiredFields) {
        if (!batchObject.contains(field)) {
            return failureResult(
                QStringLiteral(
                    "Health batch is missing field: ")
                    + field,
                false, true);
        }
    }
    const QString kind =
        batchObject.value(QStringLiteral("kind")).toString();
    const QJsonArray rows =
        batchObject.value(QStringLiteral("rows")).toArray();
    const double versionNumber =
        batchObject.value(
            QStringLiteral("migration_version")).toDouble();
    const double offsetNumber =
        batchObject.value(QStringLiteral("offset")).toDouble();
    const int limit =
        batchObject.value(QStringLiteral("limit")).toInt();
    const double limitNumber =
        batchObject.value(QStringLiteral("limit")).toDouble();
    const double rowCountNumber =
        batchObject.value(
            QStringLiteral("row_count")).toDouble();
    const QString sourceHash =
        batchObject.value(
            QStringLiteral("source_sha256")).toString();
    if (!batchObject.value(
            QStringLiteral("migration_version")).isDouble()
            || versionNumber != 1.0
            || (kind != QLatin1String("sleep_session")
                && kind != QLatin1String("daily_metric")
                && kind != QLatin1String("user_profile")
                && kind != QLatin1String("sync_import"))
            || !batchObject.value(
                QStringLiteral("offset")).isDouble()
            || offsetNumber < 0.0
            || offsetNumber > INT_MAX
            || std::floor(offsetNumber) != offsetNumber
            || !batchObject.value(
                QStringLiteral("limit")).isDouble()
            || std::floor(limitNumber) != limitNumber
            || limit < 1 || limit > MAX_BATCH_ROWS
            || rows.isEmpty()
            || rows.size() > MAX_BATCH_ROWS
            || !batchObject.value(
                QStringLiteral("row_count")).isDouble()
            || std::floor(rowCountNumber) != rowCountNumber
            || batchObject.value(
                QStringLiteral("row_count")).toInt()
                    != rows.size()
            || batchObject.value(
                QStringLiteral("source_path")).toString().isEmpty()
            || sourceHash.size() != 64
            || sourceHash != batchObject.value(
                QStringLiteral("source_sha256_after")).toString()
            || !batchObject.value(
                QStringLiteral("state")).isString()
            || !batchObject.value(
                QStringLiteral("contract_available")).toBool()) {
        return failureResult(
            QStringLiteral("Health batch contract is invalid"),
            false, true);
    }
    QJsonObject canonicalBatch = batchObject;
    canonicalBatch.remove(QStringLiteral("batch_sha256"));
    if (batchObject.value(
            QStringLiteral("batch_sha256")).toString()
            != sha256(QJsonDocument(canonicalBatch).toJson(
                QJsonDocument::Compact))) {
        return failureResult(
            QStringLiteral("Health batch hash is invalid"),
            false, true);
    }
    QSet<QString> sourceIds;
    for (const QJsonValue &value : rows) {
        if (!value.isObject()) {
            return failureResult(
                QStringLiteral("Health batch row is invalid"),
                false, true);
        }
        const QJsonObject row = value.toObject();
        const QString sourceId =
            row.value(QStringLiteral("source_id")).toString();
        const QJsonValue payload =
            row.value(QStringLiteral("payload"));
        if (row.value(QStringLiteral("kind")).toString() != kind
                || sourceId.isEmpty()
                || sourceIds.contains(sourceId)
                || !payload.isObject()
                || row.value(
                    QStringLiteral("source_hash")).toString()
                    != sha256(QJsonDocument(
                        payload.toObject()).toJson(
                            QJsonDocument::Compact))) {
            return failureResult(
                QStringLiteral("Health batch row hash is invalid"),
                false, true);
        }
        sourceIds.insert(sourceId);
    }
    const QByteArray batchBytes =
        QJsonDocument(batchObject).toJson(QJsonDocument::Compact);
    if (batchBytes.size() > MAX_BATCH_BYTES)
        return failureResult(
            QStringLiteral("Health record batch exceeds 1 MiB"),
            false, true);

    const WorkoutBackend::CallResult call =
        m_backend->importLegacyHealthBatch(
            QString::fromUtf8(batchBytes));
    if (!call.succeeded()) {
        return failureResult(
            call.error.isEmpty()
                ? QStringLiteral(
                    "Powerd health import did not complete")
                : call.error,
            call.status != WorkoutBackend::CallResult::Rejected,
            call.status == WorkoutBackend::CallResult::Rejected);
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(
        call.response.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError
            || !document.isObject()) {
        return failureResult(
            QStringLiteral(
                "Powerd health import reply was not valid JSON"),
            true);
    }
    QVariantMap validated =
        validateReply(batch, document.object().toVariantMap());
    if (validated.value(
            QStringLiteral("authoritative")).toBool())
        invalidateReadCache(
            batch.value(QStringLiteral("kind")).toString());
    return validated;
}

QVariantMap HealthRecordManager::replayPendingImports(int limit)
{
    QVariantMap result;
    result[QStringLiteral("replayed")] = 0;
    result[QStringLiteral("ambiguous")] = 0;
    result[QStringLiteral("failed")] =
        m_spool ? m_spool->failedCount() : 0;
    result[QStringLiteral("remaining")] =
        m_spool ? m_spool->count() : 0;
    if (!m_spool || !m_backend || !m_backend->isAvailable()
            || m_backend->isSimulated()) {
        result[QStringLiteral("status")] =
            QStringLiteral("retryable");
        return result;
    }

    int replayed = 0;
    int ambiguous = 0;
    int failed = 0;
    const QVariantList entries = m_spool->pendingEntries(limit);
    for (const QVariant &entry : entries) {
        const QVariantMap replay = replayOne(
            entry.toMap().value(
                QStringLiteral("record_id")).toLongLong());
        if (replay.value(QStringLiteral("replayed")).toBool())
            ++replayed;
        else if (replay.value(
                     QStringLiteral("definitive_failure")).toBool())
            ++failed;
        else
            ++ambiguous;
    }
    result[QStringLiteral("replayed")] = replayed;
    result[QStringLiteral("ambiguous")] = ambiguous;
    result[QStringLiteral("failed")] = m_spool->failedCount();
    result[QStringLiteral("remaining")] = m_spool->count();
    result[QStringLiteral("status")] =
        result.value(QStringLiteral("failed")).toInt() > 0
            ? QStringLiteral("partial_failure")
            : (ambiguous > 0
                ? QStringLiteral("retryable")
                : QStringLiteral("complete"));
    return result;
}

int HealthRecordManager::pendingCount() const
{
    return m_spool ? m_spool->count() : 0;
}

void HealthRecordManager::prefetchImportedHealthRecords(
    const QStringList &kinds)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QSet<QString> requested;
    for (const QString &kind : kinds) {
        if (kind.isEmpty() || requested.contains(kind))
            continue;
        requested.insert(kind);
        if (m_importedHealthPrefetchKinds.contains(kind))
            continue;

        m_importedHealthPrefetchKinds.insert(kind);
        if (importedHealthCacheIsFresh(kind, now)) {
            QTimer::singleShot(0, this, [this, kind]() {
                finishImportedHealthPrefetch(
                    kind, true);
            });
            continue;
        }

        m_importedHealthPrefetchAttemptMs.insert(kind, now);
        if (!m_backend || !m_backend->isAvailable()
                || m_backend->isSimulated()) {
            const QString error =
                QStringLiteral(
                    "Imported health authority is unavailable");
            QTimer::singleShot(
                0, this, [this, kind, error]() {
                    finishImportedHealthPrefetch(
                        kind, false, error);
                });
            continue;
        }

        m_importedHealthPrefetchOffsets.insert(kind, 0);
        m_importedHealthPrefetchRecords.insert(
            kind, QVariantList());
        requestImportedHealthPage(kind);
    }
}

bool HealthRecordManager::getImportedHealthRecords(
    const QString &kind, QVariantList &records)
{
    records.clear();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (importedHealthCacheIsFresh(kind, now)) {
        records = m_importedHealthCache.value(kind);
        return true;
    }
    const qint64 lastAttempt =
        m_importedHealthPrefetchAttemptMs.value(kind, 0);
    if (!kind.isEmpty()
            && (lastAttempt <= 0 || now < lastAttempt
                || now - lastAttempt
                    >= IMPORTED_HEALTH_CACHE_MS)) {
        prefetchImportedHealthRecords(
            QStringList{kind});
    }
    return false;
}

bool HealthRecordManager::getDailyMetrics(
    const QString &metricId,
    const QDate &from,
    const QDate &to,
    QVariantList &metrics)
{
    QVariantList records;
    if (!getImportedHealthRecords(
            QStringLiteral("daily_metric"), records))
        return false;

    struct LatestMetric {
        QVariantMap value;
        qint64 createdAt;
    };
    QMap<QString, LatestMetric> latest;
    for (const QVariant &value : records) {
        const QVariantMap record = value.toMap();
        const QVariantMap payload =
            record.value(QStringLiteral("payload")).toMap();
        const QString date =
            payload.value(QStringLiteral("date")).toString();
        const QString id =
            payload.value(QStringLiteral("metric_id")).toString();
        const QDate parsed = QDate::fromString(date, Qt::ISODate);
        if (!parsed.isValid() || parsed < from || parsed > to
                || (!metricId.isEmpty() && id != metricId))
            continue;
        const QString key = date + QLatin1Char('\n') + id;
        LatestMetric candidate;
        candidate.value = withProvenance(payload, record);
        candidate.createdAt =
            record.value(QStringLiteral("created_at_ms")).toLongLong();
        auto it = latest.find(key);
        if (it == latest.end()
                || candidate.createdAt >= it.value().createdAt)
            latest.insert(key, candidate);
    }
    metrics.clear();
    for (auto it = latest.constBegin();
         it != latest.constEnd(); ++it)
        metrics.append(it.value().value);
    std::sort(metrics.begin(), metrics.end(),
              [](const QVariant &left, const QVariant &right) {
        return left.toMap().value(
                   QStringLiteral("date")).toString()
            < right.toMap().value(
                   QStringLiteral("date")).toString();
    });
    return true;
}

bool HealthRecordManager::getDailyMetric(
    const QDate &date,
    const QString &metricId,
    QVariantMap &metric)
{
    QVariantList metrics;
    if (!getDailyMetrics(metricId, date, date, metrics))
        return false;
    metric.clear();
    for (const QVariant &value : metrics) {
        const QVariantMap candidate = value.toMap();
        if (candidate.value(QStringLiteral("metric_id")).toString()
                == metricId) {
            metric = candidate;
        }
    }
    return true;
}

bool HealthRecordManager::getSleepHistory(
    int days, QVariantList &history)
{
    QVariantList records;
    if (!getImportedHealthRecords(
            QStringLiteral("sleep_session"), records))
        return false;

    const qint64 cutoff =
        QDateTime::currentDateTime().addDays(
            -qMax(0, days)).toSecsSinceEpoch();
    history.clear();
    for (const QVariant &value : records) {
        const QVariantMap record = value.toMap();
        const QVariantMap payload =
            record.value(QStringLiteral("payload")).toMap();
        if (payload.value(
                QStringLiteral("end_time"),
                payload.value(
                    QStringLiteral("start_time"))).toLongLong()
                < cutoff)
            continue;
        history.append(withProvenance(payload, record));
    }
    std::sort(history.begin(), history.end(),
              [](const QVariant &left, const QVariant &right) {
        return left.toMap().value(
                   QStringLiteral("start_time")).toLongLong()
            > right.toMap().value(
                   QStringLiteral("start_time")).toLongLong();
    });
    return true;
}

bool HealthRecordManager::getLatestSleep(QVariantMap &sleep)
{
    QVariantList history;
    if (!getSleepHistory(36500, history))
        return false;
    sleep = history.isEmpty()
        ? QVariantMap()
        : history.first().toMap();
    return true;
}

bool HealthRecordManager::getUserProfile(
    QVariantMap &profile)
{
    QVariantList records;
    if (!getImportedHealthRecords(
            QStringLiteral("user_profile"), records))
        return false;

    struct LatestValue {
        QVariant value;
        qint64 createdAt;
    };
    QMap<QString, LatestValue> latest;
    for (const QVariant &recordValue : records) {
        const QVariantMap record = recordValue.toMap();
        const QVariantMap payload =
            record.value(QStringLiteral("payload")).toMap();
        const QString key =
            payload.value(QStringLiteral("key")).toString();
        if (key.isEmpty())
            continue;
        LatestValue candidate;
        candidate.value = payload.value(QStringLiteral("value"));
        candidate.createdAt =
            record.value(QStringLiteral("created_at_ms")).toLongLong();
        auto it = latest.find(key);
        if (it == latest.end()
                || candidate.createdAt >= it.value().createdAt)
            latest.insert(key, candidate);
    }
    profile.clear();
    for (auto it = latest.constBegin();
         it != latest.constEnd(); ++it)
        profile[it.key()] = it.value().value;
    return true;
}

QVariantList HealthRecordManager::mergeDailyMetrics(
    const QVariantList &authoritative, const QVariantList &legacy)
{
    QMap<QString, QVariantMap> merged;
    for (const QVariant &value : legacy) {
        QVariantMap row = value.toMap();
        row[QStringLiteral("source")] =
            QStringLiteral("fitness_legacy_cache");
        row[QStringLiteral("authoritative")] = false;
        const QString key =
            row.value(QStringLiteral("date")).toString()
            + QLatin1Char('\n')
            + row.value(QStringLiteral("metric_id")).toString();
        merged.insert(key, row);
    }
    for (const QVariant &value : authoritative) {
        QVariantMap row = value.toMap();
        row[QStringLiteral("source")] = QStringLiteral("powerd");
        row[QStringLiteral("authoritative")] = true;
        const QString key =
            row.value(QStringLiteral("date")).toString()
            + QLatin1Char('\n')
            + row.value(QStringLiteral("metric_id")).toString();
        merged.insert(key, row);
    }
    QVariantList result;
    for (auto it = merged.constBegin();
         it != merged.constEnd(); ++it)
        result.append(it.value());
    std::sort(result.begin(), result.end(),
              [](const QVariant &left, const QVariant &right) {
        return left.toMap().value(
                   QStringLiteral("date")).toString()
            < right.toMap().value(
                   QStringLiteral("date")).toString();
    });
    return result;
}

QVariantList HealthRecordManager::mergeSleepHistory(
    const QVariantList &authoritative, const QVariantList &legacy)
{
    QMap<QString, QVariantMap> merged;
    for (const QVariant &value : legacy) {
        QVariantMap row = value.toMap();
        row[QStringLiteral("source")] =
            QStringLiteral("fitness_legacy_cache");
        row[QStringLiteral("authoritative")] = false;
        const QString key = QStringLiteral("%1:%2")
            .arg(row.value(QStringLiteral("start_time")).toLongLong())
            .arg(row.value(QStringLiteral("end_time")).toLongLong());
        merged.insert(key, row);
    }
    for (const QVariant &value : authoritative) {
        QVariantMap row = value.toMap();
        row[QStringLiteral("source")] = QStringLiteral("powerd");
        row[QStringLiteral("authoritative")] = true;
        const QString key = QStringLiteral("%1:%2")
            .arg(row.value(QStringLiteral("start_time")).toLongLong())
            .arg(row.value(QStringLiteral("end_time")).toLongLong());
        merged.insert(key, row);
    }
    QVariantList result;
    for (auto it = merged.constBegin();
         it != merged.constEnd(); ++it)
        result.append(it.value());
    std::sort(result.begin(), result.end(),
              [](const QVariant &left, const QVariant &right) {
        return left.toMap().value(
                   QStringLiteral("start_time")).toLongLong()
            > right.toMap().value(
                   QStringLiteral("start_time")).toLongLong();
    });
    return result;
}

void HealthRecordManager::onBackendAvailabilityChanged(bool available)
{
    invalidateReadCache();
    if (available && m_backend && !m_backend->isSimulated())
        replayPendingImports(100);
}

void HealthRecordManager::onImportedHealthRecordsReply(
    quint64 requestId, bool succeeded,
    const QString &json, const QString &error)
{
    const QString kind =
        m_importedHealthRequestKinds.take(requestId);
    if (kind.isEmpty()
            || !m_importedHealthPrefetchKinds.contains(kind))
        return;
    if (!succeeded) {
        finishImportedHealthPrefetch(
            kind, false,
            error.isEmpty()
                ? QStringLiteral(
                    "Imported health read failed")
                : error);
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(
        json.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError
            || !document.isObject()) {
        finishImportedHealthPrefetch(
            kind, false,
            QStringLiteral(
                "Imported health reply is invalid JSON"));
        return;
    }
    const QJsonObject page = document.object();
    const int offset =
        m_importedHealthPrefetchOffsets.value(kind, -1);
    if (!page.value(QStringLiteral("found")).toBool()
            || page.value(QStringLiteral("kind")).toString()
                != kind
            || page.value(QStringLiteral("offset")).toInt()
                != offset
            || !page.value(
                QStringLiteral("records")).isArray()) {
        finishImportedHealthPrefetch(
            kind, false,
            QStringLiteral(
                "Imported health reply failed validation"));
        return;
    }

    const QVariantList pageRecords =
        page.value(QStringLiteral("records"))
            .toArray().toVariantList();
    for (const QVariant &value : pageRecords) {
        const QVariantMap record = value.toMap();
        const QVariantMap payload =
            record.value(QStringLiteral("payload")).toMap();
        const QString sourceHash =
            record.value(
                QStringLiteral("source_hash")).toString();
        if (record.value(
                QStringLiteral("migration_version")).toInt()
                != MIGRATION_VERSION
                || record.value(
                    QStringLiteral("kind")).toString() != kind
                || record.value(
                    QStringLiteral("source_id")).toString().isEmpty()
                || record.value(
                    QStringLiteral(
                        "destination_id")).toString().isEmpty()
                || record.value(
                    QStringLiteral(
                        "destination_type")).toString() != kind
                || record.value(
                    QStringLiteral("status")).toString()
                        != QLatin1String("accepted")
                || payload.isEmpty()
                || sourceHash != compactPayloadHash(payload)
                || record.value(
                    QStringLiteral(
                        "payload_hash")).toString()
                        != sourceHash) {
            finishImportedHealthPrefetch(
                kind, false,
                QStringLiteral(
                    "Imported health record failed validation"));
            return;
        }
    }

    QVariantList &records =
        m_importedHealthPrefetchRecords[kind];
    records.append(pageRecords);
    if (records.size() > MAX_READ_RECORDS) {
        finishImportedHealthPrefetch(
            kind, false,
            QStringLiteral(
                "Imported health read exceeded its limit"));
        return;
    }

    const bool truncated =
        page.value(QStringLiteral("truncated")).toBool();
    if (!truncated) {
        m_importedHealthCache.insert(kind, records);
        m_importedHealthCacheMs.insert(
            kind, QDateTime::currentMSecsSinceEpoch());
        finishImportedHealthPrefetch(kind, true);
        return;
    }

    const int next =
        page.value(QStringLiteral("next_offset")).toInt(offset);
    if (next <= offset || next != offset + pageRecords.size()) {
        finishImportedHealthPrefetch(
            kind, false,
            QStringLiteral(
                "Imported health pagination is invalid"));
        return;
    }
    m_importedHealthPrefetchOffsets.insert(kind, next);
    requestImportedHealthPage(kind);
}

QVariantMap HealthRecordManager::buildLiveBatch(
    const QString &kind, const QVariantList &rows)
{
    if (kind != QLatin1String("sleep_session")
            && kind != QLatin1String("daily_metric")
            && kind != QLatin1String("user_profile")
            && kind != QLatin1String("sync_import"))
        return QVariantMap();

    QSet<QString> sourceIds;
    for (const QVariant &value : rows) {
        const QVariantMap row = value.toMap();
        if (row.value(QStringLiteral("kind")).toString() != kind
                || row.value(
                    QStringLiteral("source_id")).toString().isEmpty()
                || row.value(
                    QStringLiteral("source_hash")).toString().size() != 64
                || row.value(
                    QStringLiteral("payload")).toMap().isEmpty()
                || sourceIds.contains(
                    row.value(
                        QStringLiteral("source_id")).toString()))
            return QVariantMap();
        sourceIds.insert(
            row.value(QStringLiteral("source_id")).toString());
        const QVariantMap payload =
            row.value(QStringLiteral("payload")).toMap();
        if (compactPayloadHash(payload)
                != row.value(
                    QStringLiteral("source_hash")).toString())
            return QVariantMap();
    }

    QVariantMap batch;
    batch[QStringLiteral("migration_version")] = MIGRATION_VERSION;
    batch[QStringLiteral("kind")] = kind;
    batch[QStringLiteral("offset")] = 0;
    batch[QStringLiteral("limit")] = rows.size();
    batch[QStringLiteral("source_path")] =
        QString::fromLatin1(LIVE_SOURCE_PATH);
    const QString sourceHash =
        sha256(QByteArray(LIVE_SOURCE_PATH));
    batch[QStringLiteral("source_sha256")] = sourceHash;
    batch[QStringLiteral("source_sha256_after")] = sourceHash;
    batch[QStringLiteral("rows")] = rows;
    batch[QStringLiteral("row_count")] = rows.size();
    batch[QStringLiteral("state")] =
        QStringLiteral("ready_for_import");
    batch[QStringLiteral("contract_available")] = true;
    batch[QStringLiteral("batch_sha256")] =
        compactHash(batch, QString());
    return batch;
}

QVariantMap HealthRecordManager::validateReply(
    const QVariantMap &batch, const QVariantMap &reply)
{
    const QString kind =
        batch.value(QStringLiteral("kind")).toString();
    const QString batchHash =
        batch.value(QStringLiteral("batch_sha256")).toString();
    const QString sourceHash =
        batch.value(QStringLiteral("source_sha256")).toString();
    const QVariantList rows =
        batch.value(QStringLiteral("rows")).toList();
    const int rowCount = rows.size();
    const int offset =
        batch.value(QStringLiteral("offset")).toInt();
    const QStringList requiredReplyFields = {
        QStringLiteral("accepted"),
        QStringLiteral("persistence_authoritative"),
        QStringLiteral("migration_version"),
        QStringLiteral("kind"),
        QStringLiteral("batch_sha256"),
        QStringLiteral("accepted_batch_sha256"),
        QStringLiteral("source_sha256"),
        QStringLiteral("copied_count"),
        QStringLiteral("skipped_count"),
        QStringLiteral("failed_count"),
        QStringLiteral("row_count"),
        QStringLiteral("next_offset"),
        QStringLiteral("retryable"),
        QStringLiteral("accepted_source_ids"),
        QStringLiteral("destinations"),
        QStringLiteral("failed")};

    auto fail = [&reply, &kind, &batchHash, &sourceHash](
        const QString &error, bool retryable) {
        QVariantMap result =
            failureResult(error, retryable, !retryable);
        result[QStringLiteral("kind")] = kind;
        result[QStringLiteral("batch_sha256")] = batchHash;
        result[QStringLiteral("source_sha256")] = sourceHash;
        if (reply.contains(QStringLiteral("failed")))
            result[QStringLiteral("failed")] =
                reply.value(QStringLiteral("failed"));
        return result;
    };

    if (!reply.value(QStringLiteral("accepted")).toBool()) {
        QString error =
            reply.value(QStringLiteral("error")).toString();
        if (error.isEmpty()) {
            error = QStringLiteral(
                "Powerd rejected the health batch");
        }
        const bool retryable = reply.contains(
            QStringLiteral("retryable"))
                ? reply.value(
                    QStringLiteral("retryable")).toBool()
                : true;
        return fail(
            error, retryable);
    }
    for (const QString &field : requiredReplyFields) {
        if (!reply.contains(field)) {
            return fail(
                QStringLiteral(
                    "Powerd health ACK is missing field: ")
                    + field,
                true);
        }
    }
    if (!reply.value(
            QStringLiteral("persistence_authoritative")).toBool())
        return fail(
            QStringLiteral(
                "Powerd did not report authoritative persistence"),
            true);
    if (reply.value(
            QStringLiteral("migration_version")).toInt()
                != MIGRATION_VERSION
            || reply.value(QStringLiteral("kind")).toString() != kind
            || reply.value(
                QStringLiteral("batch_sha256")).toString()
                    != batchHash
            || reply.value(
                QStringLiteral(
                    "accepted_batch_sha256")).toString()
                    != batchHash
            || reply.value(
                QStringLiteral("source_sha256")).toString()
                    != sourceHash
            || reply.value(
                QStringLiteral("row_count")).toInt() != rowCount
            || reply.value(
                QStringLiteral("failed_count")).toInt() != 0
            || reply.value(
                QStringLiteral("retryable")).toBool()
            || !reply.value(
                QStringLiteral("failed")).toList().isEmpty()
            || reply.value(
                QStringLiteral("next_offset")).toInt()
                    != offset + rowCount
            || reply.value(
                QStringLiteral("copied_count")).toInt()
                + reply.value(
                    QStringLiteral("skipped_count")).toInt()
                    != rowCount) {
        return fail(
            QStringLiteral(
                "Powerd health ACK did not match the batch"),
            true);
    }

    QSet<QString> expectedSources;
    QMap<QString, QVariantMap> expectedRows;
    for (const QVariant &value : rows) {
        const QVariantMap row = value.toMap();
        const QString sourceId =
            row.value(QStringLiteral("source_id")).toString();
        expectedSources.insert(sourceId);
        expectedRows.insert(sourceId, row);
    }
    QSet<QString> acceptedSources;
    for (const QVariant &value :
         reply.value(
             QStringLiteral("accepted_source_ids")).toList()) {
        const QString sourceId = value.toString();
        if (acceptedSources.contains(sourceId)) {
            return fail(
                QStringLiteral(
                    "Powerd health ACK duplicated a source ID"),
                true);
        }
        acceptedSources.insert(sourceId);
    }
    if (acceptedSources != expectedSources) {
        return fail(
            QStringLiteral(
                "Powerd health ACK source IDs did not match"),
            true);
    }

    QSet<QString> destinationSources;
    QVariantList verifiedDestinations;
    int copiedDestinations = 0;
    int skippedDestinations = 0;
    for (const QVariant &value :
         reply.value(QStringLiteral("destinations")).toList()) {
        const QVariantMap destination = value.toMap();
        const QString sourceId =
            destination.value(QStringLiteral("source_id")).toString();
        const QString destinationId =
            destination.value(
                QStringLiteral("destination_id")).toString();
        const QString status =
            destination.value(QStringLiteral("status")).toString();
        if (!expectedRows.contains(sourceId)
                || destinationSources.contains(sourceId)
                || destination.value(
                    QStringLiteral("destination_type")).toString()
                        != kind
                || destinationId.isEmpty()
                || (status != QLatin1String("copied")
                    && status != QLatin1String("skipped"))) {
            return fail(
                QStringLiteral(
                    "Powerd health destination ACK was invalid"),
                true);
        }
        destinationSources.insert(sourceId);
        if (status == QLatin1String("copied"))
            ++copiedDestinations;
        else
            ++skippedDestinations;

        QString readbackJson;
        if (!m_backend->getImportedHealthRecord(
                destinationId, readbackJson)) {
            return fail(
                QStringLiteral(
                    "Powerd health readback is unavailable"),
                true);
        }
        QJsonParseError parseError;
        const QJsonDocument readbackDocument =
            QJsonDocument::fromJson(
                readbackJson.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError
                || !readbackDocument.isObject()) {
            return fail(
                QStringLiteral(
                    "Powerd health readback was not valid JSON"),
                true);
        }
        const QJsonObject readback =
            readbackDocument.object();
        const QVariantMap row = expectedRows.value(sourceId);
        const QJsonObject expectedPayload =
            compactObject(
                row.value(QStringLiteral("payload")).toMap());
        const QJsonObject actualPayload =
            readback.value(QStringLiteral("payload")).toObject();
        if (!readback.value(QStringLiteral("found")).toBool()
                || readback.value(
                    QStringLiteral("migration_version")).toInt()
                        != MIGRATION_VERSION
                || readback.value(
                    QStringLiteral("kind")).toString() != kind
                || readback.value(
                    QStringLiteral("source_id")).toString()
                        != sourceId
                || readback.value(
                    QStringLiteral("source_hash")).toString()
                        != row.value(
                            QStringLiteral("source_hash")).toString()
                || readback.value(
                    QStringLiteral("payload_hash")).toString()
                        != row.value(
                            QStringLiteral("source_hash")).toString()
                || actualPayload != expectedPayload
                || readback.value(
                    QStringLiteral("destination_type")).toString()
                        != kind
                || readback.value(
                    QStringLiteral("destination_id")).toString()
                        != destinationId
                || readback.value(
                    QStringLiteral("status")).toString()
                        != QLatin1String("accepted")
                || readback.value(
                    QStringLiteral("source_sha256")).toString()
                        != sourceHash
                || readback.value(
                    QStringLiteral("batch_sha256")).toString()
                        != batchHash) {
            return fail(
                QStringLiteral(
                    "Powerd health readback did not match the row"),
                true);
        }
        verifiedDestinations.append(destination);
    }
    if (destinationSources != expectedSources
            || verifiedDestinations.size() != rowCount
            || copiedDestinations
                != reply.value(
                    QStringLiteral("copied_count")).toInt()
            || skippedDestinations
                != reply.value(
                    QStringLiteral("skipped_count")).toInt()) {
        return fail(
            QStringLiteral(
                "Powerd health destinations did not cover the batch"),
            true);
    }

    QVariantMap result = reply;
    result[QStringLiteral("accepted")] = true;
    result[QStringLiteral("authoritative")] = true;
    result[QStringLiteral("replayed")] = true;
    result[QStringLiteral("retryable")] = false;
    result[QStringLiteral("definitive_failure")] = false;
    result[QStringLiteral("status")] = QStringLiteral("accepted");
    result[QStringLiteral("destinations")] =
        verifiedDestinations;
    return result;
}

QVariantMap HealthRecordManager::replayOne(qint64 recordId)
{
    QVariantMap result;
    result[QStringLiteral("replayed")] = false;
    result[QStringLiteral("definitive_failure")] = false;
    if (!m_spool)
        return failureResult(
            QStringLiteral("Health record spool is unavailable"),
            true);

    const QVariantMap queued = m_spool->entry(recordId);
    if (queued.isEmpty()) {
        result[QStringLiteral("status")] =
            QStringLiteral("missing");
        return result;
    }
    const QString batchHash =
        queued.value(QStringLiteral("idempotency_key")).toString();
    if (queued.value(QStringLiteral("status")).toString()
            == QStringLiteral("failed")) {
        result = failureResult(
            queued.value(QStringLiteral("last_error")).toString(),
            false, true);
        return result;
    }

    QJsonParseError parseError;
    const QJsonDocument batchDocument =
        QJsonDocument::fromJson(
            queued.value(
                QStringLiteral("payload_json")).toString().toUtf8(),
            &parseError);
    if (parseError.error != QJsonParseError::NoError
            || !batchDocument.isObject()
            || batchDocument.object().value(
                QStringLiteral("batch_sha256")).toString()
                != batchHash) {
        const QString error =
            QStringLiteral(
                "Queued health batch is corrupt");
        m_spool->recordAttempt(
            recordId, QStringLiteral("failed"), error);
        result = failureResult(error, false, true);
        return result;
    }

    QVariantMap submitted =
        submitBatch(batchDocument.object().toVariantMap());
    if (submitted.value(
            QStringLiteral("authoritative")).toBool()) {
        const QVariantList destinations =
            submitted.value(
                QStringLiteral("destinations")).toList();
        const QString destinationId =
            destinations.isEmpty()
                ? QString()
                : destinations.first().toMap().value(
                    QStringLiteral("destination_id")).toString();
        if (!m_spool->complete(recordId, destinationId)) {
            const QString error =
                QStringLiteral(
                    "Powerd ACKed health data but the queue ACK failed");
            m_spool->recordAttempt(
                recordId, QStringLiteral("pending"), error);
            submitted[QStringLiteral("authoritative")] = false;
            submitted[QStringLiteral("replayed")] = false;
            submitted[QStringLiteral("retryable")] = true;
            submitted[QStringLiteral("error")] = error;
            submitted[QStringLiteral("status")] =
                QStringLiteral("retryable");
            return submitted;
        }
        submitted[QStringLiteral("replayed")] = true;
        const QVariantList rows =
            batchDocument.object().value(
                QStringLiteral("rows")).toArray().toVariantList();
        for (const QVariant &value : rows) {
            const QVariantMap row = value.toMap();
            emit healthRecordImported(
                row.value(QStringLiteral("kind")).toString(),
                row.value(QStringLiteral("source_id")).toString());
        }
        invalidateReadCache(
            batchDocument.object().value(
                QStringLiteral("kind")).toString());
        emit importStateChanged(
            batchHash, QStringLiteral("accepted"));
        return submitted;
    }

    const bool definitive =
        submitted.value(
            QStringLiteral("definitive_failure")).toBool();
    const QString error =
        submitted.value(QStringLiteral("error")).toString();
    m_spool->recordAttempt(
        recordId,
        definitive ? QStringLiteral("failed")
                   : QStringLiteral("pending"),
        error);
    submitted[QStringLiteral("replayed")] = false;
    emit importStateChanged(
        batchHash,
        definitive ? QStringLiteral("rejected")
                   : QStringLiteral("retryable"));
    return submitted;
}

void HealthRecordManager::invalidateReadCache(
    const QString &kind)
{
    if (kind.isEmpty()) {
        m_importedHealthCache.clear();
        m_importedHealthCacheMs.clear();
        m_importedHealthPrefetchAttemptMs.clear();
        cancelImportedHealthPrefetch(
            QString(),
            QStringLiteral(
                "Imported health cache was invalidated"));
        return;
    }
    m_importedHealthCache.remove(kind);
    m_importedHealthCacheMs.remove(kind);
    m_importedHealthPrefetchAttemptMs.remove(kind);
    cancelImportedHealthPrefetch(
        kind,
        QStringLiteral(
            "Imported health cache was invalidated"));
}

bool HealthRecordManager::importedHealthCacheIsFresh(
    const QString &kind, qint64 now) const
{
    const qint64 fetched =
        m_importedHealthCacheMs.value(kind, 0);
    return fetched > 0 && now >= fetched
        && now - fetched < IMPORTED_HEALTH_CACHE_MS
        && m_importedHealthCache.contains(kind);
}

void HealthRecordManager::requestImportedHealthPage(
    const QString &kind)
{
    if (!m_importedHealthPrefetchKinds.contains(kind))
        return;
    if (!m_backend || !m_backend->isAvailable()
            || m_backend->isSimulated()) {
        finishImportedHealthPrefetch(
            kind, false,
            QStringLiteral(
                "Imported health authority is unavailable"));
        return;
    }

    const quint64 requestId =
        ++m_nextImportedHealthRequestId;
    m_importedHealthRequestKinds.insert(requestId, kind);
    if (!m_backend->requestImportedHealthRecords(
            requestId, kind,
            m_importedHealthPrefetchOffsets.value(kind, 0),
            500)) {
        m_importedHealthRequestKinds.remove(requestId);
        QTimer::singleShot(0, this, [this, kind]() {
            finishImportedHealthPrefetch(
                kind, false,
                QStringLiteral(
                    "Imported health request could not start"));
        });
    }
}

void HealthRecordManager::finishImportedHealthPrefetch(
    const QString &kind, bool succeeded,
    const QString &error)
{
    if (!m_importedHealthPrefetchKinds.remove(kind))
        return;
    m_importedHealthPrefetchOffsets.remove(kind);
    m_importedHealthPrefetchRecords.remove(kind);
    for (auto it = m_importedHealthRequestKinds.begin();
         it != m_importedHealthRequestKinds.end();) {
        if (it.value() == kind)
            it = m_importedHealthRequestKinds.erase(it);
        else
            ++it;
    }
    if (!succeeded)
        qWarning().noquote()
            << "HealthRecordManager:" << error;
    emit importedHealthPrefetchFinished(
        kind, succeeded, error);
}

void HealthRecordManager::cancelImportedHealthPrefetch(
    const QString &kind, const QString &error)
{
    const QStringList kinds =
        kind.isEmpty()
            ? m_importedHealthPrefetchKinds.values()
            : QStringList{kind};
    for (const QString &pendingKind : kinds) {
        finishImportedHealthPrefetch(
            pendingKind, false, error);
    }
}

QString HealthRecordManager::compactPayloadHash(
    const QVariantMap &payload)
{
    return sha256(
        QJsonDocument(compactObject(payload))
            .toJson(QJsonDocument::Compact));
}

QString HealthRecordManager::compactHash(
    const QVariantMap &value, const QString &removedField)
{
    QJsonObject canonical = compactObject(value);
    if (removedField.isEmpty())
        canonical.remove(QStringLiteral("batch_sha256"));
    else
        canonical.remove(removedField);
    return sha256(
        QJsonDocument(canonical).toJson(
            QJsonDocument::Compact));
}

QString HealthRecordManager::sha256(const QByteArray &bytes)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(
            bytes, QCryptographicHash::Sha256).toHex());
}
