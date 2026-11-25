/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "sensorservice.h"

#include <QDateTime>
#include <QDebug>
#include <cmath>

SensorService::SensorService(QObject *parent)
    : SensorService(false, parent)
{
}

SensorService::SensorService(bool simulationEnabled, QObject *parent)
    : QObject(parent)
    , m_heartRate(0)
    , m_baroPressure(0.0f)
    , m_temperature(0.0f)
    , m_spo2(0)
    , m_stepCount(0)
    , m_simulationRequested(simulationEnabled)
    , m_simulated(false)
    , m_initialized(false)
{
    m_lastGps = {};
}

SensorService::~SensorService()
{
    for (auto it = m_subscriptions.constBegin();
         it != m_subscriptions.constEnd(); ++it) {
        if (m_activeBackend.contains(it.key()))
            m_activeBackend.value(it.key())->stopSensor(it.key());
    }
    qDeleteAll(m_backends);
}

void SensorService::initialize()
{
    if (m_initialized)
        return;

    if (m_simulationRequested) {
        SimulatedBackend *backend = new SimulatedBackend(this);
        if (backend->initialize()) {
            m_backends.append(backend);
            m_simulated = true;
            qInfo() << "SensorService: explicit simulation backend enabled";
        } else {
            delete backend;
            qWarning() << "SensorService: simulation backend failed to initialize";
        }
    } else {
        qInfo() << "SensorService: physical sensor acquisition is disabled;"
                << "powerd is the sensor owner";
    }

    m_initialized = true;
}

bool SensorService::subscribe(SensorType type, int intervalMs)
{
    if (!m_initialized)
        initialize();

    Backend *backend = simulationBackend();
    if (!backend) {
        const QString error =
            QStringLiteral("Physical sensor acquisition is owned by powerd; ")
            + QStringLiteral("simulation requires --simulate-sensors or ")
            + QStringLiteral("BOLIDE_FITNESS_SIMULATE=1");
        qWarning() << "SensorService:" << sensorTypeName(type) << error;
        emit sensorError(type, error);
        return false;
    }

    if (!backend->startSensor(type, qMax(1, intervalMs))) {
        emit sensorError(type,
            QStringLiteral("Failed to start explicit sensor simulation"));
        return false;
    }

    m_subscriptions[type] = intervalMs;
    m_activeBackend[type] = backend;
    qDebug() << "SensorService: simulated" << sensorTypeName(type)
             << "at" << intervalMs << "ms";
    return true;
}

bool SensorService::unsubscribe(SensorType type)
{
    if (!m_subscriptions.contains(type))
        return false;

    Backend *backend = m_activeBackend.take(type);
    if (backend)
        backend->stopSensor(type);
    m_subscriptions.remove(type);
    return true;
}

bool SensorService::isSubscribed(SensorType type) const
{
    return m_subscriptions.contains(type);
}

bool SensorService::isAvailable(SensorType type) const
{
    Backend *backend = simulationBackend();
    return backend && backend->isAvailable(type);
}

QList<SensorService::SensorType> SensorService::availableSensors() const
{
    Backend *backend = simulationBackend();
    return backend ? backend->availableSensors()
                   : QList<SensorService::SensorType>();
}

void SensorService::onBackendData(const SensorSample &sample)
{
    switch (sample.type) {
    case HeartRate:
        if (sample.channelCount >= 1) {
            const int bpm = static_cast<int>(sample.values[0]);
            if (bpm != m_heartRate) {
                m_heartRate = bpm;
                emit heartRateChanged(bpm);
            }
        }
        break;
    case Barometer:
        if (sample.channelCount >= 1) {
            m_baroPressure = sample.values[0];
            emit barometerChanged(m_baroPressure);
        }
        break;
    case SpO2:
        if (sample.channelCount >= 1) {
            const int percent = static_cast<int>(sample.values[0]);
            if (percent != m_spo2) {
                m_spo2 = percent;
                emit spo2Changed(percent);
            }
        }
        break;
    case Temperature:
        if (sample.channelCount >= 1) {
            m_temperature = sample.values[0];
            emit temperatureChanged(m_temperature);
        }
        break;
    case StepCount:
        if (sample.channelCount >= 1) {
            const int steps = static_cast<int>(sample.values[0]);
            if (steps != m_stepCount) {
                m_stepCount = steps;
                emit stepCountChanged(steps);
            }
        }
        break;
    default:
        break;
    }
    emit sensorData(sample);
}

void SensorService::onBackendGps(const GpsPosition &position)
{
    m_lastGps = position;
    emit gpsPositionChanged(position.latitude, position.longitude,
                            position.altitude, position.speed,
                            position.bearing);
}

SensorService::Backend *SensorService::simulationBackend() const
{
    for (Backend *backend : m_backends) {
        if (backend->name() == QStringLiteral("simulated"))
            return backend;
    }
    return nullptr;
}

void SensorService::setSimulatedWorkoutType(const QString &type)
{
    if (!m_initialized)
        initialize();
    SimulatedBackend *backend =
        dynamic_cast<SimulatedBackend*>(simulationBackend());
    if (backend)
        backend->setWorkoutSimulation(type);
}

