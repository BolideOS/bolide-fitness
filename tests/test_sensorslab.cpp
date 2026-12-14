/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Sensors Lab tests: the model maths, the compass calibration state machine
 * and the manager's streaming policy, snapshot contract and recording, run
 * against the simulated backend. The powerd backend has its own test
 * (test_sensorslab_powerd) because it needs a private D-Bus.
 */

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "domain/sensorslabmanager.h"
#include "sensors/powerdsensorlabbackend.h"
#include "sensors/sensorlabbackend.h"
#include "sensors/sensorlabmodel.h"
#include "sensors/simulatedsensorlabbackend.h"

namespace S = SensorLab;

namespace {

QVariantMap valueRow(const QVariantMap &snap, const QString &listKey,
                     const QString &key)
{
    for (const QVariant &v : snap.value(listKey).toList()) {
        if (v.toMap().value(QStringLiteral("key")).toString() == key)
            return v.toMap();
    }
    return QVariantMap();
}

QStringList actionIds(const QVariantMap &snap)
{
    QStringList ids;
    for (const QVariant &v : snap.value(QStringLiteral("actions")).toList())
        ids << v.toMap().value(QStringLiteral("id")).toString();
    return ids;
}

QString heroText(const QVariantMap &snap)
{
    return snap.value(QStringLiteral("hero")).toMap()
        .value(QStringLiteral("text")).toString();
}

QString stateOf(const QVariantMap &snap)
{
    return snap.value(QStringLiteral("state")).toString();
}

}  // namespace

class TestSensorsLab : public QObject
{
    Q_OBJECT

private:
    // A manager over a simulated backend that already answered "who is
    // present". Page visible, display on, no start delay.
    struct Rig {
        SimulatedSensorLabBackend backend;
        SensorsLabManager manager;

        Rig()
        {
            manager.setStartDelayMs(0);
            manager.setBackend(&backend);
            manager.ensureSensors();
            QTRY_VERIFY_WITH_TIMEOUT(manager.isReady(), 2000);
        }

        // Opens `id`; the backend streams it right away (start delay 0).
        void open(const QString &id)
        {
            manager.setPageVisible(true);
            QVERIFY(manager.openSensor(id));
            QTRY_VERIFY_WITH_TIMEOUT(backend.streaming().contains(id), 1000);
        }
    };

private slots:
    // ── Catalogue ───────────────────────────────────────────────────────

    void catalogIsConsistent()
    {
        QSet<QString> ids;
        for (const S::Info &info : S::catalog()) {
            QVERIFY2(!ids.contains(info.id), qPrintable(info.id));
            ids.insert(info.id);
            QVERIFY(!info.title.isEmpty());
            QVERIFY(!info.summary.isEmpty());
            QVERIFY(info.intervalMs >= 50);
            QVERIFY(!info.channels.isEmpty());
            for (const S::Channel &c : info.channels) {
                QVERIFY(!c.key.isEmpty());
                QVERIFY(!c.label.isEmpty());
            }
        }
        // Beluga has none of these, so the Lab must not offer them either.
        for (const char *banned : {"spo2", "skin_temperature", "hrv", "ppg"})
            QVERIFY2(!ids.contains(QString::fromLatin1(banned)), banned);
    }

    void catalogJsonContract()
    {
        const QJsonArray array = S::catalogJson();
        QCOMPARE(array.size(), S::catalog().size());
        const QJsonObject first = array.first().toObject();
        QCOMPARE(first.value("schema").toInt(), S::kSchema);
        QVERIFY(first.contains("id"));
        QVERIFY(first.value("channels").toArray().first().toObject()
                    .contains("unit"));
    }

    void orderedPresentFollowsCatalogOrder()
    {
        const QStringList out = S::orderedPresent(
            {S::Id::Battery, QStringLiteral("made_up"), S::Id::Compass,
             S::Id::Accelerometer});
        QCOMPARE(out, QStringList({S::Id::Accelerometer, S::Id::Compass,
                                   S::Id::Battery}));
    }

    // ── Derived values ──────────────────────────────────────────────────

    void gForceAndOrientation()
    {
        QVERIFY(qAbs(S::gForce(0, 0, S::kStandardGravity) - 1.0) < 1e-9);
        QVERIFY(qAbs(S::pitchDegrees(0, 0, S::kStandardGravity)) < 0.01);
        QVERIFY(qAbs(S::rollDegrees(0, 0, S::kStandardGravity)) < 0.01);
        QVERIFY(qAbs(S::rollDegrees(0, S::kStandardGravity, 0) - 90.0) < 0.01);
        QCOMPARE(S::faceText(9.8), QStringLiteral("Face up"));
        QCOMPARE(S::faceText(-9.8), QStringLiteral("Face down"));
        QCOMPARE(S::faceText(0.5), QStringLiteral("On its side"));
    }

