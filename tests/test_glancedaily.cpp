/*
 * test_glancedaily.cpp - Unit tests for the GlanceDaily QVariantMap detail
 * library used by the steps/heart-rate/sleep/calories/last-activity Glance
 * detail screens.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <QtTest>

#include "metrics/glancedaily.h"
#include "metrics/glanceinsights.h"
#include "metrics/glancemetrics.h"

using namespace GlanceDaily;
using GlanceInsights::Profile;
using GlanceInsights::WorkoutRec;

namespace {

Bucket mkStepBucket(qint64 tMs, double steps)
{
    Bucket b;
    b.tMs = tMs;
    b.avg = steps;
    b.min = steps;
    b.max = steps;
    b.count = 1;
    return b;
}

Bucket mkHrBucket(qint64 tMs, double avg, double min, double max, int count = 1)
{
    Bucket b;
    b.tMs = tMs;
    b.avg = avg;
    b.min = min;
    b.max = max;
    b.count = count;
    return b;
}

WorkoutRec mkWorkout(qint64 startMs, const QString &type, double durationSec,
                     double distanceM = 0.0, double avgHr = 0.0, double maxHr = 0.0,
                     double calories = 0.0, double ascentM = 0.0)
{
    WorkoutRec w;
    w.startMs = startMs;
    w.type = type;
    w.durationSec = durationSec;
    w.distanceM = distanceM;
    w.avgHr = avgHr;
    w.maxHr = maxHr;
    w.calories = calories;
    w.ascentM = ascentM;
    return w;
}

Profile mkProfile(double ageYears, bool male, double weightKg, double heightCm)
{
    Profile p;
    p.ageYears = ageYears;
    p.male = male;
    p.weightKg = weightKg;
    p.heightCm = heightCm;
    return p;
}

/* Recursively asserts that every QVariant reachable from `v` (through
 * nested maps/lists) is valid, i.e. no invalid/null QVariant was ever
 * inserted. This is the D-Bus safety rule GlanceDaily must never break:
 * a value that cannot be computed must be omitted (key absent), never
 * present as an invalid QVariant. */
void assertAllValid(const QVariant &v, const QString &path)
{
    QVERIFY2(v.isValid(), qPrintable(QStringLiteral("invalid QVariant at ") + path));
    if (v.canConvert<QVariantMap>() && v.type() == QVariant::Map) {
        const QVariantMap m = v.toMap();
        for (auto it = m.constBegin(); it != m.constEnd(); ++it)
            assertAllValid(it.value(), path + QLatin1Char('.') + it.key());
    } else if (v.type() == QVariant::List) {
        const QVariantList l = v.toList();
        for (int i = 0; i < l.size(); ++i)
            assertAllValid(l.at(i), path + QStringLiteral("[%1]").arg(i));
    }
}

void assertAllValid(const QVariantMap &m, const QString &label)
{
    assertAllValid(QVariant(m), label);
}

QVariantMap rdSleep(qint64 endMs, int score)
{
    QVariantMap night;
    night[QStringLiteral("endMs")] = endMs;
    night[QStringLiteral("score")] = score;
    QVariantMap sleep;
    sleep[QStringLiteral("v")] = 1;
    sleep[QStringLiteral("available")] = true;
    sleep[QStringLiteral("night")] = night;
    return sleep;
}

QVariantMap rdTraining(double acwr, double chronic, double hours, double todayLoad)
{
    QVariantMap recovery;
    recovery[QStringLiteral("hoursRemaining")] = hours;
    recovery[QStringLiteral("lastSessionStartMs")] = qint64(1710400000000LL);
    QVariantMap day;
    day[QStringLiteral("load")] = todayLoad;
    QVariantMap yesterday;
    yesterday[QStringLiteral("load")] = 999.0;
    QVariantMap load;
    load[QStringLiteral("acwr")] = acwr;
    load[QStringLiteral("chronic28")] = chronic;
    load[QStringLiteral("last7")] = QVariantList{yesterday, day};
    QVariantMap training;
    training[QStringLiteral("v")] = 1;
    training[QStringLiteral("available")] = true;
    training[QStringLiteral("recovery")] = recovery;
    training[QStringLiteral("load")] = load;
    return training;
}

QVariantMap rdHeart(const QList<int> &resting)
{
    QVariantList week;
    for (int r : resting) {
        QVariantMap d;
        if (r > 0)
            d[QStringLiteral("resting")] = r;
        week.append(d);
    }
    QVariantMap hr;
    hr[QStringLiteral("v")] = 1;
    hr[QStringLiteral("available")] = true;
    hr[QStringLiteral("week")] = week;
    return hr;
}

} // namespace

class TestGlanceDaily : public QObject
{
    Q_OBJECT

private slots:

    /* ════════════════════════ nightsFromVariants() ════════════════════ */

    void testNightsFromVariantsBasicParsing()
    {
        // Night A: start_time 1700050000 (sec), fully populated, no timeline.
        QVariantMap a;
        a[QStringLiteral("start_time")] = 1700050000.0;
        a[QStringLiteral("end_time")] = 1700078000.0;
        a[QStringLiteral("duration_minutes")] = 410.0;
        a[QStringLiteral("deep_minutes")] = 70.0;
        a[QStringLiteral("light_minutes")] = 250.0;
        a[QStringLiteral("rem_minutes")] = 90.0;
        a[QStringLiteral("awake_minutes")] = 20.0;

        // Night B: newer (start_time 1700100000), only start_time set -
        // every other key tolerantly defaults to 0, timeline stays empty.
        QVariantMap b;
        b[QStringLiteral("start_time")] = 1700100000.0;

        // Night C: no start_time at all -> must be dropped entirely.
        QVariantMap c;
        c[QStringLiteral("duration_minutes")] = 300.0;

        // Fed out of order on purpose; output must be newest-first regardless.
        QVariantList history;
        history.append(c);
        history.append(a);
        history.append(b);

        const QVector<SleepNight> nights = nightsFromVariants(history);
        QCOMPARE(nights.size(), 2);

        QCOMPARE(nights.at(0).startMs, qint64(1700100000) * 1000); // B, newest
        QCOMPARE(nights.at(0).totalMin, 0.0);
        QVERIFY(nights.at(0).timeline.isEmpty());

        QCOMPARE(nights.at(1).startMs, qint64(1700050000) * 1000); // A
        QCOMPARE(nights.at(1).endMs, qint64(1700078000) * 1000);
        QCOMPARE(nights.at(1).totalMin, 410.0);
        QCOMPARE(nights.at(1).deepMin, 70.0);
        QCOMPARE(nights.at(1).lightMin, 250.0);
        QCOMPARE(nights.at(1).remMin, 90.0);
        QCOMPARE(nights.at(1).awakeMin, 20.0);
    }

    void testNightsFromVariantsTimelineMergeWithEndTime()
    {
        // start_time=1700000000s; epochs at +0s/+30s/+60s (awake,light,light);
        // end_time = start_time + 120s, i.e. well past the last epoch (+60s).
        // The merged runs: [0s,30s) awake, then [30s, end_time) light - the
        // last run must stretch all the way to end_time (90s long), *not*
        // just to lastEpoch+30s=90s... here both happen to be 90s wide, so
        // this alone wouldn't prove which rule fired; the dedicated
        // no-end-time test below proves the lastEpoch+30s fallback distinctly.
        // Make end_time deliberately further out (+150s) so the two rules
        // give different, distinguishable results.
        QVariantMap night;
        night[QStringLiteral("start_time")] = 1700000000.0;
        night[QStringLiteral("end_time")] = 1700000150.0; // +150s
        night[QStringLiteral("duration_minutes")] = 2.0;

        QVariantList timeline;
        auto epoch = [](qint64 offsetMs, int stage) {
            QVariantMap e;
            e[QStringLiteral("timestamp")] = qint64(1700000000000LL) + offsetMs;
            e[QStringLiteral("stage")] = stage;
            return e;
        };
        timeline.append(epoch(0, 0));      // awake
        timeline.append(epoch(30000, 1));  // light
        timeline.append(epoch(60000, 1));  // light (merges with previous)
        night[QStringLiteral("stage_timeline")] = timeline;

        QVariantList history;
        history.append(night);
        const QVector<SleepNight> nights = nightsFromVariants(history);
        QCOMPARE(nights.size(), 1);
        QCOMPARE(nights.at(0).timeline.size(), 2);

        const Segment &run0 = nights.at(0).timeline.at(0);
        QCOMPARE(run0.stage, QStringLiteral("awake"));
        QCOMPARE(run0.startMs, qint64(1700000000000LL));
        QCOMPARE(run0.endMs, qint64(1700000030000LL)); // next run's start

        const Segment &run1 = nights.at(0).timeline.at(1);
        QCOMPARE(run1.stage, QStringLiteral("light"));
        QCOMPARE(run1.startMs, qint64(1700000030000LL));
        // Last run: ends at end_time (1700000150000), not lastEpoch+30s
        // (1700000060000+30000=1700000090000) - end_time is later, so it wins.
        QCOMPARE(run1.endMs, qint64(1700000150000LL));
    }

