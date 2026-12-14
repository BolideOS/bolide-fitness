/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Board-specific sensor access for the Sensors Lab. A backend reports which
 * sensors exist on this watch and streams their readings, already converted
 * to the units of the catalogue in sensorlabmodel.h. A sensor a watch lacks
 * is simply never reported, so no page for it appears.
 *
 * Battery rules every backend must follow: nothing runs (no timer, no lease,
 * no bus call) until start() is called, and stop()/stopAll() release
 * everything again.
 */

#ifndef SENSORLABBACKEND_H
#define SENSORLABBACKEND_H

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

class SensorLabBackend : public QObject
{
    Q_OBJECT

public:
    enum StreamState {
        Stopped,
        Starting,
        Live,
        Denied,   // the platform refused access (for example a lease)
        Error     // the sensor or its service failed
    };
    Q_ENUM(StreamState)

    explicit SensorLabBackend(QObject *parent = nullptr);
    ~SensorLabBackend() override;

    virtual QString name() const = 0;

    // Cached answer, never blocks. Empty until presenceKnown().
    virtual QStringList presentSensors() const = 0;
    virtual bool presenceKnown() const = 0;
    // Why no sensors are available ("" when the service is reachable).
    virtual QString offlineReason() const = 0;
    // Asks the platform again. Asynchronous; emits presenceChanged().
    virtual void refresh() = 0;

    virtual void start(const QString &id, int intervalMs) = 0;
    virtual void stop(const QString &id) = 0;
    virtual void stopAll() = 0;

signals:
    void presenceChanged();
    void readingAvailable(const QString &id, qint64 tsMs,
                          const QVector<double> &channels);
    void streamStateChanged(const QString &id, int state,
                            const QString &text);
};

// A backend for builds without sensor access: nothing is present.
class NullSensorLabBackend : public SensorLabBackend
{
    Q_OBJECT

public:
    explicit NullSensorLabBackend(QObject *parent = nullptr)
        : SensorLabBackend(parent) {}

    QString name() const override { return QStringLiteral("none"); }
    QStringList presentSensors() const override { return {}; }
    bool presenceKnown() const override { return true; }
    QString offlineReason() const override
    {
        return QStringLiteral("No sensor service in this build");
    }
    void refresh() override { emit presenceChanged(); }
    void start(const QString &, int) override {}
    void stop(const QString &) override {}
    void stopAll() override {}
};

#endif // SENSORLABBACKEND_H