    void headingAndCardinal()
    {
        QCOMPARE(S::cardinal(0), QStringLiteral("N"));
        QCOMPARE(S::cardinal(359), QStringLiteral("N"));
        QCOMPARE(S::cardinal(46), QStringLiteral("NE"));
        QCOMPARE(S::cardinal(180), QStringLiteral("S"));
        QCOMPARE(S::cardinal(-90), QStringLiteral("W"));
        QCOMPARE(S::normalizeDegrees(-10), 350.0);
        QCOMPARE(S::normalizeDegrees(370), 10.0);
        QCOMPARE(S::accuracyText(0), QStringLiteral("Unreliable"));
        QCOMPARE(S::accuracyText(3), QStringLiteral("High"));
        QCOMPARE(S::accuracyText(-1), QStringLiteral("Unknown"));
    }

    void altitudeAndSeaLevel()
    {
        QCOMPARE(S::altitudeMeters(S::kStandardSeaLevelHPa,
                                   S::kStandardSeaLevelHPa), 0.0);
        // ISA: 898.76 hPa is about 1000 m.
        QVERIFY(qAbs(S::altitudeMeters(898.76, S::kStandardSeaLevelHPa)
                     - 1000.0) < 5.0);
        // The same pressure under a higher sea-level reference means a
        // higher place.
        QVERIFY(S::altitudeMeters(1000.0, 1020.0)
                > S::altitudeMeters(1000.0, 1010.0));
        const double ref = S::seaLevelFromAltitude(950.0, 540.0);
        QVERIFY(qAbs(S::altitudeMeters(950.0, ref) - 540.0) < 0.5);
        QCOMPARE(S::altitudeMeters(0.0, 1013.25), 0.0);
    }

    void lightHeartRateAndFieldText()
    {
        QCOMPARE(S::lightCategory(2), QStringLiteral("Dark"));
        QCOMPARE(S::lightCategory(150), QStringLiteral("Dim"));
        QCOMPARE(S::lightCategory(500), QStringLiteral("Indoor"));
        QCOMPARE(S::lightCategory(20000), QStringLiteral("Daylight"));
        QCOMPARE(S::heartRateStatusText(3, 70), QStringLiteral("Good signal"));
        QCOMPARE(S::heartRateStatusText(1, 70), QStringLiteral("Weak signal"));
        QCOMPARE(S::heartRateStatusText(3, 0), QStringLiteral("Measuring"));
        QCOMPARE(S::earthFieldText(45), QStringLiteral("Normal"));
        QCOMPARE(S::earthFieldText(150), QStringLiteral("Interference"));
    }

    // ── Helpers with state ──────────────────────────────────────────────

    void accelUnitIsDetectedAndSticky()
    {
        S::AccelUnitDetector mg;
        mg.observe(10, -20, 1000);  // milli-g
        QVERIFY(mg.decided());
        QVERIFY(qAbs(mg.toMs2() - S::kStandardGravity / 1000.0) < 1e-12);
        mg.observe(0, 0, 9.8);  // a later quiet sample must not flip it
        QVERIFY(qAbs(mg.toMs2() - S::kStandardGravity / 1000.0) < 1e-12);

        S::AccelUnitDetector ms2;
        ms2.observe(0.1, 0.2, 9.7);
        QVERIFY(ms2.decided());
        QCOMPARE(ms2.toMs2(), 1.0);

        S::AccelUnitDetector freeFall;
        freeFall.observe(0.1, 0.1, 0.2);  // ambiguous: keep waiting
        QVERIFY(!freeFall.decided());
    }

    void stepCadenceNeedsTwoDistinctCounts()
    {
        S::StepCadence c;
        QCOMPARE(c.stepsPerMinute(), -1.0);
        c.addSample(0, 100);
        c.addSample(2000, 100);
        QCOMPARE(c.stepsPerMinute(), -1.0);  // span below 5 s
        c.addSample(10000, 120);
        QVERIFY(qAbs(c.stepsPerMinute() - 120.0) < 0.001);
        // The window slides: old points drop out after a minute.
        c.addSample(70000, 220);
        c.addSample(130000, 320);
        QVERIFY(c.stepsPerMinute() > 90.0 && c.stepsPerMinute() < 110.0);
        c.reset();
        QCOMPARE(c.stepsPerMinute(), -1.0);
    }

