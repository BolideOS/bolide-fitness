/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef DATAPIPELINE_H
#define DATAPIPELINE_H

#include "ringbuffer.h"
#include "sensorservice.h"

#include <QObject>
#include <QVector>

/**
 * @brief Legacy in-memory sample adapter.
 *
 * Production workout recording is owned by powerd. This adapter remains for
 * local metric experiments and unit tests and never writes sensor data to the
 * fitness database.
 */
class DataPipeline : public QObject
{
    Q_OBJECT

public:
    explicit DataPipeline(SensorService *sensorService,
                          QObject *parent = nullptr);
    ~DataPipeline() override = default;

    void setBufferCapacity(SensorService::SensorType type, int samples);
    void startRecording(qint64 workoutId);
    void stopRecording();
    void reset();

    bool isRecording() const { return m_recording; }
    qint64 currentWorkoutId() const { return m_workoutId; }

    void pushSample(SensorService::SensorType type, qint64 timestampUs,
                    const float *values, int channelCount);
    void pushGPS(qint64 timestampUs, double latitude, double longitude,
                 double altitude, float speed, float bearing);

    const RingBuffer<float> &hrBuffer() const { return m_hrBuffer; }
    const RingBuffer<float> &elevationBuffer() const
    {
        return m_elevationBuffer;
    }
    const RingBuffer<float> &paceBuffer() const { return m_paceBuffer; }
    const RingBuffer<float> &cadenceBuffer() const { return m_cadenceBuffer; }

    float hrMean(int n = -1) const { return m_hrBuffer.mean(n); }
    float hrMax(int n = -1) const { return m_hrBuffer.max(n); }
    float hrMin(int n = -1) const { return m_hrBuffer.min(n); }
    double totalDistance() const { return m_totalDistance; }
    double distance() const { return m_totalDistance; }
    double totalElevationGain() const { return m_totalElevationGain; }
    double elevationGain() const { return m_totalElevationGain; }
    int totalSteps() const { return m_totalSteps; }
    float currentPace() const;
    float currentSpeed() const { return m_currentSpeed; }
    float currentAltitude() const { return m_currentAltitude; }

    struct GpsTrackPoint {
        qint64 timestampUs;
        double latitude;
        double longitude;
        double altitude;
        float speed;
    };

    const QVector<GpsTrackPoint> &gpsTrack() const { return m_gpsTrack; }
    QVector<float> elevationSeries() const;
    bool hasBarometerElevation() const { return m_hasBaroElev; }

signals:
    void hrUpdated(int bpm);
    void distanceUpdated(double meters);
    void elevationUpdated(double gainMeters, float currentAltitude);
    void paceUpdated(float secPerKm);
    void stepsUpdated(int totalSteps);

private slots:
    void onSensorData(const SensorService::SensorSample &sample);
    void onGpsPosition(double latitude, double longitude, double altitude,
                       float speed, float bearing);

private:
    void resetAccumulators();
    void processHeartRate(const SensorService::SensorSample &sample);
    void processBarometer(const SensorService::SensorSample &sample);
    void processAccelerometer(const SensorService::SensorSample &sample);
    void processStepCount(const SensorService::SensorSample &sample);
    void processGps(qint64 timestampUs, double latitude, double longitude,
                    double altitude, float speed, float bearing);
    double haversineDistance(double lat1, double lon1,
                             double lat2, double lon2) const;
    float baroAltitude(float pressureHPa) const;

    SensorService *m_sensorService;
    bool m_recording;
    qint64 m_workoutId;

    RingBuffer<float> m_hrBuffer;
    RingBuffer<float> m_elevationBuffer;
    RingBuffer<float> m_paceBuffer;
    RingBuffer<float> m_cadenceBuffer;
    RingBuffer<float> m_rawElevWindow;

    QVector<GpsTrackPoint> m_gpsTrack;
    double m_lastLat;
    double m_lastLon;
    double m_lastAlt;
    double m_totalDistance;
    double m_totalElevationGain;
    int m_totalSteps;
    int m_startSteps;
    float m_currentSpeed;
    float m_currentAltitude;
    float m_lastBaroAltitude;
    bool m_hasBaroElev;
};

#endif
