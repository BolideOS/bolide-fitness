/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Production Sensors Lab backend for boards where bolide-powerd owns
 * SensorFW (every BolideOS watch).
 *
 *  - Presence comes from powerd's GetAvailableSensors (plus the battery
 *    gauge), so a sensor the board lacks never shows up.
 *  - A live stream takes a short sensor lease from powerd, which is what
 *    starts SensorFW for that sensor, and reads the current value from the
 *    SensorFW D-Bus getter. The lease has a 30 s TTL and is renewed only
 *    while the stream runs, so a crash cannot leave a sensor running.
 *  - Nothing is scheduled until start() is called; stop() releases the
 *    lease and every timer.
 *
 * All bus traffic is asynchronous.
 */

#ifndef POWERDSENSORLABBACKEND_H
#define POWERDSENSORLABBACKEND_H

#include "sensors/sensorlabbackend.h"
#include "sensors/sensorlabmodel.h"

#include <QDBusConnection>
#include <QDBusServiceWatcher>
#include <QHash>
#include <QTimer>

class QDBusPendingCallWatcher;

class PowerdSensorLabBackend : public SensorLabBackend
{
    Q_OBJECT

public:
    explicit PowerdSensorLabBackend(
        const QDBusConnection &bus = QDBusConnection::systemBus(),
        QObject *parent = nullptr,
        const QString &leasePurpose = QStringLiteral("sensors-lab"));
    ~PowerdSensorLabBackend() override;

    QString name() const override { return QStringLiteral("powerd"); }
    QStringList presentSensors() const override { return m_present; }
    bool presenceKnown() const override { return m_known; }
    QString offlineReason() const override { return m_offlineReason; }
    void refresh() override;
    void start(const QString &id, int intervalMs) override;
    void stop(const QString &id) override;
    void stopAll() override;

    // For tests and diagnostics.
    int leaseCount() const;
    bool timersActive() const;
    void setLeaseRenewIntervalMs(int ms) { m_renewTimer.setInterval(ms); }

    // Converts the flattened reply of the SensorFW getter of `id` to the
    // catalogue channels. Returns an empty vector when it does not fit.
    static QVector<double> convertReading(const QString &id,
                                          const QVector<double> &flat,
                                          SensorLab::AccelUnitDetector *accel);

private:
    struct Stream {
        QString id;
        quint64 token = 0;
        int intervalMs = 0;
        QString leaseId;
        QTimer *poll = nullptr;
        bool inFlight = false;
        bool live = false;
        int failures = 0;
        SensorLab::AccelUnitDetector accel;
    };

    void acquireLease(Stream *s);
    void beginPolling(Stream *s);
    void pollSensor(Stream *s);
    void pollBattery(Stream *s);
    void renewLeases();
    void releaseLease(const QString &leaseId);
    void dropStream(const QString &id, bool emitStopped);
    void failStream(const QString &id, int state, const QString &text);
    void setOffline(const QString &reason);
    Stream *streamFor(const QString &id, quint64 token) const;
    void updateRenewTimer();

    QDBusConnection m_bus;
    QString m_leasePurpose;
    QDBusServiceWatcher m_watcher;
    QStringList m_present;
    bool m_known = false;
    QString m_offlineReason;
    quint64 m_nextToken = 1;
    quint64 m_refreshToken = 0;
    QHash<QString, Stream *> m_streams;
    QTimer m_renewTimer;
};

#endif // POWERDSENSORLABBACKEND_H