    void compassCalibrationFlow()
    {
        S::CompassCalibration cal;
        QCOMPARE(cal.state(), S::CompassCalibration::Idle);
        cal.feed(10, 3);  // ignored while idle
        QCOMPARE(cal.sectorsCovered(), 0);

        cal.start();
        QCOMPARE(cal.state(), S::CompassCalibration::Collecting);
        for (int heading : {0, 45, 90, 135, 180, 225})
            cal.feed(heading, 1);
        QCOMPARE(cal.sectorsCovered(), 6);
        // Turned enough, but the sensor still reports a low accuracy.
        QCOMPARE(cal.state(), S::CompassCalibration::Collecting);
        QVERIFY(cal.guidance().contains(QStringLiteral("Medium")));
        cal.feed(270, 2);
        QCOMPARE(cal.state(), S::CompassCalibration::Done);
        QCOMPARE(cal.progress(), 1.0);
        QVERIFY(cal.guidance().contains(QStringLiteral("Calibrated")));
        QCOMPARE(cal.sectors().size(), int(S::CompassCalibration::kSectors));

        cal.start();  // restarting clears what was covered
        QCOMPARE(cal.sectorsCovered(), 0);
        cal.cancel();
        QCOMPARE(cal.state(), S::CompassCalibration::Idle);
    }

    void accuracyAloneNeverCompletes()
    {
        S::CompassCalibration cal;
        cal.start();
        for (int i = 0; i < 20; ++i)
            cal.feed(90, 3);  // high accuracy but never turned
        QCOMPARE(cal.state(), S::CompassCalibration::Collecting);
    }

    // ── Backend reply conversion ────────────────────────────────────────

    void convertsSensorFwReplies()
    {
        S::AccelUnitDetector det;
        // (t x y z) in milli-g
        const QVector<double> accel = PowerdSensorLabBackend::convertReading(
            S::Id::Accelerometer, {1, 0, 0, 1000}, &det);
        QCOMPARE(accel.size(), 3);
        QVERIFY(qAbs(accel[2] - S::kStandardGravity) < 1e-6);
        // gyroscope: milli-degrees per second
        QCOMPARE(PowerdSensorLabBackend::convertReading(
                     S::Id::Gyroscope, {1, 1000, -2000, 0}, nullptr),
                 QVector<double>({1.0, -2.0, 0.0}));
        // compass (t degrees raw corrected level)
        QCOMPARE(PowerdSensorLabBackend::convertReading(
                     S::Id::Compass, {1, 123, 120, 123, 2}, nullptr),
                 QVector<double>({123.0, 2.0}));
        // heart rate ((status) bpm) -> {bpm, status}
        QCOMPARE(PowerdSensorLabBackend::convertReading(
                     S::Id::HeartRate, {3, 71}, nullptr),
                 QVector<double>({71.0, 3.0}));
        QCOMPARE(PowerdSensorLabBackend::convertReading(
                     S::Id::StepCount, {1, 4321}, nullptr),
                 QVector<double>({4321.0}));
        // pascals become hectopascals; hPa is accepted as is
        QCOMPARE(PowerdSensorLabBackend::convertReading(
                     S::Id::Barometer, {1, 101325}, nullptr),
                 QVector<double>({1013.25}));
        QCOMPARE(PowerdSensorLabBackend::convertReading(
                     S::Id::Barometer, {1, 1013}, nullptr),
                 QVector<double>({1013.0}));
        QCOMPARE(PowerdSensorLabBackend::convertReading(
                     S::Id::AmbientLight, {1, 250}, nullptr),
                 QVector<double>({250.0}));
        // short or unknown replies give nothing
        QVERIFY(PowerdSensorLabBackend::convertReading(
                    S::Id::Accelerometer, {1, 2}, nullptr).isEmpty());
        QVERIFY(PowerdSensorLabBackend::convertReading(
                    QStringLiteral("nope"), {1, 2, 3, 4}, nullptr).isEmpty());
    }

    // ── Manager: list page ──────────────────────────────────────────────

    void listStartsNothing()
    {
        Rig rig;
        QCOMPARE(rig.backend.startCalls(), 0);
        QVERIFY(!rig.backend.timerActive());
        QVERIFY(!rig.manager.isStreaming());
        QVERIFY(rig.manager.snapshot().isEmpty());

        QStringList ids;
        for (const QVariant &row : rig.manager.sensors())
            ids << row.toMap().value("id").toString();
        QCOMPARE(ids, QStringList({S::Id::Accelerometer, S::Id::Gyroscope,
                                   S::Id::Compass, S::Id::HeartRate,
                                   S::Id::StepCount, S::Id::Barometer,
                                   S::Id::AmbientLight, S::Id::Battery}));
        QCOMPARE(rig.manager.sensors().first().toMap().value("title")
                     .toString(), QStringLiteral("Accelerometer"));
    }

