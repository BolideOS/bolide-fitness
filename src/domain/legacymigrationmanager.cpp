/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "legacymigrationmanager.h"

#include "core/database.h"
#include "core/healthrecordmanager.h"
#include "core/workoutbackend.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonParseError>
#include <QSaveFile>
#include <QFile>
#include <QVector>

namespace {

const int MIGRATION_VERSION = 1;
const int MAX_BATCH_BYTES = 1024 * 1024;
const int MAX_WORKOUT_IMPORT_BYTES = 256 * 1024;
const int MAX_WORKOUT_CHUNKS = 4096;

QString sha256Json(const QJsonObject &object)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(
            QJsonDocument(object).toJson(
                QJsonDocument::Compact),
            QCryptographicHash::Sha256).toHex());
}

QString sha256Json(const QJsonArray &array)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(
            QJsonDocument(array).toJson(
                QJsonDocument::Compact),
            QCryptographicHash::Sha256).toHex());
}

QVariantMap migrationFailure(
    const QString &error, bool retryable)
{
    QVariantMap result;
    result[QStringLiteral("authoritative")] = false;
    result[QStringLiteral("retryable")] = retryable;
    result[QStringLiteral("definitive_failure")] = !retryable;
    result[QStringLiteral("error")] = error;
    return result;
}

struct WorkoutImportPlan {
    bool valid = false;
    QString error;
    QString idempotencyKey;
    QString sourceId;
    QString sourceHash;
    QString manifestSha256;
    QString totalPayloadSha256;
    QJsonObject workout;
    QJsonArray workoutMetrics;
    QJsonArray samples;
    QJsonArray chunkHashes;
    QVector<QJsonArray> chunks;
    QJsonObject manifest;
};

QJsonObject appendEnvelope(
    const WorkoutImportPlan &plan, int chunkIndex,
    const QJsonArray &chunk, int chunkSampleCount,
    const QString &chunkHash)
{
    QJsonObject append;
    append[QStringLiteral("schema_version")] = 2;
    append[QStringLiteral("operation")] =
        QStringLiteral("append");
    append[QStringLiteral("idempotency_key")] =
        plan.idempotencyKey;
    append[QStringLiteral("migration_id")] =
        plan.idempotencyKey;
    append[QStringLiteral("legacy_source_id")] =
        plan.sourceId;
    append[QStringLiteral("source_id")] = plan.sourceId;
    append[QStringLiteral("source_hash")] = plan.sourceHash;
    append[QStringLiteral("manifest_sha256")] =
        plan.manifestSha256;
    append[QStringLiteral("total_payload_sha256")] =
        plan.totalPayloadSha256;
    append[QStringLiteral("chunk_count")] =
        static_cast<int>(plan.chunks.size());
    append[QStringLiteral("chunk_index")] = chunkIndex;
    append[QStringLiteral("chunk_sha256")] = chunkHash;
    append[QStringLiteral("chunk_sample_count")] =
        chunkSampleCount;
    append[QStringLiteral("samples")] = chunk;
    return append;
}

