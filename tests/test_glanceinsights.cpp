/*
 * test_glanceinsights.cpp - Unit tests for the GlanceInsights QVariantMap
 * aggregation library used by the Glance detail screens.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <QtTest>
#include <limits>

#include "metrics/glanceinsights.h"
#include "metrics/glancemetrics.h"

using namespace GlanceInsights;

namespace {

WorkoutRec makeWorkout(qint64 startMs, const QString &type, double durationSec,
                       double distanceM = 0.0, double ascentM = 0.0, double avgHr = 0.0,
                       double maxHr = 0.0, const QString &name = QString())
{
    WorkoutRec w;
    w.startMs = startMs;
    w.type = type;
    w.durationSec = durationSec;
    w.distanceM = distanceM;
    w.ascentM = ascentM;
    w.avgHr = avgHr;
    w.maxHr = maxHr;
    w.name = name;
    return w;
}

} // namespace

class TestGlanceInsights : public QObject
{
    Q_OBJECT

private slots:
    /* ──────────────────────── workoutsFromVariants() ─────────────────── */

    void testWorkoutsFromVariants()
    {
        QVariantList recent;

        // "startTime" in seconds; duration_seconds; distance_m; elevation_gain_m.
        QVariantMap a;
        a[QStringLiteral("startTime")] = 1700000000.0;
        a[QStringLiteral("duration_seconds")] = 1800.0;
        a[QStringLiteral("distance_m")] = 5000.0;
        a[QStringLiteral("elevation_gain_m")] = 50.0;
        a[QStringLiteral("avg_hr")] = 140.0;
        a[QStringLiteral("max_hr")] = 170.0;
        a[QStringLiteral("calories")] = 300.0;
        a[QStringLiteral("type")] = QStringLiteral("run");
        a[QStringLiteral("name")] = QStringLiteral("Morning run");
        a[QStringLiteral("session_id")] = QStringLiteral("session-a");
        recent.append(a);

        // "start_time" in seconds (1 h later); elapsed_seconds; distance (fallback);
        // ascent_m (fallback); workout_type (fallback).
        QVariantMap b;
        b[QStringLiteral("start_time")] = 1700003600.0;
        b[QStringLiteral("elapsed_seconds")] = 2400.0;
        b[QStringLiteral("distance")] = 8000.0;
        b[QStringLiteral("ascent_m")] = 120.0;
        // The spelling WorkoutManager::recentWorkouts() uses.
        b[QStringLiteral("avgHR")] = 118.0;
        b[QStringLiteral("maxHR")] = 151.0;
        b[QStringLiteral("workout_type")] = QStringLiteral("hike");
        recent.append(b);

        // "startTime" already in milliseconds (> 1e12); plain int "duration".
        QVariantMap c;
        c[QStringLiteral("startTime")] = 1700007200000.0;
        c[QStringLiteral("duration")] = 600;
        c[QStringLiteral("elevationGain")] = 33.0;
        c[QStringLiteral("type")] = QStringLiteral("walk");
        recent.append(c);

        // No start time at all -> must be dropped.
        QVariantMap d;
        d[QStringLiteral("duration_seconds")] = 100.0;
        d[QStringLiteral("type")] = QStringLiteral("run");
        recent.append(d);

        const QVector<WorkoutRec> ws = workoutsFromVariants(recent);
        QCOMPARE(ws.size(), 3);

        // Sorted newest first: c (already-ms) > b (+1h) > a.
        QCOMPARE(ws.at(0).startMs, qint64(1700007200000));
        QCOMPARE(ws.at(0).durationSec, 600.0);
        QCOMPARE(ws.at(0).ascentM, 33.0);
        QCOMPARE(ws.at(0).type, QStringLiteral("walk"));

        QCOMPARE(ws.at(1).startMs, qint64(1700003600000));
        QCOMPARE(ws.at(1).durationSec, 2400.0);
        QCOMPARE(ws.at(1).distanceM, 8000.0);
        QCOMPARE(ws.at(1).ascentM, 120.0);
        QCOMPARE(ws.at(1).avgHr, 118.0);
        QCOMPARE(ws.at(1).maxHr, 151.0);
        QCOMPARE(ws.at(1).type, QStringLiteral("hike"));

        QCOMPARE(ws.at(2).startMs, qint64(1700000000000));
        QCOMPARE(ws.at(2).durationSec, 1800.0);
        QCOMPARE(ws.at(2).distanceM, 5000.0);
        QCOMPARE(ws.at(2).ascentM, 50.0);
        QCOMPARE(ws.at(2).avgHr, 140.0);
        QCOMPARE(ws.at(2).maxHr, 170.0);
        QCOMPARE(ws.at(2).calories, 300.0);
        QCOMPARE(ws.at(2).type, QStringLiteral("run"));
        QCOMPARE(ws.at(2).name, QStringLiteral("Morning run"));
        QCOMPARE(ws.at(2).sessionId, QStringLiteral("session-a"));
        QVERIFY(ws.at(1).sessionId.isEmpty());

        QVERIFY(isRun(QStringLiteral("Trail Run")));
        QVERIFY(isRun(QStringLiteral("TREADMILL")));
        QVERIFY(isHike(QStringLiteral("Hiking")));
        QVERIFY(isWalk(QStringLiteral("walk")));
        QVERIFY(!isHike(QStringLiteral("run")));
    }

    /* ──────────────────────────── vo2Detail() ─────────────────────────── */

    void testVo2MedianRecencyStale()
    {
        Profile p;
        p.ageYears = 30;
        p.male = true;
        p.restHr = 50;
        p.maxHr = 190;

        const qint64 nowMs = 1700000000000LL;
        const qint64 dayMs = 86400000LL;

        // Six runs, distances 5000..10000 m, fixed 2400 s duration / 150 bpm avg HR, so
        // each yields a strictly higher raw VO2max estimate than the previous one, and
        // the newest (today, 5000 m) is the lowest while the oldest (5 days back,
        // 10000 m) is the highest. "Current" uses only the 5 MOST RECENT estimates, so
        // the oldest (highest, 73.5) must be excluded from the median.
        QVector<WorkoutRec> workouts;
        const double distances[6] = {5000.0, 6000.0, 7000.0, 8000.0, 9000.0, 10000.0};
        for (int i = 0; i < 6; ++i) {
            workouts.append(makeWorkout(nowMs - static_cast<qint64>(i) * dayMs,
                                         QStringLiteral("run"), 2400.0, distances[i], 0.0,
                                         150.0, 0.0));
        }

        const QVariantMap r = vo2Detail(workouts, p, nowMs, 0);
        QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);
        const QVariantMap vo2 = r.value(QStringLiteral("vo2")).toMap();
        QVERIFY(qAbs(vo2.value(QStringLiteral("value")).toDouble() - 52.5) < 0.05);
        QCOMPARE(vo2.value(QStringLiteral("stale")).toBool(), false);
        QCOMPARE(vo2.value(QStringLiteral("basisStartMs")).toLongLong(), nowMs);
        QCOMPARE(vo2.value(QStringLiteral("updatedMs")).toLongLong(), nowMs + 2400000LL);

        // Stale fallback: every workout is more than 28 days old.
        QVector<WorkoutRec> oldOnly;
        oldOnly.append(makeWorkout(nowMs - 40LL * dayMs, QStringLiteral("run"), 2400.0, 7000.0,
                                    0.0, 150.0, 0.0));
        const QVariantMap rOld = vo2Detail(oldOnly, p, nowMs, 0);
        QCOMPARE(rOld.value(QStringLiteral("available")).toBool(), true);
        const QVariantMap vo2Old = rOld.value(QStringLiteral("vo2")).toMap();
        QVERIFY(qAbs(vo2Old.value(QStringLiteral("value")).toDouble() - 52.5) < 0.05);
        QCOMPARE(vo2Old.value(QStringLiteral("stale")).toBool(), true);

        // Workouts exist but none ever produces a valid per-workout estimate
        // (duration below vo2maxFromWorkout()'s 600 s floor) -> "no-vo2".
        QVector<WorkoutRec> invalid;
        invalid.append(makeWorkout(nowMs, QStringLiteral("run"), 100.0, 7000.0, 0.0, 150.0, 0.0));
        const QVariantMap rInvalid = vo2Detail(invalid, p, nowMs, 0);
        QCOMPARE(rInvalid.value(QStringLiteral("available")).toBool(), false);
        QCOMPARE(rInvalid.value(QStringLiteral("reason")).toString(), QStringLiteral("no-vo2"));
    }

    void testWeekWithGapDay()
    {
        Profile p;
        p.ageYears = 30;
        p.male = true;
        p.restHr = 50;
        p.maxHr = 190;

        const qint64 dayMs = 86400000LL;
        const qint64 todayIndex = 19700;
        const qint64 nowMs = todayIndex * dayMs + 43200000LL; // local noon, utcOffsetSec = 0

        QVector<WorkoutRec> workouts;
        workouts.append(makeWorkout(todayIndex * dayMs + 3600000LL, QStringLiteral("run"), 2400.0,
                                     5000.0, 0.0, 150.0, 0.0)); // today
        workouts.append(makeWorkout((todayIndex - 1) * dayMs + 3600000LL, QStringLiteral("run"),
                                     2400.0, 6000.0, 0.0, 150.0, 0.0)); // yesterday
        // (todayIndex - 2) deliberately left with no workout: the gap day under test.
        workouts.append(makeWorkout((todayIndex - 3) * dayMs + 3600000LL, QStringLiteral("run"),
                                     2400.0, 7000.0, 0.0, 150.0, 0.0)); // 3 days ago

        const QVariantMap r = vo2Detail(workouts, p, nowMs, 0);
        QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);
        const QVariantList week = r.value(QStringLiteral("week")).toList();
        QCOMPARE(week.size(), 7);

        for (int i = 0; i < 7; ++i) {
            const QVariantMap entry = week.at(i).toMap();
            const int back = 6 - i;
            QCOMPARE(entry.value(QStringLiteral("t")).toLongLong(), (todayIndex - back) * dayMs);
        }

        QVERIFY(qAbs(week.at(6).toMap().value(QStringLiteral("value")).toDouble() - 38.5) < 0.05);
        QVERIFY(qAbs(week.at(5).toMap().value(QStringLiteral("value")).toDouble() - 45.5) < 0.05);
        QVERIFY(!week.at(4).toMap().contains(QStringLiteral("value"))); // gap day
        QVERIFY(qAbs(week.at(3).toMap().value(QStringLiteral("value")).toDouble() - 52.5) < 0.05);
        QVERIFY(!week.at(2).toMap().contains(QStringLiteral("value")));
        QVERIFY(!week.at(1).toMap().contains(QStringLiteral("value")));
        QVERIFY(!week.at(0).toMap().contains(QStringLiteral("value")));
    }

    void testPredictionsMatchGlanceMetrics()
    {
        Profile p;
        p.ageYears = 30;
        p.male = true;
        p.restHr = 50;
        p.maxHr = 190;

        const qint64 nowMs = 1700000000000LL;
        const qint64 dayMs = 86400000LL;
        QVector<WorkoutRec> workouts;
        const double distances[6] = {5000.0, 6000.0, 7000.0, 8000.0, 9000.0, 10000.0};
        for (int i = 0; i < 6; ++i) {
            workouts.append(makeWorkout(nowMs - static_cast<qint64>(i) * dayMs,
                                         QStringLiteral("run"), 2400.0, distances[i], 0.0,
                                         150.0, 0.0));
        }

        const QVariantMap r = vo2Detail(workouts, p, nowMs, 0);
        const QVariantMap predictions = r.value(QStringLiteral("predictions")).toMap();
        QCOMPARE(predictions.value(QStringLiteral("basis")).toString(), QStringLiteral("vdot"));
        const double vdot = predictions.value(QStringLiteral("vdot")).toDouble();
        QVERIFY(qAbs(vdot - 52.5) < 0.05);

        const GlanceMetrics::RacePredictions expected = GlanceMetrics::predictRaces(vdot);
        const QVariantList races = predictions.value(QStringLiteral("races")).toList();
        QCOMPARE(races.size(), 4);
        const QVariantMap r5k = races.at(0).toMap();
        const QVariantMap r10k = races.at(1).toMap();
        const QVariantMap rHalf = races.at(2).toMap();
        const QVariantMap rMarathon = races.at(3).toMap();
        QCOMPARE(r5k.value(QStringLiteral("id")).toString(), QStringLiteral("5k"));
        QCOMPARE(r5k.value(QStringLiteral("sec")).toDouble(), expected.fiveK);
        QCOMPARE(r10k.value(QStringLiteral("sec")).toDouble(), expected.tenK);
        QCOMPARE(rHalf.value(QStringLiteral("sec")).toDouble(), expected.half);
        QCOMPARE(rMarathon.value(QStringLiteral("sec")).toDouble(), expected.marathon);

        QVERIFY(r5k.value(QStringLiteral("sec")).toDouble() < r10k.value(QStringLiteral("sec")).toDouble());
        QVERIFY(r10k.value(QStringLiteral("sec")).toDouble() < rHalf.value(QStringLiteral("sec")).toDouble());
        QVERIFY(rHalf.value(QStringLiteral("sec")).toDouble() < rMarathon.value(QStringLiteral("sec")).toDouble());

        const QVariantMap trend = predictions.value(QStringLiteral("trend")).toMap();
        const QVariantList fiveKTrend = trend.value(QStringLiteral("5k")).toList();
        QVERIFY(fiveKTrend.size() >= 1);
        for (const QVariant &pt : fiveKTrend) {
            const QVariantMap pm = pt.toMap();
            QVERIFY(pm.contains(QStringLiteral("t")));
            QVERIFY(pm.value(QStringLiteral("sec")).toDouble() > 0.0);
        }
    }

    void testHikesListOrderingLimitAndDescent()
    {
        Profile p;
        p.ageYears = 30;
        p.male = true;
        p.restHr = 50;
        p.maxHr = 190;

        const qint64 dayMs = 86400000LL;
        const qint64 nowMs = 1700000000000LL;

        QVector<WorkoutRec> workouts;
        // A single run far in the past (100 days) that is the sole source of "VO2 as of"
        // every hike below (each hike has avgHr = 0 and so contributes no estimate of its
        // own), pinning every hike's "vo2" to the same exact raw value for a tight
        // predictedSec cross-check.
        workouts.append(makeWorkout(nowMs - 100LL * dayMs, QStringLiteral("run"), 2400.0,
                                     7000.0, 0.0, 150.0, 0.0));

        for (int k = 1; k <= 7; ++k) {
            workouts.append(makeWorkout(nowMs - static_cast<qint64>(k) * dayMs,
                                         QStringLiteral("hike"), 14400.0, 12000.0, 500.0, 0.0,
                                         0.0, QStringLiteral("Hike %1").arg(k)));
        }

        const QVariantMap r = vo2Detail(workouts, p, nowMs, 0);
        QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);
        const QVariantList hikes = r.value(QStringLiteral("hikes")).toList();
        QCOMPARE(hikes.size(), 5); // capped at 5 even though 7 qualify

        const GlanceMetrics::HikeInput hi{12000.0, 500.0, 500.0};
        const double expectedPredicted = GlanceMetrics::hikeTimeSec(hi, 52.5);

        for (int i = 0; i < 5; ++i) {
            const QVariantMap entry = hikes.at(i).toMap();
            const int k = i + 1; // newest (k=1) first
            QCOMPARE(entry.value(QStringLiteral("name")).toString(), QStringLiteral("Hike %1").arg(k));
            QCOMPARE(entry.value(QStringLiteral("t")).toLongLong(), nowMs - static_cast<qint64>(k) * dayMs);
            QCOMPARE(entry.value(QStringLiteral("distanceM")).toDouble(), 12000.0);
            QCOMPARE(entry.value(QStringLiteral("ascentM")).toDouble(), 500.0);
            QCOMPARE(entry.value(QStringLiteral("durationSec")).toDouble(), 14400.0);
            QVERIFY(qAbs(entry.value(QStringLiteral("predictedSec")).toDouble() - expectedPredicted) < 1e-6);
            QVERIFY(qAbs(entry.value(QStringLiteral("deltaSec")).toDouble()
                         - (14400.0 - expectedPredicted)) < 1e-6);
        }
    }

    /* ─────────────────────────── trainingDetail() ─────────────────────── */

    void testTrainingLoadDayBucketingAcrossUtcOffsets()
    {
        Profile p;
        p.ageYears = 30;
        p.male = true;
        p.restHr = 50;
        p.maxHr = 190;

        // t1 = local 23:30, t2 = t1 + 1h = local 00:30 next day, for each offset: the two
        // instants are only 1h apart in absolute time but must land on different LOCAL
        // calendar days. now = t2 + 12h (local 12:30 of t2's day) for both.
        struct Case {
            int utcOffsetSec;
            qint64 t1;
            qint64 t2;
        };
        const Case cases[2] = {
            {-8 * 3600, 1710747000000LL, 1710750600000LL},
            {static_cast<int>(5.5 * 3600), 1710698400000LL, 1710702000000LL},
        };

        const double trimpW1 = GlanceMetrics::trimpBanister(60.0, 140.0, 50.0, 190.0, true);
        const double trimpW2 = GlanceMetrics::trimpBanister(30.0, 160.0, 50.0, 190.0, true);

        for (const Case &c : cases) {
            const qint64 nowMs = c.t2 + 12LL * 3600000LL;
            QVector<WorkoutRec> workouts;
            workouts.append(makeWorkout(c.t1, QStringLiteral("run"), 3600.0, 8000.0, 0.0, 140.0, 0.0));
            workouts.append(makeWorkout(c.t2, QStringLiteral("run"), 1800.0, 4000.0, 0.0, 160.0, 0.0));

            const QVariantMap r = trainingDetail(workouts, p, nowMs, c.utcOffsetSec, QVariantMap());
            QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);
            const QVariantList last7 =
                r.value(QStringLiteral("load")).toMap().value(QStringLiteral("last7")).toList();
            QCOMPARE(last7.size(), 7);

            // index 6 = today (t2's day): must be t2's TRIMP alone, not t1+t2 combined.
            QVERIFY(qAbs(last7.at(6).toMap().value(QStringLiteral("load")).toDouble() - trimpW2) < 1e-6);
            // index 5 = yesterday (t1's day): must be t1's TRIMP alone.
            QVERIFY(qAbs(last7.at(5).toMap().value(QStringLiteral("load")).toDouble() - trimpW1) < 1e-6);
        }
    }

    void testOptimalLoadRange()
    {
        Profile p;
        p.ageYears = 30;
        p.male = true;
        p.restHr = 50;
        p.maxHr = 190;

        const qint64 dayMs = 86400000LL;
        const qint64 todayIndex = 19800;
        const qint64 nowMs = todayIndex * dayMs + 43200000LL;

        const double trimpPerDay = GlanceMetrics::trimpBanister(60.0, 150.0, 50.0, 190.0, true);
        QVector<WorkoutRec> workouts;
        for (int k = 0; k < 28; ++k) {
            workouts.append(makeWorkout((todayIndex - k) * dayMs + 3600000LL, QStringLiteral("run"),
                                         3600.0, 10000.0, 0.0, 150.0, 0.0));
        }

        const QVariantMap r = trainingDetail(workouts, p, nowMs, 0, QVariantMap());
        QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);
        const QVariantMap load = r.value(QStringLiteral("load")).toMap();
        QVERIFY(qAbs(load.value(QStringLiteral("chronic28")).toDouble() - trimpPerDay) < 1e-6);
        QVERIFY(qAbs(load.value(QStringLiteral("acute7")).toDouble() - trimpPerDay) < 1e-6);
        QVERIFY(qAbs(load.value(QStringLiteral("acwr")).toDouble() - 1.0) < 1e-6);
        QVERIFY(qAbs(load.value(QStringLiteral("optimalLo")).toDouble() - trimpPerDay * 7.0 * 0.8) < 1e-6);
        QVERIFY(qAbs(load.value(QStringLiteral("optimalHi")).toDouble() - trimpPerDay * 7.0 * 1.3) < 1e-6);
    }

    void testPushedSuggestionValidation()
    {
        Profile p;
        p.ageYears = 30;
        p.male = true;
        p.restHr = 50;
        p.maxHr = 190;
        const qint64 nowMs = 1700000000000LL;
        QVector<WorkoutRec> workouts;
        workouts.append(makeWorkout(nowMs - 86400000LL, QStringLiteral("run"), 1800.0, 5000.0,
                                     0.0, 140.0, 0.0));

        auto buildPushed = [](qint64 issuedMs) {
            QVariantMap m;
            m[QStringLiteral("v")] = 1;
            m[QStringLiteral("id")] = QStringLiteral("tempo");
            m[QStringLiteral("label")] = QStringLiteral("Pushed Tempo");
            m[QStringLiteral("detail")] = QStringLiteral("From MicroCore");
            m[QStringLiteral("durationMin")] = 42.0;
            m[QStringLiteral("issuedMs")] = issuedMs;
            return m;
        };

        { // accepted: issued 1 h ago.
            const QVariantMap r = trainingDetail(workouts, p, nowMs, 0, buildPushed(nowMs - 3600000LL));
            const QVariantMap next = r.value(QStringLiteral("next")).toMap();
            QCOMPARE(next.value(QStringLiteral("source")).toString(), QStringLiteral("microcore"));
            QCOMPARE(next.value(QStringLiteral("label")).toString(), QStringLiteral("Pushed Tempo"));
            QCOMPARE(next.value(QStringLiteral("durationMin")).toDouble(), 42.0);
        }
        { // expired: issued 37 h ago (> 36 h window).
            const QVariantMap r =
                trainingDetail(workouts, p, nowMs, 0, buildPushed(nowMs - 37LL * 3600000LL));
            QCOMPARE(r.value(QStringLiteral("next")).toMap().value(QStringLiteral("source")).toString(),
                     QStringLiteral("watch"));
        }
        { // future: issued after "now".
            const QVariantMap r = trainingDetail(workouts, p, nowMs, 0, buildPushed(nowMs + 3600000LL));
            QCOMPARE(r.value(QStringLiteral("next")).toMap().value(QStringLiteral("source")).toString(),
                     QStringLiteral("watch"));
        }
        { // invalid: missing label.
            QVariantMap pushed = buildPushed(nowMs - 3600000LL);
            pushed.remove(QStringLiteral("label"));
            const QVariantMap r = trainingDetail(workouts, p, nowMs, 0, pushed);
            QCOMPARE(r.value(QStringLiteral("next")).toMap().value(QStringLiteral("source")).toString(),
                     QStringLiteral("watch"));
        }
        { // invalid: wrong version.
            QVariantMap pushed = buildPushed(nowMs - 3600000LL);
            pushed[QStringLiteral("v")] = 2;
            const QVariantMap r = trainingDetail(workouts, p, nowMs, 0, pushed);
            QCOMPARE(r.value(QStringLiteral("next")).toMap().value(QStringLiteral("source")).toString(),
                     QStringLiteral("watch"));
        }
        { // absent: empty map -> local fallback, derived from the load-focus suggestion.
            const QVariantMap r = trainingDetail(workouts, p, nowMs, 0, QVariantMap());
            const QVariantMap next = r.value(QStringLiteral("next")).toMap();
            QCOMPARE(next.value(QStringLiteral("source")).toString(), QStringLiteral("watch"));
            QVERIFY(!next.value(QStringLiteral("id")).toString().isEmpty());
            QVERIFY(!next.value(QStringLiteral("label")).toString().isEmpty());
        }
    }

    void testRecoveryStates()
    {
        Profile p;
        p.ageYears = 30;
        p.male = true;
        p.restHr = 50;
        p.maxHr = 190;

        const qint64 dayMs = 86400000LL;
        const qint64 todayIndex = 19800;
        const qint64 baseNowMs = todayIndex * dayMs + 23LL * 3600000LL; // 23:00 local
        const qint64 noonAnchor = todayIndex * dayMs + 12LL * 3600000LL;

        auto buildUniformSeries = [&](double hoursSinceLast) {
            QVector<WorkoutRec> workouts;
            // 27 historical days (back = 1..27), each an identical 60-min/150-bpm session.
            for (int k = 1; k <= 27; ++k) {
                workouts.append(makeWorkout(noonAnchor - static_cast<qint64>(k) * dayMs,
                                             QStringLiteral("run"), 3600.0, 10000.0, 0.0, 150.0, 0.0));
            }
            // The most-recent ("today") session, whose recency is what we vary (kept
            // under 24 h so it always lands in "today"'s bucket, not yesterday's).
            workouts.append(makeWorkout(
                baseNowMs - static_cast<qint64>(hoursSinceLast * 3600000.0), QStringLiteral("run"),
                3600.0, 10000.0, 0.0, 150.0, 0.0));
            return workouts;
        };

        const double trimpPerDay = GlanceMetrics::trimpBanister(60.0, 150.0, 50.0, 190.0, true);

        { // "recovering": 5 h after a session matching the chronic baseline.
            const QVariantMap r =
                trainingDetail(buildUniformSeries(5.0), p, baseNowMs, 0, QVariantMap());
            const QVariantMap recovery = r.value(QStringLiteral("recovery")).toMap();
            QVERIFY(qAbs(recovery.value(QStringLiteral("lastSessionTrimp")).toDouble() - trimpPerDay) < 1e-6);
            QVERIFY(qAbs(recovery.value(QStringLiteral("totalHours")).toDouble() - 15.926) < 0.05);
            QVERIFY(qAbs(recovery.value(QStringLiteral("hoursRemaining")).toDouble() - 10.926) < 0.05);
            QCOMPARE(recovery.value(QStringLiteral("stateId")).toString(), QStringLiteral("recovering"));
        }
        { // "recovered": 20 h after the same kind of session -> fully recovered.
            const QVariantMap r =
                trainingDetail(buildUniformSeries(20.0), p, baseNowMs, 0, QVariantMap());
            const QVariantMap recovery = r.value(QStringLiteral("recovery")).toMap();
            QVERIFY(qAbs(recovery.value(QStringLiteral("hoursRemaining")).toDouble()) < 1e-6);
            QCOMPARE(recovery.value(QStringLiteral("stateId")).toString(), QStringLiteral("recovered"));
        }
        { // "extended": a single, much harder isolated session (chronic floored at 25).
            QVector<WorkoutRec> hard;
            hard.append(makeWorkout(baseNowMs, QStringLiteral("run"), 5400.0, 18000.0, 0.0, 175.0, 0.0));
            const QVariantMap r = trainingDetail(hard, p, baseNowMs, 0, QVariantMap());
            const QVariantMap recovery = r.value(QStringLiteral("recovery")).toMap();
            QVERIFY(qAbs(recovery.value(QStringLiteral("hoursRemaining")).toDouble() - 67.859) < 0.05);
            QCOMPARE(recovery.value(QStringLiteral("stateId")).toString(), QStringLiteral("extended"));
        }

        // Monotonicity: hoursRemaining must be non-increasing as hoursSinceLast grows,
        // reaching exactly 0 well before the 96 h cap.
        double lastRemaining = std::numeric_limits<double>::max();
        const double hourSteps[6] = {1.0, 3.0, 5.0, 10.0, 15.0, 20.0};
        for (double hrs : hourSteps) {
            const QVariantMap r = trainingDetail(buildUniformSeries(hrs), p, baseNowMs, 0, QVariantMap());
            const double remaining = r.value(QStringLiteral("recovery")).toMap()
                                          .value(QStringLiteral("hoursRemaining")).toDouble();
            QVERIFY(remaining <= lastRemaining + 1e-9);
            lastRemaining = remaining;
        }
        QVERIFY(qAbs(lastRemaining) < 1e-6);
    }

    /* ────────────────────────── trainingEffectDetail() ────────────────── */

    void testTrainingEffectHardVsEasy()
    {
        Profile p;
        p.ageYears = 30;
        p.male = true;
        p.restHr = 50;
        p.maxHr = 190;
        const qint64 nowMs = 1700000000000LL;

        QVector<WorkoutRec> hard;
        hard.append(makeWorkout(nowMs - 3600000LL, QStringLiteral("run"), 3600.0, 12000.0, 0.0,
                                 178.0, 188.0));
        const QVariantMap rHard = trainingEffectDetail(hard, p, nowMs, 0);
        QCOMPARE(rHard.value(QStringLiteral("available")).toBool(), true);
        QVERIFY(qAbs(rHard.value(QStringLiteral("aerobic")).toDouble() - 4.9) < 0.1);
        QVERIFY(qAbs(rHard.value(QStringLiteral("minutesAbove90")).toDouble() - 55.155) < 0.5);

        QVector<WorkoutRec> easy;
        easy.append(makeWorkout(nowMs - 3600000LL, QStringLiteral("run"), 3600.0, 7000.0, 0.0,
                                 115.0, 140.0));
        const QVariantMap rEasy = trainingEffectDetail(easy, p, nowMs, 0);
        QCOMPARE(rEasy.value(QStringLiteral("available")).toBool(), true);
        QVERIFY(qAbs(rEasy.value(QStringLiteral("aerobic")).toDouble() - 2.9) < 0.1);
        QVERIFY(rEasy.value(QStringLiteral("minutesAbove90")).toDouble() < 0.1);

        QVERIFY(rHard.value(QStringLiteral("aerobic")).toDouble() > rEasy.value(QStringLiteral("aerobic")).toDouble());
        QVERIFY(rHard.value(QStringLiteral("anaerobic")).toDouble() > rEasy.value(QStringLiteral("anaerobic")).toDouble());
        QVERIFY(rHard.value(QStringLiteral("aerobic")).toDouble() <= 5.0);
        QVERIFY(rHard.value(QStringLiteral("anaerobic")).toDouble() <= 5.0);
        QVERIFY(!rHard.value(QStringLiteral("aerobicLabel")).toString().isEmpty());
        QVERIFY(!rEasy.value(QStringLiteral("aerobicLabel")).toString().isEmpty());

        QVector<WorkoutRec> noHr;
        noHr.append(makeWorkout(nowMs - 3600000LL, QStringLiteral("run"), 3600.0, 7000.0, 0.0, 0.0, 0.0));
        const QVariantMap rNoHr = trainingEffectDetail(noHr, p, nowMs, 0);
        QCOMPARE(rNoHr.value(QStringLiteral("available")).toBool(), false);
        QCOMPARE(rNoHr.value(QStringLiteral("reason")).toString(), QStringLiteral("no-hr"));

        const QVariantMap rEmpty = trainingEffectDetail(QVector<WorkoutRec>(), p, nowMs, 0);
        QCOMPARE(rEmpty.value(QStringLiteral("available")).toBool(), false);
        QCOMPARE(rEmpty.value(QStringLiteral("reason")).toString(), QStringLiteral("no-workouts"));
    }

    /* ─────────────────────────── enduranceDetail() ────────────────────── */

    void testEnduranceDeltaSign()
    {
        Profile p;
        p.ageYears = 30;
        p.male = true;
        p.restHr = 50;
        p.maxHr = 190;
        const qint64 dayMs = 86400000LL;
        const qint64 nowMs = 1700000000000LL;

        const GlanceMetrics::HikeInput hikeInput{10000.0, 500.0, 500.0};
        const double referenceSec = GlanceMetrics::hikeTimeSecReference(hikeInput);

        auto makeHike = [&]() {
            return makeWorkout(nowMs - 10LL * dayMs, QStringLiteral("hike"), referenceSec, 10000.0,
                                500.0, 0.0, 0.0, QStringLiteral("Ridge loop"));
        };

        { // Fitness clearly above the vo2=40 reference (raw vo2 = 73.5): today's course
          // should predict FASTER than last time -> deltaSec < 0.
            QVector<WorkoutRec> workouts;
            workouts.append(makeHike());
            workouts.append(makeWorkout(nowMs - 1LL * dayMs, QStringLiteral("run"), 2400.0,
                                         10000.0, 0.0, 150.0, 0.0));
            const QVariantMap r = enduranceDetail(workouts, p, nowMs, 0);
            QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);
            QVERIFY(qAbs(r.value(QStringLiteral("vo2")).toDouble() - 73.5) < 0.05);
            QVERIFY(qAbs(r.value(QStringLiteral("previousSec")).toDouble() - referenceSec) < 1e-6);
            QVERIFY(r.value(QStringLiteral("predictedSec")).toDouble() < referenceSec);
            QVERIFY(r.value(QStringLiteral("deltaSec")).toDouble() < 0.0);
        }
        { // Fitness clearly below the reference (raw vo2 = 33.5): today's course should
          // predict SLOWER than last time -> deltaSec > 0.
            QVector<WorkoutRec> workouts;
            workouts.append(makeHike());
            workouts.append(makeWorkout(nowMs - 1LL * dayMs, QStringLiteral("run"), 2400.0,
                                         3000.0, 0.0, 120.0, 0.0));
            const QVariantMap r = enduranceDetail(workouts, p, nowMs, 0);
            QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);
            QVERIFY(qAbs(r.value(QStringLiteral("vo2")).toDouble() - 33.5) < 0.05);
            QVERIFY(r.value(QStringLiteral("predictedSec")).toDouble() > referenceSec);
            QVERIFY(r.value(QStringLiteral("deltaSec")).toDouble() > 0.0);
        }
        { // No qualifying hike -> "no-hike".
            QVector<WorkoutRec> workouts;
            workouts.append(makeWorkout(nowMs - 1LL * dayMs, QStringLiteral("run"), 2400.0,
                                         10000.0, 0.0, 150.0, 0.0));
            const QVariantMap r = enduranceDetail(workouts, p, nowMs, 0);
            QCOMPARE(r.value(QStringLiteral("available")).toBool(), false);
            QCOMPARE(r.value(QStringLiteral("reason")).toString(), QStringLiteral("no-hike"));
        }
        { // Hike present but no VO2max estimate ever available -> "no-vo2".
            QVector<WorkoutRec> workouts;
            workouts.append(makeHike());
            const QVariantMap r = enduranceDetail(workouts, p, nowMs, 0);
            QCOMPARE(r.value(QStringLiteral("available")).toBool(), false);
            QCOMPARE(r.value(QStringLiteral("reason")).toString(), QStringLiteral("no-vo2"));
        }
    }

    /* ───────────────────── available=false / reason coverage ─────────── */

    void testAvailableFalseReasons()
    {
        Profile p;
        p.ageYears = 30;
        p.male = true;
        p.restHr = 50;
        p.maxHr = 190;
        const qint64 nowMs = 1700000000000LL;

        const QVector<WorkoutRec> empty;
        QCOMPARE(vo2Detail(empty, p, nowMs, 0).value(QStringLiteral("reason")).toString(),
                 QStringLiteral("no-workouts"));
        QCOMPARE(trainingDetail(empty, p, nowMs, 0, QVariantMap())
                     .value(QStringLiteral("reason")).toString(),
                 QStringLiteral("no-workouts"));
        QCOMPARE(trainingEffectDetail(empty, p, nowMs, 0).value(QStringLiteral("reason")).toString(),
                 QStringLiteral("no-workouts"));
        QCOMPARE(enduranceDetail(empty, p, nowMs, 0).value(QStringLiteral("reason")).toString(),
                 QStringLiteral("no-hike"));

        // vo2Detail: workouts exist but none ever yields a valid estimate (duration
        // below the 600 s floor every time) -> "no-vo2".
        QVector<WorkoutRec> tooShort;
        tooShort.append(makeWorkout(nowMs - 86400000LL, QStringLiteral("run"), 100.0, 5000.0,
                                     0.0, 150.0, 0.0));
        const QVariantMap vo2r = vo2Detail(tooShort, p, nowMs, 0);
        QCOMPARE(vo2r.value(QStringLiteral("available")).toBool(), false);
        QCOMPARE(vo2r.value(QStringLiteral("reason")).toString(), QStringLiteral("no-vo2"));

        // trainingDetail still reports available with *some* workouts, even with no HR
        // at all (status/recovery simply reflect "no load"/"recovered").
        const QVariantMap trNoHr = trainingDetail(tooShort, p, nowMs, 0, QVariantMap());
        QCOMPARE(trNoHr.value(QStringLiteral("available")).toBool(), true);

        // trainingEffectDetail: workouts exist but none has avgHr>0 and duration>=300s.
        const QVariantMap teR = trainingEffectDetail(tooShort, p, nowMs, 0);
        QCOMPARE(teR.value(QStringLiteral("available")).toBool(), false);
        QCOMPARE(teR.value(QStringLiteral("reason")).toString(), QStringLiteral("no-hr"));
    }
};

QTEST_APPLESS_MAIN(TestGlanceInsights)
#include "test_glanceinsights.moc"
