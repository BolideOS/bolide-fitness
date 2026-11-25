/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "workoutimportmanager.h"

#include "workoutimportspool.h"
#include "workoutbackend.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QTimer>

WorkoutImportManager::WorkoutImportManager(QObject *parent)
    : QObject(parent)
    , m_spool(nullptr)
    , m_backend(nullptr)
{
}

void WorkoutImportManager::setSpool(WorkoutImportSpool *spool)
{
    m_spool = spool;
}

void WorkoutImportManager::setWorkoutBackend(WorkoutBackend *backend)
{
    if (m_backend == backend)
        return;
    if (m_backend)
        disconnect(m_backend, nullptr, this, nullptr);

    m_backend = backend;
    if (m_backend) {
        connect(m_backend, &WorkoutBackend::availabilityChanged,
                this, &WorkoutImportManager::onBackendAvailabilityChanged);
        if (m_backend->isAvailable() && !m_backend->isSimulated()) {
            QTimer::singleShot(
                0, this, [this]() { replayPendingImports(100); });
        }
    }
}

QVariantMap WorkoutImportManager::enqueueWorkout(
    const QVariantMap &workout, const QVariantList &samples)
{
    QVariantMap result;
    result[QStringLiteral("accepted")] = false;
    result[QStringLiteral("authoritative")] = false;

    if (!m_spool) {
        result[QStringLiteral("status")] = QStringLiteral("failure");
        result[QStringLiteral("retryable")] = false;
        result[QStringLiteral("error")] =
            QStringLiteral("Workout import queue is unavailable");
        return result;
    }
    if (workout.isEmpty()
            || workout.value(QStringLiteral("type")).toString().isEmpty()
            || (workout.value(QStringLiteral("startTime")).toLongLong() <= 0
                && workout.value(QStringLiteral("start_time")).toLongLong() <= 0)) {
        result[QStringLiteral("status")] = QStringLiteral("failure");
        result[QStringLiteral("retryable")] = false;
        result[QStringLiteral("error")] =
            QStringLiteral("Workout type and start time are required");
        return result;
    }

    QJsonObject envelope;
    envelope[QStringLiteral("schema_version")] = 1;
    envelope[QStringLiteral("workout")] =
        QJsonObject::fromVariantMap(workout);
    envelope[QStringLiteral("samples")] =
        QJsonArray::fromVariantList(samples);
    const QString preliminary = QString::fromUtf8(
        QJsonDocument(envelope).toJson(QJsonDocument::Compact));
    const QString key = idempotencyKeyFor(preliminary, workout);
    envelope[QStringLiteral("idempotency_key")] = key;
    const QString payload = QString::fromUtf8(
        QJsonDocument(envelope).toJson(QJsonDocument::Compact));

    const WorkoutImportSpool::EnqueueResult queued =
        m_spool->enqueue(key, payload);
    result[QStringLiteral("idempotency_key")] = key;

    if (queued.status == WorkoutImportSpool::QueueFull) {
        result[QStringLiteral("status")] = QStringLiteral("retryable");
        result[QStringLiteral("retryable")] = true;
        result[QStringLiteral("error")] = queued.error;
        return result;
    }
    if (queued.status == WorkoutImportSpool::Failed) {
        result[QStringLiteral("status")] = QStringLiteral("failure");
        result[QStringLiteral("retryable")] = false;
        result[QStringLiteral("error")] = queued.error;
        return result;
    }

    result[QStringLiteral("accepted")] = true;
    result[QStringLiteral("queued")] = true;
    result[QStringLiteral("record_id")] = -queued.recordId;
    result[QStringLiteral("duplicate")] =
        queued.status == WorkoutImportSpool::Duplicate;
    result[QStringLiteral("status")] = QStringLiteral("accepted");
    result[QStringLiteral("retryable")] = true;
    result[QStringLiteral("persistence")] =
        QStringLiteral("legacy_import_outbox");

    emit importStateChanged(key, QStringLiteral("queued"));
    if (m_backend && m_backend->isAvailable()
            && !m_backend->isSimulated()) {
        const QVariantMap replay = replayOne(queued.recordId);
        if (replay.value(QStringLiteral("replayed")).toBool()) {
            result[QStringLiteral("status")] =
                QStringLiteral("accepted");
            result[QStringLiteral("authoritative")] = true;
            result[QStringLiteral("retryable")] = false;
            result[QStringLiteral("session_id")] =
                replay.value(QStringLiteral("session_id"));
            result[QStringLiteral("queued")] = false;
            result.remove(QStringLiteral("record_id"));
            result[QStringLiteral("duplicate")] =
                replay.value(QStringLiteral("duplicate")).toBool();
        } else if (replay.value(QStringLiteral("definitive_failure")).toBool()) {
            result[QStringLiteral("status")] = QStringLiteral("failure");
            result[QStringLiteral("accepted")] = false;
            result[QStringLiteral("retryable")] = false;
            result[QStringLiteral("error")] =
                replay.value(QStringLiteral("error"));
        } else {
            result[QStringLiteral("status")] =
                QStringLiteral("accepted");
            result[QStringLiteral("retryable")] = true;
            result[QStringLiteral("replay_state")] =
                replay.value(QStringLiteral("status"));
        }
    }
    return result;
}