WorkoutImportPlan buildWorkoutImportPlan(const QVariantMap &row)
{
    WorkoutImportPlan plan;
    const QVariantMap payload =
        row.value(QStringLiteral("payload")).toMap();
    plan.sourceId =
        row.value(QStringLiteral("source_id")).toString();
    plan.sourceHash =
        row.value(QStringLiteral("source_hash")).toString();
    if (plan.sourceId.isEmpty() || plan.sourceHash.size() != 64) {
        plan.error =
            QStringLiteral("Legacy workout source identity is invalid");
        return plan;
    }
    plan.idempotencyKey =
        QStringLiteral("legacy-v1-") + plan.sourceHash;

    QJsonObject workout;
    workout[QStringLiteral("type")] =
        payload.value(QStringLiteral("type")).toString();
    workout[QStringLiteral("startTime")] =
        static_cast<double>(
            payload.value(
                QStringLiteral("start_time")).toLongLong());
    workout[QStringLiteral("endTime")] =
        static_cast<double>(
            payload.value(
                QStringLiteral("end_time")).toLongLong());
    workout[QStringLiteral("duration")] =
        payload.value(
            QStringLiteral("duration_seconds")).toInt();
    workout[QStringLiteral("distance")] =
        payload.value(QStringLiteral("distance_m")).toDouble();
    workout[QStringLiteral("elevationGain")] =
        payload.value(
            QStringLiteral("elevation_gain_m")).toDouble();
    workout[QStringLiteral("calories")] =
        payload.value(QStringLiteral("calories")).toInt();
    workout[QStringLiteral("avgHR")] =
        payload.value(QStringLiteral("avg_hr")).toInt();
    workout[QStringLiteral("maxHR")] =
        payload.value(QStringLiteral("max_hr")).toInt();
    workout[QStringLiteral("avgPace")] =
        payload.value(QStringLiteral("avg_pace")).toDouble();
    workout[QStringLiteral("profile_id")] =
        payload.value(QStringLiteral("profile_id")).toString();
    workout[QStringLiteral("legacy_database_id")] =
        static_cast<double>(
            payload.value(QStringLiteral("id")).toLongLong());
    workout[QStringLiteral("legacy_source_id")] =
        plan.sourceId;
    workout[QStringLiteral("source_id")] = plan.sourceId;
    workout[QStringLiteral("source_hash")] = plan.sourceHash;
    if (payload.contains(QStringLiteral("metadata")))
        workout[QStringLiteral("metadata")] =
            QJsonObject::fromVariantMap(
                payload.value(
                    QStringLiteral("metadata")).toMap());
    plan.workout = workout;

    plan.workoutMetrics =
        QJsonArray::fromVariantList(
            payload.value(QStringLiteral("metrics")).toList());
    for (const QVariant &sampleValue :
         payload.value(QStringLiteral("samples")).toList()) {
        const QVariantMap sample = sampleValue.toMap();
        QJsonObject converted;
        converted[QStringLiteral("timestamp")] =
            static_cast<double>(
                sample.value(
                    QStringLiteral("timestamp")).toLongLong());
        const QString sensor =
            sample.value(QStringLiteral("sensor")).toString();
        if (sensor.contains(QStringLiteral("hr"),
                            Qt::CaseInsensitive)) {
            converted[QStringLiteral("heartRate")] =
                sample.value(QStringLiteral("value")).toDouble();
        } else {
            converted[QStringLiteral("sensor")] = sensor;
            converted[QStringLiteral("value")] =
                sample.value(QStringLiteral("value")).toDouble();
        }
        plan.samples.append(converted);
    }
    for (const QVariant &gpsValue :
         payload.value(QStringLiteral("gps")).toList()) {
        plan.samples.append(
            QJsonObject::fromVariantMap(gpsValue.toMap()));
    }

    WorkoutImportPlan sizingPlan = plan;
    sizingPlan.manifestSha256 =
        QString(64, QLatin1Char('0'));
    sizingPlan.totalPayloadSha256 =
        QString(64, QLatin1Char('0'));
    sizingPlan.chunks.resize(MAX_WORKOUT_CHUNKS);
    auto appendChunk = [&plan, &sizingPlan](
        const QJsonArray &candidate) {
        const QByteArray bytes =
            QJsonDocument(appendEnvelope(
                sizingPlan, plan.chunks.size(),
                candidate, candidate.size(),
                QString(64, QLatin1Char('0'))))
                .toJson(QJsonDocument::Compact);
        return bytes.size() <= MAX_WORKOUT_IMPORT_BYTES;
    };

    QJsonArray current;
    for (const QJsonValue &sample : plan.samples) {
        QJsonArray candidate = current;
        candidate.append(sample);
        if (appendChunk(candidate)) {
            current = candidate;
            continue;
        }
        if (current.isEmpty()) {
            plan.error =
                QStringLiteral(
                    "Workout sample exceeds the 256 KiB append limit");
            return plan;
        }
        plan.chunks.append(current);
        current = QJsonArray();
        current.append(sample);
        if (!appendChunk(current)) {
            plan.error =
                QStringLiteral(
                    "Workout sample exceeds the 256 KiB append limit");
            return plan;
        }
        if (plan.chunks.size() >= MAX_WORKOUT_CHUNKS) {
            plan.error =
                QStringLiteral(
                    "Workout exceeds the 4096 chunk limit");
            return plan;
        }
    }
    if (!current.isEmpty() || plan.chunks.isEmpty())
        plan.chunks.append(current);
    if (plan.chunks.size() > MAX_WORKOUT_CHUNKS) {
        plan.error =
            QStringLiteral(
                "Workout exceeds the 4096 chunk limit");
        return plan;
    }

    for (const QJsonArray &chunk : plan.chunks)
        plan.chunkHashes.append(sha256Json(chunk));
    QJsonObject completePayload;
    completePayload[QStringLiteral("workout")] = plan.workout;
    completePayload[QStringLiteral("workout_metrics")] =
        plan.workoutMetrics;
    completePayload[QStringLiteral("samples")] = plan.samples;
    plan.totalPayloadSha256 = sha256Json(completePayload);

    QJsonObject manifest;
    manifest[QStringLiteral("schema_version")] = 2;
    manifest[QStringLiteral("operation")] =
        QStringLiteral("manifest");
    manifest[QStringLiteral("idempotency_key")] =
        plan.idempotencyKey;
    manifest[QStringLiteral("migration_id")] =
        plan.idempotencyKey;
    manifest[QStringLiteral("legacy_source_id")] =
        plan.sourceId;
    manifest[QStringLiteral("source_id")] = plan.sourceId;
    manifest[QStringLiteral("source_hash")] = plan.sourceHash;
    manifest[QStringLiteral("workout")] = plan.workout;
    manifest[QStringLiteral("workout_metrics")] =
        plan.workoutMetrics;
    manifest[QStringLiteral("sample_count")] =
        plan.samples.size();
    manifest[QStringLiteral("chunk_count")] =
        static_cast<int>(plan.chunks.size());
    manifest[QStringLiteral("chunk_sha256")] =
        plan.chunkHashes;
    manifest[QStringLiteral("total_payload_sha256")] =
        plan.totalPayloadSha256;
    plan.manifestSha256 = sha256Json(manifest);
    manifest[QStringLiteral("manifest_sha256")] =
        plan.manifestSha256;
    if (QJsonDocument(manifest).toJson(
            QJsonDocument::Compact).size()
            > MAX_WORKOUT_IMPORT_BYTES) {
        plan.error =
            QStringLiteral(
                "Workout manifest exceeds the 256 KiB import limit");
        return plan;
    }
    plan.manifest = manifest;
    plan.valid = true;
    return plan;
}

bool parseImportReply(
    const WorkoutBackend::CallResult &call,
    QJsonObject &reply,
    QVariantMap &failure)
{
    if (!call.succeeded()) {
        failure = migrationFailure(
            call.error,
            call.status
                != WorkoutBackend::CallResult::Rejected);
        failure[QStringLiteral("state")] =
            call.ambiguous()
                ? QStringLiteral("migration_ack_ambiguous")
                : (call.status
                        == WorkoutBackend::CallResult::Rejected
                    ? QStringLiteral("migration_rejected")
                    : QStringLiteral(
                        "migration_readback_ambiguous"));
        return false;
    }
    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(
            call.response.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError
            || !document.isObject()) {
        failure = migrationFailure(
            QStringLiteral(
                "Powerd workout import reply is not valid JSON"),
            true);
        return false;
    }
    reply = document.object();
    if (!reply.value(QStringLiteral("accepted")).toBool()) {
        const bool retryable =
            reply.contains(QStringLiteral("retryable"))
                ? reply.value(
                    QStringLiteral("retryable")).toBool()
                : true;
        failure = migrationFailure(
            reply.value(QStringLiteral("error")).toString(
                QStringLiteral(
                    "Powerd rejected workout import")),
            retryable);
        return false;
    }
    return true;
}

} // namespace