QString SensorService::sensorTypeName(SensorType type)
{
    switch (type) {
    case Accelerometer: return QStringLiteral("accelerometer");
    case Gyroscope: return QStringLiteral("gyroscope");
    case HeartRate: return QStringLiteral("heart_rate");
    case PPGRaw: return QStringLiteral("ppg_raw");
    case Barometer: return QStringLiteral("barometer");
    case SpO2: return QStringLiteral("spo2");
    case Temperature: return QStringLiteral("temperature");
    case Compass: return QStringLiteral("compass");
    case AmbientLight: return QStringLiteral("ambient_light");
    case GPS: return QStringLiteral("gps");
    case StepCount: return QStringLiteral("step_count");
    default: return QStringLiteral("unknown");
    }
}

SimulatedBackend::SimulatedBackend(SensorService *service)
    : m_service(service)
    , m_simulatedSteps(0)
    , m_startTimeUs(0)
{
}

SimulatedBackend::~SimulatedBackend()
{
    qDeleteAll(m_timers);
}

bool SimulatedBackend::initialize()
{
    m_startTimeUs = QDateTime::currentMSecsSinceEpoch() * 1000;
    return true;
}

bool SimulatedBackend::startSensor(SensorService::SensorType type,
                                   int intervalMs)
{
    if (m_timers.contains(type))
        delete m_timers.take(type);

    QTimer *timer = new QTimer(m_service);
    timer->setInterval(intervalMs);
    QObject::connect(timer, &QTimer::timeout, [this, type, timer]() {
        SensorService::SensorSample sample;
        sample.type = type;
        sample.timestampUs =
            QDateTime::currentMSecsSinceEpoch() * 1000;
        sample.channelCount = 0;

        const qint64 elapsedSeconds =
            (sample.timestampUs - m_startTimeUs) / 1000000;
        const double phase = static_cast<double>(elapsedSeconds) / 60.0;

        switch (type) {
        case SensorService::HeartRate: {
            int base = m_workoutType.isEmpty() ? 70 : 112;
            if (m_workoutType == QStringLiteral("outdoor_run")
                    || m_workoutType == QStringLiteral("cycling"))
                base = 132;
            sample.values[0] =
                static_cast<float>(base + 10.0 * std::sin(phase * 3.14159));
            sample.channelCount = 1;
            break;
        }
        case SensorService::Barometer:
            sample.values[0] =
                1013.25f - static_cast<float>(std::sin(phase * 0.1) * 5.0);
            sample.channelCount = 1;
            break;
        case SensorService::Accelerometer:
            sample.values[0] = static_cast<float>(
                std::sin(phase * 2.0) * 1.5);
            sample.values[1] = static_cast<float>(
                std::cos(phase * 2.0) * 1.5);
            sample.values[2] =
                9.81f + static_cast<float>(std::sin(phase * 4.0) * 0.3);
            sample.channelCount = 3;
            break;
        case SensorService::Gyroscope:
            sample.values[0] = static_cast<float>(
                std::sin(phase * 3.0) * 0.5);
            sample.values[1] = static_cast<float>(
                std::cos(phase * 3.0) * 0.5);
            sample.values[2] = static_cast<float>(
                std::sin(phase * 1.5) * 0.25);
            sample.channelCount = 3;
            break;
        case SensorService::SpO2:
            sample.values[0] =
                96.0f + static_cast<float>(std::sin(phase * 0.2) * 2.0);
            sample.channelCount = 1;
            break;
        case SensorService::Temperature:
            sample.values[0] =
                36.5f + static_cast<float>(std::sin(phase * 0.05) * 0.5);
            sample.channelCount = 1;
            break;
        case SensorService::StepCount:
            if (!m_workoutType.isEmpty())
                m_simulatedSteps += qMax(1, timer->interval() / 500);
            sample.values[0] =
                static_cast<float>(m_simulatedSteps);
            sample.channelCount = 1;
            break;
        case SensorService::Compass:
            sample.values[0] =
                static_cast<float>(std::fmod(phase * 10.0, 360.0));
            sample.channelCount = 1;
            break;
        default:
            break;
        }

        if (sample.channelCount > 0)
            m_service->onBackendData(sample);

        if (type == SensorService::GPS) {
            SensorService::GpsPosition position;
            position.timestampUs = sample.timestampUs;
            position.latitude =
                48.8566 + std::sin(phase * 0.01) * 0.001;
            position.longitude =
                2.3522 + std::cos(phase * 0.01) * 0.001;
            position.altitude =
                35.0 + std::sin(phase * 0.05) * 20.0;
            position.speed = m_workoutType.isEmpty()
                ? 0.0f
                : 2.5f + static_cast<float>(std::sin(phase) * 0.5);
            position.bearing =
                static_cast<float>(std::fmod(phase * 5.0, 360.0));
            position.accuracy = 5.0f;
            m_service->onBackendGps(position);
        }
    });
    timer->start();
    m_timers.insert(type, timer);
    return true;
}

bool SimulatedBackend::stopSensor(SensorService::SensorType type)
{
    delete m_timers.take(type);
    return true;
}

bool SimulatedBackend::isAvailable(
    SensorService::SensorType type) const
{
    Q_UNUSED(type);
    return true;
}

QList<SensorService::SensorType>
SimulatedBackend::availableSensors() const
{
    QList<SensorService::SensorType> sensors;
    for (int i = 0; i < SensorService::SensorTypeCount; ++i)
        sensors.append(static_cast<SensorService::SensorType>(i));
    return sensors;
}

void SimulatedBackend::setWorkoutSimulation(const QString &workoutType)
{
    m_workoutType = workoutType;
    m_startTimeUs = QDateTime::currentMSecsSinceEpoch() * 1000;
    m_simulatedSteps = 0;
}

void SimulatedBackend::clearWorkoutSimulation()
{
    m_workoutType.clear();
}
