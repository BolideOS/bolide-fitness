/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "workoutimportspool.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <limits>

namespace {

const int MAX_QUEUE_ENTRIES = 100;
const int MAX_PAYLOAD_BYTES = 256 * 1024;

} // namespace

WorkoutImportSpool::WorkoutImportSpool(
    const QString &directory, QObject *parent)
    : QObject(parent)
    , m_directory(directory)
{
    QDir dir;
    if (!dir.mkpath(m_directory))
        emit spoolError(
            QStringLiteral("Could not create workout import spool"));
}

WorkoutImportSpool::EnqueueResult WorkoutImportSpool::enqueue(
    const QString &idempotencyKey, const QString &payloadJson)
{
    EnqueueResult result;
    result.status = Failed;
    result.recordId = -1;

    if (idempotencyKey.isEmpty() || payloadJson.isEmpty()) {
        result.error = QStringLiteral("Workout import payload is incomplete");
        return result;
    }
    if (payloadJson.toUtf8().size() > MAX_PAYLOAD_BYTES) {
        result.error = QStringLiteral("Workout import exceeds 256 KiB");
        return result;
    }

    const QString path = filePathForKey(idempotencyKey);
    const QVariantMap existing = readEntryFile(path);
    if (!existing.isEmpty()) {
        result.recordId =
            existing.value(QStringLiteral("record_id")).toLongLong();
        if (existing.value(QStringLiteral("payload_json")).toString()
                != payloadJson) {
            result.error =
                QStringLiteral("Idempotency key reused with a different payload");
            return result;
        }
        result.status = Duplicate;
        return result;
    }
    if (entryPaths().size() >= MAX_QUEUE_ENTRIES) {
        result.status = QueueFull;
        result.error = QStringLiteral("Workout import spool is full");
        return result;
    }

    const qint64 recordId = recordIdForKey(idempotencyKey);
    QVariantMap queued;
    queued[QStringLiteral("record_id")] = recordId;
    queued[QStringLiteral("idempotency_key")] = idempotencyKey;
    queued[QStringLiteral("payload_json")] = payloadJson;
    queued[QStringLiteral("status")] = QStringLiteral("pending");
    queued[QStringLiteral("created_at")] =
        QDateTime::currentSecsSinceEpoch();
    queued[QStringLiteral("attempts")] = 0;
    if (!writeEntry(path, queued)) {
        result.error =
            QStringLiteral("Could not persist workout import spool entry");
        return result;
    }
    result.status = Queued;
    result.recordId = recordId;
    return result;
}

QVariantList WorkoutImportSpool::pendingEntries(int limit) const
{
    QVariantList result;
    for (const QString &path : entryPaths()) {
        const QVariantMap entry = readEntryFile(path);
        if (entry.value(QStringLiteral("status")).toString()
                == QStringLiteral("pending"))
            result.append(entry);
        if (result.size() >= limit)
            break;
    }
    return result;
}

QVariantList WorkoutImportSpool::allEntries(int limit) const
{
    QVariantList result;
    for (const QString &path : entryPaths()) {
        const QVariantMap entry = readEntryFile(path);
        if (!entry.isEmpty())
            result.append(entry);
        if (result.size() >= limit)
            break;
    }
    return result;
}

QVariantMap WorkoutImportSpool::entry(qint64 recordId) const
{
    for (const QString &path : entryPaths()) {
        const QVariantMap candidate = readEntryFile(path);
        if (candidate.value(QStringLiteral("record_id")).toLongLong()
                == recordId)
            return candidate;
    }
    return QVariantMap();
}

QVariantMap WorkoutImportSpool::workoutEntry(qint64 recordId) const
{
    const QVariantMap queued = entry(recordId);
    if (queued.isEmpty())
        return QVariantMap();
    const QJsonDocument payload = QJsonDocument::fromJson(
        queued.value(QStringLiteral("payload_json")).toString().toUtf8());
    if (!payload.isObject())
        return QVariantMap();

    QVariantMap workout =
        payload.object().value(QStringLiteral("workout"))
            .toObject().toVariantMap();
    workout[QStringLiteral("id")] = -recordId;
    workout[QStringLiteral("record_id")] = recordId;
    workout[QStringLiteral("status")] =
        QStringLiteral("queued_import_")
        + queued.value(QStringLiteral("status")).toString();
    workout[QStringLiteral("authoritative")] = false;
    workout[QStringLiteral("retryable")] =
        queued.value(QStringLiteral("status")).toString()
            == QStringLiteral("pending");
    workout[QStringLiteral("source")] =
        QStringLiteral("companion_import_spool");
    workout[QStringLiteral("idempotency_key")] =
        queued.value(QStringLiteral("idempotency_key"));
    if (queued.contains(QStringLiteral("last_error")))
        workout[QStringLiteral("last_error")] =
            queued.value(QStringLiteral("last_error"));
    return workout;
}

