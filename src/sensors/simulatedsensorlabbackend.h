/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Deterministic sensor source for development hosts and tests. It never
 * invents sensors a real watch lacks: the default set is the Beluga set.
 */

#ifndef SIMULATEDSENSORLABBACKEND_H
#define SIMULATEDSENSORLABBACKEND_H

#include "sensors/sensorlabbackend.h"

#include <QHash>
#include <QTimer>

class SimulatedSensorLabBackend : public SensorLabBackend
{
    Q_OBJECT

public:
    explicit SimulatedSensorLabBackend(QObject *parent = nullptr);

    // Replaces the reported sensor set (tests, other boards).
    void setPresent(const QStringList &ids);
    // The reply to refresh() is delivered after this many ms (0 = queued).
    void setRefreshDelayMs(int ms) { m_refreshDelayMs = ms; }
    // Test hook: emits a reading as if the stream had produced it.
    void injectReading(const QString &id, qint64 tsMs,
                       const QVector<double> &channels);
    // Test hook: makes the next start() of `id` end in this state.
    void setStartOutcome(const QString &id, StreamState state);

    QStringList streaming() const { return m_streams.keys(); }
    int startCalls() const { return m_startCalls; }
    int stopCalls() const { return m_stopCalls; }
    bool timerActive() const { return m_timer.isActive(); }

    QString name() const override { return QStringLiteral("simulated"); }
    QStringList presentSensors() const override { return m_present; }
    bool presenceKnown() const override { return m_known; }
    QString offlineReason() const override { return QString(); }
    void refresh() override;
    void start(const QString &id, int intervalMs) override;
    void stop(const QString &id) override;
    void stopAll() override;

private:
    void tick();
    QVector<double> sample(const QString &id, double t) const;

    QStringList m_present;
    bool m_known = false;
    int m_refreshDelayMs = 0;
    int m_startCalls = 0;
    int m_stopCalls = 0;
    QHash<QString, int> m_streams;
    QHash<QString, StreamState> m_outcomes;
    QTimer m_timer;
    qint64 m_startedMs = 0;
};

#endif // SIMULATEDSENSORLABBACKEND_H
