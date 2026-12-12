/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef HEALTHSUMMARYMANAGER_H
#define HEALTHSUMMARYMANAGER_H

#include <QObject>
#include <QVariantMap>

class WorkoutBackend;

class HealthSummaryManager : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool available READ available NOTIFY summaryChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString statusMessage READ statusMessage
                   NOTIFY statusMessageChanged)
    Q_PROPERTY(QVariantMap summary READ summary
                   NOTIFY summaryChanged)

public:
    explicit HealthSummaryManager(QObject *parent = nullptr);

    void setWorkoutBackend(WorkoutBackend *backend);

    bool loading() const { return m_loading; }
    bool available() const;
    QString status() const { return m_status; }
    QString statusMessage() const
    {
        return m_statusMessage;
    }
    QVariantMap summary() const { return m_summary; }

    int heartRate() const;
    int dailySteps() const;
    int recentSteps() const;
    QString activityState() const;
    double activityConfidence() const;
    QVariantMap sleep() const;

public slots:
    void refresh(bool force = false);

signals:
    void loadingChanged();
    void statusChanged();
    void statusMessageChanged();
    void summaryChanged();

private slots:
    void onBackendAvailabilityChanged(bool available);
    void onHealthSummaryReply(
        quint64 requestId, bool succeeded,
        const QString &json, const QString &error);

private:
    void publishStatus(
        const QString &status, const QString &message);
    void setLoading(bool loading);
    bool cacheIsFresh(qint64 nowMs) const;

    WorkoutBackend *m_backend;
    QVariantMap m_summary;
    bool m_loading;
    QString m_status;
    QString m_statusMessage;
    quint64 m_nextRequestId;
    quint64 m_pendingRequestId;
    qint64 m_fetchedAtMs;
};

#endif
