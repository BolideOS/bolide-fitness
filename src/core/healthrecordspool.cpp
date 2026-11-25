/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "healthrecordspool.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDebug>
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

HealthRecordSpool::HealthRecordSpool(
    const QString &directory, QObject *parent)
    : QObject(parent)
    , m_directory(directory)
{
    if (!QDir().mkpath(m_directory))
        emit spoolError(
            QStringLiteral("Could not create health record spool"));
}

HealthRecordSpool::EnqueueResult HealthRecordSpool::enqueue(
    const QString &idempotencyKey, const QString &payloadJson)
{
    EnqueueResult result;
    result.status = Failed;
    result.recordId = -1;

    if (idempotencyKey.isEmpty() || payloadJson.isEmpty()) {
        result.error = QStringLiteral(
            "Health record batch is incomplete");
        return result;
    }
    if (payloadJson.toUtf8().size() > MAX_PAYLOAD_BYTES) {
        result.error = QStringLiteral(
            "Health record batch exceeds 256 KiB");
        return result;
    }

    const QString path = filePathForKey(idempotencyKey);
    const QVariantMap existing = readEntryFile(path);
    if (!existing.isEmpty()) {
        result.recordId =
            existing.value(QStringLiteral("record_id")).toLongLong();
        if (existing.value(
                QStringLiteral("payload_json")).toString()
                != payloadJson) {
            result.error = QStringLiteral(
                "Health batch key reused with a different payload");
            return result;
        }
        result.status = Duplicate;
        return result;
    }
    if (entryPaths().size() >= MAX_QUEUE_ENTRIES) {
        result.status = QueueFull;
        result.error = QStringLiteral("Health record spool is full");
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
        result.error = QStringLiteral(
            "Could not persist health record spool entry");
        return result;
    }
    result.status = Queued;
    result.recordId = recordId;
    return result;
}

QVariantList HealthRecordSpool::pendingEntries(int limit) const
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

QVariantList HealthRecordSpool::allEntries(int limit) const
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

QVariantMap HealthRecordSpool::entry(qint64 recordId) const
{
    for (const QString &path : entryPaths()) {
        const QVariantMap candidate = readEntryFile(path);
        if (candidate.value(
                QStringLiteral("record_id")).toLongLong()
                == recordId)
            return candidate;
    }
    return QVariantMap();
}

int HealthRecordSpool::count() const
{
    return entryPaths().size();
}

int HealthRecordSpool::failedCount() const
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

bool HealthRecordSpool::recordAttempt(
    qint64 recordId, const QString &status, const QString &error)
{
    for (const QString &path : entryPaths()) {
        QVariantMap queued = readEntryFile(path);
        if (queued.value(
                QStringLiteral("record_id")).toLongLong()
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

bool HealthRecordSpool::complete(
    qint64 recordId, const QString &authoritativeDestinationId)
{
    if (authoritativeDestinationId.isEmpty())
        return false;
    for (const QString &path : entryPaths()) {
        const QVariantMap queued = readEntryFile(path);
        if (queued.value(
                QStringLiteral("record_id")).toLongLong()
                == recordId)
            return QFile::remove(path);
    }
    return false;
}

QString HealthRecordSpool::filePathForKey(
    const QString &idempotencyKey) const
{
    const QByteArray hash = QCryptographicHash::hash(
        idempotencyKey.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QDir(m_directory).absoluteFilePath(
        QString::fromLatin1(hash) + QStringLiteral(".json"));
}

QVariantMap HealthRecordSpool::readEntryFile(
    const QString &path) const
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return QVariantMap();
    const QJsonDocument document =
        QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) {
        qWarning() << "HealthRecordSpool: invalid entry" << path;
        return QVariantMap();
    }
    return document.object().toVariantMap();
}

bool HealthRecordSpool::writeEntry(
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

qint64 HealthRecordSpool::recordIdForKey(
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
            if (existing.value(
                    QStringLiteral("record_id")).toLongLong()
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

QStringList HealthRecordSpool::entryPaths() const
{
    QDir dir(m_directory);
    QStringList paths =
        dir.entryList(QStringList() << QStringLiteral("*.json"),
                      QDir::Files, QDir::Time | QDir::Reversed);
    for (QString &path : paths)
        path = dir.absoluteFilePath(path);
    return paths;
}
