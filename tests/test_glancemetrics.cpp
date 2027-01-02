/*
 * test_glancemetrics.cpp - Unit tests for the GlanceMetrics pure-math
 * library used by the Glance widgets.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <QtTest>
#include <cmath>
#include <limits>

#include "metrics/glancemetrics.h"

using namespace GlanceMetrics;

namespace {
const double kNan = std::numeric_limits<double>::quiet_NaN();
}

class TestGlanceMetrics : public QObject
{
    Q_OBJECT

private slots:
    /* ───────────────────────── A) Running predictions ──────────────── */

    void testVdotFromRace()
    {
        // Daniels' tables give VDOT 49.8 for a 20:00 5K.
        const double vdot = vdotFromRace(5000.0, 20 * 60.0);
        QVERIFY(qAbs(vdot - 49.8) < 0.3);

        QCOMPARE(vdotFromRace(0.0, 1200.0), 0.0);
        QCOMPARE(vdotFromRace(5000.0, 0.0), 0.0);
        QCOMPARE(vdotFromRace(-5000.0, 1200.0), 0.0);
    }

    void testRaceTimeRoundTrip()
    {
        const double vdot = vdotFromRace(5000.0, 1200.0);
        const double t = raceTimeSec(vdot, 5000.0);
        QVERIFY(qAbs(t - 1200.0) < 0.5);

        QCOMPARE(raceTimeSec(0.0, 5000.0), 0.0);
        QCOMPARE(raceTimeSec(50.0, 0.0), 0.0);
    }

    void testPredictRaces()
    {
        const RacePredictions r = predictRaces(50.0);
        // Daniels' VDOT-50 tables: 5K ~19:57, 10K ~41:21, half ~1:31:35,
        // marathon ~3:10:49.
        QVERIFY(qAbs(r.fiveK - (19 * 60 + 57)) < 15.0);
        QVERIFY(qAbs(r.tenK - (41 * 60 + 21)) < 30.0);
        QVERIFY(qAbs(r.half - (1 * 3600 + 31 * 60 + 35)) < 60.0);
        QVERIFY(qAbs(r.marathon - (3 * 3600 + 10 * 60 + 49)) < 120.0);

        const RacePredictions bad = predictRaces(10.0);
        QCOMPARE(bad.fiveK, 0.0);
        QCOMPARE(bad.marathon, 0.0);
        const RacePredictions tooHigh = predictRaces(95.0);
        QCOMPARE(tooHigh.fiveK, 0.0);
    }

    void testRiegel()
    {
        // Mutation guard: this is the exact Riegel (1981) power-law value
        // for a 20:00 5K -> 10K with the standard 1.06 exponent
        // (1200 * 2^1.06 s); if the exponent constant is perturbed, this
        // tight assertion fails. Note this published formula gives
        // 41:41.9, not the rough 41:50 some hand calculations suggest.
        const double t = riegelTimeSec(1200.0, 5000.0, 10000.0);
        QVERIFY(qAbs(t - 2501.918) < 0.01);

        QCOMPARE(riegelTimeSec(0.0, 5000.0, 10000.0), 0.0);
        QCOMPARE(riegelTimeSec(1200.0, 0.0, 10000.0), 0.0);
    }

    void testFormatDuration()
    {
        QCOMPARE(formatDuration(1282.0), QStringLiteral("21:22"));
        QCOMPARE(formatDuration(6307.0), QStringLiteral("1:45:07"));
        QCOMPARE(formatDuration(62.0), QStringLiteral("1:02"));
        QCOMPARE(formatDuration(0.0), QStringLiteral("--"));
        QCOMPARE(formatDuration(-5.0), QStringLiteral("--"));
    }

    /* ──────────────────── B) VO2max rating by age and sex ───────────── */

    void testVo2Rating()
    {
        // Cooper Institute / ACSM-Heyward six-band table (see the citation
        // in glancemetrics.h): for a 30-year-old man, 52 ml/kg/min falls
        // at/above the 30-39 "superior" threshold (52+).
        const Vo2Rating manRating = vo2Rating(52.0, 30, true);
        QCOMPARE(manRating.id, QStringLiteral("superior"));
        QCOMPARE(manRating.band, 5);

        // The same raw value classifies differently for women (40 is
        // "good" for a 30-year-old man, "excellent" for a woman).
        const Vo2Rating manMid = vo2Rating(40.0, 30, true);
        const Vo2Rating womanMid = vo2Rating(40.0, 30, false);
        QCOMPARE(manMid.id, QStringLiteral("good"));
        QCOMPARE(womanMid.id, QStringLiteral("excellent"));
        QVERIFY(manMid.id != womanMid.id);

        // Band must be monotone non-decreasing in vo2max.
        int lastBand = -1;
        for (double v = 10.0; v <= 70.0; v += 1.0) {
            const Vo2Rating r = vo2Rating(v, 45, true);
            QVERIFY(r.band >= lastBand);
            lastBand = r.band;
        }

        const Vo2Rating empty = vo2Rating(0.0, 30, true);
        QCOMPARE(empty.band, -1);
    }

    void testVo2Bands()
    {
        // Same 30-year-old man table as testVo2Rating(): bands must be
        // contiguous and in the same order vo2Rating() uses, except the
        // very-poor floor is clamped to the library's plausible VO2max
        // floor of 15 (not 0).
        const QVector<Vo2Band> bands = vo2Bands(30, true);
        QCOMPARE(bands.size(), 6);
        QCOMPARE(bands.at(0).id, QStringLiteral("very-poor"));
        QCOMPARE(bands.at(0).lo, 15.0);
        QCOMPARE(bands.at(0).hi, 23.0); // first cut: men 30-39 "poor" starts at 23
        QCOMPARE(bands.at(5).id, QStringLiteral("superior"));
        QCOMPARE(bands.at(5).lo, 52.0);
        QCOMPARE(bands.at(5).hi, bands.at(5).lo + 10.0);

        // Each band's hi must equal the next band's lo (contiguous scale),
        // and bands must agree with vo2Rating()'s own classification.
        for (int i = 0; i < 5; ++i)
            QCOMPARE(bands.at(i).hi, bands.at(i + 1).lo);
        for (int i = 1; i < 6; ++i) {
            const Vo2Rating r = vo2Rating(bands.at(i).lo, 30, true);
            QCOMPARE(r.band, i);
        }

        // Sex difference carries through: the same age/value classifies
        // into a different band for women (see testVo2Rating()'s 40
        // ml/kg/min man-vs-woman case).
        const QVector<Vo2Band> womenBands = vo2Bands(30, false);
        QVERIFY(womenBands.at(1).lo != bands.at(1).lo);
    }

    /* ──── C) VO2max estimate from one workout, hiking-time predictor ── */

    void testVo2maxFromWorkout()
    {
        const double v = vo2maxFromWorkout(QStringLiteral("run"), 10000.0, 3600.0,
                                            0.0, 150.0, 55.0, 190.0);
        QVERIFY(qAbs(v - 50.8) < 0.5);

        // Too short a duration, and an out-of-range %HRR, must return 0.
        QCOMPARE(vo2maxFromWorkout(QStringLiteral("run"), 10000.0, 300.0,
                                    0.0, 150.0, 55.0, 190.0), 0.0);
        QCOMPARE(vo2maxFromWorkout(QStringLiteral("run"), 10000.0, 3600.0,
                                    0.0, 60.0, 55.0, 190.0), 0.0);
        QCOMPARE(vo2maxFromWorkout(QStringLiteral("hike"), 0.0, 3600.0,
                                    0.0, 150.0, 55.0, 190.0), 0.0);
    }

    void testHikeTimeSec()
    {
        const HikeInput flat{ 10000.0, 0.0, 0.0 };
        QCOMPARE(hikeTimeSec(flat, 40.0), 7200.0);

        const HikeInput climb{ 10000.0, 600.0, 0.0 };
        QVERIFY(qAbs(hikeTimeSec(climb, 40.0) - 10800.0) < 0.01);

        // Higher fitness -> shorter time (monotone).
        const double t40 = hikeTimeSec(flat, 40.0);
        const double t55 = hikeTimeSec(flat, 55.0);
        const double t70 = hikeTimeSec(flat, 70.0);
        QVERIFY(t55 < t40);
        QVERIFY(t70 < t55);

        QCOMPARE(hikeTimeSecReference(flat), hikeTimeSec(flat, 40.0));

        const HikeInput empty{ 0.0, 0.0, 0.0 };
        QCOMPARE(hikeTimeSec(empty, 40.0), 0.0);
    }

    /* ───────────────── D) Training load, status, effect, recovery ───── */

    void testTrimpBanister()
    {
        // Mutation guard: exact Banister (1991) value for x = 0.7037,
        // 60 * x * 0.64 * e^(1.92x); perturbing the 1.92 (or 0.64)
        // constant breaks this tight assertion.
        const double trimp = trimpBanister(60.0, 150.0, 55.0, 190.0, true);
        QVERIFY(qAbs(trimp - 104.352) < 0.01);

        QCOMPARE(trimpBanister(0.0, 150.0, 55.0, 190.0, true), 0.0);
        QCOMPARE(trimpBanister(60.0, 150.0, 190.0, 190.0, true), 0.0);
    }

    void testTrainingStatus()
    {
        // One crafted 28-day load vector per status, today-first.
        QVector<double> productive = QVector<double>(7, 110.0) + QVector<double>(21, 100.0);
        const StatusResult sProductive = trainingStatus(summariseLoad(productive), kNan, 30);
        QCOMPARE(sProductive.id, QStringLiteral("productive"));

        QVector<double> maintaining = QVector<double>(7, 90.0) + QVector<double>(21, 100.0);
        const StatusResult sMaintaining = trainingStatus(summariseLoad(maintaining), 0.1, 30);
        QCOMPARE(sMaintaining.id, QStringLiteral("maintaining"));

        QVector<double> recovery = QVector<double>(7, 55.0) + QVector<double>(21, 80.0);
        const StatusResult sRecovery = trainingStatus(summariseLoad(recovery), kNan, 30);
        QCOMPARE(sRecovery.id, QStringLiteral("recovery"));

        QVector<double> detraining = QVector<double>(10, 0.0) + QVector<double>(18, 60.0);
        const StatusResult sDetraining = trainingStatus(summariseLoad(detraining), kNan, 40);
        QCOMPARE(sDetraining.id, QStringLiteral("detraining"));

        QVector<double> overreaching = QVector<double>(7, 200.0) + QVector<double>(21, 50.0);
        const StatusResult sOverreaching = trainingStatus(summariseLoad(overreaching), kNan, 30);
        QCOMPARE(sOverreaching.id, QStringLiteral("overreaching"));

        QVector<double> shortHistory(5, 80.0);
        const StatusResult sNoStatus = trainingStatus(summariseLoad(shortHistory), kNan, 3);
        QCOMPARE(sNoStatus.id, QStringLiteral("no-status"));

        // Same vector as "productive" but with a known, clearly falling trend.
        const StatusResult sUnproductive = trainingStatus(summariseLoad(productive), -1.0, 30);
        QCOMPARE(sUnproductive.id, QStringLiteral("unproductive"));

        // An unknown (NaN) trend must never crash, for any ACWR bucket.
        for (const QVector<double> *v : { &productive, &maintaining, &recovery,
                                           &detraining, &overreaching }) {
            const StatusResult s = trainingStatus(summariseLoad(*v), kNan, 30);
            QVERIFY(!s.id.isEmpty());
        }
    }

    void testTrainingEffect()
    {
        const TrainingEffect eq = trainingEffect(100.0, 100.0, 0.0, 0.0);
        QVERIFY(qAbs(eq.aerobic - 1.967) < 0.01);

        const TrainingEffect doubled = trainingEffect(200.0, 100.0, 0.0, 0.0);
        QVERIFY(qAbs(doubled.aerobic - 3.161) < 0.01);

        const TrainingEffect low = trainingEffect(50.0, 100.0, 10.0, 0.0);
        const TrainingEffect high = trainingEffect(50.0, 100.0, 20.0, 0.0);
        QVERIFY(high.anaerobic > low.anaerobic);
        QVERIFY(eq.aerobic <= 5.0 && eq.anaerobic <= 5.0);
        QVERIFY(doubled.aerobic <= 5.0);
    }

    void testRecoveryHoursRemaining()
    {
        const double r100 = recoveryHoursRemaining(100.0, 50.0, 0.0);
        const double r200 = recoveryHoursRemaining(200.0, 50.0, 0.0);
        QVERIFY(r200 > r100);

        const double rLater = recoveryHoursRemaining(100.0, 50.0, 20.0);
        QVERIFY(rLater < r100);

        QCOMPARE(recoveryHoursRemaining(100.0, 50.0, 50.0), 0.0);
    }

    void testLoadFocus()
    {
        QVector<WorkoutLoad> allEasy;
        for (int i = 0; i < 10; ++i)
            allEasy.append({ 50.0, 0.60 });
        const LoadFocus easyFocus = loadFocus(allEasy);
        QVERIFY(easyFocus.suggestionId == QLatin1String("tempo")
                || easyFocus.suggestionId == QLatin1String("intervals"));

        QVector<WorkoutLoad> balanced{ { 60.0, 0.50 }, { 30.0, 0.75 }, { 10.0, 0.90 } };
        const LoadFocus balancedFocus = loadFocus(balanced);
        QCOMPARE(balancedFocus.suggestionId, QStringLiteral("recovery"));

        const LoadFocus emptyFocus = loadFocus(QVector<WorkoutLoad>());
        QCOMPARE(emptyFocus.suggestionId, QStringLiteral("none"));
    }

    /* ───────────────────────── E) Steps, distance, energy ───────────── */

    void testStrideAndBmr()
    {
        QVERIFY(qAbs(strideLengthM(180.0) - 0.7434) < 1e-6);
        QCOMPARE(strideLengthM(0.0), 0.0);

        QCOMPARE(bmrMifflinStJeor(80.0, 180.0, 30.0, true), 1780.0);
        QCOMPARE(bmrMifflinStJeor(60.0, 165.0, 30.0, false), 1320.25);

        const double bf1 = bmrKatchMcArdle(80.0, 15.0);
        const double bf2 = bmrKatchMcArdle(80.0, 25.0);
        QVERIFY(bf1 > bf2); // less body fat -> more lean mass -> higher BMR
        QCOMPARE(bmrKatchMcArdle(0.0, 15.0), 0.0);
    }

    void testKeytelAndWalking()
    {
        const double kcal = keytelKcal(150.0, 60.0, 80.0, 30.0, true);
        QVERIFY(qAbs(kcal - 880.0) < 3.0);
        QCOMPARE(keytelKcal(0.0, 60.0, 80.0, 30.0, true), 0.0);

        QCOMPARE(walkingActiveKcal(5.0, 70.0), 175.0);
        QCOMPARE(walkingActiveKcal(0.0, 70.0), 0.0);
    }

    void testDayEnergy()
    {
        const DayEnergy noon = dayEnergy(1800.0, 12 * 3600.0, 200.0, -1.0);
        QCOMPARE(noon.rest, 900.0);
        QCOMPARE(noon.total, 1100.0);
        QVERIFY(noon.projectedTotal >= noon.total);
        QVERIFY(noon.projectedActive >= noon.active);
    }

    /* ───────────────── F) Sleep score ────────────────────────────────── */

    void testSleepScore()
    {
        SleepInput perfect;
        perfect.totalMin = 450.0;
        perfect.inBedMin = 480.0;
        perfect.deepMin = 0.18 * 450.0;
        perfect.remMin = 0.22 * 450.0;
        perfect.awakeMin = 15.0;
        perfect.bedtimeDeviationMin = 20.0;
        const SleepScore perfectScore = sleepScore(perfect);
        QVERIFY(perfectScore.score >= 90);
        QCOMPARE(perfectScore.id, QStringLiteral("excellent"));

        SleepInput shortNight = perfect;
        shortNight.totalMin = 300.0;
        shortNight.deepMin = 0.18 * 300.0;
        shortNight.remMin = 0.22 * 300.0;
        const SleepScore shortScore = sleepScore(shortNight);
        QVERIFY(shortScore.score < perfectScore.score - 20);

        SleepInput noInBed;
        noInBed.totalMin = 480.0;
        noInBed.inBedMin = 0.0; // unknown
        noInBed.deepMin = 0.18 * 480.0;
        noInBed.remMin = 0.22 * 480.0;
        noInBed.awakeMin = 15.0;
        noInBed.bedtimeDeviationMin = 20.0;
        const SleepScore renormalised = sleepScore(noInBed);
        QVERIFY(renormalised.score >= 95);
        bool efficiencyFound = false;
        for (const SleepComponent &c : renormalised.components) {
            if (c.id == QLatin1String("efficiency")) {
                efficiencyFound = true;
                QVERIFY(!c.available);
            }
        }
        QVERIFY(efficiencyFound);

        // A sensor without a REM stage does not cost a good night its score.
        SleepInput noRem = perfect;
        noRem.remMin = 0.0;
        const SleepScore noRemScore = sleepScore(noRem);
        QVERIFY(noRemScore.score >= 90);
        for (const SleepComponent &c : noRemScore.components)
            QCOMPARE(c.available, c.id != QLatin1String("rem"));
        noRem.deepMin = 0.35 * noRem.totalMin;
        QCOMPARE(sleepScore(noRem).score, noRemScore.score);

        SleepInput zero;
        const SleepScore zeroScore = sleepScore(zero);
        QCOMPARE(zeroScore.score, 0);
        QVERIFY(zeroScore.label.isEmpty());
    }

    /* ───────────────────────── G) Readiness ────────────────────────── */

    void testReadinessCharge()
    {
        ReadinessInput in;
        in.sleepScore = 80.0;
        in.recoveryHoursRemaining = 0.0;
        in.acwr = 1.0;
        in.hasRestingHrDelta = true;
        in.restingHrDelta = 0.0;
        // 100 * (.45*.8 + .25*1 + .15*.84 + .15*1) = 88.6
        const Readiness full = readiness(in);
        QCOMPARE(full.score, 89);
        QCOMPARE(full.id, QStringLiteral("high"));
        QVERIFY(qAbs(full.charge - 88.6) < 1e-9);
        QCOMPARE(full.trainingDrain, 0.0);
        QCOMPARE(full.awakeDrain, 0.0);
        QCOMPARE(full.components.size(), 4);

        // 120 TRIMP costs 30 points and 8 h awake 12: 88.6 - 42 = 46.6.
        in.todayTrimp = 120.0;
        in.hoursAwake = 8.0;
        const Readiness drained = readiness(in);
        QVERIFY(qAbs(drained.trainingDrain - 30.0) < 1e-9);
        QVERIFY(qAbs(drained.awakeDrain - 12.0) < 1e-9);
        QCOMPARE(drained.score, 47);
        QCOMPARE(drained.label, QStringLiteral("Low"));

        // Both drains are capped, and the score never leaves 5..100.
        in.todayTrimp = 5000.0;
        in.hoursAwake = 40.0;
        const Readiness capped = readiness(in);
        QCOMPARE(capped.trainingDrain, 50.0);
        QCOMPARE(capped.awakeDrain, 24.0);
        QCOMPARE(capped.score, 15); // 88.6 - 74 = 14.6
        in.sleepScore = 0.0;
        in.recoveryHoursRemaining = 96.0;
        in.acwr = 2.5;
        in.restingHrDelta = 12.0;
        const Readiness floor = readiness(in);
        QCOMPARE(floor.score, 5);
        QCOMPARE(floor.id, QStringLiteral("poor"));

        ReadinessInput best;
        best.sleepScore = 100.0;
        best.recoveryHoursRemaining = 0.0;
        best.acwr = 0.5;
        best.hasRestingHrDelta = true;
        best.restingHrDelta = -4.0;
        const Readiness prime = readiness(best);
        QCOMPARE(prime.score, 100);
        QCOMPARE(prime.id, QStringLiteral("prime"));
    }

    void testReadinessComponentsAndRenormalising()
    {
        // Sleep alone carries the whole score: the rest are dropped and the
        // weights renormalised, never counted as 0.
        ReadinessInput sleepOnly;
        sleepOnly.sleepScore = 60.0;
        const Readiness r = readiness(sleepOnly);
        QCOMPARE(r.score, 60);
        QCOMPARE(r.id, QStringLiteral("moderate"));
        int available = 0;
        for (const ReadinessComponent &c : r.components)
            available += c.available ? 1 : 0;
        QCOMPARE(available, 1);

        const auto value = [](const Readiness &x, const char *id) {
            for (const ReadinessComponent &c : x.components) {
                if (c.id == QLatin1String(id))
                    return c.available ? c.value : -1.0;
            }
            return -2.0;
        };
        ReadinessInput in;
        in.sleepScore = 50.0;
        in.acwr = 1.3;
        QVERIFY(qAbs(value(readiness(in), "load") - 0.6) < 1e-9);
        in.acwr = 1.8;
        QVERIFY(qAbs(value(readiness(in), "load")) < 1e-9);
        in.acwr = 1.05;
        QVERIFY(qAbs(value(readiness(in), "load") - 0.8) < 1e-9);
        in.acwr = 0.85;
        QVERIFY(qAbs(value(readiness(in), "load") - 0.96) < 1e-9);
        in.acwr = 0.4;
        QCOMPARE(value(readiness(in), "load"), 1.0);
        in.hasRestingHrDelta = true;
        in.restingHrDelta = 4.0;
        QVERIFY(qAbs(value(readiness(in), "resting-hr") - 0.5) < 1e-9);
        in.restingHrDelta = -3.0;
        QCOMPARE(value(readiness(in), "resting-hr"), 1.0);
        in.recoveryHoursRemaining = 36.0;
        QVERIFY(qAbs(value(readiness(in), "recovery") - 0.5) < 1e-9);
        QCOMPARE(value(readiness(in), "sleep"), 0.5);
    }

    void testReadinessNeedsSleepAndIgnoresNonFinite()
    {
        ReadinessInput none;
        none.recoveryHoursRemaining = 0.0;
        none.acwr = 1.0;
        const Readiness r = readiness(none);
        QCOMPARE(r.score, 0);
        QVERIFY(r.id.isEmpty());
        QVERIFY(r.label.isEmpty());
        QVERIFY(r.components.isEmpty());

        ReadinessInput bad;
        bad.sleepScore = kNan;
        QCOMPARE(readiness(bad).score, 0);

        ReadinessInput nan;
        nan.sleepScore = 70.0;
        nan.todayTrimp = kNan;
        nan.hoursAwake = kNan;
        nan.acwr = kNan;
        nan.hasRestingHrDelta = true;
        nan.restingHrDelta = kNan;
        const Readiness ok = readiness(nan);
        QCOMPARE(ok.score, 70);
        QCOMPARE(ok.trainingDrain, 0.0);
        QCOMPARE(ok.awakeDrain, 0.0);
    }
};

QTEST_MAIN(TestGlanceMetrics)
#include "test_glancemetrics.moc"