LegacyMigrationManager::LegacyMigrationManager(
    const QString &reportDirectory, QObject *parent)
    : QObject(parent)
    , m_database(nullptr)
    , m_backend(nullptr)
    , m_healthRecords(nullptr)
    , m_reportDirectory(reportDirectory)
{
    QDir().mkpath(m_reportDirectory);
    m_status[QStringLiteral("migration_version")] = MIGRATION_VERSION;
    m_status[QStringLiteral("state")] =
        QStringLiteral("not_started");
    m_status[QStringLiteral("contract_available")] = true;
    m_checkpoint = loadCheckpoint();
}

void LegacyMigrationManager::setDatabase(Database *database)
{
    m_database = database;
}

void LegacyMigrationManager::setWorkoutBackend(WorkoutBackend *backend)
{
    m_backend = backend;
}

void LegacyMigrationManager::setHealthRecordManager(
    HealthRecordManager *manager)
{
    m_healthRecords = manager;
}

QVariantMap LegacyMigrationManager::auditSource()
{
    QVariantMap report;
    report[QStringLiteral("migration_version")] = MIGRATION_VERSION;
    report[QStringLiteral("contract_available")] = true;
    report[QStringLiteral("source_read_only")] = true;
    report[QStringLiteral(
        "workout_import_contract_available")] = true;
    report[QStringLiteral("destination")]
        = QStringLiteral("bolide-powerd");

    if (!m_database || !m_database->isOpen()) {
        report[QStringLiteral("state")] =
            QStringLiteral("source_unavailable");
        report[QStringLiteral("retryable")] = true;
        report[QStringLiteral("error")] =
            QStringLiteral("fitness.db legacy source is unavailable");
        if (!persistReport(
                report, QStringLiteral("migration-report-v1.json"))) {
            report[QStringLiteral("state")] =
                QStringLiteral("migration_report_write_failed");
            report[QStringLiteral("retryable")] = true;
            report[QStringLiteral("error")] =
                QStringLiteral("Migration audit report could not be persisted");
        }
        setStatus(report);
        return report;
    }

    const QVariantMap audit = m_database->legacyMigrationAudit();
    report[QStringLiteral("source_audit")] = audit;
    const bool stable =
        audit.value(QStringLiteral("source_stable")).toBool();
    const QVariantList missing =
        audit.value(QStringLiteral(
            "missing_expected_tables")).toList();
    report[QStringLiteral("verified")] =
        stable && missing.isEmpty()
        && audit.value(QStringLiteral("rows_complete")).toBool();
    report[QStringLiteral("retryable")] = false;
    report[QStringLiteral("state")] =
        !stable || !missing.isEmpty()
        || !audit.value(QStringLiteral("rows_complete")).toBool()
            ? QStringLiteral("partial_source")
            : QStringLiteral("ready_for_import");
    report[QStringLiteral("message")] =
        report.value(QStringLiteral("state")).toString()
            == QStringLiteral("partial_source")
            ? QStringLiteral(
                "Legacy source is incomplete or changed during audit")
            : QStringLiteral(
                "Workout and generic health contracts are available");

    if (!m_checkpoint.isEmpty()
            && m_checkpoint.value(
                QStringLiteral("source_sha256")).toString()
                != audit.value(
                    QStringLiteral("source_sha256_after")).toString()) {
        report[QStringLiteral("state")] =
            QStringLiteral("source_changed_rebase_required");
        report[QStringLiteral("message")] =
            QStringLiteral(
                "Legacy source changed since the migration checkpoint");
        report[QStringLiteral("verified")] = false;
    } else if (report.value(
                   QStringLiteral("verified")).toBool()
               && m_checkpoint.isEmpty()) {
        QVariantMap checkpoint;
        checkpoint[QStringLiteral("migration_version")] =
            MIGRATION_VERSION;
        checkpoint[QStringLiteral("source_sha256")] =
            audit.value(QStringLiteral("source_sha256_after"));
        checkpoint[QStringLiteral("source_files_sha256")] =
            audit.value(QStringLiteral("source_files_after"))
                .toMap().value(QStringLiteral("aggregate_sha256"));
        checkpoint[QStringLiteral("created_at")] =
            QDateTime::currentSecsSinceEpoch();
        QVariantMap cursors;
        for (const QString &kind : {
                QStringLiteral("workout"),
                QStringLiteral("sleep_session"),
                QStringLiteral("daily_metric"),
                QStringLiteral("user_profile"),
                QStringLiteral("sync_import")}) {
            cursors[kind] = 0;
        }
        checkpoint[QStringLiteral("kind_cursors")] = cursors;
        if (persistReport(
                checkpoint, QStringLiteral(
                    "migration-checkpoint-v1.json")))
            m_checkpoint = checkpoint;
    }

    persistReport(report, QStringLiteral("migration-report-v1.json"));
    setStatus(report);
    return report;
}