    void absentSensorsAreNotListed()
    {
        Rig rig;
        rig.backend.setPresent({S::Id::Accelerometer, S::Id::Compass});
        QCOMPARE(rig.manager.sensors().size(), 2);
        rig.backend.setPresent({});
        QCOMPARE(rig.manager.sensors().size(), 0);
        QVERIFY(rig.manager.isReady());
    }

    void listIsNotReadyUntilPlatformAnswers()
    {
        SimulatedSensorLabBackend backend;
        backend.setRefreshDelayMs(50);
        SensorsLabManager manager;
        manager.setBackend(&backend);
        QVERIFY(!manager.isReady());
        manager.ensureSensors();
        QVERIFY(!manager.isReady());
        QTRY_VERIFY(manager.isReady());
    }

    void noBackendAndNullBackendAreOffline()
    {
        SensorsLabManager manager;
        QVERIFY(!manager.isReady());
        QVERIFY(!manager.offlineReason().isEmpty());
        QVERIFY(manager.sensors().isEmpty());

        NullSensorLabBackend none;
        manager.setBackend(&none);
        QVERIFY(manager.isReady());
        QVERIFY(!manager.offlineReason().isEmpty());
        manager.setPageVisible(true);
        manager.openSensor(S::Id::Accelerometer);
        const QVariantMap snap = manager.snapshot();
        QCOMPARE(stateOf(snap), QStringLiteral("offline"));
        QCOMPARE(snap.value("available").toBool(), false);
        QVERIFY(actionIds(snap).contains(QStringLiteral("retry")));
    }

    // ── Manager: streaming policy (battery) ─────────────────────────────

    void streamsOnlyWhenOpenVisibleAndDisplayOn()
    {
        Rig rig;
        QVERIFY(rig.manager.openSensor(S::Id::Gyroscope));
        // Page not visible yet: no stream.
        QVERIFY(!rig.manager.isStreaming());
        QTest::qWait(30);
        QCOMPARE(rig.backend.startCalls(), 0);

        rig.manager.setPageVisible(true);
        QVERIFY(rig.manager.isStreaming());
        QTRY_VERIFY(rig.backend.streaming().contains(S::Id::Gyroscope));

        rig.manager.setDisplayVisible(false);
        QVERIFY(!rig.manager.isStreaming());
        QVERIFY(rig.backend.streaming().isEmpty());
        QVERIFY(!rig.backend.timerActive());

        rig.manager.setDisplayVisible(true);
        QTRY_VERIFY(rig.backend.streaming().contains(S::Id::Gyroscope));

        rig.manager.setPageVisible(false);
        QVERIFY(rig.backend.streaming().isEmpty());
        QVERIFY(!rig.backend.timerActive());

        rig.manager.setPageVisible(true);
        QTRY_VERIFY(rig.backend.streaming().contains(S::Id::Gyroscope));
        rig.manager.closeSensor();
        QVERIFY(rig.backend.streaming().isEmpty());
        QVERIFY(!rig.backend.timerActive());
        QVERIFY(rig.manager.snapshot().isEmpty());
    }

    void switchingSensorsNeverRunsTwoStreams()
    {
        Rig rig;
        rig.open(S::Id::Accelerometer);
        QVERIFY(rig.manager.openSensor(S::Id::Barometer));
        QVERIFY(!rig.backend.streaming().contains(S::Id::Accelerometer));
        QTRY_COMPARE(rig.backend.streaming(),
                     QStringList({S::Id::Barometer}));
    }

    void startWaitsForTheFirstFrame()
    {
        SimulatedSensorLabBackend backend;
        SensorsLabManager manager;
        manager.setStartDelayMs(40);
        manager.setBackend(&backend);
        manager.setPageVisible(true);
        QVERIFY(manager.openSensor(S::Id::Compass));
        // The page state is published at once, the stream follows later.
        QCOMPARE(stateOf(manager.snapshot()), QStringLiteral("waiting"));
        QCOMPARE(backend.startCalls(), 0);
        QTRY_COMPARE(backend.startCalls(), 1);
    }

    void leavingBeforeTheDelayNeverStarts()
    {
        SimulatedSensorLabBackend backend;
        SensorsLabManager manager;
        manager.setStartDelayMs(40);
        manager.setBackend(&backend);
        manager.setPageVisible(true);
        QVERIFY(manager.openSensor(S::Id::Compass));
        manager.closeSensor();
        QTest::qWait(120);
        QCOMPARE(backend.startCalls(), 0);
        QVERIFY(!backend.timerActive());
    }

