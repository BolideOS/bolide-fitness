/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "sensors/sensorlabmodel.h"

#include <QJsonObject>
#include <QtMath>

#include <algorithm>

namespace SensorLab {

namespace Id {
const QString Accelerometer = QStringLiteral("accelerometer");
const QString Gyroscope = QStringLiteral("gyroscope");
const QString Compass = QStringLiteral("compass");
const QString Magnetometer = QStringLiteral("magnetometer");
const QString HeartRate = QStringLiteral("heart_rate");
const QString StepCount = QStringLiteral("step_count");
const QString Barometer = QStringLiteral("barometer");
const QString AmbientLight = QStringLiteral("ambient_light");
const QString Proximity = QStringLiteral("proximity");
const QString Battery = QStringLiteral("battery");
}

namespace {

Channel ch(const char *key, const char *label, const char *unit, int decimals)
{
    return {QString::fromLatin1(key), QString::fromUtf8(label),
            QString::fromUtf8(unit), decimals};
}

Info info(const QString &id, const char *title, const char *summary,
          const QString &powerdName, int intervalMs,
          const QVector<Channel> &channels)
{
    return {id, QString::fromUtf8(title), QString::fromUtf8(summary),
            powerdName, intervalMs, channels};
}

QVector<Info> buildCatalog()
{
    // Order is the order of the list page. Only sensors that the backend
    // reports as present are shown; the table is not a claim that a watch has
    // all of them. Beluga, for one, has no magnetometer or proximity sensor.
    const QVector<Channel> xyzAccel = {
        ch("x", "X", "m/s²", 2), ch("y", "Y", "m/s²", 2),
        ch("z", "Z", "m/s²", 2)};
    const QVector<Channel> xyzGyro = {
        ch("x", "X", "°/s", 1), ch("y", "Y", "°/s", 1),
        ch("z", "Z", "°/s", 1)};
    const QVector<Channel> xyzMag = {
        ch("x", "X", "µT", 1), ch("y", "Y", "µT", 1),
        ch("z", "Z", "µT", 1)};
    return {
        info(Id::Accelerometer, "Accelerometer",
             "Motion, tilt and g-force", QStringLiteral("accelerometer"),
             200, xyzAccel),
        info(Id::Gyroscope, "Gyroscope", "Rotation rate",
             QStringLiteral("gyroscope"), 200, xyzGyro),
        info(Id::Compass, "Compass", "Heading and calibration",
             QStringLiteral("compass"), 250,
             {ch("heading", "Heading", "°", 0),
              ch("accuracy", "Accuracy", "", 0)}),
        info(Id::Magnetometer, "Magnetometer", "Magnetic field strength",
             QStringLiteral("magnetometer"), 250, xyzMag),
        info(Id::HeartRate, "Heart rate", "Beats per minute and signal",
             QStringLiteral("heart_rate"), 1000,
             {ch("bpm", "Heart rate", "bpm", 0),
              ch("status", "Status", "", 0)}),
        info(Id::StepCount, "Step counter", "Steps and cadence",
             QStringLiteral("step_count"), 1000,
             {ch("steps", "Steps since boot", "steps", 0)}),
        info(Id::Barometer, "Barometer", "Pressure and altitude",
             QStringLiteral("barometer"), 500,
             {ch("pressure", "Pressure", "hPa", 2)}),
        info(Id::AmbientLight, "Light", "Ambient light level",
             QStringLiteral("ambient_light"), 500,
             {ch("lux", "Light", "lux", 0)}),
        info(Id::Proximity, "Proximity", "Near or far",
             QStringLiteral("proximity"), 500,
             {ch("near", "Near", "", 0)}),
        // The battery gauge is read through powerd; it takes no sensor lease.
        info(Id::Battery, "Battery", "Temperature and voltage",
             QString(), 5000,
             {ch("temperature", "Temperature", "°C", 1),
              ch("voltage", "Voltage", "V", 2),
              ch("current", "Current", "mA", 0)}),
    };
}

}  // namespace

const QVector<Info> &catalog()
{
    static const QVector<Info> table = buildCatalog();
    return table;
}

const Info *find(const QString &id)
{
    for (const Info &entry : catalog()) {
        if (entry.id == id)
            return &entry;
    }
    return nullptr;
}

QJsonArray catalogJson()
{
    QJsonArray out;
    for (const Info &entry : catalog()) {
        QJsonObject obj;
        obj[QStringLiteral("schema")] = kSchema;
        obj[QStringLiteral("id")] = entry.id;
        obj[QStringLiteral("title")] = entry.title;
        obj[QStringLiteral("summary")] = entry.summary;
        obj[QStringLiteral("interval_ms")] = entry.intervalMs;
        QJsonArray channels;
        for (const Channel &c : entry.channels) {
            QJsonObject o;
            o[QStringLiteral("key")] = c.key;
            o[QStringLiteral("label")] = c.label;
            o[QStringLiteral("unit")] = c.unit;
            o[QStringLiteral("decimals")] = c.decimals;
            channels.append(o);
        }
        obj[QStringLiteral("channels")] = channels;
        out.append(obj);
    }
    return out;
}

QStringList orderedPresent(const QStringList &present)
{
    QStringList out;
    for (const Info &entry : catalog()) {
        if (present.contains(entry.id))
            out.append(entry.id);
    }
    return out;
}

// ── Derived values ──────────────────────────────────────────────────────────

double gForce(double x, double y, double z)
{
    return qSqrt(x * x + y * y + z * z) / kStandardGravity;
}

double pitchDegrees(double x, double y, double z)
{
    return qRadiansToDegrees(qAtan2(-x, qSqrt(y * y + z * z)));
}

double rollDegrees(double x, double y, double z)
{
    Q_UNUSED(x);
    return qRadiansToDegrees(qAtan2(y, z));
}

QString faceText(double z)
{
    const double g = z / kStandardGravity;
    if (g > 0.8)
        return QStringLiteral("Face up");
    if (g < -0.8)
        return QStringLiteral("Face down");
    return QStringLiteral("On its side");
}

double normalizeDegrees(double degrees)
{
    double d = std::fmod(degrees, 360.0);
    if (d < 0)
        d += 360.0;
    return d;
}

QString cardinal(double degrees)
{
    static const char *const names[] = {"N", "NE", "E", "SE",
                                        "S", "SW", "W", "NW"};
    const int index =
        static_cast<int>(std::floor(normalizeDegrees(degrees) / 45.0 + 0.5))
        % 8;
    return QString::fromLatin1(names[index]);
}

QString accuracyText(int level)
{
    switch (level) {
    case 0: return QStringLiteral("Unreliable");
    case 1: return QStringLiteral("Low");
    case 2: return QStringLiteral("Medium");
    case 3: return QStringLiteral("High");
    default: return QStringLiteral("Unknown");
    }
}

QString lightCategory(double lux)
{
    // Typical illuminance bands, see docs/SENSORS_LAB.md for the source.
    if (lux < 10)
        return QStringLiteral("Dark");
    if (lux < 200)
        return QStringLiteral("Dim");
    if (lux < 1000)
        return QStringLiteral("Indoor");
    if (lux < 10000)
        return QStringLiteral("Bright or overcast");
    return QStringLiteral("Daylight");
}

QString heartRateStatusText(int status, int bpm)
{
    // powerd accepts a reading when status >= 3 and 0 < bpm <= 300.
    if (status < 0)
        return QStringLiteral("Unknown");
    if (bpm <= 0)
        return QStringLiteral("Measuring");
    if (status >= 3)
        return QStringLiteral("Good signal");
    return QStringLiteral("Weak signal");
}

QString earthFieldText(double microTesla)
{
    // Earth's field is roughly 25..65 µT at the surface.
    if (microTesla < 20)
        return QStringLiteral("Weak");
    if (microTesla <= 70)
        return QStringLiteral("Normal");
    return QStringLiteral("Interference");
}

double altitudeMeters(double pressureHPa, double seaLevelHPa)
{
    if (pressureHPa <= 0 || seaLevelHPa <= 0)
        return 0.0;
    return 44330.0 * (1.0 - qPow(pressureHPa / seaLevelHPa, 1.0 / 5.255));
}

double seaLevelFromAltitude(double pressureHPa, double altitudeM)
{
    const double ratio = 1.0 - altitudeM / 44330.0;
    if (pressureHPa <= 0 || ratio <= 0)
        return kStandardSeaLevelHPa;
    return pressureHPa / qPow(ratio, 5.255);
}

// ── AccelUnitDetector ───────────────────────────────────────────────────────

void AccelUnitDetector::observe(double x, double y, double z)
{
    if (m_decided)
        return;
    const double mag = qSqrt(x * x + y * y + z * z);
    if (mag >= 300.0) {
        m_factor = kStandardGravity / 1000.0;  // milli-g, the SensorFW default
        m_decided = true;
    } else if (mag >= 5.0 && mag <= 30.0) {
        m_factor = 1.0;  // already m/s²
        m_decided = true;
    }
    // Anything smaller could be free fall in either unit: keep waiting.
}

double AccelUnitDetector::toMs2() const
{
    return m_factor;
}

// ── StepCadence ─────────────────────────────────────────────────────────────

namespace {
constexpr qint64 kCadenceWindowMs = 60 * 1000;
constexpr qint64 kCadenceMinSpanMs = 5 * 1000;
}

void StepCadence::reset()
{
    m_points.clear();
}

void StepCadence::addSample(qint64 tsMs, double steps)
{
    // Keep the first point of every run of equal counts and the newest one.
    if (m_points.size() >= 2
            && m_points.at(m_points.size() - 1).steps == steps
            && m_points.at(m_points.size() - 2).steps == steps)
        m_points.removeLast();
    m_points.append({tsMs, steps});
    while (m_points.size() > 2
           && tsMs - m_points.at(1).tsMs > kCadenceWindowMs)
        m_points.removeFirst();
}

double StepCadence::stepsPerMinute() const
{
    if (m_points.size() < 2)
        return -1.0;
    const Point first = m_points.first();
    const Point last = m_points.last();
    const qint64 span = last.tsMs - first.tsMs;
    if (span < kCadenceMinSpanMs)
        return -1.0;
    if (last.steps < first.steps)
        return -1.0;
    return (last.steps - first.steps) * 60000.0 / double(span);
}

// ── CompassCalibration ──────────────────────────────────────────────────────

QString CompassCalibration::stateName() const
{
    switch (m_state) {
    case Collecting: return QStringLiteral("collecting");
    case Done: return QStringLiteral("done");
    default: return QStringLiteral("idle");
    }
}

void CompassCalibration::start()
{
    std::fill(std::begin(m_sector), std::end(m_sector), false);
    m_level = -1;
    m_state = Collecting;
}

void CompassCalibration::cancel()
{
    m_state = Idle;
}

void CompassCalibration::feed(double headingDegrees, int level)
{
    if (m_state != Collecting)
        return;
    m_level = level;
    const int sector = static_cast<int>(
        std::floor(normalizeDegrees(headingDegrees) / (360.0 / kSectors)))
        % kSectors;
    m_sector[sector] = true;
    if (sectorsCovered() >= kSectorsNeeded && m_level >= kLevelNeeded)
        m_state = Done;
}

int CompassCalibration::sectorsCovered() const
{
    int n = 0;
    for (bool b : m_sector)
        n += b ? 1 : 0;
    return n;
}

double CompassCalibration::progress() const
{
    if (m_state == Done)
        return 1.0;
    return std::min(1.0, double(sectorsCovered()) / kSectorsNeeded);
}

QVariantList CompassCalibration::sectors() const
{
    QVariantList out;
    for (bool b : m_sector)
        out.append(b);
    return out;
}

QString CompassCalibration::guidance() const
{
    switch (m_state) {
    case Idle:
        return QStringLiteral(
            "Move away from metal, speakers and magnets, then trace a "
            "figure 8 in the air.");
    case Done:
        return QStringLiteral("Calibrated. Accuracy: %1.")
            .arg(accuracyText(m_level));
    case Collecting:
        break;
    }
    if (sectorsCovered() < kSectorsNeeded)
        return QStringLiteral(
            "Trace a figure 8 and tilt the watch every way. %1 of %2 "
            "directions covered.")
            .arg(sectorsCovered()).arg(kSectorsNeeded);
    return QStringLiteral(
        "Keep going. Accuracy is %1; it needs to reach Medium.")
        .arg(accuracyText(m_level));
}

}  // namespace SensorLab