QVariantMap LegacyMigrationManager::prepareBatch(
    const QString &kind, int offset, int limit)
{
    QVariantMap batch;
    batch[QStringLiteral("migration_version")] =
        MIGRATION_VERSION;
    batch[QStringLiteral("kind")] = kind;
    batch[QStringLiteral("offset")] = qMax(0, offset);
    batch[QStringLiteral("limit")] = qBound(1, limit, 100);
    if (!m_database || !m_database->isOpen()) {
        batch[QStringLiteral("state")] =
            QStringLiteral("source_unavailable");
        batch[QStringLiteral("retryable")] = true;
        return batch;
    }

    const QString sourceHash = m_database->legacySourceSha256();
    QVariantList rows = m_database->legacyMigrationRows(
        kind, qMax(0, offset), qBound(1, limit, 100));
    batch[QStringLiteral("source_path")] =
        m_database->legacySourcePath();
    batch[QStringLiteral("source_sha256")] = sourceHash;
    batch[QStringLiteral("rows")] = rows;
    batch[QStringLiteral("row_count")] = rows.size();
    batch[QStringLiteral("source_sha256_after")] =
        m_database->legacySourceSha256();
    if (sourceHash
            != batch.value(
                QStringLiteral("source_sha256_after")).toString()) {
        batch[QStringLiteral("state")] =
            QStringLiteral("source_changed_during_batch");
        batch[QStringLiteral("retryable")] = true;
        return batch;
    }

    batch[QStringLiteral("state")] =
        QStringLiteral("ready_for_import");
    batch[QStringLiteral("contract_available")] = true;
    if (kind != QLatin1String("workout")) {
        while (!rows.isEmpty()) {
            batch[QStringLiteral("rows")] = rows;
            batch[QStringLiteral("row_count")] = rows.size();
            QJsonObject withHash =
                QJsonObject::fromVariantMap(batch);
            withHash[QStringLiteral("batch_sha256")] =
                QString(64, QLatin1Char('0'));
            if (QJsonDocument(withHash).toJson(
                    QJsonDocument::Compact).size()
                    <= MAX_BATCH_BYTES)
                break;
            rows.removeLast();
        }
        if (rows.isEmpty()
                && batch.value(
                    QStringLiteral("row_count")).toInt() > 0) {
            batch[QStringLiteral("rows")] = QVariantList();
            batch[QStringLiteral("row_count")] = 0;
            batch[QStringLiteral("state")] =
                QStringLiteral("legacy_row_exceeds_batch_limit");
            batch[QStringLiteral("retryable")] = false;
            return batch;
        }
    }
    QJsonObject canonical =
        QJsonObject::fromVariantMap(batch);
    canonical.remove(QStringLiteral("batch_sha256"));
    batch[QStringLiteral("batch_sha256")] = QString::fromLatin1(
        QCryptographicHash::hash(
            QJsonDocument(canonical).toJson(
                QJsonDocument::Compact),
            QCryptographicHash::Sha256).toHex());
    QVariantMap report = batch;
    report.remove(QStringLiteral("rows"));
    persistReport(report, QStringLiteral("migration-batch-v1.json"));
    return batch;
}

