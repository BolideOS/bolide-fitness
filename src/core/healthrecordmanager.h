/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef HEALTHRECORDMANAGER_H
#define HEALTHRECORDMANAGER_H

#include <QDate>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

class HealthRecordSpool;
class WorkoutBackend;

class HealthRecordManager : public QObject
{
    Q_OBJECT

public:
    explicit HealthRecordManager(QObject *parent = nullptr);

    void setSpool(HealthRecordSpool *spool);
    void setWorkoutBackend(WorkoutBackend *backend);

    static QVariantMap makeRow(
        const QString &kind,
        const QString &logicalId,
        const QVariantMap &payload);
    QVariantMap enqueueRecord(
        const QString &kind,
        const QString &logicalId,
        const QVariantMap &payload);
    QVariantMap enqueueRows(
        const QString &kind, const QVariantList &rows);
    QVariantMap submitBatch(const QVariantMap &batch);
    QVariantMap replayPendingImports(int limit = 100);
    int pendingCount() const;

    void prefetchImportedHealthRecords(
        const QStringList &kinds);
    bool getImportedHealthRecords(
        const QString &kind, QVariantList &records);
    bool getDailyMetrics(
        const QString &metricId,
        const QDate &from,
        const QDate &to,
        QVariantList &metrics);
    bool getDailyMetric(
        const QDate &date,
        const QString &metricId,
        QVariantMap &metric);
    bool getSleepHistory(int days, QVariantList &history);
    bool getLatestSleep(QVariantMap &sleep);
    bool getUserProfile(QVariantMap &profile);

    static QVariantList mergeDailyMetrics(
        const QVariantList &authoritative,
        const QVariantList &legacy);
    static QVariantList mergeSleepHistory(
        const QVariantList &authoritative,
        const QVariantList &legacy);

signals:
    void healthRecordImported(
        const QString &kind, const QString &sourceId);
    void importStateChanged(
        const QString &batchHash, const QString &state);
    void importedHealthPrefetchFinished(
        const QString &kind, bool succeeded,
        const QString &error);

private slots:
    void onBackendAvailabilityChanged(bool available);
    void onImportedHealthRecordsReply(
        quint64 requestId, bool succeeded,
        const QString &json, const QString &error);

private:
    QVariantMap buildLiveBatch(
        const QString &kind, const QVariantList &rows);
    QVariantMap validateReply(
        const QVariantMap &batch, const QVariantMap &reply);
    QVariantMap replayOne(qint64 recordId);
    void invalidateReadCache(
        const QString &kind = QString());
    bool importedHealthCacheIsFresh(
        const QString &kind, qint64 now) const;
    void requestImportedHealthPage(const QString &kind);
    void finishImportedHealthPrefetch(
        const QString &kind, bool succeeded,
        const QString &error = QString());
    void cancelImportedHealthPrefetch(
        const QString &kind, const QString &error);
    static QString compactPayloadHash(const QVariantMap &payload);
    static QString compactHash(
        const QVariantMap &value, const QString &removedField);
    static QString sha256(const QByteArray &bytes);

    HealthRecordSpool *m_spool;
    WorkoutBackend *m_backend;
    quint64 m_nextImportedHealthRequestId;
    QHash<QString, QVariantList> m_importedHealthCache;
    QHash<QString, qint64> m_importedHealthCacheMs;
    QHash<QString, qint64> m_importedHealthPrefetchAttemptMs;
    QSet<QString> m_importedHealthPrefetchKinds;
    QHash<QString, int> m_importedHealthPrefetchOffsets;
    QHash<QString, QVariantList> m_importedHealthPrefetchRecords;
    QHash<quint64, QString> m_importedHealthRequestKinds;
};

#endif