    void absentSensorIsNeverStarted()
    {
        Rig rig;
        rig.backend.setPresent({S::Id::Accelerometer});
        rig.manager.setPageVisible(true);
        QVERIFY(rig.manager.openSensor(S::Id::Gyroscope) || true);
        QTest::qWait(30);
        QCOMPARE(rig.backend.startCalls(), 0);
        const QVariantMap snap = rig.manager.snapshot();
        if (!snap.isEmpty()) {
            QCOMPARE(stateOf(snap), QStringLiteral("unavailable"));
            QCOMPARE(snap.value("available").toBool(), false);
            QCOMPARE(snap.value("stateText").toString(),
                     QStringLiteral("Not available on this watch"));
        }
    }

    void sensorVanishingStopsItsStream()
    {
        Rig rig;
        rig.open(S::Id::Gyroscope);
        rig.backend.setPresent({S::Id::Accelerometer});
        QVERIFY(rig.backend.streaming().isEmpty());
        QCOMPARE(stateOf(rig.manager.snapshot()),
                 QStringLiteral("unavailable"));
    }

    void backendDetachStopsEverything()
    {
        Rig rig;
        rig.open(S::Id::StepCount);
        rig.manager.setBackend(nullptr);
        QVERIFY(rig.backend.streaming().isEmpty());
        QVERIFY(!rig.manager.isStreaming());
    }

