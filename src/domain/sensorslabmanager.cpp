/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "domain/sensorslabmanager.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTextStream>
#include <QTimer>
#include <QtMath>

#include <algorithm>

namespace S = SensorLab;

namespace {

// A reading burst of 5 Hz is shown at most this often.
constexpr qint64 kSnapshotMinGapMs = 200;
// Recording counters feed the glance tile; keep that update rate low.
constexpr qint64 kCounterMinGapMs = 1000;
constexpr int kMaxRecordedSamples = 12000;
constexpr double kSeaLevelMin = 900.0;
constexpr double kSeaLevelMax = 1100.0;

QString num(double v, int decimals)
{
    return QString::number(v, 'f', decimals);
}

QVariantMap textRow(const QString &key, const QString &label,
                    const QString &text, const QString &unit = QString())
{
    QVariantMap m;
    m[QStringLiteral("key")] = key;
    m[QStringLiteral("label")] = label;
    m[QStringLiteral("text")] = text;
    m[QStringLiteral("unit")] = unit;
    return m;
}

QVariantMap numRow(const QString &key, const QString &label, double value,
                   int decimals, const QString &unit)
{
    QVariantMap m = textRow(key, label, num(value, decimals), unit);
    m[QStringLiteral("value")] = value;
    return m;
}

QVariantMap action(const QString &id, const QString &label)
{
    QVariantMap m;
    m[QStringLiteral("id")] = id;
    m[QStringLiteral("label")] = label;
    return m;
}

}  // namespace

SensorsLabManager::SensorsLabManager(QObject *parent)
    : QObject(parent)
{
}

SensorsLabManager::~SensorsLabManager()
{
    stopStream();
}

// ── Backend and list ────────────────────────────────────────────────────────

void SensorsLabManager::setBackend(SensorLabBackend *backend)
{
    if (backend == m_backend)
        return;
    if (m_backend) {
        stopStream();
        disconnect(m_backend, nullptr, this, nullptr);
    }
    m_backend = backend;
    if (m_backend) {
        connect(m_backend, &SensorLabBackend::presenceChanged,
                this, &SensorsLabManager::onPresenceChanged);
        connect(m_backend, &SensorLabBackend::readingAvailable,
                this, &SensorsLabManager::onReading);
        connect(m_backend, &SensorLabBackend::streamStateChanged,
                this, &SensorsLabManager::onStreamState);
    }
    rebuildSensorRows();
    emit sensorsChanged();
    if (!m_current.isEmpty()) {
        updateStreaming();
        publish();
    }
}

bool SensorsLabManager::isReady() const
{
    return m_backend && m_backend->presenceKnown();
}

QString SensorsLabManager::offlineReason() const
{
    if (!m_backend)
        return QStringLiteral("No sensor service");
    return m_backend->offlineReason();
}

void SensorsLabManager::rebuildSensorRows()
{
    m_sensorRows.clear();
    if (!m_backend)
        return;
    for (const QString &id :
         S::orderedPresent(m_backend->presentSensors())) {
        const S::Info *info = S::find(id);
        QVariantMap row;
        row[QStringLiteral("id")] = info->id;
        row[QStringLiteral("title")] = info->title;
        row[QStringLiteral("summary")] = info->summary;
        m_sensorRows.append(row);
    }
}

void SensorsLabManager::ensureSensors()
{
    if (m_backend && (!isReady() || !offlineReason().isEmpty()))
        m_backend->refresh();
}

void SensorsLabManager::refreshSensors()
{
    if (m_backend)
        m_backend->refresh();
}

void SensorsLabManager::onPresenceChanged()
{
    rebuildSensorRows();
    emit sensorsChanged();
    if (!m_current.isEmpty()) {
        updateStreaming();
        publish();
    }
}

// ── Open sensor ─────────────────────────────────────────────────────────────

void SensorsLabManager::resetSensorState()
{
    m_streamState = SensorLabBackend::Stopped;
    m_streamText.clear();
    m_values.clear();
    m_lastTs = 0;
    m_lastPublishTs = 0;
    m_peakG = 0.0;
    m_peakRate = 0.0;
    m_stepsFirst = -1.0;
    m_hrLastValidTs = 0;
    m_cadence.reset();
    m_calibration.cancel();
}