QVariantMap WorkoutImportManager::replayPendingImports(int limit)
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
        result[QStringLiteral("status")] = QStringLiteral("retryable");
        return result;
    }

    int replayed = 0;
    int ambiguous = 0;
    int failed = 0;
    const QVariantList pending =
        m_spool->pendingEntries(limit);
    for (const QVariant &entry : pending) {
        const QVariantMap replay = replayOne(
            entry.toMap().value(QStringLiteral("record_id")).toLongLong());
        if (replay.value(QStringLiteral("replayed")).toBool())
            ++replayed;
        else if (replay.value(QStringLiteral("definitive_failure")).toBool())
            ++failed;
        else
            ++ambiguous;
    }

    result[QStringLiteral("replayed")] = replayed;
    result[QStringLiteral("ambiguous")] = ambiguous;
    failed = m_spool->failedCount();
    result[QStringLiteral("failed")] = failed;
    result[QStringLiteral("remaining")] =
        m_spool->count();
    result[QStringLiteral("status")] = failed > 0
        ? QStringLiteral("partial_failure")
        : (ambiguous > 0 ? QStringLiteral("retryable")
                         : QStringLiteral("complete"));
    return result;
}

QVariantList WorkoutImportManager::pendingWorkouts(int limit)
{
    QVariantList result;
    if (!m_spool)
        return result;
    for (const QVariant &value : m_spool->allEntries(limit)) {
        const QVariantMap entry = value.toMap();
        const QVariantMap workout =
            m_spool->workoutEntry(
                entry.value(QStringLiteral("record_id")).toLongLong());
        if (!workout.isEmpty())
            result.append(workout);
    }
    return result;
}

QVariantMap WorkoutImportManager::queuedWorkout(qint64 recordId)
{
    return m_spool ? m_spool->workoutEntry(recordId)
                   : QVariantMap();
}

QVariantList WorkoutImportManager::queuedWorkoutSamples(qint64 recordId)
{
    QVariantList result;
    if (!m_spool)
        return result;
    const QVariantMap entry = m_spool->entry(recordId);
    const QJsonDocument payload = QJsonDocument::fromJson(
        entry.value(QStringLiteral("payload_json"))
            .toString().toUtf8());
    if (payload.isObject())
        result = payload.object().value(
            QStringLiteral("samples")).toArray().toVariantList();
    return result;
}

bool WorkoutImportManager::markGadgetbridgeSynced(qint64 recordId)
{
    return m_spool && m_spool->markGadgetbridgeSynced(recordId);
}

int WorkoutImportManager::pendingCount()
{
    return m_spool ? m_spool->count() : 0;
}

void WorkoutImportManager::onBackendAvailabilityChanged(bool available)
{
    if (available && m_backend && !m_backend->isSimulated())
        replayPendingImports(100);
}

