/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef HEALTHRECORDSPOOL_H
#define HEALTHRECORDSPOOL_H

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

class HealthRecordSpool : public QObject
{
    Q_OBJECT

public:
    enum EnqueueStatus {
        Queued,
        Duplicate,
        QueueFull,
        Failed
    };

    struct EnqueueResult {
        EnqueueStatus status;
        qint64 recordId;
        QString error;
    };

    explicit HealthRecordSpool(
        const QString &directory, QObject *parent = nullptr);

    EnqueueResult enqueue(const QString &idempotencyKey,
                          const QString &payloadJson);
    QVariantList pendingEntries(int limit = 100) const;
    QVariantList allEntries(int limit = 100) const;
    QVariantMap entry(qint64 recordId) const;
    int count() const;
    int failedCount() const;

    bool recordAttempt(qint64 recordId, const QString &status,
                       const QString &error = QString());
    bool complete(qint64 recordId,
                  const QString &authoritativeDestinationId);

signals:
    void spoolError(const QString &error);

private:
    QString filePathForKey(const QString &idempotencyKey) const;
    QVariantMap readEntryFile(const QString &path) const;
    bool writeEntry(const QString &path, const QVariantMap &entry);
    qint64 recordIdForKey(const QString &key) const;
    QStringList entryPaths() const;

    QString m_directory;
};

#endif