QVariantMap LegacyMigrationManager::importLegacyWorkout(
    const QVariantMap &row)
{
    const WorkoutImportPlan plan =
        buildWorkoutImportPlan(row);
    if (!plan.valid)
        return migrationFailure(plan.error, false);

    QJsonObject reply;
    QVariantMap failure;
    const WorkoutBackend::CallResult manifestCall =
        m_backend->importWorkout(QString::fromUtf8(
            QJsonDocument(plan.manifest).toJson(
                QJsonDocument::Compact)));
    if (!parseImportReply(manifestCall, reply, failure))
        return failure;
    const QString manifestStatus =
        reply.value(QStringLiteral("status")).toString();
    if (reply.value(
            QStringLiteral("operation")).toString()
                != QStringLiteral("manifest")
            || !reply.contains(QStringLiteral(
                "persistence_authoritative"))
            || reply.value(
                QStringLiteral(
                    "persistence_authoritative")).toBool()
            || (manifestStatus != QLatin1String("manifested")
                && manifestStatus
                    != QLatin1String("duplicate_manifest"))
            || reply.value(
                QStringLiteral("idempotency_key")).toString()
                    != plan.idempotencyKey
            || reply.value(
                QStringLiteral("migration_id")).toString()
                    != plan.idempotencyKey
            || reply.value(
                QStringLiteral("legacy_source_id")).toString()
                    != plan.sourceId
            || reply.value(
                QStringLiteral("source_id")).toString()
                    != plan.sourceId
            || reply.value(
                QStringLiteral("source_hash")).toString()
                    != plan.sourceHash
            || reply.value(
                QStringLiteral("manifest_sha256")).toString()
                    != plan.manifestSha256
            || reply.value(
                QStringLiteral(
                    "total_payload_sha256")).toString()
                    != plan.totalPayloadSha256
            || reply.value(
                QStringLiteral("sample_count")).toInt()
                    != plan.samples.size()
            || reply.value(
                QStringLiteral("chunk_count")).toInt()
                    != plan.chunks.size()
            || reply.value(
                QStringLiteral(
                    "workout_metrics_count")).toInt()
                    != plan.workoutMetrics.size()
            || reply.value(
                QStringLiteral("retryable")).toBool()
            || !reply.value(
                QStringLiteral("failed")).toArray().isEmpty()) {
        return migrationFailure(
            QStringLiteral(
                "Powerd workout manifest ACK did not match"),
            true);
    }

    bool committed = false;
    QString sessionId;
    for (int index = 0; index < plan.chunks.size(); ++index) {
        const QString chunkHash =
            plan.chunkHashes.at(index).toString();
        const QJsonObject append = appendEnvelope(
            plan, index, plan.chunks.at(index),
            plan.chunks.at(index).size(), chunkHash);
        const QByteArray appendJson =
            QJsonDocument(append).toJson(
                QJsonDocument::Compact);
        if (appendJson.size() > MAX_WORKOUT_IMPORT_BYTES) {
            return migrationFailure(
                QStringLiteral(
                    "Workout append exceeds the 256 KiB import limit"),
                false);
        }
        const WorkoutBackend::CallResult appendCall =
            m_backend->importWorkout(
                QString::fromUtf8(appendJson));
        if (!parseImportReply(appendCall, reply, failure))
            return failure;

        const QString appendStatus =
            reply.value(QStringLiteral("status")).toString();
        const bool authoritative =
            reply.value(
                QStringLiteral(
                    "persistence_authoritative")).toBool();
        const int appendedChunks =
            reply.value(
                QStringLiteral(
                    "appended_chunk_count")).toInt();
        const int appendedSamples =
            reply.value(
                QStringLiteral(
                    "appended_sample_count")).toInt();
        if (reply.value(
                QStringLiteral("operation")).toString()
                    != QStringLiteral("append")
                || reply.value(
                    QStringLiteral(
                        "idempotency_key")).toString()
                        != plan.idempotencyKey
                || reply.value(
                    QStringLiteral("migration_id")).toString()
                        != plan.idempotencyKey
                || reply.value(
                    QStringLiteral(
                        "legacy_source_id")).toString()
                        != plan.sourceId
                || reply.value(
                    QStringLiteral("source_id")).toString()
                        != plan.sourceId
                || reply.value(
                    QStringLiteral("source_hash")).toString()
                        != plan.sourceHash
                || reply.value(
                    QStringLiteral(
                        "manifest_sha256")).toString()
                        != plan.manifestSha256
                || reply.value(
                    QStringLiteral(
                        "total_payload_sha256")).toString()
                        != plan.totalPayloadSha256
                || reply.value(
                    QStringLiteral("chunk_count")).toInt()
                        != plan.chunks.size()
                || reply.value(
                    QStringLiteral("chunk_index")).toInt()
                        != index
                || reply.value(
                    QStringLiteral(
                        "chunk_sha256")).toString()
                        != chunkHash
                || reply.value(
                    QStringLiteral(
                        "sample_count")).toInt()
                        != plan.samples.size()
                || reply.value(
                    QStringLiteral(
                        "workout_metrics_count")).toInt()
                        != plan.workoutMetrics.size()
                || appendedChunks < 0
                || appendedChunks > plan.chunks.size()
                || appendedSamples < 0
                || appendedSamples > plan.samples.size()
                || reply.value(
                    QStringLiteral("retryable")).toBool()
                || !reply.value(
                    QStringLiteral("failed")).toArray()
                        .isEmpty()
                || (appendStatus != QLatin1String("chunk_appended")
                    && appendStatus
                        != QLatin1String("duplicate_chunk")
                    && appendStatus
                        != QLatin1String("committed"))) {
            return migrationFailure(
                QStringLiteral(
                    "Powerd workout append ACK did not match"),
                true);
        }

        if (appendStatus == QLatin1String("committed")) {
            sessionId =
                reply.value(
                    QStringLiteral("session_id")).toString();
            if (!authoritative || sessionId.isEmpty()
                    || appendedChunks != plan.chunks.size()
                    || appendedSamples != plan.samples.size()) {
                return migrationFailure(
                    QStringLiteral(
                        "Powerd reported an incomplete workout commit"),
                    true);
            }
            committed = true;
            break;
        }
        if (authoritative
                || !reply.value(
                    QStringLiteral("session_id")).toString()
                    .isEmpty()) {
            return migrationFailure(
                QStringLiteral(
                    "Powerd acknowledged partial workout authority"),
                true);
        }
    }
    if (!committed) {
        return migrationFailure(
            QStringLiteral(
                "Powerd did not acknowledge a committed workout"),
            true);
    }

    QVariantMap authoritative;
    if (!m_backend->getAuthoritativeWorkout(
            sessionId, authoritative)
            || !authoritative.value(
                QStringLiteral("found")).toBool()) {
        return migrationFailure(
            QStringLiteral(
                "Committed workout readback is unavailable"),
            true);
    }
    if (!authoritative.contains(
            QStringLiteral("truncated"))) {
        return migrationFailure(
            QStringLiteral(
                "Powerd workout readback omitted truncation state"),
            true);
    }
    const QVariantMap workout =
        authoritative.value(
            QStringLiteral("workout")).toMap();
    if (!workout.value(
            QStringLiteral(
                "persistence_authoritative")).toBool()
            || workout.value(
                QStringLiteral("session_id")).toString()
                    != sessionId
            || workout.value(
                QStringLiteral(
                    "idempotency_key")).toString()
                    != plan.idempotencyKey
            || workout.value(
                QStringLiteral("migration_id")).toString()
                    != plan.idempotencyKey
            || workout.value(
                QStringLiteral(
                    "legacy_source_id")).toString()
                    != plan.sourceId
            || workout.value(
                QStringLiteral("source_id")).toString()
                    != plan.sourceId
            || workout.value(
                QStringLiteral("source_hash")).toString()
                    != plan.sourceHash
            || workout.value(
                QStringLiteral(
                    "manifest_sha256")).toString()
                    != plan.manifestSha256
            || workout.value(
                QStringLiteral(
                    "total_payload_sha256")).toString()
                    != plan.totalPayloadSha256
            || workout.value(
                QStringLiteral("sample_count")).toInt()
                    != plan.samples.size()
            || workout.value(
                QStringLiteral("chunk_count")).toInt()
                    != plan.chunks.size()
            || workout.value(
                QStringLiteral(
                    "workout_metrics_count")).toInt()
                    != plan.workoutMetrics.size()
            || QJsonArray::fromVariantList(
                workout.value(
                    QStringLiteral(
                        "chunk_sha256")).toList())
                    != plan.chunkHashes
            || QJsonArray::fromVariantList(
                workout.value(
                    QStringLiteral(
                        "workout_metrics")).toList())
                    != plan.workoutMetrics
            || QJsonObject::fromVariantMap(
                workout.value(
                    QStringLiteral(
                        "workout_payload")).toMap())
                    != plan.workout
            || QJsonObject::fromVariantMap(
                workout.value(
                    QStringLiteral("metadata")).toMap())
                    != plan.workout.value(
                        QStringLiteral(
                            "metadata")).toObject()) {
        return migrationFailure(
            QStringLiteral(
                "Committed workout metadata readback did not match"),
            true);
    }

    QJsonArray pagedSamples;
    int sampleOffset = 0;
    bool firstPage = true;
    bool pageTruncated = true;
    const int maximumPages =
        plan.samples.size() / 500
        + (plan.samples.size() % 500 == 0 ? 0 : 1)
        + 2;
    for (int pages = 0;
         pages < maximumPages
             && (firstPage || pageTruncated);
         ++pages) {
        firstPage = false;
        QString json;
        if (!m_backend->getWorkoutSamplesJson(
                sessionId, sampleOffset, 500, json)) {
            return migrationFailure(
                QStringLiteral(
                    "Powerd workout sample paging is unavailable"),
                true);
        }
        QJsonParseError parseError;
        const QJsonDocument document =
            QJsonDocument::fromJson(
                json.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError
                || !document.isObject()) {
            return migrationFailure(
                QStringLiteral(
                    "Powerd workout sample page is invalid JSON"),
                true);
        }
        const QJsonObject page = document.object();
        if (!page.value(QStringLiteral("found")).toBool()
                || page.value(
                    QStringLiteral("session_id")).toString()
                        != sessionId
                || page.value(
                    QStringLiteral("idempotency_key")).toString()
                        != plan.idempotencyKey
                || page.value(
                    QStringLiteral("migration_id")).toString()
                        != plan.idempotencyKey
                || page.value(
                    QStringLiteral(
                        "legacy_source_id")).toString()
                        != plan.sourceId
                || page.value(
                    QStringLiteral(
                        "source_id")).toString()
                        != plan.sourceId
                || page.value(
                    QStringLiteral(
                        "source_hash")).toString()
                        != plan.sourceHash
                || page.value(
                    QStringLiteral(
                        "manifest_sha256")).toString()
                        != plan.manifestSha256
                || page.value(
                    QStringLiteral(
                        "total_payload_sha256")).toString()
                        != plan.totalPayloadSha256
                || page.value(
                    QStringLiteral("sample_count")).toInt()
                        != plan.samples.size()
                || page.value(
                    QStringLiteral("chunk_count")).toInt()
                        != plan.chunks.size()
                || page.value(
                    QStringLiteral(
                        "workout_metrics_count")).toInt()
                        != plan.workoutMetrics.size()
                || page.value(
                    QStringLiteral("offset")).toInt()
                        != sampleOffset
                || page.value(
                    QStringLiteral("limit")).toInt() < 1
                || page.value(
                    QStringLiteral("limit")).toInt() > 500
                || !page.value(
                    QStringLiteral("samples")).isArray()
                || !page.contains(
                    QStringLiteral("truncated"))
                || page.value(
                    QStringLiteral("retryable")).toBool()) {
            return migrationFailure(
                QStringLiteral(
                    "Powerd workout sample page metadata did not match"),
                true);
        }
        const QJsonArray samples =
            page.value(QStringLiteral("samples")).toArray();
        const int nextOffset =
            page.value(QStringLiteral("next_offset")).toInt();
        if (nextOffset != sampleOffset + samples.size()
                || nextOffset > plan.samples.size()) {
            return migrationFailure(
                QStringLiteral(
                    "Powerd workout sample page cursor is invalid"),
                true);
        }
        for (const QJsonValue &sample : samples)
            pagedSamples.append(sample);
        sampleOffset = nextOffset;
        pageTruncated =
            page.value(QStringLiteral("truncated")).toBool();
    }
    if (pageTruncated
            || sampleOffset != plan.samples.size()
            || pagedSamples != plan.samples) {
        return migrationFailure(
            QStringLiteral(
                "Powerd workout sample readback was incomplete"),
            true);
    }

    QJsonObject completeReadback;
    completeReadback[QStringLiteral("workout")] =
        plan.workout;
    completeReadback[QStringLiteral("workout_metrics")] =
        plan.workoutMetrics;
    completeReadback[QStringLiteral("samples")] =
        pagedSamples;
    if (sha256Json(completeReadback)
            != plan.totalPayloadSha256) {
        return migrationFailure(
            QStringLiteral(
                "Powerd workout total payload hash did not match"),
            true);
    }

    QVariantMap result;
    result[QStringLiteral("authoritative")] = true;
    result[QStringLiteral("retryable")] = false;
    result[QStringLiteral("definitive_failure")] = false;
    result[QStringLiteral("session_id")] = sessionId;
    result[QStringLiteral("sample_count")] =
        plan.samples.size();
    result[QStringLiteral("chunk_count")] =
        plan.chunks.size();
    result[QStringLiteral("manifest_sha256")] =
        plan.manifestSha256;
    result[QStringLiteral("total_payload_sha256")] =
        plan.totalPayloadSha256;
    result[QStringLiteral("initial_readback_truncated")] =
        authoritative.value(QStringLiteral("truncated"));
    return result;
}