QVariantMap WorkoutImportManager::replayOne(qint64 recordId)
{
    QVariantMap result;
    result[QStringLiteral("replayed")] = false;
    result[QStringLiteral("definitive_failure")] = false;

    const QVariantMap queued = m_spool->entry(recordId);
    if (queued.isEmpty()) {
        result[QStringLiteral("status")] = QStringLiteral("missing");
        return result;
    }
    const QString key =
        queued.value(QStringLiteral("idempotency_key")).toString();
    QVariantMap importedWorkout =
        queued.value(QStringLiteral("workout")).toMap();
    const QString queuedStatus =
        queued.value(QStringLiteral("status")).toString();
    if (queuedStatus == QStringLiteral("failed")) {
        result[QStringLiteral("status")] = QStringLiteral("failure");
        result[QStringLiteral("definitive_failure")] = true;
        result[QStringLiteral("retryable")] = false;
        result[QStringLiteral("error")] =
            queued.value(QStringLiteral("last_error"));
        return result;
    }
    if (!m_backend || !m_backend->isAvailable()
            || m_backend->isSimulated()) {
        result[QStringLiteral("status")] = QStringLiteral("retryable");
        result[QStringLiteral("error")] =
            QStringLiteral("Powerd authoritative importer is unavailable");
        return result;
    }

    const WorkoutBackend::CallResult call = m_backend->importWorkout(
        queued.value(QStringLiteral("payload_json")).toString());
    if (!call.succeeded()) {
        const bool definitive =
            call.status == WorkoutBackend::CallResult::Rejected;
        m_spool->recordAttempt(
            recordId,
            definitive ? QStringLiteral("failed")
                       : QStringLiteral("pending"),
            call.error);
        result[QStringLiteral("status")] =
            definitive ? QStringLiteral("failure")
                       : QStringLiteral("ambiguous");
        result[QStringLiteral("definitive_failure")] = definitive;
        result[QStringLiteral("retryable")] = !definitive;
        result[QStringLiteral("error")] = call.error;
        emit importStateChanged(
            key, result.value(QStringLiteral("status")).toString());
        return result;
    }

    QJsonParseError parseError;
    const QJsonDocument reply =
        QJsonDocument::fromJson(call.response.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError || !reply.isObject()) {
        const QString error =
            QStringLiteral("Powerd import reply was not valid JSON");
        m_spool->recordAttempt(
            recordId, QStringLiteral("pending"), error);
        result[QStringLiteral("status")] = QStringLiteral("ambiguous");
        result[QStringLiteral("retryable")] = true;
        result[QStringLiteral("error")] = error;
        emit importStateChanged(key, QStringLiteral("ambiguous"));
        return result;
    }

    const QJsonObject response = reply.object();
    const QString responseKey =
        response.value(QStringLiteral("idempotency_key")).toString();
    if (!responseKey.isEmpty() && responseKey != key) {
        const QString error =
            QStringLiteral("Powerd import reply idempotency key did not match");
        m_spool->recordAttempt(
            recordId, QStringLiteral("pending"), error);
        result[QStringLiteral("status")] = QStringLiteral("ambiguous");
        result[QStringLiteral("retryable")] = true;
        result[QStringLiteral("error")] = error;
        emit importStateChanged(key, QStringLiteral("ambiguous"));
        return result;
    }
    const bool accepted =
        response.value(QStringLiteral("accepted")).toBool()
        || response.value(QStringLiteral("duplicate")).toBool();
    result[QStringLiteral("duplicate")] =
        response.value(QStringLiteral("duplicate")).toBool();
    const bool authoritative =
        response.value(QStringLiteral("persistence_authoritative")).toBool();
    const QString sessionId =
        response.value(QStringLiteral("session_id")).toString();
    if (accepted && authoritative && !sessionId.isEmpty()) {
        if (!m_spool->complete(recordId, sessionId)) {
            const QString error =
                QStringLiteral("Powerd acknowledged import but queue acknowledgement failed");
            m_spool->recordAttempt(
                recordId, QStringLiteral("pending"), error);
            result[QStringLiteral("status")] = QStringLiteral("retryable");
            result[QStringLiteral("error")] = error;
            return result;
        }
        result[QStringLiteral("replayed")] = true;
        result[QStringLiteral("status")] = QStringLiteral("replayed");
        result[QStringLiteral("session_id")] = sessionId;
        importedWorkout[QStringLiteral("session_id")] = sessionId;
        importedWorkout[QStringLiteral("source")] =
            QStringLiteral("powerd");
        importedWorkout[QStringLiteral("authoritative")] = true;
        emit workoutImported(sessionId, importedWorkout);
        emit importStateChanged(key, QStringLiteral("replayed"));
        return result;
    }

    const bool definitiveFailure =
        response.contains(QStringLiteral("accepted"))
        && !accepted
        && !response.value(QStringLiteral("retryable")).toBool(true);
    const QString error = response.value(
        QStringLiteral("error")).toString(
            QStringLiteral("Powerd import did not return authoritative persistence"));
    m_spool->recordAttempt(
        recordId,
        definitiveFailure ? QStringLiteral("failed")
                          : QStringLiteral("pending"),
        error);
    result[QStringLiteral("definitive_failure")] = definitiveFailure;
    result[QStringLiteral("retryable")] = !definitiveFailure;
    result[QStringLiteral("status")] = definitiveFailure
        ? QStringLiteral("failure")
        : QStringLiteral("retryable");
    result[QStringLiteral("error")] = error;
    emit importStateChanged(
        key, result.value(QStringLiteral("status")).toString());
    return result;
}

QString WorkoutImportManager::idempotencyKeyFor(
    const QString &payloadJson, const QVariantMap &workout) const
{
    QString supplied =
        workout.value(QStringLiteral("idempotency_key")).toString();
    if (!supplied.isEmpty())
        return supplied;
    const QByteArray digest = QCryptographicHash::hash(
        payloadJson.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStringLiteral("companion-") + QString::fromLatin1(digest);
}
