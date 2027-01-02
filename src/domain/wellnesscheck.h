/*
 * Copyright (C) 2027 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The one minute wellness check: pulse, how still the arm was and, with the
 * watch hand resting on the stomach, the breathing rate. The result is
 * compared with the person's own earlier checks only. It is not a medical
 * test and makes no claim about health.
 *
 * Battery rules: sensors and timer exist only while a check runs (at most
 * 105 s). The screen is held for that time and a few seconds more to read the
 * result. Leaving the page or turning the screen off ends all of it.
 */

#ifndef WELLNESSCHECK_H
#define WELLNESSCHECK_H

#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantMap>
#include <QVector>

#include "metrics/wellnessmetrics.h"
#include "sensors/sensorlabbackend.h"

class HealthRecordManager;

class WellnessCheck : public QObject
{
    Q_OBJECT

    // "idle", "settling" (waiting for the pulse), "measuring" or "failed".
    Q_PROPERTY(QString state READ state NOTIFY stateChanged)
    Q_PROPERTY(bool running READ isRunning NOTIFY stateChanged)
    // Why the last check failed: "pulse", "signal", "sensor" or "".
    Q_PROPERTY(QString failure READ failure NOTIFY stateChanged)
    Q_PROPERTY(double progress READ progress NOTIFY ticked)
    Q_PROPERTY(int secondsLeft READ secondsLeft NOTIFY ticked)
    Q_PROPERTY(int livePulse READ livePulse NOTIFY ticked)
    // The newest check: atMs, pulse, low, high, still and quality (percent),
    // breathing (0 = not clear), verdict ("learning", "usual", "higher",
    // "lower"), daysLeft, usualLow, usualHigh. Empty before the first check.
    Q_PROPERTY(QVariantMap result READ result NOTIFY resultChanged)
    // Last night and readiness, shown beside the result.
    Q_PROPERTY(QVariantMap context READ context NOTIFY contextChanged)

public:
    explicit WellnessCheck(QObject *parent = nullptr);
    ~WellnessCheck() override;

    // Not owned. nullptr detaches and cancels.
    void setBackend(SensorLabBackend *backend);
    // Not owned. Without it results are shown but not kept.
    void setHealthRecordManager(HealthRecordManager *records);
    void setDisplayVisible(bool visible);
    void setContext(const QVariantMap &context);
    void setDurations(int settleMs, int measureMs);

    QString state() const;
    bool isRunning() const
    { return m_state == Settling || m_state == Measuring; }
    QString failure() const { return m_failure; }
    double progress() const;
    int secondsLeft() const;
    int livePulse() const { return m_livePulse; }
    bool holdsScreen() const { return m_holdsScreen; }
    QVariantMap result() const { return m_result; }
    QVariantMap context() const { return m_context; }

    Q_INVOKABLE void start();
    Q_INVOKABLE void cancel();
    // Reads the earlier checks from the health store.
    Q_INVOKABLE void load();

signals:
    void stateChanged();
    void ticked();
    void resultChanged();
    void contextChanged();
    void holdsScreenChanged();

private:
    enum State { Idle, Settling, Measuring, Failed };

    void onReading(const QString &id, qint64 tsMs,
                   const QVector<double> &channels);
    void onStreamState(const QString &id, int state);
    void onTick();
    void finish();
    void updateHold();
    void end(State state, const QString &failure = QString());
    void judge(QVariantMap *result) const;
    void store(const QVariantMap &result);

    QPointer<SensorLabBackend> m_backend;
    QPointer<HealthRecordManager> m_records;
    State m_state = Idle;
    QString m_failure;
    QTimer m_tick;
    QTimer m_reading;  // time to read the result
    bool m_holdsScreen = false;
    QElapsedTimer m_clock;
    int m_settleMs = 45000;
    int m_measureMs = 60000;
    bool m_displayVisible = true;

    int m_livePulse = 0;
    int m_readings = 0;
    QVector<double> m_pulses;
    QVector<WellnessMetrics::Motion> m_motion;

    QVariantMap m_result;
    QVariantMap m_context;
    QVariantList m_history;  // one record per day, oldest first
};

#endif // WELLNESSCHECK_H
