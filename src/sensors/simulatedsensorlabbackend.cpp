/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "sensors/simulatedsensorlabbackend.h"

#include "sensors/sensorlabmodel.h"

#include <QDateTime>
#include <QtMath>

#include <algorithm>

SimulatedSensorLabBackend::SimulatedSensorLabBackend(QObject *parent)
    : SensorLabBackend(parent)
{
    namespace S = SensorLab::Id;
    // The sensors the Beluga watch really has, see powerd GetSensorDiagnostics.
    m_present = SensorLab::orderedPresent(
        {S::Accelerometer, S::Gyroscope, S::Compass, S::HeartRate,
         S::StepCount, S::Barometer, S::AmbientLight, S::Battery});
    m_timer.setTimerType(Qt::CoarseTimer);
    connect(&m_timer, &QTimer::timeout, this, &SimulatedSensorLabBackend::tick);
}

void SimulatedSensorLabBackend::setPresent(const QStringList &ids)
{
    m_present = SensorLab::orderedPresent(ids);
    m_known = true;
    emit presenceChanged();
}

void SimulatedSensorLabBackend::refresh()
{
    QTimer::singleShot(m_refreshDelayMs, this, [this]() {
        m_known = true;
        emit presenceChanged();
    });
}

void SimulatedSensorLabBackend::setStartOutcome(const QString &id,
                                                StreamState state)
{
    m_outcomes.insert(id, state);
}

void SimulatedSensorLabBackend::injectReading(
    const QString &id, qint64 tsMs, const QVector<double> &channels)
{
    emit readingAvailable(id, tsMs, channels);
}

void SimulatedSensorLabBackend::start(const QString &id, int intervalMs)
{
    ++m_startCalls;
    if (!m_present.contains(id))
        return;
    const StreamState outcome = m_outcomes.value(id, Live);
    if (outcome == Denied || outcome == Error) {
        emit streamStateChanged(
            id, outcome,
            outcome == Denied ? QStringLiteral("Access denied")
                              : QStringLiteral("Sensor failed"));
        return;
    }
    if (m_streams.isEmpty())
        m_startedMs = QDateTime::currentMSecsSinceEpoch();
    m_streams.insert(id, std::max(50, intervalMs));
    emit streamStateChanged(id, Live, QString());
    int fastest = 1000;
    for (int ms : m_streams)
        fastest = std::min(fastest, ms);
    m_timer.start(fastest);
}

void SimulatedSensorLabBackend::stop(const QString &id)
{
    ++m_stopCalls;
    if (m_streams.remove(id) > 0)
        emit streamStateChanged(id, Stopped, QString());
    if (m_streams.isEmpty())
        m_timer.stop();
}

void SimulatedSensorLabBackend::stopAll()
{
    const QStringList ids = m_streams.keys();
    for (const QString &id : ids)
        stop(id);
    m_timer.stop();
}

void SimulatedSensorLabBackend::tick()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const double t = double(now - m_startedMs) / 1000.0;
    const QStringList ids = m_streams.keys();
    for (const QString &id : ids)
        emit readingAvailable(id, now, sample(id, t));
}

QVector<double> SimulatedSensorLabBackend::sample(const QString &id,
                                                  double t) const
{
    namespace S = SensorLab::Id;
    const double g = SensorLab::kStandardGravity;
    if (id == S::Accelerometer)
        return {0.6 * qSin(t * 1.3), 0.4 * qCos(t * 0.9),
                g + 0.15 * qSin(t * 2.1)};
    if (id == S::Gyroscope)
        return {8.0 * qSin(t), 5.0 * qCos(t * 0.7), 2.0 * qSin(t * 1.9)};
    if (id == S::Compass)
        return {SensorLab::normalizeDegrees(t * 30.0),
                double(std::min(3, int(t / 4.0)))};
    if (id == S::Magnetometer)
        return {20.0 * qSin(t), -12.0 * qCos(t), -38.0};
    if (id == S::HeartRate)
        return {72.0 + 6.0 * qSin(t / 3.0), 3.0};
    if (id == S::StepCount)
        return {1200.0 + std::floor(t * 1.6)};
    if (id == S::Barometer)
        return {1009.0 + 0.25 * qSin(t / 5.0)};
    if (id == S::AmbientLight)
        return {180.0 + 60.0 * qSin(t / 4.0)};
    if (id == S::Proximity)
        return {std::fmod(t, 6.0) < 3.0 ? 1.0 : 0.0};
    if (id == S::Battery)
        return {31.5, 4.02, -42.0};
    return {};
}