    void testNightsFromVariantsTimelineNoEndTimeAndInvalidStageDropped()
    {
        QVariantMap night;
        night[QStringLiteral("start_time")] = 1700200000.0;
        // No end_time key at all.
        night[QStringLiteral("duration_minutes")] = 2.0;

        QVariantList timeline;
        auto epoch = [](qint64 offsetMs, int stage) {
            QVariantMap e;
            e[QStringLiteral("timestamp")] = qint64(1700200000000LL) + offsetMs;
            e[QStringLiteral("stage")] = stage;
            return e;
        };
        timeline.append(epoch(0, 2));      // deep
        timeline.append(epoch(30000, 2));  // deep (merges)
        timeline.append(epoch(45000, 9));  // invalid stage -> dropped
        timeline.append(epoch(60000, 3));  // rem
        night[QStringLiteral("stage_timeline")] = timeline;

        QVariantList history;
        history.append(night);
        const QVector<SleepNight> nights = nightsFromVariants(history);
        QCOMPARE(nights.size(), 1);
        QCOMPARE(nights.at(0).timeline.size(), 2);

        const Segment &run0 = nights.at(0).timeline.at(0);
        QCOMPARE(run0.stage, QStringLiteral("deep"));
        QCOMPARE(run0.startMs, qint64(1700200000000LL));
        QCOMPARE(run0.endMs, qint64(1700200060000LL)); // next (valid) run's start

        const Segment &run1 = nights.at(0).timeline.at(1);
        QCOMPARE(run1.stage, QStringLiteral("rem"));
        QCOMPARE(run1.startMs, qint64(1700200060000LL));
        // No end_time -> last run ends at its own last epoch + 30s.
        QCOMPARE(run1.endMs, qint64(1700200090000LL));
    }

    /* ═══════════════════════════ stepsDetail() ═════════════════════════ */

    void testStepsDetailHappyPath()
    {
        // Fri 2024-03-15, IST (+19800). "now" = 18:23:00 local.
        const qint64 nowMs = 1710507180000LL;
        const int offset = 19800;

        // Today's buckets fed deliberately out of chronological order to
        // prove the function doesn't depend on input ordering.
        QVector<Bucket> steps;
        steps.append(mkStepBucket(1710497700000LL, 1000)); // 15:45 today
        steps.append(mkStepBucket(1710468000000LL, 500));  // 07:30 today
        steps.append(mkStepBucket(1710506400000LL, 300));  // 18:10 today (partial hour)
        steps.append(mkStepBucket(1710474300000LL, 800));  // 09:15 today
        steps.append(mkStepBucket(1710484200000LL, 1200)); // 12:00 today
        // Prior 6 days (today-6..today-1):
        steps.append(mkStepBucket(1709965800000LL, 6000));  // Sat 03-09 (pos0)
        // pos1 (Sun 03-10) deliberately has no bucket at all.
        steps.append(mkStepBucket(1710138600000LL, 7000));  // Mon 03-11 (pos2)
        steps.append(mkStepBucket(1710225000000LL, 9000));  // Tue 03-12 (pos3)
        steps.append(mkStepBucket(1710311400000LL, 4000));  // Wed 03-13 (pos4)
        steps.append(mkStepBucket(1710397800000LL, 11000)); // Thu 03-14 (pos5)

        QVector<WorkoutRec> workouts;
        // Tue 03-12 run: 5000 m -> "mixed" day (part stride, part GPS).
        workouts.append(mkWorkout(1710210600000LL, QStringLiteral("run"), 1800, 5000.0));
        // Wed 03-13 walk: distance == 4000 * stride exactly -> "gps" day.
        workouts.append(mkWorkout(1710293400000LL, QStringLiteral("walk"), 2400, 2973.6));

        Profile profile = mkProfile(35, true, 70, 180); // stride = 0.413*1.8 = 0.7434 m
        Settings settings;
        settings.stepGoal = 10000; // force goalSource "user" for this test

        const QVariantMap r = stepsDetail(steps, workouts, profile, settings, nowMs, offset);
        assertAllValid(r, QStringLiteral("stepsDetail(happyPath)"));

        QCOMPARE(r.value(QStringLiteral("v")).toInt(), 1);
        QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);

        const QVariantMap today = r.value(QStringLiteral("today")).toMap();
        QCOMPARE(today.value(QStringLiteral("steps")).toInt(), 3800);
        QCOMPARE(today.value(QStringLiteral("goal")).toInt(), 10000);
        QCOMPARE(today.value(QStringLiteral("goalSource")).toString(), QStringLiteral("user"));
        QVERIFY(qAbs(today.value(QStringLiteral("progress")).toDouble() - 0.38) < 1e-9);
        QCOMPARE(today.value(QStringLiteral("updatedMs")).toLongLong(), qint64(1710506400000LL));

        const QVariantList last12h = r.value(QStringLiteral("last12h")).toList();
        QCOMPARE(last12h.size(), 12);
        // hour 07 (pos0): steps=500, total=500
        QCOMPARE(last12h.at(0).toMap().value(QStringLiteral("steps")).toInt(), 500);
        QCOMPARE(last12h.at(0).toMap().value(QStringLiteral("total")).toInt(), 500);
        // hour 08 (pos1): no data -> keys absent
        QVERIFY(!last12h.at(1).toMap().contains(QStringLiteral("steps")));
        QVERIFY(!last12h.at(1).toMap().contains(QStringLiteral("total")));
        // hour 09 (pos2): steps=800, total=1300
        QCOMPARE(last12h.at(2).toMap().value(QStringLiteral("steps")).toInt(), 800);
        QCOMPARE(last12h.at(2).toMap().value(QStringLiteral("total")).toInt(), 1300);
        // hour 12 (pos5): steps=1200, total=2500
        QCOMPARE(last12h.at(5).toMap().value(QStringLiteral("steps")).toInt(), 1200);
        QCOMPARE(last12h.at(5).toMap().value(QStringLiteral("total")).toInt(), 2500);
        // hour 15 (pos8): steps=1000, total=3500
        QCOMPARE(last12h.at(8).toMap().value(QStringLiteral("steps")).toInt(), 1000);
        QCOMPARE(last12h.at(8).toMap().value(QStringLiteral("total")).toInt(), 3500);
        // hour 18 (pos11, current partial hour): steps=300, total=3800
        QCOMPARE(last12h.at(11).toMap().value(QStringLiteral("steps")).toInt(), 300);
        QCOMPARE(last12h.at(11).toMap().value(QStringLiteral("total")).toInt(), 3800);

        const QVariantList week = r.value(QStringLiteral("week")).toList();
        QCOMPARE(week.size(), 7);
        const int expectedSteps[7] = {6000, 0, 7000, 9000, 4000, 11000, 3800};
        for (int i = 0; i < 7; ++i) {
            const QVariantMap day = week.at(i).toMap();
            QCOMPARE(day.value(QStringLiteral("steps")).toInt(), expectedSteps[i]);
            QCOMPARE(day.value(QStringLiteral("goal")).toInt(), 10000);
            QCOMPARE(day.value(QStringLiteral("goalMet")).toBool(), expectedSteps[i] >= 10000);
        }
        QCOMPARE(week.at(6).toMap().value(QStringLiteral("t")).toLongLong(),
                 qint64(1710441000000LL)); // today's local midnight

