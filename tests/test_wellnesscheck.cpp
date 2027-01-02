/*
 * Copyright (C) 2027 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The one minute wellness check: the breathing and stillness calculations
 * on made-up arm movement, and the life of a check against the simulated
 * sensors. Keeping and comparing results is tested in test_companion.
 */

#include <QSignalSpy>
#include <QtTest>

#include <cmath>
#include <random>

#include "domain/wellnesscheck.h"
#include "sensors/sensorlabmodel.h"
#include "wellness/quietbackend.h"

using WellnessMetrics::Motion;

namespace {

// A watch on a resting hand: gravity, sensor noise, a slow drift and the
// stomach tilting the watch `perMinute` times a minute.
QVector<Motion> restingHand(double perMinute, double tilt, int seconds = 60)
{
    std::mt19937 random(7);
    std::normal_distribution<double> noise(0.0, 0.02);
    QVector<Motion> out;
    for (int i = 0; i < seconds * 10; ++i) {
        const double t = i / 10.0;
        const double breath =
            tilt * std::sin(2.0 * M_PI * perMinute / 60.0 * t);
        out.append({1000 + i * 100,
                    1.0 + 0.6 * breath + 0.002 * t + noise(random),
                    -2.0 + 0.8 * breath + noise(random),
                    9.5 - 0.1 * breath + noise(random)});
    }
    return out;
}

void feedMotion(QuietBackend *sim, const QVector<Motion> &motion)
{
    for (const Motion &m : motion)
        sim->injectReading(SensorLab::Id::Accelerometer, m.tsMs,
                           {m.x, m.y, m.z});
}

}  // namespace

class TestWellnessCheck : public QObject
{
    Q_OBJECT

private slots:
    void breathingRate_data()
    {
        QTest::addColumn<double>("perMinute");
        for (double rate : {7.0, 10.0, 14.0, 18.0, 24.0})
            QTest::newRow(qPrintable(QString::number(rate))) << rate;
    }

    void breathingRate()
    {
        QFETCH(double, perMinute);
        const auto found =
            WellnessMetrics::breathing(restingHand(perMinute, 0.12));
        QVERIFY2(std::abs(found.perMinute - perMinute) <= 1.0,
                 qPrintable(QString::number(found.perMinute)));
    }

    void noRateWithoutARhythm()
    {
        QCOMPARE(WellnessMetrics::breathing(restingHand(14, 0.0)).perMinute,
                 0.0);
        QCOMPARE(WellnessMetrics::breathing({}).perMinute, 0.0);
        // 20 s are too short.
        QCOMPARE(WellnessMetrics::breathing(
                     restingHand(14, 0.12, 20)).perMinute, 0.0);
    }

    void movementIsLeftOut()
    {
        QVector<Motion> samples = restingHand(14, 0.12);
        // The arm moves from second 10 to second 20.
        for (int i = 100; i < 200; ++i)
            samples[i].x += i % 2 ? 4.0 : -4.0;
        const auto found = WellnessMetrics::breathing(samples);
        QVERIFY2(std::abs(found.perMinute - 14.0) <= 1.0,
                 qPrintable(QString::number(found.perMinute)));
        QVERIFY(std::abs(WellnessMetrics::stillness(samples) - 50.0 / 60.0)
                < 0.03);
        QCOMPARE(WellnessMetrics::stillness(restingHand(14, 0.12)), 1.0);

        // Moving all the time leaves nothing to read.
        for (int i = 0; i < samples.size(); ++i)
            samples[i].x += i % 2 ? 4.0 : -4.0;
        QCOMPARE(WellnessMetrics::breathing(samples).perMinute, 0.0);
    }

    void usualRange()
    {
        QCOMPARE(WellnessMetrics::usual({60, 62}).daysLeft, 1);
        QVERIFY(!WellnessMetrics::usual({60, 62}).known);
        const auto steady = WellnessMetrics::usual({60, 61, 62});
        QVERIFY(steady.known);
        QCOMPARE(steady.low, 55.0);
        QCOMPARE(steady.high, 67.0);
        // One odd day widens the range but does not move its middle.
        const auto odd = WellnessMetrics::usual({60, 61, 62, 61, 95});
        QCOMPARE((odd.low + odd.high) / 2.0, 61.0);
        QVERIFY(odd.high > steady.high);
    }