bool SensorsLabManager::openSensor(const QString &id)
{
    if (!S::find(id))
        return false;
    if (m_current == id) {
        updateStreaming();
        return true;
    }
    closeSensor();
    m_current = id;
    resetSensorState();
    emit currentSensorChanged();
    publish();
    updateStreaming();
    return true;
}

void SensorsLabManager::closeSensor()
{
    if (m_current.isEmpty())
        return;
    m_current.clear();
    updateStreaming();
    resetSensorState();
    m_snapshot.clear();
    emit currentSensorChanged();
    emit snapshotChanged();
}

void SensorsLabManager::setPageVisible(bool visible)
{
    if (visible == m_pageVisible)
        return;
    m_pageVisible = visible;
    emit pageVisibleChanged();
    updateStreaming();
}

void SensorsLabManager::setDisplayVisible(bool visible)
{
    if (visible == m_displayVisible)
        return;
    m_displayVisible = visible;
    updateStreaming();
}

// ── Streaming policy ────────────────────────────────────────────────────────

void SensorsLabManager::updateStreaming()
{
    // A sensor the backend has reported as absent is never started.
    const bool present = m_backend
        && (!m_backend->presenceKnown()
            || m_backend->presentSensors().contains(m_current));
    const bool want = present && !m_current.isEmpty()
        && m_pageVisible && m_displayVisible;
    if (want == m_streamWanted)
        return;
    m_streamWanted = want;
    emit streamingChanged();
    if (want) {
        const quint64 generation = ++m_streamGeneration;
        const QString id = m_current;
        m_streamState = SensorLabBackend::Starting;
        m_streamText.clear();
        m_values.clear();  // values from before a pause are stale
        if (m_startDelayMs <= 0) {
            startStreamNow(id, generation);
        } else {
            QTimer::singleShot(m_startDelayMs, this,
                               [this, id, generation]() {
                startStreamNow(id, generation);
            });
        }
    } else {
        stopStream();
    }
    if (!m_current.isEmpty())
        publish();
}

void SensorsLabManager::startStreamNow(const QString &id, quint64 generation)
{
    if (generation != m_streamGeneration || !m_streamWanted
            || m_current != id || !m_backend)
        return;
    const S::Info *info = S::find(id);
    m_startedId = id;
    m_backend->start(id, info ? info->intervalMs : 1000);
}

void SensorsLabManager::stopStream()
{
    ++m_streamGeneration;  // cancels a start that is still pending
    if (!m_startedId.isEmpty() && m_backend)
        m_backend->stop(m_startedId);
    m_startedId.clear();
    m_streamWanted = false;
    m_streamState = SensorLabBackend::Stopped;
    m_calibration.cancel();
    finishRecording();
}

void SensorsLabManager::onStreamState(const QString &id, int state,
                                      const QString &text)
{
    if (id != m_current || state == SensorLabBackend::Stopped)
        return;
    m_streamState = state;
    m_streamText = text;
    if (state == SensorLabBackend::Denied
            || state == SensorLabBackend::Error) {
        m_startedId.clear();  // the backend has already dropped it
        m_calibration.cancel();
        finishRecording();
    }
    publish();
}

void SensorsLabManager::onReading(const QString &id, qint64 tsMs,
                                  const QVector<double> &channels)
{
    if (id != m_current || !m_streamWanted)
        return;
    m_values = channels;
    m_lastTs = tsMs;
    m_streamState = SensorLabBackend::Live;

    bool calibrationChanged = false;
    if (id == S::Id::Accelerometer && channels.size() >= 3) {
        m_peakG = std::max(
            m_peakG, S::gForce(channels[0], channels[1], channels[2]));
    } else if (id == S::Id::Gyroscope && channels.size() >= 3) {
        m_peakRate = std::max(
            m_peakRate, qSqrt(channels[0] * channels[0]
                              + channels[1] * channels[1]
                              + channels[2] * channels[2]));
    } else if (id == S::Id::Compass && channels.size() >= 2) {
        const auto before = m_calibration.state();
        const int sectors = m_calibration.sectorsCovered();
        const int level = m_calibration.level();
        m_calibration.feed(channels[0], int(channels[1]));
        calibrationChanged = before != m_calibration.state()
            || sectors != m_calibration.sectorsCovered()
            || level != m_calibration.level();
    } else if (id == S::Id::HeartRate && channels.size() >= 2) {
        if (channels[0] > 0 && channels[1] >= 3)
            m_hrLastValidTs = tsMs;
    } else if (id == S::Id::StepCount && !channels.isEmpty()) {
        if (m_stepsFirst < 0)
            m_stepsFirst = channels[0];
        m_cadence.addSample(tsMs, channels[0]);
    }

    if (m_recording && id == m_recId) {
        m_recSamples.append({tsMs, channels});
        const bool full = m_recSamples.size() >= kMaxRecordedSamples;
        if (full) {
            finishRecording();
        } else if (tsMs - m_recLastSignalTs >= kCounterMinGapMs) {
            m_recLastSignalTs = tsMs;
            emit sampleCountChanged();
            emit durationChanged();
        }
    }

    if (m_lastPublishTs == 0 || calibrationChanged
            || tsMs - m_lastPublishTs >= kSnapshotMinGapMs) {
        m_lastPublishTs = tsMs;
        publish();
    }
}