QVariantMap LegacyMigrationManager::runNextBatch()
{
    QVariantMap status;
    status[QStringLiteral("migration_version")] = MIGRATION_VERSION;
    status[QStringLiteral("copied_rows")] = 0;

    if (!m_database || !m_database->isOpen()) {
        status[QStringLiteral("state")] =
            QStringLiteral("source_unavailable");
        status[QStringLiteral("retryable")] = true;
        setStatus(status);
        return status;
    }
    if (!m_backend || !m_backend->isAvailable()
            || m_backend->isSimulated()) {
        status[QStringLiteral("state")] =
            QStringLiteral("blocked_powerd_unavailable");
        status[QStringLiteral("retryable")] = true;
        persistReport(status, QStringLiteral("migration-report-v1.json"));
        setStatus(status);
        return status;
    }

    if (m_checkpoint.isEmpty()
            || m_checkpoint.value(
                QStringLiteral("source_sha256")).toString().isEmpty()) {
        auditSource();
    }
    if (m_checkpoint.isEmpty()) {
        status[QStringLiteral("state")] =
            QStringLiteral("blocked_unverified_source");
        status[QStringLiteral("retryable")] = false;
        setStatus(status);
        return status;
    }

    const QVariantMap sourceAudit =
        m_database->legacyMigrationAudit();
    const QString sourceHash =
        m_checkpoint.value(QStringLiteral("source_sha256")).toString();
    const QString sourceFilesHash =
        m_checkpoint.value(
            QStringLiteral("source_files_sha256")).toString();
    if (!sourceAudit.value(
            QStringLiteral("source_stable")).toBool()
            || sourceHash != sourceAudit.value(
                QStringLiteral("source_sha256_after")).toString()
            || sourceFilesHash
                != sourceAudit.value(
                    QStringLiteral("source_files_after"))
                    .toMap().value(
                        QStringLiteral("aggregate_sha256")).toString()) {
        status[QStringLiteral("state")] =
            QStringLiteral("source_changed_rebase_required");
        status[QStringLiteral("retryable")] = false;
        setStatus(status);
        return status;
    }

    const int workoutCount =
        m_database->legacyMigrationRowCount(QStringLiteral("workout"));
    QVariantMap cursors =
        m_checkpoint.value(QStringLiteral("kind_cursors")).toMap();
    const int workoutCursor =
        cursors.value(QStringLiteral("workout")).toInt();
    if (workoutCursor < workoutCount) {
        const QVariantMap batch =
            prepareBatch(QStringLiteral("workout"), workoutCursor, 1);
        const QVariantList rows =
            batch.value(QStringLiteral("rows")).toList();
        if (batch.value(QStringLiteral("state")).toString()
                != QStringLiteral("ready_for_import")) {
            status[QStringLiteral("state")] =
                batch.value(QStringLiteral("state")).toString()
                    == QStringLiteral(
                        "source_changed_during_batch")
                    ? QStringLiteral(
                        "source_changed_rebase_required")
                    : batch.value(
                        QStringLiteral("state")).toString();
            status[QStringLiteral("retryable")] =
                batch.contains(QStringLiteral("retryable"))
                    ? batch.value(
                        QStringLiteral("retryable")).toBool()
                    : false;
            setStatus(status);
            return status;
        }

        const QVariantMap row =
            rows.isEmpty() ? QVariantMap() : rows.first().toMap();
        const QVariantMap imported = importLegacyWorkout(row);
        if (!imported.value(
                QStringLiteral("authoritative")).toBool()) {
            status[QStringLiteral("state")] =
                imported.value(
                    QStringLiteral("state")).toString().isEmpty()
                    ? (imported.value(
                        QStringLiteral(
                            "definitive_failure")).toBool()
                        ? QStringLiteral("migration_rejected")
                        : QStringLiteral(
                            "migration_readback_ambiguous"))
                    : imported.value(
                        QStringLiteral("state")).toString();
            status[QStringLiteral("retryable")] =
                imported.value(
                    QStringLiteral("retryable")).toBool();
            status[QStringLiteral("copied_rows")] = 0;
            status[QStringLiteral("error")] =
                imported.value(QStringLiteral("error"));
            persistReport(
                status,
                QStringLiteral("migration-report-v1.json"));
            setStatus(status);
            return status;
        }

        const QString sessionId =
            imported.value(
                QStringLiteral("session_id")).toString();
        const QVariantMap previousCheckpoint = m_checkpoint;
        cursors[QStringLiteral("workout")] = workoutCursor + 1;
        m_checkpoint[QStringLiteral("kind_cursors")] = cursors;
        m_checkpoint[QStringLiteral("last_session_id")] =
            sessionId;
        m_checkpoint[QStringLiteral("last_source_id")] =
            row.value(QStringLiteral("source_id"));
        m_checkpoint[QStringLiteral("last_manifest_sha256")] =
            imported.value(QStringLiteral("manifest_sha256"));
        m_checkpoint[QStringLiteral(
            "last_total_payload_sha256")] =
            imported.value(
                QStringLiteral("total_payload_sha256"));
        m_checkpoint[QStringLiteral("last_sample_count")] =
            imported.value(QStringLiteral("sample_count"));
        if (!persistReport(
                m_checkpoint,
                QStringLiteral("migration-checkpoint-v1.json"))) {
            m_checkpoint = previousCheckpoint;
            status[QStringLiteral("state")] =
                QStringLiteral("checkpoint_write_failed");
            status[QStringLiteral("retryable")] = true;
            status[QStringLiteral("copied_rows")] = 1;
            status[QStringLiteral("error")] =
                QStringLiteral(
                    "Powerd committed and fully read back the workout but the cursor could not be persisted");
            persistReport(
                status,
                QStringLiteral("migration-report-v1.json"));
            setStatus(status);
            return status;
        }

        status[QStringLiteral("state")] =
            cursors.value(QStringLiteral("workout")).toInt()
                < workoutCount
                ? QStringLiteral("partial")
                : QStringLiteral("workouts_complete");
        status[QStringLiteral("copied_rows")] = 1;
        status[QStringLiteral("retryable")] = false;
        status[QStringLiteral("contract_available")] = true;
        status[QStringLiteral("workout_import_contract_available")] = true;
        status[QStringLiteral("sample_count")] =
            imported.value(QStringLiteral("sample_count"));
        status[QStringLiteral("chunk_count")] =
            imported.value(QStringLiteral("chunk_count"));
        status[QStringLiteral("manifest_sha256")] =
            imported.value(
                QStringLiteral("manifest_sha256"));
        status[QStringLiteral("total_payload_sha256")] =
            imported.value(
                QStringLiteral("total_payload_sha256"));
        status[QStringLiteral("initial_readback_truncated")] =
            imported.value(
                QStringLiteral("initial_readback_truncated"));
        status[QStringLiteral("source_sha256")] = sourceHash;
        status[QStringLiteral("next_offsets")] = cursors;
        persistReport(status, QStringLiteral("migration-report-v1.json"));
        setStatus(status);
        if (cursors.value(
                QStringLiteral("workout")).toInt() < workoutCount)
            return status;
    }

    const QStringList healthKinds = {
        QStringLiteral("sleep_session"),
        QStringLiteral("daily_metric"),
        QStringLiteral("user_profile"),
        QStringLiteral("sync_import")
    };
    for (const QString &kind : healthKinds) {
        const int count =
            m_database->legacyMigrationRowCount(kind);
        const int cursor = cursors.value(kind).toInt();
        if (cursor >= count)
            continue;
        if (!m_healthRecords) {
            status[QStringLiteral("state")] =
                QStringLiteral(
                    "blocked_health_transport_unavailable");
            status[QStringLiteral("contract_available")] = true;
            status[QStringLiteral("retryable")] = true;
            status[QStringLiteral("next_offsets")] = cursors;
            setStatus(status);
            return status;
        }

        const QVariantMap batch = prepareBatch(kind, cursor, 100);
        const QVariantList rows =
            batch.value(QStringLiteral("rows")).toList();
        if (batch.value(QStringLiteral("state")).toString()
                != QStringLiteral("ready_for_import")) {
            status[QStringLiteral("state")] =
                batch.value(QStringLiteral("state")).toString();
            status[QStringLiteral("retryable")] =
                batch.contains(QStringLiteral("retryable"))
                    ? batch.value(
                        QStringLiteral("retryable")).toBool()
                    : true;
            setStatus(status);
            return status;
        }

        const QVariantMap imported =
            m_healthRecords->submitBatch(batch);
        if (!imported.value(
                QStringLiteral("authoritative")).toBool()) {
            status[QStringLiteral("state")] =
                imported.value(
                    QStringLiteral("definitive_failure")).toBool()
                    ? QStringLiteral("migration_rejected")
                    : QStringLiteral("migration_readback_ambiguous");
            status[QStringLiteral("retryable")] =
                imported.contains(QStringLiteral("retryable"))
                    ? imported.value(
                        QStringLiteral("retryable")).toBool()
                    : true;
            status[QStringLiteral("copied_rows")] = 0;
            status[QStringLiteral("kind")] = kind;
            status[QStringLiteral("next_offset")] = cursor;
            status[QStringLiteral("error")] =
                imported.value(QStringLiteral("error"));
            persistReport(
                status,
                QStringLiteral("migration-report-v1.json"));
            setStatus(status);
            return status;
        }

        const int nextOffset =
            imported.value(
                QStringLiteral("next_offset")).toInt();
        const QVariantMap previousCheckpoint = m_checkpoint;
        cursors[kind] = nextOffset;
        m_checkpoint[QStringLiteral("kind_cursors")] = cursors;
        m_checkpoint[QStringLiteral("last_kind")] = kind;
        m_checkpoint[QStringLiteral("last_source_id")] =
            rows.isEmpty()
                ? QVariant()
                : rows.last().toMap().value(
                    QStringLiteral("source_id"));
        if (!persistReport(
                m_checkpoint,
                QStringLiteral(
                    "migration-checkpoint-v1.json"))) {
            m_checkpoint = previousCheckpoint;
            status[QStringLiteral("state")] =
                QStringLiteral("checkpoint_write_failed");
            status[QStringLiteral("retryable")] = true;
            status[QStringLiteral("kind")] = kind;
            status[QStringLiteral("copied_rows")] =
                imported.value(
                    QStringLiteral("copied_count")).toInt();
            status[QStringLiteral("next_offset")] =
                imported.value(
                    QStringLiteral("next_offset")).toInt();
            status[QStringLiteral("error")] =
                QStringLiteral(
                    "Powerd ACKed and read back the batch but the cursor could not be persisted");
            persistReport(
                status,
                QStringLiteral("migration-report-v1.json"));
            setStatus(status);
            return status;
        }

        status[QStringLiteral("state")] =
            nextOffset < count
                ? QStringLiteral("partial")
                : QStringLiteral("health_batch_complete");
        status[QStringLiteral("kind")] = kind;
        status[QStringLiteral("copied_rows")] =
            imported.value(
                QStringLiteral("copied_count")).toInt()
            + imported.value(
                QStringLiteral("skipped_count")).toInt();
        status[QStringLiteral("copied_count")] =
            imported.value(QStringLiteral("copied_count"));
        status[QStringLiteral("skipped_count")] =
            imported.value(QStringLiteral("skipped_count"));
        status[QStringLiteral("retryable")] = false;
        status[QStringLiteral("contract_available")] = true;
        status[QStringLiteral("source_sha256")] = sourceHash;
        status[QStringLiteral("batch_sha256")] =
            batch.value(QStringLiteral("batch_sha256"));
        status[QStringLiteral("next_offset")] = nextOffset;
        status[QStringLiteral("next_offsets")] = cursors;
        persistReport(
            status,
            QStringLiteral("migration-report-v1.json"));
        setStatus(status);
        return status;
    }

    status[QStringLiteral("state")] =
        QStringLiteral("migration_complete");
    status[QStringLiteral("contract_available")] = true;
    status[QStringLiteral("workout_import_contract_available")] = true;
    status[QStringLiteral("retryable")] = false;
    status[QStringLiteral("source_sha256")] = sourceHash;
    status[QStringLiteral("next_offsets")] = cursors;
    persistReport(status, QStringLiteral("migration-report-v1.json"));
    setStatus(status);
    return status;
}

bool LegacyMigrationManager::persistReport(
    const QVariantMap &report, const QString &filename)
{
    QDir().mkpath(m_reportDirectory);
    QSaveFile file(
        QDir(m_reportDirectory).absoluteFilePath(filename));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    const QByteArray data = QJsonDocument(
        QJsonObject::fromVariantMap(report))
            .toJson(QJsonDocument::Indented);
    if (file.write(data) != data.size())
        return false;
    return file.commit();
}

void LegacyMigrationManager::setStatus(const QVariantMap &status)
{
    if (m_status == status)
        return;
    m_status = status;
    emit statusChanged();
}

QVariantMap LegacyMigrationManager::loadCheckpoint() const
{
    QFile file(QDir(m_reportDirectory).absoluteFilePath(
        QStringLiteral("migration-checkpoint-v1.json")));
    if (!file.open(QIODevice::ReadOnly))
        return QVariantMap();
    const QJsonDocument document =
        QJsonDocument::fromJson(file.readAll());
    return document.isObject()
        ? document.object().toVariantMap()
        : QVariantMap();
}
