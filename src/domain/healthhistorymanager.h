/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef HEALTHHISTORYMANAGER_H
#define HEALTHHISTORYMANAGER_H

#include <QHash>
#include <QObject>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>

class WorkoutBackend;

class HealthHistoryManager : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString metric READ metric WRITE setMetric
                   NOTIFY metricChanged)
    Q_PROPERTY(bool active READ active WRITE setActive
                   NOTIFY activeChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool backendAvailable READ backendAvailable
                   NOTIFY backendAvailableChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage
                   NOTIFY statusMessageChanged)
    Q_PROPERTY(QVariantList samples READ samples
                   NOTIFY historyChanged)
    Q_PROPERTY(QVariantList events READ events
                   NOTIFY historyChanged)
    Q_PROPERTY(QVariantList gaps READ gaps
                   NOTIFY historyChanged)
    Q_PROPERTY(int readingCount READ readingCount
                   NOTIFY historyChanged)
    Q_PROPERTY(int missCount READ missCount
                   NOTIFY historyChanged)
    Q_PROPERTY(int resetCount READ resetCount
                   NOTIFY historyChanged)
    Q_PROPERTY(double latestValue READ latestValue
                   NOTIFY historyChanged)
    Q_PROPERTY(double minimumValue READ minimumValue
                   NOTIFY historyChanged)
    Q_PROPERTY(double maximumValue READ maximumValue
                   NOTIFY historyChanged)
    Q_PROPERTY(double averageValue READ averageValue
                   NOTIFY historyChanged)
    Q_PROPERTY(double totalValue READ totalValue
                   NOTIFY historyChanged)
    Q_PROPERTY(qint64 firstTimestampMs READ firstTimestampMs
                   NOTIFY historyChanged)
    Q_PROPERTY(qint64 lastTimestampMs READ lastTimestampMs
                   NOTIFY historyChanged)
    Q_PROPERTY(qint64 expectedIntervalMs READ expectedIntervalMs
                   NOTIFY historyChanged)

public:
    explicit HealthHistoryManager(QObject *parent = nullptr);

    void setWorkoutBackend(WorkoutBackend *backend);

    QString metric() const { return m_metric; }
    bool active() const { return m_active; }
    bool loading() const { return m_loading; }
    bool backendAvailable() const { return m_backendAvailable; }
    QString status() const { return m_status; }
    QString statusMessage() const { return m_statusMessage; }
    QVariantList samples() const { return m_samples; }
    QVariantList events() const { return m_events; }
    QVariantList gaps() const { return m_gaps; }
    int readingCount() const { return m_samples.size(); }
    int missCount() const { return m_missCount; }
    int resetCount() const { return m_resetCount; }
    double latestValue() const { return m_latestValue; }
    double minimumValue() const { return m_minimumValue; }
    double maximumValue() const { return m_maximumValue; }
    double averageValue() const { return m_averageValue; }
    double totalValue() const { return m_totalValue; }
    qint64 firstTimestampMs() const { return m_firstTimestampMs; }
    qint64 lastTimestampMs() const { return m_lastTimestampMs; }
    qint64 expectedIntervalMs() const { return m_expectedIntervalMs; }

public slots:
    void setMetric(const QString &metric);
    void setActive(bool active);
    Q_INVOKABLE void setDemanded(
        const QString &demandId, bool demanded);
    void refresh();

signals:
    void metricChanged();
    void activeChanged();
    void loadingChanged();
    void backendAvailableChanged();
    void statusChanged();
    void statusMessageChanged();
    void historyChanged();

private slots:
    void onBackendAvailabilityChanged(bool available);
    void onHealthDataReply(
        quint64 requestId, bool succeeded,
        const QString &json, const QString &error);

private:
    struct PendingRequest {
        quint64 generation = 0;
        QString metric;
        QString dataKind;
        bool primary = false;
        bool aggregated = false;
        qint64 windowFromMs = 0;
        qint64 windowToMs = 0;
    };
    struct Snapshot {
        QString status;
        QString statusMessage;
        QVariantList samples;
        QVariantList events;
        QVariantList gaps;
        int missCount = 0;
        int resetCount = 0;
        double latestValue = 0.0;
        double minimumValue = 0.0;
        double maximumValue = 0.0;
        double averageValue = 0.0;
        double totalValue = 0.0;
        qint64 firstTimestampMs = 0;
        qint64 lastTimestampMs = 0;
        qint64 expectedIntervalMs = 0;
        qint64 fetchedMs = 0;
    };

    static QString normalizedMetric(const QString &metric);
    static QString emptyMessage(const QString &metric);
    static QString unavailableMessage(const QString &metric);
    bool cacheIsFresh(const QString &metric, qint64 now) const;
    void publishSnapshot(const Snapshot &snapshot);
    void publishStatus(
        const QString &status,
        const QString &message);
    void requestKind(
        const QString &metric,
        const QString &kind,
        bool primary,
        int count,
        qint64 windowFromMs = 0,
        qint64 windowToMs = 0);
    void requestStepBuckets(
        qint64 windowFromMs, qint64 windowToMs);
    bool parseReply(
        const QString &kind,
        const QString &json,
        QVariantList &result,
        QString &error);
    static bool parseStepBuckets(
        const QString &json,
        QVariantList &result,
        QString &error);
    void completeRefresh();
    void rebuildDerivedData();

    WorkoutBackend *m_backend;
    QString m_metric;
    bool m_active;
    bool m_loading;
    bool m_backendAvailable;
    QString m_status;
    QString m_statusMessage;
    QVariantList m_samples;
    QVariantList m_events;
    QVariantList m_gaps;
    int m_missCount;
    int m_resetCount;
    double m_latestValue;
    double m_minimumValue;
    double m_maximumValue;
    double m_averageValue;
    double m_totalValue;
    qint64 m_firstTimestampMs;
    qint64 m_lastTimestampMs;
    qint64 m_expectedIntervalMs;

    quint64 m_nextRequestId;
    quint64 m_generation;
    int m_pendingCount;
    bool m_primaryFailed;
    bool m_primaryMalformed;
    bool m_secondaryFailed;
    QHash<quint64, PendingRequest> m_pendingRequests;
    QHash<QString, Snapshot> m_cache;
    QSet<QString> m_demands;
};

#endif