// ── Actions ─────────────────────────────────────────────────────────────────

bool SensorsLabManager::perform(const QString &actionId)
{
    if (actionId == QLatin1String("calibrate")) {
        startCalibration();
        return m_calibration.state() != S::CompassCalibration::Idle;
    }
    if (actionId == QLatin1String("calibrate_cancel")) {
        cancelCalibration();
        return true;
    }
    if (actionId == QLatin1String("sea_down")) {
        adjustSeaLevel(-1.0);
        return true;
    }
    if (actionId == QLatin1String("sea_up")) {
        adjustSeaLevel(1.0);
        return true;
    }
    if (actionId == QLatin1String("sea_reset")) {
        resetSeaLevel();
        return true;
    }
    if (actionId == QLatin1String("retry")) {
        if (!m_backend || m_current.isEmpty())
            return false;
        if (!m_backend->offlineReason().isEmpty())
            m_backend->refresh();
        if (m_streamWanted) {
            m_streamState = SensorLabBackend::Starting;
            m_streamText.clear();
            startStreamNow(m_current, ++m_streamGeneration);
            publish();
        }
        return true;
    }
    return false;
}

void SensorsLabManager::startCalibration()
{
    if (m_current != S::Id::Compass)
        return;
    m_calibration.start();
    publish();
}

void SensorsLabManager::cancelCalibration()
{
    m_calibration.cancel();
    if (!m_current.isEmpty())
        publish();
}

void SensorsLabManager::adjustSeaLevel(double deltaHPa)
{
    m_seaLevel = qBound(kSeaLevelMin, m_seaLevel + deltaHPa, kSeaLevelMax);
    if (m_current == S::Id::Barometer)
        publish();
}

void SensorsLabManager::resetSeaLevel()
{
    m_seaLevel = S::kStandardSeaLevelHPa;
    if (m_current == S::Id::Barometer)
        publish();
}

void SensorsLabManager::setSeaLevelFromAltitude(double meters)
{
    if (m_current != S::Id::Barometer || m_values.isEmpty())
        return;
    m_seaLevel = qBound(kSeaLevelMin,
                        S::seaLevelFromAltitude(m_values[0], meters),
                        kSeaLevelMax);
    publish();
}

// ── Recording ───────────────────────────────────────────────────────────────

double SensorsLabManager::recordingDuration() const
{
    if (m_recSamples.size() < 2)
        return 0.0;
    return double(m_recSamples.last().tsMs - m_recSamples.first().tsMs)
        / 1000.0;
}

bool SensorsLabManager::startRecording()
{
    if (m_recording)
        return true;
    if (m_current.isEmpty() || !m_streamWanted)
        return false;
    m_recSamples.clear();
    m_recId = m_current;
    m_recLastSignalTs = 0;
    m_recording = true;
    emit recordingChanged();
    emit sampleCountChanged();
    emit durationChanged();
    publish();
    return true;
}

void SensorsLabManager::stopRecording()
{
    finishRecording();
    if (!m_current.isEmpty())
        publish();
}

void SensorsLabManager::finishRecording()
{
    if (!m_recording)
        return;
    m_recording = false;
    emit recordingChanged();
    emit sampleCountChanged();
    emit durationChanged();
}