    void aCompleteCheck()
    {
        QuietBackend sim;
        WellnessCheck check;
        check.setBackend(&sim);
        check.setDurations(5000, 300);
        QSignalSpy results(&check, &WellnessCheck::resultChanged);

        check.start();
        QCOMPARE(check.state(), QStringLiteral("settling"));
        QCOMPARE(sim.running.size(), 2);

        // No pulse yet: the minute does not start.
        sim.injectReading(SensorLab::Id::HeartRate, 1, {0.0, 1.0});
        QCOMPARE(check.state(), QStringLiteral("settling"));
        sim.injectReading(SensorLab::Id::HeartRate, 2, {61.0, 3.0});
        QCOMPARE(check.state(), QStringLiteral("measuring"));
        QCOMPARE(check.livePulse(), 61);

        feedMotion(&sim, restingHand(14, 0.12));
        for (int i = 0; i < 20; ++i)
            sim.injectReading(SensorLab::Id::HeartRate, 3 + i,
                              {60.0 + i % 5, 3.0});
        sim.injectReading(SensorLab::Id::HeartRate, 90, {0.0, 0.0});

        QVERIFY(results.wait(2000));
        const QVariantMap result = check.result();
        QCOMPARE(result.value("pulse").toInt(), 62);
        QCOMPARE(result.value("low").toInt(), 60);
        QCOMPARE(result.value("high").toInt(), 64);
        QCOMPARE(result.value("breathing").toInt(), 14);
        QCOMPARE(result.value("still").toInt(), 100);
        QCOMPARE(result.value("quality").toInt(), 95);
        QCOMPARE(result.value("verdict").toString(),
                 QStringLiteral("learning"));
        QCOMPARE(check.state(), QStringLiteral("idle"));
        QVERIFY(sim.running.isEmpty());
        // Time to read it, unless the page is left or the screen goes off.
        QVERIFY(check.holdsScreen());
        check.cancel();
        QVERIFY(!check.holdsScreen());
    }

    void failures()
    {
        QuietBackend sim;
        WellnessCheck check;
        QSignalSpy results(&check, &WellnessCheck::resultChanged);

        check.start();  // no sensors at all
        QCOMPARE(check.failure(), QStringLiteral("sensor"));

        check.setBackend(&sim);
        check.setDurations(200, 300);
        check.start();
        QVERIFY(check.failure().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(check.failure(), QStringLiteral("pulse"),
                                  2000);
        QVERIFY(sim.running.isEmpty());

        // The pulse drops out for most of the minute.
        check.start();
        for (int i = 0; i < 30; ++i)
            sim.injectReading(SensorLab::Id::HeartRate, i,
                              {i % 3 ? 0.0 : 61.0, i % 3 ? 0.0 : 3.0});
        QTRY_COMPARE_WITH_TIMEOUT(check.failure(), QStringLiteral("signal"),
                                  2000);
        QVERIFY(sim.running.isEmpty());

        // powerd refuses the pulse sensor.
        check.start();
        emit sim.streamStateChanged(SensorLab::Id::HeartRate,
                                    SensorLabBackend::Denied, QString());
        QCOMPARE(check.failure(), QStringLiteral("sensor"));
        QVERIFY(sim.running.isEmpty());
        QCOMPARE(results.count(), 0);
    }

    void leavingStopsEverything()
    {
        QuietBackend sim;
        WellnessCheck check;
        check.setBackend(&sim);
        QSignalSpy results(&check, &WellnessCheck::resultChanged);

        check.start();
        QVERIFY(check.holdsScreen());
        check.cancel();
        QCOMPARE(check.state(), QStringLiteral("idle"));
        QVERIFY(!check.holdsScreen());
        QVERIFY(sim.running.isEmpty());

        check.start();
        sim.injectReading(SensorLab::Id::HeartRate, 1, {61.0, 3.0});
        check.setDisplayVisible(false);
        QCOMPARE(check.state(), QStringLiteral("idle"));
        QVERIFY(sim.running.isEmpty());
        check.start();  // nothing starts behind a dark screen
        QVERIFY(!check.isRunning());

        check.setDisplayVisible(true);
        check.start();
        check.setBackend(nullptr);
        QVERIFY(!check.isRunning());
        QVERIFY(sim.running.isEmpty());
        QCOMPARE(results.count(), 0);
    }
};

QTEST_MAIN(TestWellnessCheck)
#include "test_wellnesscheck.moc"
