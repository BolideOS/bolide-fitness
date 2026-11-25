/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef SENSORSERVICE_H
#define SENSORSERVICE_H

#include <QMap>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>

/**
 * @brief Legacy sensor consumer adapter.
 *
 * Production fitness code no longer acquires physical sensors. powerd owns
 * SensorFW, IIO, GPS and sensor leases. This service remains available only
 * for an explicitly requested simulator.
 */
class SensorService : public QObject
{
    Q_OBJECT

public:
    enum SensorType {
        Accelerometer = 0,
        Gyroscope,
        HeartRate,
        PPGRaw,
        Barometer,
        SpO2,
        Temperature,
        Compass,
        AmbientLight,
        GPS,
        StepCount,
        SensorTypeCount
    };
    Q_ENUM(SensorType)

    struct SensorSample {
        SensorType type;
        qint64 timestampUs;
        float values[4];
        int channelCount;
    };

    struct GpsPosition {
        qint64 timestampUs;
        double latitude;
        double longitude;
        double altitude;
        float speed;
        float bearing;
        float accuracy;
    };

    class Backend {
    public:
        virtual ~Backend() = default;
        virtual QString name() const = 0;
        virtual bool initialize() = 0;
        virtual bool startSensor(SensorType type, int intervalMs) = 0;
        virtual bool stopSensor(SensorType type) = 0;
        virtual bool isAvailable(SensorType type) const = 0;
        virtual QList<SensorType> availableSensors() const = 0;
    };

    explicit SensorService(QObject *parent = nullptr);
    explicit SensorService(bool simulationEnabled, QObject *parent = nullptr);
    ~SensorService() override;

    void initialize();

    bool subscribe(SensorType type, int intervalMs);
    bool unsubscribe(SensorType type);
    bool isSubscribed(SensorType type) const;

    bool isAvailable(SensorType type) const;
    QList<SensorType> availableSensors() const;

    int heartRate() const { return m_heartRate; }
    float baroPressure() const { return m_baroPressure; }
    float temperature() const { return m_temperature; }
    int spo2() const { return m_spo2; }
    int stepCount() const { return m_stepCount; }
    GpsPosition lastGpsPosition() const { return m_lastGps; }

    bool isSimulated() const { return m_simulated; }
    void setSimulatedWorkoutType(const QString &type);

signals:
    void sensorData(const SensorSample &sample);
    void heartRateChanged(int bpm);
    void gpsPositionChanged(double lat, double lon, double alt,
                            float speed, float bearing);
    void barometerChanged(float pressureHPa);
    void spo2Changed(int percent);
    void stepCountChanged(int steps);
    void temperatureChanged(float celsius);
    void sensorError(SensorType type, const QString &error);

public slots:
    void onBackendData(const SensorSample &sample);
    void onBackendGps(const GpsPosition &position);

private:
    Backend *simulationBackend() const;
    static QString sensorTypeName(SensorType type);

    QVector<Backend*> m_backends;
    QMap<SensorType, int> m_subscriptions;
    QMap<SensorType, Backend*> m_activeBackend;

    int m_heartRate;
    float m_baroPressure;
    float m_temperature;
    int m_spo2;
    int m_stepCount;
    GpsPosition m_lastGps;

    bool m_simulationRequested;
    bool m_simulated;
    bool m_initialized;
};

class SimulatedBackend : public SensorService::Backend
{
public:
    explicit SimulatedBackend(SensorService *service);
    ~SimulatedBackend() override;

    QString name() const override { return QStringLiteral("simulated"); }
    bool initialize() override;
    bool startSensor(SensorService::SensorType type, int intervalMs) override;
    bool stopSensor(SensorService::SensorType type) override;
    bool isAvailable(SensorService::SensorType type) const override;
    QList<SensorService::SensorType> availableSensors() const override;

    void setWorkoutSimulation(const QString &workoutType);
    void clearWorkoutSimulation();

private:
    SensorService *m_service;
    QMap<SensorService::SensorType, QTimer*> m_timers;
    QString m_workoutType;
    int m_simulatedSteps;
    qint64 m_startTimeUs;
};

#endif