QString SensorsLabManager::exportCSV(const QString &filePath)
{
    const S::Info *info = S::find(m_recId);
    if (!info || m_recSamples.isEmpty())
        return QString();
    QString path = filePath;
    if (path.isEmpty()) {
        const QString dir =
            QStandardPaths::writableLocation(QStandardPaths::DataLocation)
            + QStringLiteral("/exports");
        QDir().mkpath(dir);
        path = dir + QStringLiteral("/sensor-%1-%2.csv").arg(
            info->id,
            QDateTime::currentDateTime().toString(
                QStringLiteral("yyyyMMdd-HHmmss")));
    } else {
        QDir().mkpath(QFileInfo(path).absolutePath());
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate
                   | QIODevice::Text))
        return QString();
    QTextStream out(&file);
    QStringList header{QStringLiteral("timestamp_ms")};
    for (const S::Channel &c : info->channels)
        header << c.key;
    out << header.join(QLatin1Char(',')) << '\n';
    for (const RecSample &s : m_recSamples) {
        out << s.tsMs;
        for (double v : s.channels)
            out << ',' << QString::number(v, 'g', 9);
        out << '\n';
    }
    out.flush();
    if (file.error() != QFileDevice::NoError)
        return QString();
    m_lastExportPath = path;
    emit lastExportPathChanged();
    return path;
}

// ── Snapshot (the data contract) ────────────────────────────────────────────

QString SensorsLabManager::stateName(QString *text) const
{
    if (m_current.isEmpty()) {
        *text = QString();
        return QStringLiteral("idle");
    }
    if (!m_backend) {
        *text = QStringLiteral("No sensor service");
        return QStringLiteral("offline");
    }
    if (!m_backend->offlineReason().isEmpty()) {
        *text = m_backend->offlineReason();
        return QStringLiteral("offline");
    }
    if (m_backend->presenceKnown()
            && !m_backend->presentSensors().contains(m_current)) {
        *text = QStringLiteral("Not available on this watch");
        return QStringLiteral("unavailable");
    }
    if (!m_streamWanted) {
        *text = QStringLiteral("Paused while this page is hidden");
        return QStringLiteral("idle");
    }
    switch (m_streamState) {
    case SensorLabBackend::Live:
        if (m_values.isEmpty()) {
            *text = QStringLiteral("Waiting for the first reading");
            return QStringLiteral("waiting");
        }
        *text = QStringLiteral("Live");
        return QStringLiteral("live");
    case SensorLabBackend::Denied:
        *text = m_streamText.isEmpty()
            ? QStringLiteral("Access to this sensor was refused")
            : m_streamText;
        return QStringLiteral("permission");
    case SensorLabBackend::Error:
        *text = m_streamText.isEmpty() ? QStringLiteral("Sensor error")
                                       : m_streamText;
        return QStringLiteral("error");
    default:
        *text = QStringLiteral("Starting");
        return QStringLiteral("waiting");
    }
}

QString SensorsLabManager::channelText(const QString &id, int index,
                                       double value) const
{
    const S::Info *info = S::find(id);
    const int decimals = info && index < info->channels.size()
        ? info->channels[index].decimals : 2;
    if (id == S::Id::Compass) {
        return index == 0 ? num(qRound(S::normalizeDegrees(value)), 0)
                          : S::accuracyText(int(value));
    }
    if (id == S::Id::HeartRate) {
        if (index == 0)
            return value > 0 ? num(value, 0) : QStringLiteral("--");
        const int bpm = m_values.isEmpty() ? 0 : int(m_values[0]);
        return S::heartRateStatusText(int(value), bpm);
    }
    if (id == S::Id::Proximity)
        return value > 0.5 ? QStringLiteral("Near") : QStringLiteral("Far");
    return num(value, decimals);
}