        // weekAvgSteps over days with data (pos1/Sun excluded): mean of
        // 6000,7000,9000,4000,11000,3800 = 40800/6 = 6800.
        QCOMPARE(r.value(QStringLiteral("weekAvgSteps")).toInt(), 6800);

        const QVariantList distanceWeek = r.value(QStringLiteral("distanceWeek")).toList();
        QCOMPARE(distanceWeek.size(), 7);
        QCOMPARE(distanceWeek.at(0).toMap().value(QStringLiteral("source")).toString(),
                 QStringLiteral("stride")); // pos0: no workout
        QVERIFY(qAbs(distanceWeek.at(0).toMap().value(QStringLiteral("meters")).toDouble()
                      - 4460.4) < 0.01);
        QCOMPARE(distanceWeek.at(3).toMap().value(QStringLiteral("source")).toString(),
                 QStringLiteral("mixed")); // pos3: Tue, partial GPS
        QVERIFY(qAbs(distanceWeek.at(3).toMap().value(QStringLiteral("meters")).toDouble()
                      - 6690.6) < 0.01);
        QCOMPARE(distanceWeek.at(4).toMap().value(QStringLiteral("source")).toString(),
                 QStringLiteral("gps")); // pos4: Wed, fully GPS-covered
        QVERIFY(qAbs(distanceWeek.at(4).toMap().value(QStringLiteral("meters")).toDouble()
                      - 2973.6) < 0.01);

        QVERIFY(qAbs(r.value(QStringLiteral("weekAvgDistanceM")).toDouble() - 4332.96) < 0.01);
        QVERIFY(qAbs(r.value(QStringLiteral("strideM")).toDouble() - 0.7434) < 1e-9);
        QCOMPARE(r.value(QStringLiteral("strideSource")).toString(), QStringLiteral("height"));

