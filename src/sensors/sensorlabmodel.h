/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Sensors Lab data model: the sensor catalogue (static, device independent),
 * the pure derived-value maths and the compass calibration state machine.
 * Nothing in here touches a device, a bus or the event loop.
 */

#ifndef SENSORLABMODEL_H
#define SENSORLABMODEL_H

#include <QJsonArray>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVector>

namespace SensorLab {

// Version of the per-sensor snapshot / catalogue JSON contract. Consumers
// (MicroCore sync, tests) must ignore keys they do not know.
constexpr int kSchema = 1;

// One reported channel of a sensor. Backends deliver values already converted
// to these units, so a page never depends on a board's native units.
struct Channel {
    QString key;
    QString label;
    QString unit;
    int decimals;
};

struct Info {
    QString id;         // stable id, equal to powerd's canonical sensor name
    QString title;
    QString summary;    // one line for the list row
    QString powerdName; // sensor lease name ("" when no lease is needed)
    int intervalMs;     // default sampling interval while the page is open
    QVector<Channel> channels;
};

// Sensor ids. Which of them exist on a watch is decided by the backend.
namespace Id {
extern const QString Accelerometer;
extern const QString Gyroscope;
extern const QString Compass;
extern const QString Magnetometer;
extern const QString HeartRate;
extern const QString StepCount;
extern const QString Barometer;
extern const QString AmbientLight;
extern const QString Proximity;
extern const QString Battery;
}

const QVector<Info> &catalog();
const Info *find(const QString &id);
QJsonArray catalogJson();
// Ids in catalogue order, restricted to the ones in `present`.
QStringList orderedPresent(const QStringList &present);

// ── Derived values (SI inputs: m/s², µT, hPa, degrees) ───────────────────────
constexpr double kStandardGravity = 9.80665;
constexpr double kStandardSeaLevelHPa = 1013.25;

double gForce(double x, double y, double z);
// Android convention: z points out of the screen. Both in degrees.
double pitchDegrees(double x, double y, double z);
double rollDegrees(double x, double y, double z);
QString faceText(double z);
double normalizeDegrees(double degrees);
QString cardinal(double degrees);
QString accuracyText(int level);
QString lightCategory(double lux);
QString heartRateStatusText(int status, int bpm);
QString earthFieldText(double microTesla);

// International Standard Atmosphere, valid below ~11 km.
double altitudeMeters(double pressureHPa, double seaLevelHPa);
double seaLevelFromAltitude(double pressureHPa, double altitudeM);

// SensorFW documents accelerometer values in milli-g, but hybris adaptors
// differ between boards. The unit is guessed from the magnitude of the first
// readings and then kept, so a free fall cannot flip it. The factor converts
// the board's value to m/s².
class AccelUnitDetector
{
public:
    void observe(double x, double y, double z);
    bool decided() const { return m_decided; }
    double toMs2() const;

private:
    bool m_decided = false;
    double m_factor = kStandardGravity / 1000.0;
};

// Steps per minute from cumulative step counts. The step counter reports
// slowly, so the estimate needs two distinct counts; until then it is -1.
class StepCadence
{
public:
    void reset();
    void addSample(qint64 tsMs, double steps);
    double stepsPerMinute() const;

private:
    struct Point {
        qint64 tsMs;
        double steps;
    };
    QVector<Point> m_points;
};

// Figure-8 calibration guidance for the compass. SensorFW calibrates in the
// background and only reports a 0..3 accuracy level, so the state machine
// tracks how widely the watch has been turned (eight 45° heading sectors) and
// that level. It never claims a calibration that the sensor did not report.
class CompassCalibration
{
public:
    enum State { Idle, Collecting, Done };

    static constexpr int kSectors = 8;
    static constexpr int kSectorsNeeded = 6;
    static constexpr int kLevelNeeded = 2;

    State state() const { return m_state; }
    QString stateName() const;

    void start();
    void cancel();
    // Feed one heading (degrees) and the sensor's accuracy level (-1 unknown).
    void feed(double headingDegrees, int level);

    int sectorsCovered() const;
    double progress() const;
    int level() const { return m_level; }
    QVariantList sectors() const;
    QString guidance() const;

private:
    State m_state = Idle;
    bool m_sector[kSectors] = {};
    int m_level = -1;
};

}  // namespace SensorLab

#endif // SENSORLABMODEL_H