QVariantMap SensorsLabManager::buildSnapshot() const
{
    QVariantMap out;
    const S::Info *info = S::find(m_current);
    if (!info)
        return out;
    const QString id = info->id;
    const bool has = !m_values.isEmpty();

    QString stateText;
    const QString state = stateName(&stateText);
    out[QStringLiteral("schema")] = S::kSchema;
    out[QStringLiteral("id")] = id;
    out[QStringLiteral("title")] = info->title;
    out[QStringLiteral("state")] = state;
    out[QStringLiteral("stateText")] = stateText;
    out[QStringLiteral("available")] =
        state != QLatin1String("unavailable")
        && state != QLatin1String("offline");
    out[QStringLiteral("updatedMs")] = m_lastTs;

    QVariantList values;
    for (int i = 0; i < info->channels.size(); ++i) {
        const S::Channel &c = info->channels[i];
        if (has && i < m_values.size()) {
            QVariantMap row = numRow(c.key, c.label, m_values[i],
                                     c.decimals, c.unit);
            row[QStringLiteral("text")] = channelText(id, i, m_values[i]);
            // Rows whose text is a word carry no unit.
            if (id == S::Id::Compass && i == 1)
                row[QStringLiteral("unit")] = QString();
            values.append(row);
        } else {
            values.append(textRow(c.key, c.label, QStringLiteral("--"),
                                  c.unit));
        }
    }
    out[QStringLiteral("values")] = values;

    QString heroText = QStringLiteral("--");
    QString heroUnit;
    QString heroCaption;
    QVariantList extras;
    QVariantList actions;
    QStringList notes;

    auto v = [&](int i) { return m_values.value(i, 0.0); };

    if (id == S::Id::Accelerometer) {
        heroUnit = QStringLiteral("g");
        notes << QStringLiteral(
            "Gravity reads about 1 g when the watch is still.");
        if (has) {
            const double g = S::gForce(v(0), v(1), v(2));
            heroText = num(g, 2);
            heroCaption = S::faceText(v(2));
            extras << numRow(QStringLiteral("pitch"), QStringLiteral("Pitch"),
                             S::pitchDegrees(v(0), v(1), v(2)), 0,
                             QStringLiteral("°"))
                   << numRow(QStringLiteral("roll"), QStringLiteral("Roll"),
                             S::rollDegrees(v(0), v(1), v(2)), 0,
                             QStringLiteral("°"))
                   << numRow(QStringLiteral("peak_g"),
                             QStringLiteral("Peak force"), m_peakG, 2,
                             QStringLiteral("g"));
        }
    } else if (id == S::Id::Gyroscope) {
        heroUnit = QStringLiteral("°/s");
        heroCaption = QStringLiteral("Total rotation rate");
        if (has) {
            const double rate = qSqrt(v(0) * v(0) + v(1) * v(1) + v(2) * v(2));
            heroText = num(rate, 1);
            extras << numRow(QStringLiteral("peak_rate"),
                             QStringLiteral("Peak rate"), m_peakRate, 1,
                             QStringLiteral("°/s"));
        }
    } else if (id == S::Id::Compass) {
        heroUnit = QStringLiteral("°");
        notes << QStringLiteral(
            "Keep the watch away from metal, speakers and magnets.");
        if (has) {
            heroText = channelText(id, 0, v(0));
            heroCaption = S::cardinal(v(0)) + QStringLiteral(" · ")
                + S::accuracyText(int(v(1))) + QStringLiteral(" accuracy");
        }
        const bool collecting =
            m_calibration.state() == S::CompassCalibration::Collecting;
        actions << (collecting ? action(QStringLiteral("calibrate_cancel"),
                                        QStringLiteral("Stop"))
                               : action(QStringLiteral("calibrate"),
                                        QStringLiteral("Calibrate")));
        QVariantMap cal;
        cal[QStringLiteral("state")] = m_calibration.stateName();
        cal[QStringLiteral("progress")] = m_calibration.progress();
        cal[QStringLiteral("sectors")] = m_calibration.sectors();
        cal[QStringLiteral("sectorsCovered")] = m_calibration.sectorsCovered();
        cal[QStringLiteral("sectorsNeeded")] = S::CompassCalibration::kSectorsNeeded;
        cal[QStringLiteral("guidance")] = m_calibration.guidance();
        // Show what the sensor reports now, also while no calibration runs.
        const int liveLevel = has ? int(v(1)) : m_calibration.level();
        cal[QStringLiteral("level")] = liveLevel;
        cal[QStringLiteral("levelText")] = S::accuracyText(liveLevel);
        out[QStringLiteral("calibration")] = cal;
    } else if (id == S::Id::Magnetometer) {
        heroUnit = QStringLiteral("µT");
        if (has) {
            const double field = qSqrt(v(0) * v(0) + v(1) * v(1) + v(2) * v(2));
            heroText = num(field, 1);
            heroCaption = S::earthFieldText(field);
        }
    } else if (id == S::Id::HeartRate) {
        heroUnit = QStringLiteral("bpm");
        notes << QStringLiteral(
            "The heart rate sensor draws power: it runs only while this "
            "page is open.");
        if (has) {
            heroText = channelText(id, 0, v(0));
            heroCaption = channelText(id, 1, v(1));
            extras << textRow(
                QStringLiteral("last_valid"), QStringLiteral("Last valid"),
                m_hrLastValidTs > 0
                    ? num(double(m_lastTs - m_hrLastValidTs) / 1000.0, 0)
                    : QStringLiteral("none yet"),
                m_hrLastValidTs > 0 ? QStringLiteral("s ago") : QString());
        }
    } else if (id == S::Id::StepCount) {
        heroUnit = QStringLiteral("steps");
        heroCaption = QStringLiteral("Since boot");
        if (has) {
            heroText = num(v(0), 0);
            const double cadence = m_cadence.stepsPerMinute();
            extras << numRow(QStringLiteral("since_open"),
                             QStringLiteral("Since opened"),
                             std::max(0.0, v(0) - m_stepsFirst), 0,
                             QStringLiteral("steps"))
                   << (cadence >= 0
                           ? numRow(QStringLiteral("cadence"),
                                    QStringLiteral("Cadence"), cadence, 0,
                                    QStringLiteral("steps/min"))
                           : textRow(QStringLiteral("cadence"),
                                     QStringLiteral("Cadence"),
                                     QStringLiteral("--"),
                                     QStringLiteral("steps/min")));
        }
    } else if (id == S::Id::Barometer) {
        heroUnit = QStringLiteral("hPa");
        notes << QStringLiteral(
            "Altitude uses the sea level reference below. Set it from the "
            "local weather report for accuracy.");
        if (has) {
            heroText = num(v(0), 1);
            const double alt = S::altitudeMeters(v(0), m_seaLevel);
            heroCaption = QStringLiteral("About %1 m").arg(num(alt, 0));
            extras << numRow(QStringLiteral("altitude"),
                             QStringLiteral("Altitude"), alt, 0,
                             QStringLiteral("m"));
        }
        extras << numRow(QStringLiteral("sea_level"),
                         QStringLiteral("Sea level ref"), m_seaLevel, 1,
                         QStringLiteral("hPa"));
        actions << action(QStringLiteral("sea_down"), QStringLiteral("−1 hPa"))
                << action(QStringLiteral("sea_up"), QStringLiteral("+1 hPa"))
                << action(QStringLiteral("sea_reset"), QStringLiteral("Reset"));
    } else if (id == S::Id::AmbientLight) {
        heroUnit = QStringLiteral("lux");
        if (has) {
            heroText = num(v(0), 0);
            heroCaption = S::lightCategory(v(0));
        }
    } else if (id == S::Id::Proximity) {
        if (has)
            heroText = channelText(id, 0, v(0));
    } else if (id == S::Id::Battery) {
        heroUnit = QStringLiteral("°C");
        heroCaption = QStringLiteral("Battery temperature");
        if (has) {
            heroText = num(v(0), 1);
            extras << numRow(QStringLiteral("power"),
                             QStringLiteral("Power flow"),
                             std::abs(v(1) * v(2)), 0, QStringLiteral("mW"));
        }
    }

    if (state == QLatin1String("permission") || state == QLatin1String("error")
            || state == QLatin1String("offline"))
        actions << action(QStringLiteral("retry"), QStringLiteral("Retry"));

    QVariantMap hero;
    hero[QStringLiteral("text")] = heroText;
    hero[QStringLiteral("unit")] = heroUnit;
    hero[QStringLiteral("caption")] = heroCaption;
    out[QStringLiteral("hero")] = hero;
    out[QStringLiteral("extras")] = extras;
    out[QStringLiteral("actions")] = actions;
    notes << QStringLiteral("Values update only while this page is open.");
    out[QStringLiteral("notes")] = notes;

    QVariantMap rec;
    const bool mine = m_recId == id;
    rec[QStringLiteral("active")] = m_recording && mine;
    rec[QStringLiteral("samples")] = mine ? m_recSamples.size() : 0;
    rec[QStringLiteral("duration")] = mine ? recordingDuration() : 0.0;
    out[QStringLiteral("recording")] = rec;
    return out;
}

void SensorsLabManager::publish()
{
    m_snapshot = buildSnapshot();
    emit snapshotChanged();
}

QString SensorsLabManager::snapshotJson() const
{
    return QString::fromUtf8(QJsonDocument(
        QJsonObject::fromVariantMap(m_snapshot)).toJson(QJsonDocument::Compact));
}

QString SensorsLabManager::catalogJson() const
{
    return QString::fromUtf8(
        QJsonDocument(S::catalogJson()).toJson(QJsonDocument::Compact));
}