        const QVariantMap glance = r.value(QStringLiteral("glance")).toMap();
        QCOMPARE(glance.value(QStringLiteral("value")).toString(), QStringLiteral("3800"));
        QCOMPARE(glance.value(QStringLiteral("goal")).toInt(), 10000);
        QVERIFY(qAbs(glance.value(QStringLiteral("progress")).toDouble() - 0.38) < 1e-9);
    }

    void testStepsDetailGoalAdaptive()
    {
        const qint64 nowMs = 1710507180000LL; // Fri 2024-03-15 18:23 IST
        const int offset = 19800;

        // 4 of the 6 prior days have data (>= 3 threshold met):
        // 6000, 8000, 10000, 12000 -> mean = 9000; 1.10*9000 = 9900,
        // round-to-nearest-10 = 9900 (already a multiple of 10).
        QVector<Bucket> steps;
        steps.append(mkStepBucket(1709965800000LL, 6000));  // pos0 Sat
        steps.append(mkStepBucket(1710138600000LL, 8000));  // pos2 Mon
        steps.append(mkStepBucket(1710225000000LL, 10000)); // pos3 Tue
        steps.append(mkStepBucket(1710311400000LL, 12000)); // pos4 Wed

        Profile profile = mkProfile(35, true, 70, 175);
        Settings settings; // stepGoal = 0 -> automatic
        const QVariantMap r = stepsDetail(steps, {}, profile, settings, nowMs, offset);

        const QVariantMap today = r.value(QStringLiteral("today")).toMap();
        QCOMPARE(today.value(QStringLiteral("goalSource")).toString(), QStringLiteral("adaptive"));
        QCOMPARE(today.value(QStringLiteral("goal")).toInt(), 9900);
    }

    void testStepsDetailGoalDefault()
    {
        const qint64 nowMs = 1710507180000LL;
        const int offset = 19800;

        // Only 2 of the 6 prior days have data -> below the 3-day
        // threshold -> falls back to the population default, 7500.
        QVector<Bucket> steps;
        steps.append(mkStepBucket(1709965800000LL, 6000)); // pos0
        steps.append(mkStepBucket(1710138600000LL, 8000)); // pos2

        Profile profile = mkProfile(35, true, 70, 175);
        Settings settings;
        const QVariantMap r = stepsDetail(steps, {}, profile, settings, nowMs, offset);

        const QVariantMap today = r.value(QStringLiteral("today")).toMap();
        QCOMPARE(today.value(QStringLiteral("goalSource")).toString(), QStringLiteral("default"));
        QCOMPARE(today.value(QStringLiteral("goal")).toInt(), 7500);
    }

    void testStepsDetailNoBucketsStillAvailable()
    {
        const qint64 nowMs = 1710507180000LL;
        const int offset = 19800;

        Profile profile = mkProfile(35, true, 70, 175);
        Settings settings;
        const QVariantMap r =
            stepsDetail(QVector<Bucket>(), QVector<WorkoutRec>(), profile, settings, nowMs, offset);
        assertAllValid(r, QStringLiteral("stepsDetail(empty)"));

        QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);
        const QVariantMap today = r.value(QStringLiteral("today")).toMap();
        QCOMPARE(today.value(QStringLiteral("steps")).toInt(), 0);
        QCOMPARE(today.value(QStringLiteral("goalSource")).toString(), QStringLiteral("default"));
        QVERIFY(!today.contains(QStringLiteral("updatedMs")));

        const QVariantList last12h = r.value(QStringLiteral("last12h")).toList();
        QCOMPARE(last12h.size(), 12);
        for (const QVariant &entry : last12h) {
            QVERIFY(!entry.toMap().contains(QStringLiteral("steps")));
            QVERIFY(!entry.toMap().contains(QStringLiteral("total")));
        }
        QCOMPARE(r.value(QStringLiteral("weekAvgSteps")).toInt(), 0);
        QVERIFY(qAbs(r.value(QStringLiteral("weekAvgDistanceM")).toDouble() - 0.0) < 1e-9);
    }

    void testStepsDetailFutureBucketIgnored()
    {
        const qint64 nowMs = 1710507180000LL;
        const int offset = 19800;

        QVector<Bucket> steps;
        steps.append(mkStepBucket(nowMs + 1000, 500)); // 1 s in the future
        Profile profile = mkProfile(35, true, 70, 175);
        Settings settings;
        const QVariantMap r = stepsDetail(steps, {}, profile, settings, nowMs, offset);

        QCOMPARE(r.value(QStringLiteral("today")).toMap().value(QStringLiteral("steps")).toInt(),
                 0);
    }

    /* ═════════════════════════ heartRateDetail() ═══════════════════════ */

    void testHeartRateDetailNoData()
    {
        const QVariantMap r =
            heartRateDetail(QVector<Bucket>(), Profile(), 1710507180000LL, 19800);
        assertAllValid(r, QStringLiteral("heartRateDetail(no-data)"));
        QCOMPARE(r.value(QStringLiteral("available")).toBool(), false);
        QCOMPARE(r.value(QStringLiteral("reason")).toString(), QStringLiteral("no-data"));
        QCOMPARE(r.keys().size(), 3); // v, available, reason only
    }

    void testHeartRateDetailHappyPath()
    {
        // Fri 2024-03-15, IST. "now" = 18:23:00 local.
        const qint64 nowMs = 1710507180000LL;
        const int offset = 19800;

        QVector<Bucket> hr;
        hr.append(mkHrBucket(1710441000000LL, 70, 65, 75)); // 00:00
        hr.append(mkHrBucket(1710444600000LL, 60, 55, 65)); // 01:00
        hr.append(mkHrBucket(1710448200000LL, 55, 50, 60)); // 02:00
        hr.append(mkHrBucket(1710451800000LL, 65, 60, 70)); // 03:00
        hr.append(mkHrBucket(1710469800000LL, 75, 70, 80)); // 08:00
        hr.append(mkHrBucket(1710484200000LL, 85, 80, 92)); // 12:00
        hr.append(mkHrBucket(1710506400000LL, 72, 68, 78)); // 18:10 (newest)

        // today-6 (Sat 03-09): only 2 buckets -> no window ever reaches 3.
        hr.append(mkHrBucket(1709958000000LL, 65, 60, 70)); // 10:00
        hr.append(mkHrBucket(1709961600000LL, 68, 63, 73)); // 11:00
        // today-5 (Sun 03-10): no buckets at all.

        const QVariantMap r = heartRateDetail(hr, Profile(), nowMs, offset);
        assertAllValid(r, QStringLiteral("heartRateDetail(happyPath)"));

        QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);
        const QVariantMap last = r.value(QStringLiteral("last")).toMap();
        QCOMPARE(last.value(QStringLiteral("bpm")).toInt(), 72);
        QCOMPARE(last.value(QStringLiteral("tMs")).toLongLong(), qint64(1710506400000LL));
        QCOMPARE(last.value(QStringLiteral("ageMin")).toInt(), 13);

        const QVariantList last12h = r.value(QStringLiteral("last12h")).toList();
        QCOMPARE(last12h.size(), 3); // 08:00, 12:00, 18:10 only
        QCOMPARE(last12h.at(0).toMap().value(QStringLiteral("avg")).toInt(), 75);
        QCOMPARE(last12h.at(1).toMap().value(QStringLiteral("avg")).toInt(), 85);
        QCOMPARE(last12h.at(2).toMap().value(QStringLiteral("avg")).toInt(), 72);

        QCOMPARE(r.value(QStringLiteral("min12")).toInt(), 68);
        QCOMPARE(r.value(QStringLiteral("max12")).toInt(), 92);
        QCOMPARE(r.value(QStringLiteral("min24")).toInt(), 50);
        QCOMPARE(r.value(QStringLiteral("max24")).toInt(), 92);

        const QVariantList week = r.value(QStringLiteral("week")).toList();
        QCOMPARE(week.size(), 7);
        const QVariantMap todayEntry = week.at(6).toMap();
        QCOMPARE(todayEntry.value(QStringLiteral("min")).toInt(), 50);
        QCOMPARE(todayEntry.value(QStringLiteral("max")).toInt(), 92);
        QCOMPARE(todayEntry.value(QStringLiteral("avg")).toInt(), 69); // round(482/7)
        QCOMPARE(todayEntry.value(QStringLiteral("resting")).toInt(), 60);

        const QVariantMap pos0 = week.at(0).toMap(); // Sat, 2 buckets, no resting
        QCOMPARE(pos0.value(QStringLiteral("min")).toInt(), 60);
        QCOMPARE(pos0.value(QStringLiteral("max")).toInt(), 73);
        QVERIFY(!pos0.contains(QStringLiteral("resting")));

        const QVariantMap pos1 = week.at(1).toMap(); // Sun, no data at all
        QVERIFY(!pos1.contains(QStringLiteral("min")));
        QVERIFY(pos1.contains(QStringLiteral("t")));

        // restingAvg7: only today has a known resting (60).
        QCOMPARE(r.value(QStringLiteral("restingAvg7")).toInt(), 60);

        const QVariantMap glance = r.value(QStringLiteral("glance")).toMap();
        QCOMPARE(glance.value(QStringLiteral("value")).toString(), QStringLiteral("72"));
        QCOMPARE(glance.value(QStringLiteral("unit")).toString(), QStringLiteral("bpm"));
        const QVariantList spark = glance.value(QStringLiteral("sparkline")).toList();
        QCOMPARE(spark.size(), 24);
        QCOMPARE(spark.at(3).toInt(), 75);
        QCOMPARE(spark.at(11).toInt(), 85);
        QCOMPARE(spark.at(23).toInt(), 72);
        QCOMPARE(spark.at(0).toInt(), 0);
        QCOMPARE(glance.value(QStringLiteral("sparkMin")).toInt(), 72);
        QCOMPARE(glance.value(QStringLiteral("sparkMax")).toInt(), 85);
    }

    void testHeartRateDetailRestingWindowIsHalfOpen()
    {
        // 3 buckets 2h apart: a window boundary bug would let anchor@0's
        // [0,4h) window wrongly include the bucket exactly at 4h, reaching
        // 3 members; the correct half-open window excludes it, so no
        // window here ever reaches 3 and "resting" must be omitted.
        const qint64 nowMs = 1710599400000LL; // 2024-03-16 20:00 IST
        const int offset = 19800;

        QVector<Bucket> hr;
        hr.append(mkHrBucket(1710527400000LL, 65, 65, 65)); // 00:00
        hr.append(mkHrBucket(1710534600000LL, 70, 70, 70)); // 02:00
        hr.append(mkHrBucket(1710541800000LL, 75, 75, 75)); // 04:00

        const QVariantMap r = heartRateDetail(hr, Profile(), nowMs, offset);
        const QVariantMap today = r.value(QStringLiteral("week")).toList().at(6).toMap();
        QCOMPARE(today.value(QStringLiteral("min")).toInt(), 65);
        QCOMPARE(today.value(QStringLiteral("max")).toInt(), 75);
        QCOMPARE(today.value(QStringLiteral("avg")).toInt(), 70);
        QVERIFY(!today.contains(QStringLiteral("resting")));
    }

    void testHeartRateDetailOutsideLast12hStillCountsFor24h()
    {
        // Single bucket 14 h before "now": outside the 12 h window (so
        // last12h is empty and min12/max12 must be omitted) but inside the
        // 24 h window (so min24/max24 and the week/day stats still see it).
        const qint64 nowMs = 1710599400000LL; // 2024-03-16 20:00 IST
        const int offset = 19800;

        QVector<Bucket> hr;
        hr.append(mkHrBucket(1710549000000LL, 80, 75, 85)); // 06:00 same day

        const QVariantMap r = heartRateDetail(hr, Profile(), nowMs, offset);
        assertAllValid(r, QStringLiteral("heartRateDetail(outside12h)"));

        QCOMPARE(r.value(QStringLiteral("last12h")).toList().size(), 0);
        QVERIFY(!r.contains(QStringLiteral("min12")));
        QVERIFY(!r.contains(QStringLiteral("max12")));
        QCOMPARE(r.value(QStringLiteral("min24")).toInt(), 75);
        QCOMPARE(r.value(QStringLiteral("max24")).toInt(), 85);

        const QVariantMap last = r.value(QStringLiteral("last")).toMap();
        QCOMPARE(last.value(QStringLiteral("bpm")).toInt(), 80);
        QCOMPARE(last.value(QStringLiteral("ageMin")).toInt(), 14 * 60);

        const QVariantMap glance = r.value(QStringLiteral("glance")).toMap();
        const QVariantList spark = glance.value(QStringLiteral("sparkline")).toList();
        for (const QVariant &s : spark)
            QCOMPARE(s.toInt(), 0);
        QVERIFY(!glance.contains(QStringLiteral("sparkMin")));
        QVERIFY(!glance.contains(QStringLiteral("sparkMax")));
    }

    /* ═══════════════════════════ sleepDetail() ══════════════════════════ */

    void testSleepDetailNoData()
    {
        const QVariantMap r =
            sleepDetail(QVector<SleepNight>(), Profile(), 1710507180000LL, 19800);
        assertAllValid(r, QStringLiteral("sleepDetail(no-data)"));
        QCOMPARE(r.value(QStringLiteral("available")).toBool(), false);
        QCOMPARE(r.value(QStringLiteral("reason")).toString(), QStringLiteral("no-data"));

        SleepNight zero;
        zero.startMs = 1;
        zero.endMs = 2;
        zero.totalMin = 0; // <= 0 -> also no-data even though the night "exists"
        QVector<SleepNight> nights;
        nights.append(zero);
        const QVariantMap r2 = sleepDetail(nights, Profile(), 1710507180000LL, 19800);
        QCOMPARE(r2.value(QStringLiteral("available")).toBool(), false);
    }

    void testSleepDetailScoreAveragesAndBedtimeDeviation()
    {
        // Newest night: bedtime 22:30 local -> minute-of-day 1350.
        SleepNight n0;
        n0.startMs = 1710522000000LL;
        n0.endMs = 1710550800000LL; // +8h -> elapsed 480 min >= totalMin
        n0.totalMin = 440;
        n0.deepMin = 90;
        n0.remMin = 100;
        n0.lightMin = 250;
        n0.awakeMin = 30; // -> "fair" / "Some Restlessness"

        SleepNight n1; // bedtime 23:00 -> minute 1380
        n1.startMs = 1710437400000LL;
        n1.endMs = 1710462600000LL;
        n1.totalMin = 400;
        n1.deepMin = 70;
        n1.remMin = 90;
        n1.lightMin = 240;
        n1.awakeMin = 10;

        SleepNight n2; // bedtime 22:00 -> minute 1320
        n2.startMs = 1710347400000LL;
        n2.endMs = 1710372600000LL;
        n2.totalMin = 420;
        n2.deepMin = 80;
        n2.remMin = 95;
        n2.lightMin = 245;
        n2.awakeMin = 15;

        SleepNight n3; // bedtime 23:30 -> minute 1410; a "no-data" filler
        n3.startMs = 1710266400000LL;
        n3.endMs = 1710270000000LL;
        n3.totalMin = 0; // excluded from averages, but still counts for gating

        QVector<SleepNight> nights;
        nights.append(n0);
        nights.append(n1);
        nights.append(n2);
        nights.append(n3);

        const QVariantMap r = sleepDetail(nights, Profile(), 1710507180000LL, 19800);
        assertAllValid(r, QStringLiteral("sleepDetail(happyPath)"));
        QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);

        const QVariantMap night = r.value(QStringLiteral("night")).toMap();
        QCOMPARE(night.value(QStringLiteral("inBedMin")).toDouble(), 480.0);
        QCOMPARE(night.value(QStringLiteral("restfulness")).toString(), QStringLiteral("fair"));
        QCOMPARE(night.value(QStringLiteral("restfulnessLabel")).toString(),
                 QStringLiteral("Some Restlessness"));

        // Hand-check: circular mean of the 3 *other* nights' bedtimes
        // (1380, 1320, 1410) ~= 1370.064 min; deviation of 1350 from that
        // ~= 20.064 min (computed independently in Python during design).
        GlanceMetrics::SleepInput expectedInput;
        expectedInput.totalMin = 440;
        expectedInput.inBedMin = 480;
        expectedInput.deepMin = 90;
        expectedInput.remMin = 100;
        expectedInput.lightMin = 250;
        expectedInput.awakeMin = 30;
        expectedInput.needMin = 480;
        expectedInput.bedtimeDeviationMin = 20.064102252039447;
        const GlanceMetrics::SleepScore expected = GlanceMetrics::sleepScore(expectedInput);

        QCOMPARE(night.value(QStringLiteral("score")).toInt(), expected.score);
        QCOMPARE(night.value(QStringLiteral("scoreId")).toString(), expected.id);
        QCOMPARE(night.value(QStringLiteral("scoreLabel")).toString(), expected.label);

        const QVariantList components = r.value(QStringLiteral("components")).toList();
        QCOMPARE(components.size(), expected.components.size());
        for (int i = 0; i < components.size(); ++i) {
            QCOMPARE(components.at(i).toMap().value(QStringLiteral("id")).toString(),
                     expected.components.at(i).id);
            QCOMPARE(components.at(i).toMap().value(QStringLiteral("available")).toBool(),
                     expected.components.at(i).available);
        }

        const QVariantMap averages = r.value(QStringLiteral("averages")).toMap();
        QCOMPARE(averages.value(QStringLiteral("nights")).toInt(), 3); // n3 excluded
        QCOMPARE(averages.value(QStringLiteral("totalMin")).toInt(), 420);
        QCOMPARE(averages.value(QStringLiteral("deepMin")).toInt(), 80);
        QCOMPARE(averages.value(QStringLiteral("lightMin")).toInt(), 245);
        QCOMPARE(averages.value(QStringLiteral("remMin")).toInt(), 95);
        QCOMPARE(averages.value(QStringLiteral("awakeMin")).toInt(), 18);

        const QVariantMap glance = r.value(QStringLiteral("glance")).toMap();
        QCOMPARE(glance.value(QStringLiteral("score")).toInt(), expected.score);
        QCOMPARE(glance.value(QStringLiteral("durationMinutes")).toInt(), 440);
    }

    void testSleepDetailBedtimeDeviationGatingBelowThreshold()
    {
        // Only 3 nights total (2 "others") -> gate not met -> -1 -> the
        // consistency component must be unavailable in the score.
        SleepNight n0;
        n0.startMs = 1710522000000LL;
        n0.endMs = 1710550800000LL;
        n0.totalMin = 440;
        n0.deepMin = 90;
        n0.remMin = 100;
        n0.lightMin = 250;
        n0.awakeMin = 30;

        SleepNight n1 = n0;
        n1.startMs -= 86400000LL;
        n1.endMs -= 86400000LL;
        SleepNight n2 = n0;
        n2.startMs -= 2 * 86400000LL;
        n2.endMs -= 2 * 86400000LL;

        QVector<SleepNight> nights;
        nights.append(n0);
        nights.append(n1);
        nights.append(n2);

        const QVariantMap r = sleepDetail(nights, Profile(), 1710507180000LL, 19800);
        const QVariantList components = r.value(QStringLiteral("components")).toList();
        bool foundConsistency = false;
        for (const QVariant &c : components) {
            const QVariantMap cm = c.toMap();
            if (cm.value(QStringLiteral("id")).toString() == QStringLiteral("consistency")) {
                foundConsistency = true;
                QCOMPARE(cm.value(QStringLiteral("available")).toBool(), false);
            }
        }
        QVERIFY(foundConsistency);
    }

    void testSleepDetailRestfulnessBuckets()
    {
        auto makeNight = [](double awakeMin) {
            SleepNight n;
            n.startMs = 1710522000000LL;
            n.endMs = 1710550800000LL;
            n.totalMin = 400;
            n.deepMin = 80;
            n.remMin = 80;
            n.lightMin = 240;
            n.awakeMin = awakeMin;
            return n;
        };

        QVector<SleepNight> calmNights;
        calmNights.append(makeNight(10));
        QCOMPARE(sleepDetail(calmNights, Profile(), 1710507180000LL, 19800)
                     .value(QStringLiteral("night"))
                     .toMap()
                     .value(QStringLiteral("restfulness"))
                     .toString(),
                 QStringLiteral("calm"));

        QVector<SleepNight> restlessNights;
        restlessNights.append(makeNight(60));
        QCOMPARE(sleepDetail(restlessNights, Profile(), 1710507180000LL, 19800)
                     .value(QStringLiteral("night"))
                     .toMap()
                     .value(QStringLiteral("restfulness"))
                     .toString(),
                 QStringLiteral("restless"));
    }

    void testSleepDetailTimelinePassthrough()
    {
        SleepNight withTimeline;
        withTimeline.startMs = 1710522000000LL;
        withTimeline.endMs = 1710550800000LL;
        withTimeline.totalMin = 400;
        withTimeline.deepMin = 80;
        withTimeline.remMin = 80;
        withTimeline.lightMin = 240;
        withTimeline.awakeMin = 10;
        Segment seg;
        seg.startMs = withTimeline.startMs;
        seg.endMs = withTimeline.startMs + 1800000;
        seg.stage = QStringLiteral("light");
        withTimeline.timeline.append(seg);

        QVector<SleepNight> nights1;
        nights1.append(withTimeline);
        const QVariantMap withR = sleepDetail(nights1, Profile(), 1710507180000LL, 19800);
        QCOMPARE(withR.value(QStringLiteral("hasTimeline")).toBool(), true);
        QCOMPARE(withR.value(QStringLiteral("timeline")).toList().size(), 1);

        SleepNight noTimeline = withTimeline;
        noTimeline.timeline.clear();
        QVector<SleepNight> nights2;
        nights2.append(noTimeline);
        const QVariantMap noR = sleepDetail(nights2, Profile(), 1710507180000LL, 19800);
        QCOMPARE(noR.value(QStringLiteral("hasTimeline")).toBool(), false);
        QCOMPARE(noR.value(QStringLiteral("timeline")).toList().size(), 0);
    }

    /* ═══════════════════════════ caloriesDetail() ══════════════════════ */

    void testCaloriesDetailHappyPathAndDoubleCountClamp()
    {
        const qint64 nowMs = 1710507180000LL; // Fri 2024-03-15 18:23 IST
        const int offset = 19800;

        QVector<Bucket> steps;
        steps.append(mkStepBucket(1710468000000LL, 500));
        steps.append(mkStepBucket(1710474300000LL, 800));
        steps.append(mkStepBucket(1710484200000LL, 1200));
        steps.append(mkStepBucket(1710497700000LL, 1000));
        steps.append(mkStepBucket(1710506400000LL, 300)); // today total = 3800

        QVector<WorkoutRec> workouts;
        // Today: a "run" with distance 5000 m (> daySteps*stride) and
        // avgHr=150 (no calories reported) -> keytelKcal estimate, and the
        // non-workout-steps subtraction clamps to 0 (workout "steps
        // equivalent" exceeds daySteps, documented max(0, ...) rule).
        workouts.append(
            mkWorkout(1710473400000LL, QStringLiteral("run"), 1800, 5000.0, 150.0));
        // Yesterday (Thu 03-14): a "walk" with no HR/calories -> estimated
        // via walkingActiveKcal(3 km, 70 kg) = 105 kcal exactly.
        workouts.append(mkWorkout(1710379800000LL, QStringLiteral("walk"), 2400, 3000.0));

        Profile profile = mkProfile(35, true, 70, 175);
        Settings settings; // bodyFatPct unknown -> mifflin-st-jeor

        const QVariantMap r = caloriesDetail(steps, workouts, profile, settings, nowMs, offset);
        assertAllValid(r, QStringLiteral("caloriesDetail(happyPath)"));

        QCOMPARE(r.value(QStringLiteral("assumedProfile")).toBool(), false);
        const QVariantMap today = r.value(QStringLiteral("today")).toMap();
        QCOMPARE(today.value(QStringLiteral("bmrFormula")).toString(),
                 QStringLiteral("mifflin-st-jeor"));
        QCOMPARE(today.value(QStringLiteral("bmr")).toInt(), 1624); // round(1623.75)
        QCOMPARE(today.value(QStringLiteral("active")).toInt(), 434); // round(433.89...)
        QCOMPARE(today.value(QStringLiteral("rest")).toInt(), 1244);
        QCOMPARE(today.value(QStringLiteral("total")).toInt(), 1678);
        QCOMPARE(today.value(QStringLiteral("projectedActive")).toInt(), 434);
        QCOMPARE(today.value(QStringLiteral("projectedTotal")).toInt(), 2058);

        // weekAvgActive: (105 + 434) / 2 = 269 (integer mean, matching
        // weekAvgSteps's own integer-division convention elsewhere).
        QCOMPARE(r.value(QStringLiteral("weekAvgActive")).toInt(), 269);
        QCOMPARE(r.value(QStringLiteral("typicalActive")).toInt(), 105);

        const QVariantMap glance = r.value(QStringLiteral("glance")).toMap();
        QCOMPARE(glance.value(QStringLiteral("value")).toString(), QStringLiteral("1678"));
        QVERIFY(qAbs(glance.value(QStringLiteral("progress")).toDouble() - 0.8153214) < 1e-5);
        QCOMPARE(glance.value(QStringLiteral("projected")).toInt(), 2058);
    }

    void testCaloriesDetailAssumedProfileDefaults()
    {
        const qint64 nowMs = 1710507180000LL;
        const int offset = 19800;
        const QVariantMap r = caloriesDetail(QVector<Bucket>(), QVector<WorkoutRec>(), Profile(),
                                             Settings(), nowMs, offset);
        assertAllValid(r, QStringLiteral("caloriesDetail(assumedProfile)"));
        QCOMPARE(r.value(QStringLiteral("assumedProfile")).toBool(), true);
        // Defaults: 70 kg / 175 cm / 35 years -> same BMR as the happy-path test.
        QCOMPARE(r.value(QStringLiteral("today")).toMap().value(QStringLiteral("bmr")).toInt(),
                 1624);
        QVERIFY(!r.contains(QStringLiteral("typicalActive"))); // no prior-day data at all
    }

    void testCaloriesDetailBmrFormulaSelection()
    {
        const qint64 nowMs = 1710507180000LL;
        const int offset = 19800;
        Profile profile = mkProfile(35, true, 70, 175);

        Settings katch;
        katch.bodyFatPct = 25.0; // open interval (0,100) -> katch-mcardle
        const QVariantMap rKatch =
            caloriesDetail(QVector<Bucket>(), QVector<WorkoutRec>(), profile, katch, nowMs, offset);
        QCOMPARE(rKatch.value(QStringLiteral("today"))
                     .toMap()
                     .value(QStringLiteral("bmrFormula"))
                     .toString(),
                 QStringLiteral("katch-mcardle"));
        // bmrKatchMcArdle(70, 25) = 370 + 21.6*70*0.75 = 1504.
        QCOMPARE(
            rKatch.value(QStringLiteral("today")).toMap().value(QStringLiteral("bmr")).toInt(),
            1504);

        Settings zeroBf;
        zeroBf.bodyFatPct = 0.0; // boundary: excluded (open interval) -> mifflin
        const QVariantMap rZero =
            caloriesDetail(QVector<Bucket>(), QVector<WorkoutRec>(), profile, zeroBf, nowMs, offset);
        QCOMPARE(rZero.value(QStringLiteral("today"))
                     .toMap()
                     .value(QStringLiteral("bmrFormula"))
                     .toString(),
                 QStringLiteral("mifflin-st-jeor"));

        Settings hundredBf;
        hundredBf.bodyFatPct = 100.0; // boundary: excluded -> mifflin
        const QVariantMap rHundred = caloriesDetail(QVector<Bucket>(), QVector<WorkoutRec>(),
                                                     profile, hundredBf, nowMs, offset);
        QCOMPARE(rHundred.value(QStringLiteral("today"))
                     .toMap()
                     .value(QStringLiteral("bmrFormula"))
                     .toString(),
                 QStringLiteral("mifflin-st-jeor"));
    }

    /* ═════════════════════════ lastActivityDetail() ═══════════════════ */

    void testLastActivityDetailNoData()
    {
        const QVariantMap r =
            lastActivityDetail(QVector<WorkoutRec>(), Profile(), 1710507180000LL, 19800);
        assertAllValid(r, QStringLiteral("lastActivityDetail(no-data)"));
        QCOMPARE(r.value(QStringLiteral("available")).toBool(), false);
        QCOMPARE(r.value(QStringLiteral("reason")).toString(), QStringLiteral("no-data"));
    }

    void testLastActivityDetailHappyPathAndWeeklyRollup()
    {
        // "now" = Fri 2024-03-15 18:23 IST; week starts Mon 2024-03-11 00:00.
        const qint64 nowMs = 1710507180000LL;
        const int offset = 19800;

        QVector<WorkoutRec> workouts;
        // Newest: matches the task's own worked example numbers exactly
        // (15.01 km / 1:10:17).
        workouts.append(mkWorkout(1710502200000LL, QStringLiteral("run"), 4217, 15010.0, 145.0,
                                  172.0, 812.0, 120.0));
        workouts.last().sessionId = QStringLiteral("session-new");
        workouts.append(mkWorkout(1710210600000LL, QStringLiteral("run"), 1800, 5000.0)); // Tue
        workouts.append(mkWorkout(1710297000000LL, QStringLiteral("bike"), 3600, 20000.0)); // Wed
        workouts.append(
            mkWorkout(1710037800000LL, QStringLiteral("run"), 2400, 8000.0)); // Sun, before week
        workouts.append(
            mkWorkout(nowMs + 120000, QStringLiteral("run"), 1800, 99999.0)); // future -> ignored

        const QVariantMap r = lastActivityDetail(workouts, Profile(), nowMs, offset);
        assertAllValid(r, QStringLiteral("lastActivityDetail(happyPath)"));

        QCOMPARE(r.value(QStringLiteral("available")).toBool(), true);
        const QVariantMap workout = r.value(QStringLiteral("workout")).toMap();
        QCOMPARE(workout.value(QStringLiteral("startMs")).toLongLong(), qint64(1710502200000LL));
        QCOMPARE(workout.value(QStringLiteral("type")).toString(), QStringLiteral("run"));
        QCOMPARE(workout.value(QStringLiteral("durationSec")).toInt(), 4217);
        QCOMPARE(workout.value(QStringLiteral("distanceM")).toDouble(), 15010.0);
        QCOMPARE(workout.value(QStringLiteral("paceSecPerKm")).toInt(), 281);
        QCOMPARE(workout.value(QStringLiteral("avgHr")).toInt(), 145);
        QCOMPARE(workout.value(QStringLiteral("maxHr")).toInt(), 172);
        QCOMPARE(workout.value(QStringLiteral("calories")).toInt(), 812);
        QCOMPARE(workout.value(QStringLiteral("ascentM")).toInt(), 120);
        QCOMPARE(workout.value(QStringLiteral("sessionId")).toString(),
                 QStringLiteral("session-new"));

        const QVariantMap weekly = r.value(QStringLiteral("weekly")).toMap();
        QCOMPARE(weekly.value(QStringLiteral("count")).toInt(), 2); // newest + Tue run
        QCOMPARE(weekly.value(QStringLiteral("distanceM")).toDouble(), 20010.0);

        // History: newest first, any type, future records left out.
        const QVariantList history = r.value(QStringLiteral("history")).toList();
        QCOMPARE(history.size(), 4);
        QCOMPARE(history.at(0).toMap().value(QStringLiteral("startMs")).toLongLong(),
                 qint64(1710502200000LL));
        QCOMPARE(history.at(0).toMap().value(QStringLiteral("avgHr")).toInt(), 145);
        QCOMPARE(history.at(0).toMap().value(QStringLiteral("sessionId")).toString(),
                 QStringLiteral("session-new"));
        QVERIFY(history.at(1).toMap().value(QStringLiteral("sessionId")).toString().isEmpty());
        QCOMPARE(history.at(1).toMap().value(QStringLiteral("type")).toString(),
                 QStringLiteral("bike"));
        QCOMPARE(history.at(3).toMap().value(QStringLiteral("startMs")).toLongLong(),
                 qint64(1710037800000LL));

        const QVariantMap glance = r.value(QStringLiteral("glance")).toMap();
        QCOMPARE(glance.value(QStringLiteral("valueLeft")).toString(), QStringLiteral("15.01 km"));
        QCOMPARE(glance.value(QStringLiteral("valueRight")).toString(), QStringLiteral("1:10:17"));
    }

    void testLastActivityDetailZeroDistanceZeroPace()
    {
        QVector<WorkoutRec> workouts;
        workouts.append(mkWorkout(1710502200000LL, QStringLiteral("yoga"), 1800, 0.0));
        const QVariantMap r =
            lastActivityDetail(workouts, Profile(), 1710507180000LL, 19800);
        QCOMPARE(
            r.value(QStringLiteral("workout")).toMap().value(QStringLiteral("paceSecPerKm")).toInt(),
            0);
    }

    void testLastActivityDetailWeekBoundaryMonday()
    {
        // Monday 2024-03-11 00:00:00 IST = 1710095400000.
        const qint64 nowMs = 1710507180000LL;
        const int offset = 19800;

        QVector<WorkoutRec> workouts;
        workouts.append(
            mkWorkout(1710502200000LL, QStringLiteral("run"), 1800, 5000.0)); // newest
        workouts.append(
            mkWorkout(1710095400000LL, QStringLiteral("run"), 600, 1000.0)); // exactly Monday 00:00
        workouts.append(
            mkWorkout(1710095399000LL, QStringLiteral("run"), 600, 2000.0)); // 1s before Monday

        const QVariantMap r = lastActivityDetail(workouts, Profile(), nowMs, offset);
        const QVariantMap weekly = r.value(QStringLiteral("weekly")).toMap();
        QCOMPARE(weekly.value(QStringLiteral("count")).toInt(), 2); // newest + exact-Monday one
        QCOMPARE(weekly.value(QStringLiteral("distanceM")).toDouble(), 6000.0);
    }

    /* ════════════════════ TZ-independence / day boundaries ═════════════ */

    void testDayBoundaryBucketAttributionIst()
    {
        // "now" = Wed 2024-03-20 23:59:59 IST. A bucket at today's exact
        // local midnight must count as *today*; one 1 s earlier (the
        // previous day's last second) must count as *yesterday* - they
        // must never be merged into the same day.
        const qint64 nowMs = 1710959399000LL;
        const int offset = 19800;

        QVector<Bucket> steps;
        steps.append(mkStepBucket(1710873000000LL, 100)); // today's midnight, exactly
        steps.append(mkStepBucket(1710872999000LL, 50));  // yesterday, 23:59:59

        Profile profile = mkProfile(35, true, 70, 175);
        const QVariantMap r = stepsDetail(steps, {}, profile, Settings(), nowMs, offset);
        const QVariantList week = r.value(QStringLiteral("week")).toList();
        QCOMPARE(week.at(6).toMap().value(QStringLiteral("steps")).toInt(), 100); // today
        QCOMPARE(week.at(6).toMap().value(QStringLiteral("t")).toLongLong(),
                 qint64(1710873000000LL));
        QCOMPARE(week.at(5).toMap().value(QStringLiteral("steps")).toInt(), 50); // yesterday
    }

    void testStepsDetailNonWholeHourOffsetPacific()
    {
        // A different, negative, non-IST offset (US Pacific Standard
        // Time, UTC-8 = -28800 s) to prove nothing hardcodes +19800 or a
        // positive sign: a bucket just after local midnight must still
        // land in *today*, not the previous UTC day.
        const int offset = -28800;
        const qint64 nowMs = 1704916800000LL;            // 2024-01-10 12:00:00 PST
        const qint64 bucketMs = 1704873900000LL;         // 2024-01-10 00:05:00 PST

        QVector<Bucket> steps;
        steps.append(mkStepBucket(bucketMs, 321));

        Profile profile = mkProfile(35, true, 70, 175);
        const QVariantMap r = stepsDetail(steps, {}, profile, Settings(), nowMs, offset);
        const QVariantList week = r.value(QStringLiteral("week")).toList();
        QCOMPARE(week.at(6).toMap().value(QStringLiteral("steps")).toInt(), 321);
        QCOMPARE(week.at(6).toMap().value(QStringLiteral("t")).toLongLong(),
                 qint64(1704873600000LL)); // 2024-01-10 00:00:00 PST
    }
    /* ═══════════════════════ readinessDetail ═══════════════════════ */

    void testReadinessDetailFullInputs()
    {
        const qint64 nowMs = 1710507180000LL;
        const qint64 endMs = nowMs - 8LL * 3600000LL;
        // sleep 80, recovered, ACWR 1.0, resting 60 vs earlier mean 60.
        const QVariantMap r = readinessDetail(rdTraining(1.0, 40.0, 0.0, 120.0),
                                              rdSleep(endMs, 80),
                                              rdHeart({60, 60, 60, 0, 60, 60, 60}), nowMs);
        QCOMPARE(r.value(QStringLiteral("v")).toInt(), 1);
        QVERIFY(r.value(QStringLiteral("available")).toBool());
        // charge 88.6, training drain 30 (120 TRIMP), awake drain 12 (8 h).
        QCOMPARE(r.value(QStringLiteral("charge")).toDouble(), 88.6);
        const QVariantMap drain = r.value(QStringLiteral("drain")).toMap();
        QCOMPARE(drain.value(QStringLiteral("training")).toDouble(), 30.0);
        QCOMPARE(drain.value(QStringLiteral("awake")).toDouble(), 12.0);
        QCOMPARE(r.value(QStringLiteral("score")).toInt(), 47);
        QCOMPARE(r.value(QStringLiteral("id")).toString(), QStringLiteral("low"));
        QCOMPARE(r.value(QStringLiteral("updatedMs")).toLongLong(), nowMs);
        QCOMPARE(r.value(QStringLiteral("nightEndMs")).toLongLong(), endMs);
        QCOMPARE(r.value(QStringLiteral("components")).toList().size(), 4);
        const QVariantMap inputs = r.value(QStringLiteral("inputs")).toMap();
        QCOMPARE(inputs.value(QStringLiteral("todayTrimp")).toDouble(), 120.0);
        QCOMPARE(inputs.value(QStringLiteral("hoursAwake")).toDouble(), 8.0);
        QCOMPARE(inputs.value(QStringLiteral("restingDeltaBpm")).toDouble(), 0.0);
        assertAllValid(r, QStringLiteral("readinessDetail(full)"));
    }

    void testReadinessDetailDropsMissingInputs()
    {
        const qint64 nowMs = 1710507180000LL;
        const qint64 endMs = nowMs - 2LL * 3600000LL;
        // No training, no HR: sleep alone gives the charge, so 60 - 3 = 57.
        const QVariantMap r = readinessDetail({}, rdSleep(endMs, 60), {}, nowMs);
        QVERIFY(r.value(QStringLiteral("available")).toBool());
        QCOMPARE(r.value(QStringLiteral("score")).toInt(), 57);
        const QVariantMap inputs = r.value(QStringLiteral("inputs")).toMap();
        QVERIFY(!inputs.contains(QStringLiteral("acwr")));
        QVERIFY(!inputs.contains(QStringLiteral("recoveryHours")));
        QVERIFY(!inputs.contains(QStringLiteral("restingDeltaBpm")));
        int available = 0;
        for (const QVariant &c : r.value(QStringLiteral("components")).toList())
            available += c.toMap().value(QStringLiteral("available")).toBool() ? 1 : 0;
        QCOMPARE(available, 1);
        assertAllValid(r, QStringLiteral("readinessDetail(sleep only)"));

        // No chronic load: ACWR is dropped; a missing last session drops recovery.
        QVariantMap training = rdTraining(0.0, 0.0, 0.0, 0.0);
        QVariantMap recovery = training.value(QStringLiteral("recovery")).toMap();
        recovery[QStringLiteral("lastSessionStartMs")] = qint64(0);
        training[QStringLiteral("recovery")] = recovery;
        const QVariantMap noLoad = readinessDetail(training, rdSleep(endMs, 60), {}, nowMs);
        const QVariantMap noLoadInputs = noLoad.value(QStringLiteral("inputs")).toMap();
        QVERIFY(!noLoadInputs.contains(QStringLiteral("acwr")));
        QVERIFY(!noLoadInputs.contains(QStringLiteral("recoveryHours")));

        // Resting HR needs today and two earlier days.
        const QVariantMap fewDays = readinessDetail({}, rdSleep(endMs, 60),
                                                    rdHeart({0, 0, 0, 0, 58, 0, 60}), nowMs);
        QVERIFY(!fewDays.value(QStringLiteral("inputs")).toMap()
                     .contains(QStringLiteral("restingDeltaBpm")));
        const QVariantMap noToday = readinessDetail({}, rdSleep(endMs, 60),
                                                    rdHeart({58, 58, 58, 58, 58, 58, 0}), nowMs);
        QVERIFY(!noToday.value(QStringLiteral("inputs")).toMap()
                     .contains(QStringLiteral("restingDeltaBpm")));
        const QVariantMap raised = readinessDetail({}, rdSleep(endMs, 60),
                                                   rdHeart({56, 56, 56, 0, 0, 56, 60}), nowMs);
        QCOMPARE(raised.value(QStringLiteral("inputs")).toMap()
                       .value(QStringLiteral("restingDeltaBpm")).toDouble(), 4.0);
    }

    void testReadinessDetailNeedsRecentSleep()
    {
        const qint64 nowMs = 1710507180000LL;
        const QVariantMap none = readinessDetail(rdTraining(1.0, 40.0, 0.0, 0.0), {}, {}, nowMs);
        QVERIFY(!none.value(QStringLiteral("available")).toBool());
        QCOMPARE(none.value(QStringLiteral("reason")).toString(), QStringLiteral("no-sleep"));
        QCOMPARE(none.value(QStringLiteral("v")).toInt(), 1);
        QVERIFY(!none.contains(QStringLiteral("score")));

        const QVariantMap stale =
            readinessDetail({}, rdSleep(nowMs - 37LL * 3600000LL, 90), {}, nowMs);
        QVERIFY(!stale.value(QStringLiteral("available")).toBool());
        QCOMPARE(stale.value(QStringLiteral("reason")).toString(), QStringLiteral("stale-sleep"));

        const QVariantMap edge =
            readinessDetail({}, rdSleep(nowMs - 36LL * 3600000LL, 90), {}, nowMs);
        QVERIFY(edge.value(QStringLiteral("available")).toBool());

        // A night that has not ended yet drains nothing.
        const QVariantMap asleep = readinessDetail({}, rdSleep(nowMs + 3600000LL, 90), {}, nowMs);
        QCOMPARE(asleep.value(QStringLiteral("drain")).toMap()
                       .value(QStringLiteral("awake")).toDouble(), 0.0);
        assertAllValid(none, QStringLiteral("readinessDetail(no-sleep)"));
        assertAllValid(stale, QStringLiteral("readinessDetail(stale)"));
    }

    /* ═══════════ consolidated D-Bus QVariant-validity sweep ═══════════ */

    void testNoFunctionEverEmitsInvalidQVariant()
    {
        // One pass over every function's available *and* unavailable path,
        // with a representative non-trivial fixture, asserting recursively
        // that no invalid/null QVariant is ever present (gaps must be
        // omitted keys, never invalid values) - the core D-Bus safety rule.
        const qint64 nowMs = 1710507180000LL;
        const int offset = 19800;
        Profile profile = mkProfile(35, true, 70, 180);

        QVector<Bucket> steps;
        steps.append(mkStepBucket(1710468000000LL, 500));
        assertAllValid(stepsDetail(steps, {}, profile, Settings(), nowMs, offset),
                        QStringLiteral("sweep:stepsDetail(available)"));
        assertAllValid(stepsDetail({}, {}, Profile(), Settings(), nowMs, offset),
                        QStringLiteral("sweep:stepsDetail(empty)"));

        QVector<Bucket> hr;
        hr.append(mkHrBucket(1710506400000LL, 72, 68, 78));
        assertAllValid(heartRateDetail(hr, profile, nowMs, offset),
                        QStringLiteral("sweep:heartRateDetail(available)"));
        assertAllValid(heartRateDetail({}, profile, nowMs, offset),
                        QStringLiteral("sweep:heartRateDetail(no-data)"));

        SleepNight night;
        night.startMs = 1710522000000LL;
        night.endMs = 1710550800000LL;
        night.totalMin = 440;
        night.deepMin = 90;
        night.remMin = 100;
        night.lightMin = 250;
        night.awakeMin = 30;
        QVector<SleepNight> nights;
        nights.append(night);
        assertAllValid(sleepDetail(nights, profile, nowMs, offset),
                        QStringLiteral("sweep:sleepDetail(available)"));
        assertAllValid(sleepDetail({}, profile, nowMs, offset),
                        QStringLiteral("sweep:sleepDetail(no-data)"));

        QVector<WorkoutRec> workouts;
        workouts.append(mkWorkout(1710473400000LL, QStringLiteral("run"), 1800, 5000.0, 150.0));
        assertAllValid(caloriesDetail(steps, workouts, profile, Settings(), nowMs, offset),
                        QStringLiteral("sweep:caloriesDetail"));
        assertAllValid(caloriesDetail({}, {}, Profile(), Settings(), nowMs, offset),
                        QStringLiteral("sweep:caloriesDetail(assumedProfile)"));

        assertAllValid(lastActivityDetail(workouts, profile, nowMs, offset),
                        QStringLiteral("sweep:lastActivityDetail(available)"));
        assertAllValid(lastActivityDetail({}, profile, nowMs, offset),
                        QStringLiteral("sweep:lastActivityDetail(no-data)"));
    }
};

QTEST_APPLESS_MAIN(TestGlanceDaily)
#include "test_glancedaily.moc"
