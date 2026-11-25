/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "datapipeline.h"

#include <QDateTime>
#include <QDebug>
#include <cmath>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace {

const float SEA_LEVEL_PRESSURE = 1013.25f;

} // namespace

DataPipeline::DataPipeline(SensorService *sensorService, QObject *parent)
    : QObject(parent)
    , m_sensorService(sensorService)
    , m_recording(false)
    , m_workoutId(-1)
    , m_hrBuffer(360)
    , m_elevationBuffer(600)
    , m_paceBuffer(120)
    , m_cadenceBuffer(120)
    , m_rawElevWindow(10)
    , m_lastLat(0.0)
    , m_lastLon(0.0)
    , m_lastAlt(0.0)
    , m_totalDistance(0.0)
    , m_totalElevationGain(0.0)
    , m_totalSteps(0)
    , m_startSteps(0)
    , m_currentSpeed(0.0f)
    , m_currentAltitude(0.0f)
    , m_lastBaroAltitude(0.0f)
    , m_hasBaroElev(false)
{
    if (m_sensorService) {
        connect(m_sensorService, &SensorService::sensorData,
                this, &DataPipeline::onSensorData);
        connect(m_sensorService, &SensorService::gpsPositionChanged,
                this, &DataPipeline::onGpsPosition);
    }
}

void DataPipeline::setBufferCapacity(SensorService::SensorType type,
                                     int samples)
{
    if (samples <= 0)
        return;
    switch (type) {
    case SensorService::HeartRate:
        m_hrBuffer.reserve(samples);
        break;
    case SensorService::Barometer:
        m_elevationBuffer.reserve(samples);
        break;
    default:
        break;
    }
}

void DataPipeline::startRecording(qint64 workoutId)
{
    reset();
    m_workoutId = workoutId;
    m_recording = true;
    if (m_sensorService)
        m_startSteps = m_sensorService->stepCount();
}

void DataPipeline::stopRecording()
{
    m_recording = false;
}

void DataPipeline::reset()
{
    m_workoutId = -1;
    resetAccumulators();
}

void DataPipeline::pushSample(SensorService::SensorType type,
                             qint64 timestampUs,
                             const float *values,
                             int channelCount)
{
    if (!values || channelCount <= 0)
        return;
    SensorService::SensorSample sample;
    sample.type = type;
    sample.timestampUs = timestampUs;
    sample.channelCount = qMin(channelCount, 4);
    for (int i = 0; i < sample.channelCount; ++i)
        sample.values[i] = values[i];
    for (int i = sample.channelCount; i < 4; ++i)
        sample.values[i] = 0.0f;

    switch (type) {
    case SensorService::HeartRate:
        processHeartRate(sample);
        break;
    case SensorService::Barometer:
        processBarometer(sample);
        break;
    case SensorService::Accelerometer:
        processAccelerometer(sample);
        break;
    case SensorService::StepCount:
        processStepCount(sample);
        break;
    default:
        break;
    }
}

void DataPipeline::pushGPS(qint64 timestampUs, double latitude,
                           double longitude, double altitude,
                           float speed, float bearing)
{
    processGps(timestampUs, latitude, longitude, altitude, speed, bearing);
}

float DataPipeline::currentPace() const
{
    return m_currentSpeed <= 0.01f ? 0.0f : 1000.0f / m_currentSpeed;
}

QVector<float> DataPipeline::elevationSeries() const
{
    QVector<float> series(m_elevationBuffer.count());
    m_elevationBuffer.copyAll(series.data());
    return series;
}

void DataPipeline::onSensorData(
    const SensorService::SensorSample &sample)
{
    if (!m_recording)
        return;
    pushSample(sample.type, sample.timestampUs,
               sample.values, sample.channelCount);
}

void DataPipeline::onGpsPosition(double latitude, double longitude,
                                 double altitude, float speed,
                                 float bearing)
{
    if (m_recording) {
        processGps(QDateTime::currentMSecsSinceEpoch() * 1000,
                   latitude, longitude, altitude, speed, bearing);
    }
}