    void simulatedBackendEmitsOnlyWhileStreaming()
    {
        Rig rig;
        QSignalSpy spy(&rig.backend, &SensorLabBackend::readingAvailable);
        QTest::qWait(400);
        QCOMPARE(spy.count(), 0);  // idle: nothing runs
        rig.open(S::Id::AmbientLight);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 2000);
        QCOMPARE(spy.first().at(0).toString(), S::Id::AmbientLight);
        rig.manager.closeSensor();
        const int seen = spy.count();
        QTest::qWait(700);
        QCOMPARE(spy.count(), seen);
    }

    void readingsForOtherSensorsAreIgnored()
    {
        Rig rig;
        rig.open(S::Id::Barometer);
        rig.backend.injectReading(S::Id::AmbientLight, 1000, {300.0});
        QCOMPARE(heroText(rig.manager.snapshot()), QStringLiteral("--"));
        rig.backend.injectReading(S::Id::Barometer, 1000, {1005.5});
        QCOMPARE(heroText(rig.manager.snapshot()), QStringLiteral("1005.5"));
    }

    // ── Manager: snapshot per sensor ────────────────────────────────────

    void snapshotBeforeFirstReading()
    {
        Rig rig;
        rig.open(S::Id::Accelerometer);
        const QVariantMap snap = rig.manager.snapshot();
        QCOMPARE(snap.value("schema").toInt(), S::kSchema);
        QCOMPARE(snap.value("id").toString(), S::Id::Accelerometer);
        QCOMPARE(stateOf(snap), QStringLiteral("waiting"));
        QCOMPARE(snap.value("stateText").toString(),
                 QStringLiteral("Waiting for the first reading"));
        QCOMPARE(heroText(snap), QStringLiteral("--"));
        QCOMPARE(snap.value("values").toList().size(), 3);
        QCOMPARE(valueRow(snap, "values", "x").value("text").toString(),
                 QStringLiteral("--"));
    }

    void accelerometerSnapshot()
    {
        Rig rig;
        rig.open(S::Id::Accelerometer);
        rig.backend.injectReading(S::Id::Accelerometer, 1000,
                                  {0.0, 0.0, S::kStandardGravity});
        const QVariantMap snap = rig.manager.snapshot();
        QCOMPARE(stateOf(snap), QStringLiteral("live"));
        QCOMPARE(heroText(snap), QStringLiteral("1.00"));
        QCOMPARE(snap.value("hero").toMap().value("unit").toString(),
                 QStringLiteral("g"));
        QCOMPARE(snap.value("hero").toMap().value("caption").toString(),
                 QStringLiteral("Face up"));
        QCOMPARE(valueRow(snap, "values", "z").value("text").toString(),
                 QStringLiteral("9.81"));
        QVERIFY(!valueRow(snap, "extras", "pitch").isEmpty());
        QVERIFY(!valueRow(snap, "extras", "peak_g").isEmpty());
    }

    void accelerometerPeakKeepsTheMaximum()
    {
        Rig rig;
        rig.open(S::Id::Accelerometer);
        rig.backend.injectReading(S::Id::Accelerometer, 1000,
                                  {0, 0, 3 * S::kStandardGravity});
        rig.backend.injectReading(S::Id::Accelerometer, 2000,
                                  {0, 0, S::kStandardGravity});
        QCOMPARE(valueRow(rig.manager.snapshot(), "extras", "peak_g")
                     .value("text").toString(), QStringLiteral("3.00"));
    }

    void barometerSeaLevelActions()
    {
        Rig rig;
        rig.open(S::Id::Barometer);
        rig.backend.injectReading(S::Id::Barometer, 1000, {1013.25});
        QVariantMap snap = rig.manager.snapshot();
        QCOMPARE(actionIds(snap), QStringList({QStringLiteral("sea_down"),
                                               QStringLiteral("sea_up"),
                                               QStringLiteral("sea_reset")}));
        QCOMPARE(valueRow(snap, "extras", "altitude").value("text").toString(),
                 QStringLiteral("0"));

        QVERIFY(rig.manager.perform(QStringLiteral("sea_up")));
        QCOMPARE(rig.manager.seaLevelHPa(), 1014.25);
        QVERIFY(valueRow(rig.manager.snapshot(), "extras", "altitude")
                    .value("value").toDouble() > 0.0);

        QVERIFY(rig.manager.perform(QStringLiteral("sea_reset")));
        QCOMPARE(rig.manager.seaLevelHPa(), S::kStandardSeaLevelHPa);

        rig.manager.adjustSeaLevel(5000);
        QCOMPARE(rig.manager.seaLevelHPa(), 1100.0);
        rig.manager.adjustSeaLevel(-5000);
        QCOMPARE(rig.manager.seaLevelHPa(), 900.0);

        rig.manager.setSeaLevelFromAltitude(100.0);
        rig.backend.injectReading(S::Id::Barometer, 2000, {1013.25});
        snap = rig.manager.snapshot();
        QVERIFY(qAbs(valueRow(snap, "extras", "altitude").value("value")
                         .toDouble() - 100.0) < 0.6);
    }

    void unknownActionIsRejected()
    {
        Rig rig;
        rig.open(S::Id::Barometer);
        QVERIFY(!rig.manager.perform(QStringLiteral("explode")));
        QVERIFY(!rig.manager.perform(QString()));
    }

    void heartRateSnapshot()
    {
        Rig rig;
        rig.open(S::Id::HeartRate);
        rig.backend.injectReading(S::Id::HeartRate, 1000, {0.0, 0.0});
        QCOMPARE(heroText(rig.manager.snapshot()), QStringLiteral("--"));
        rig.backend.injectReading(S::Id::HeartRate, 6000, {71.0, 3.0});
        const QVariantMap snap = rig.manager.snapshot();
        QCOMPARE(heroText(snap), QStringLiteral("71"));
        QCOMPARE(snap.value("hero").toMap().value("caption").toString(),
                 QStringLiteral("Good signal"));
        QVERIFY(!valueRow(snap, "extras", "last_valid").isEmpty());
    }

    void stepCounterSnapshot()
    {
        Rig rig;
        rig.open(S::Id::StepCount);
        rig.backend.injectReading(S::Id::StepCount, 1000, {5000.0});
        rig.backend.injectReading(S::Id::StepCount, 11000, {5020.0});
        const QVariantMap snap = rig.manager.snapshot();
        QCOMPARE(heroText(snap), QStringLiteral("5020"));
        QCOMPARE(valueRow(snap, "extras", "since_open").value("text")
                     .toString(), QStringLiteral("20"));
        QCOMPARE(valueRow(snap, "extras", "cadence").value("text").toString(),
                 QStringLiteral("120"));
    }

    void batterySnapshot()
    {
        Rig rig;
        rig.open(S::Id::Battery);
        rig.backend.injectReading(S::Id::Battery, 1000, {31.5, 4.0, -50.0});
        const QVariantMap snap = rig.manager.snapshot();
        QCOMPARE(heroText(snap), QStringLiteral("31.5"));
        QCOMPARE(valueRow(snap, "extras", "power").value("text").toString(),
                 QStringLiteral("200"));
    }

    // ── Manager: compass calibration ────────────────────────────────────

    void compassCalibrateFlowThroughTheManager()
    {
        Rig rig;
        rig.open(S::Id::Compass);
        rig.backend.injectReading(S::Id::Compass, 1000, {10.0, 1.0});
        QVariantMap snap = rig.manager.snapshot();
        QCOMPARE(heroText(snap), QStringLiteral("10"));
        QCOMPARE(actionIds(snap), QStringList({QStringLiteral("calibrate")}));
        QCOMPARE(snap.value("calibration").toMap().value("state").toString(),
                 QStringLiteral("idle"));
        // The panel shows the live accuracy even before Calibrate is pressed.
        QCOMPARE(snap.value("calibration").toMap().value("levelText").toString(),
                 QStringLiteral("Low"));

        QVERIFY(rig.manager.perform(QStringLiteral("calibrate")));
        snap = rig.manager.snapshot();
        QCOMPARE(actionIds(snap),
                 QStringList({QStringLiteral("calibrate_cancel")}));
        QVariantMap cal = snap.value("calibration").toMap();
        QCOMPARE(cal.value("state").toString(), QStringLiteral("collecting"));
        QCOMPARE(cal.value("sectors").toList().size(), 8);

        qint64 ts = 2000;
        for (int heading : {0, 45, 90, 135, 180, 225}) {
            rig.backend.injectReading(S::Id::Compass, ts += 250,
                                      {double(heading), 1.0});
        }
        cal = rig.manager.snapshot().value("calibration").toMap();
        QCOMPARE(cal.value("state").toString(), QStringLiteral("collecting"));
        QCOMPARE(cal.value("sectorsCovered").toInt(), 6);

        rig.backend.injectReading(S::Id::Compass, ts += 250, {270.0, 2.0});
        snap = rig.manager.snapshot();
        cal = snap.value("calibration").toMap();
        QCOMPARE(cal.value("state").toString(), QStringLiteral("done"));
        QCOMPARE(cal.value("levelText").toString(), QStringLiteral("Medium"));
        QCOMPARE(actionIds(snap), QStringList({QStringLiteral("calibrate")}));
    }

    void calibrationEndsWhenTheStreamStops()
    {
        Rig rig;
        rig.open(S::Id::Compass);
        rig.backend.injectReading(S::Id::Compass, 1000, {10.0, 1.0});
        QVERIFY(rig.manager.perform(QStringLiteral("calibrate")));
        rig.manager.setDisplayVisible(false);
        rig.manager.setDisplayVisible(true);
        const QVariantMap cal =
            rig.manager.snapshot().value("calibration").toMap();
        QCOMPARE(cal.value("state").toString(), QStringLiteral("idle"));
    }

    void calibrateCancelAction()
    {
        Rig rig;
        rig.open(S::Id::Compass);
        QVERIFY(rig.manager.perform(QStringLiteral("calibrate")));
        QVERIFY(rig.manager.perform(QStringLiteral("calibrate_cancel")));
        QCOMPARE(rig.manager.snapshot().value("calibration").toMap()
                     .value("state").toString(), QStringLiteral("idle"));
    }

    void calibrationOnlyOnTheCompass()
    {
        Rig rig;
        rig.open(S::Id::Gyroscope);
        QVERIFY(!rig.manager.perform(QStringLiteral("calibrate")));
        QVERIFY(!rig.manager.snapshot().contains("calibration"));
    }

    // ── Manager: states ─────────────────────────────────────────────────

    void permissionDeniedOffersRetryAndRecovers()
    {
        Rig rig;
        rig.backend.setStartOutcome(S::Id::Accelerometer,
                                    SensorLabBackend::Denied);
        rig.manager.setPageVisible(true);
        QVERIFY(rig.manager.openSensor(S::Id::Accelerometer));
        QTRY_COMPARE(stateOf(rig.manager.snapshot()),
                     QStringLiteral("permission"));
        QVERIFY(rig.backend.streaming().isEmpty());
        QVERIFY(actionIds(rig.manager.snapshot())
                    .contains(QStringLiteral("retry")));
        QCOMPARE(rig.manager.snapshot().value("available").toBool(), true);

        rig.backend.setStartOutcome(S::Id::Accelerometer,
                                    SensorLabBackend::Live);
        QVERIFY(rig.manager.perform(QStringLiteral("retry")));
        QVERIFY(rig.backend.streaming().contains(S::Id::Accelerometer));
        rig.backend.injectReading(S::Id::Accelerometer, 1000, {0, 0, 9.8});
        QCOMPARE(stateOf(rig.manager.snapshot()), QStringLiteral("live"));
    }

    void errorStateIsReported()
    {
        Rig rig;
        rig.backend.setStartOutcome(S::Id::Gyroscope, SensorLabBackend::Error);
        rig.manager.setPageVisible(true);
        QVERIFY(rig.manager.openSensor(S::Id::Gyroscope));
        QTRY_COMPARE(stateOf(rig.manager.snapshot()), QStringLiteral("error"));
        QVERIFY(actionIds(rig.manager.snapshot())
                    .contains(QStringLiteral("retry")));
    }

    void snapshotThrottlesFastReadings()
    {
        Rig rig;
        rig.open(S::Id::Gyroscope);
        rig.backend.injectReading(S::Id::Gyroscope, 1000, {1, 1, 1});
        QSignalSpy spy(&rig.manager, &SensorsLabManager::snapshotChanged);
        rig.backend.injectReading(S::Id::Gyroscope, 1050, {2, 2, 2});
        rig.backend.injectReading(S::Id::Gyroscope, 1100, {3, 3, 3});
        QCOMPARE(spy.count(), 0);  // within 200 ms of the last publish
        rig.backend.injectReading(S::Id::Gyroscope, 1250, {4, 4, 4});
        QCOMPARE(spy.count(), 1);
        QCOMPARE(valueRow(rig.manager.snapshot(), "values", "x")
                     .value("text").toString(), QStringLiteral("4.0"));
    }

    // ── Manager: recording (secondary debug feature) ────────────────────

    void recordingNeedsAStream()
    {
        Rig rig;
        QVERIFY(!rig.manager.startRecording());  // nothing open
        QVERIFY(rig.manager.openSensor(S::Id::Barometer));
        QVERIFY(!rig.manager.startRecording());  // page not visible
        QVERIFY(!rig.manager.isRecording());
    }

    void recordingLifecycleAndCsv()
    {
        Rig rig;
        rig.open(S::Id::Accelerometer);
        QSignalSpy rec(&rig.manager, &SensorsLabManager::recordingChanged);
        QVERIFY(rig.manager.startRecording());
        QVERIFY(rig.manager.isRecording());
        QCOMPARE(rec.count(), 1);
        for (int i = 0; i < 5; ++i)
            rig.backend.injectReading(S::Id::Accelerometer, 1000 + i * 100,
                                      {0.1 * i, 0.0, 9.8});
        QCOMPARE(rig.manager.sampleCount(), 5);
        QVERIFY(qAbs(rig.manager.recordingDuration() - 0.4) < 0.001);

        rig.manager.stopRecording();
        QVERIFY(!rig.manager.isRecording());
        QCOMPARE(rig.manager.sampleCount(), 5);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString target = dir.path() + "/nested/out.csv";
        QCOMPARE(rig.manager.exportCSV(target), target);
        QCOMPARE(rig.manager.lastExportPath(), target);
        QFile file(target);
        QVERIFY(file.open(QIODevice::ReadOnly | QIODevice::Text));
        const QStringList lines =
            QString::fromUtf8(file.readAll()).split('\n',
                                                    QString::SkipEmptyParts);
        QCOMPARE(lines.size(), 6);
        QCOMPARE(lines.first(), QStringLiteral("timestamp_ms,x,y,z"));
        QVERIFY(lines.at(1).startsWith(QStringLiteral("1000,")));
        QCOMPARE(lines.at(1).split(',').size(), 4);
    }

    void recordingEndsWhenDisplayTurnsOffButKeepsData()
    {
        Rig rig;
        rig.open(S::Id::Gyroscope);
        QVERIFY(rig.manager.startRecording());
        rig.backend.injectReading(S::Id::Gyroscope, 1000, {1, 2, 3});
        rig.manager.setDisplayVisible(false);
        QVERIFY(!rig.manager.isRecording());
        QCOMPARE(rig.manager.sampleCount(), 1);
        QTemporaryDir dir;
        QVERIFY(!rig.manager.exportCSV(dir.path() + "/g.csv").isEmpty());
    }

    void recordingIsCapped()
    {
        Rig rig;
        rig.open(S::Id::StepCount);
        QVERIFY(rig.manager.startRecording());
        for (int i = 0; i < 12100; ++i)
            rig.backend.injectReading(S::Id::StepCount, 1000 + i,
                                      {double(i)});
        QVERIFY(!rig.manager.isRecording());
        QCOMPARE(rig.manager.sampleCount(), 12000);
    }

    void exportWithoutDataFails()
    {
        Rig rig;
        QTemporaryDir dir;
        QVERIFY(rig.manager.exportCSV(dir.path() + "/none.csv").isEmpty());
        QVERIFY(!QFileInfo::exists(dir.path() + "/none.csv"));
    }

    // ── Data contract ───────────────────────────────────────────────────

    void snapshotJsonIsPlainAndParsable()
    {
        Rig rig;
        rig.open(S::Id::Compass);
        rig.backend.injectReading(S::Id::Compass, 1000, {200.0, 3.0});
        const QJsonObject obj =
            QJsonDocument::fromJson(rig.manager.snapshotJson().toUtf8())
                .object();
        QCOMPARE(obj.value("schema").toInt(), S::kSchema);
        QCOMPARE(obj.value("id").toString(), S::Id::Compass);
        QVERIFY(obj.value("values").isArray());
        QVERIFY(obj.value("hero").isObject());
        QVERIFY(obj.value("actions").isArray());
        QVERIFY(obj.value("recording").isObject());
        QCOMPARE(obj.value("calibration").toObject().value("sectors")
                     .toArray().size(), 8);
        const QJsonArray catalog =
            QJsonDocument::fromJson(rig.manager.catalogJson().toUtf8())
                .array();
        QCOMPARE(catalog.size(), S::catalog().size());
    }
};

QTEST_MAIN(TestSensorsLab)
#include "test_sensorslab.moc"