int WorkoutImportSpool::count() const
{
    return entryPaths().size();
}

int WorkoutImportSpool::failedCount() const
{
    int count = 0;
    for (const QString &path : entryPaths()) {
        if (readEntryFile(path).value(
                QStringLiteral("status")).toString()
                == QStringLiteral("failed"))
            ++count;
    }
    return count;
}

bool WorkoutImportSpool::recordAttempt(
    qint64 recordId, const QString &status, const QString &error)
{
    for (const QString &path : entryPaths()) {
        QVariantMap queued = readEntryFile(path);
        if (queued.value(QStringLiteral("record_id")).toLongLong()
                != recordId)
            continue;
        queued[QStringLiteral("status")] = status;
        queued[QStringLiteral("attempts")] =
            queued.value(QStringLiteral("attempts")).toInt() + 1;
        queued[QStringLiteral("last_attempt_at")] =
            QDateTime::currentSecsSinceEpoch();
        if (error.isEmpty())
            queued.remove(QStringLiteral("last_error"));
        else
            queued[QStringLiteral("last_error")] = error;
        return writeEntry(path, queued);
    }
    return false;
}

bool WorkoutImportSpool::complete(
    qint64 recordId, const QString &authoritativeSessionId)
{
    if (authoritativeSessionId.isEmpty())
        return false;
    for (const QString &path : entryPaths()) {
        const QVariantMap queued = readEntryFile(path);
        if (queued.value(QStringLiteral("record_id")).toLongLong()
                == recordId) {
            return QFile::remove(path);
        }
    }
    return false;
}

bool WorkoutImportSpool::markGadgetbridgeSynced(qint64 recordId)
{
    for (const QString &path : entryPaths()) {
        QVariantMap queued = readEntryFile(path);
        if (queued.value(QStringLiteral("record_id")).toLongLong()
                != recordId)
            continue;
        queued[QStringLiteral("gadgetbridge_synced_at")] =
            QDateTime::currentSecsSinceEpoch();
        return writeEntry(path, queued);
    }
    return false;
}

QString WorkoutImportSpool::filePathForKey(
    const QString &idempotencyKey) const
{
    const QByteArray hash = QCryptographicHash::hash(
        idempotencyKey.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QDir(m_directory).absoluteFilePath(
        QString::fromLatin1(hash) + QStringLiteral(".json"));
}

QVariantMap WorkoutImportSpool::readEntryFile(
    const QString &path) const
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QVariantMap();
    QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) {
        qWarning() << "WorkoutImportSpool: invalid entry" << path;
        return QVariantMap();
    }
    return document.object().toVariantMap();
}

bool WorkoutImportSpool::writeEntry(
    const QString &path, const QVariantMap &entry)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit spoolError(file.errorString());
        return false;
    }
    const QByteArray json = QJsonDocument(
        QJsonObject::fromVariantMap(entry))
            .toJson(QJsonDocument::Compact);
    if (file.write(json) != json.size() || !file.commit()) {
        emit spoolError(file.errorString());
        return false;
    }
    return true;
}

qint64 WorkoutImportSpool::recordIdForKey(
    const QString &key) const
{
    const QByteArray hash = QCryptographicHash::hash(
        key.toUtf8(), QCryptographicHash::Sha256);
    quint64 value = 0;
    const int bytes = qMin<int>(8, hash.size());
    for (int i = 0; i < bytes; ++i)
        value = (value << 8)
            | static_cast<quint8>(hash.at(i));
    qint64 result = static_cast<qint64>(
        value & static_cast<quint64>(
            std::numeric_limits<qint32>::max()));
    result = result > 0 ? result : 1;
    const qint64 original = result;
    while (result < std::numeric_limits<qint32>::max()) {
        bool collision = false;
        for (const QString &path : entryPaths()) {
            const QVariantMap existing = readEntryFile(path);
            if (existing.value(QStringLiteral("record_id")).toLongLong()
                    == result) {
                collision = true;
                break;
            }
        }
        if (!collision)
            return result;
        ++result;
    }
    return original;
}

QStringList WorkoutImportSpool::entryPaths() const
{
    QDir dir(m_directory);
    QStringList paths =
        dir.entryList(QStringList() << QStringLiteral("*.json"),
                      QDir::Files, QDir::Time | QDir::Reversed);
    for (QString &path : paths)
        path = dir.absoluteFilePath(path);
    return paths;
}