void DataPipeline::resetAccumulators()
{
    m_hrBuffer.clear();
    m_elevationBuffer.clear();
    m_paceBuffer.clear();
    m_cadenceBuffer.clear();
    m_rawElevWindow.clear();
    m_gpsTrack.clear();
    m_lastLat = 0.0;
    m_lastLon = 0.0;
    m_lastAlt = 0.0;
    m_totalDistance = 0.0;
    m_totalElevationGain = 0.0;
    m_totalSteps = 0;
    m_startSteps = m_sensorService ? m_sensorService->stepCount() : 0;
    m_currentSpeed = 0.0f;
    m_currentAltitude = 0.0f;
    m_lastBaroAltitude = 0.0f;
    m_hasBaroElev = false;
}

void DataPipeline::processHeartRate(
    const SensorService::SensorSample &sample)
{
    const float bpm = sample.values[0];
    if (bpm < 30.0f || bpm > 220.0f)
        return;
    m_hrBuffer.push(bpm);
    emit hrUpdated(static_cast<int>(bpm));
}

void DataPipeline::processBarometer(
    const SensorService::SensorSample &sample)
{
    const float altitude = baroAltitude(sample.values[0]);
    m_rawElevWindow.push(altitude);
    const float smoothed = m_rawElevWindow.mean();
    m_currentAltitude = smoothed;
    m_elevationBuffer.push(smoothed);
    m_hasBaroElev = true;

    if (m_lastBaroAltitude > 0.0f) {
        const float delta = smoothed - m_lastBaroAltitude;
        if (delta > 1.0f)
            m_totalElevationGain += delta;
    }
    m_lastBaroAltitude = smoothed;
    emit elevationUpdated(m_totalElevationGain, m_currentAltitude);
}

void DataPipeline::processAccelerometer(
    const SensorService::SensorSample &sample)
{
    Q_UNUSED(sample);
}

void DataPipeline::processStepCount(
    const SensorService::SensorSample &sample)
{
    const int currentSteps = static_cast<int>(sample.values[0]);
    m_totalSteps = qMax(0, currentSteps - m_startSteps);
    emit stepsUpdated(m_totalSteps);
}

void DataPipeline::processGps(qint64 timestampUs, double latitude,
                              double longitude, double altitude,
                              float speed, float bearing)
{
    Q_UNUSED(bearing);

    if (m_lastLat != 0.0 && m_lastLon != 0.0) {
        const double distance =
            haversineDistance(m_lastLat, m_lastLon, latitude, longitude);
        if (distance > 1.0 && distance < 1000.0)
            m_totalDistance += distance;
    }

    if (!m_hasBaroElev) {
        m_currentAltitude = static_cast<float>(altitude);
        m_elevationBuffer.push(m_currentAltitude);
        if (m_lastAlt > 0.0) {
            const double delta = altitude - m_lastAlt;
            if (delta > 1.0)
                m_totalElevationGain += delta;
        }
        m_lastAlt = altitude;
        emit elevationUpdated(m_totalElevationGain, m_currentAltitude);
    }

    m_lastLat = latitude;
    m_lastLon = longitude;
    m_currentSpeed = speed;
    const float pace = speed > 0.1f ? 1000.0f / speed : 0.0f;
    m_paceBuffer.push(pace);
    emit distanceUpdated(m_totalDistance);
    emit paceUpdated(pace);

    GpsTrackPoint point;
    point.timestampUs = timestampUs;
    point.latitude = latitude;
    point.longitude = longitude;
    point.altitude = altitude;
    point.speed = speed;
    m_gpsTrack.append(point);
}

float DataPipeline::baroAltitude(float pressureHPa) const
{
    if (pressureHPa <= 0.0f)
        return 0.0f;
    return 44330.0f
        * (1.0f - std::pow(pressureHPa / SEA_LEVEL_PRESSURE, 0.19029f));
}

double DataPipeline::haversineDistance(double lat1, double lon1,
                                       double lat2, double lon2) const
{
    const double radius = 6371000.0;
    const double dLat = (lat2 - lat1) * M_PI / 180.0;
    const double dLon = (lon2 - lon1) * M_PI / 180.0;
    const double a =
        std::sin(dLat / 2.0) * std::sin(dLat / 2.0)
        + std::cos(lat1 * M_PI / 180.0)
            * std::cos(lat2 * M_PI / 180.0)
            * std::sin(dLon / 2.0) * std::sin(dLon / 2.0);
    const double c = 2.0 * std::atan2(std::sqrt(a),
                                     std::sqrt(1.0 - a));
    return radius * c;
}
