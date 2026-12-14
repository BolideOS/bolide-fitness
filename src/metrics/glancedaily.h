/*
 * Copyright (C) 2026 BolideOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef GLANCEDAILY_H
#define GLANCEDAILY_H

#include "glanceinsights.h"

#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

/**
 * @brief Assembles the day-to-day "at a glance" detail records (steps,
 * heart rate, sleep, calories, last activity) the watch's Glance detail
 * screens read, from raw powerd/sensor aggregates and recent history.
 *
 * Like GlanceMetrics and GlanceInsights, every function here is
 * deterministic given its explicit inputs: no QDateTime::currentDateTime(),
 * no QTimer, no QFile or other I/O, no Qt private API. "Now" and local-day
 * boundaries are always derived from the caller-supplied `nowMs` (epoch
 * milliseconds) and `utcOffsetSec` (a fixed signed UTC offset in seconds)
 * by plain integer arithmetic — never from the host's time zone database.
 * This means **no daylight-saving transitions are modelled**: a caller
 * that wants a calendar-correct local day must recompute the offset itself
 * (e.g. once a day, or on a timezone-change notification) and pass the
 * result in; this library only ever applies one fixed offset per call.
 *
 * Distances are metres, durations are seconds, timestamps are epoch
 * milliseconds (qint64) unless documented otherwise. Every function
 * returns a QVariantMap with "v":1 and "available":bool; when unavailable
 * it carries only "v", "available":false and a short machine-readable
 * "reason" (e.g. "no-data") — never NaN, infinity, or a crash. Because
 * these maps travel over D-Bus, an invalid/null QVariant can never appear
 * in a returned map or list: a value that cannot be computed is always
 * represented by omitting its key (or, where the contract below says so,
 * by a defined 0/empty value), never by inserting QVariant().
 *
 * `Bucket` (a single powerd aggregate over some period) carries only a
 * start timestamp, not an explicit width: the per-glance functions below
 * therefore always attribute a whole bucket to the local day/hour/window
 * containing its *start* time `tMs`, even though a real bucket "may
 * overlap day boundaries" per its own contract. This is a deliberate,
 * documented simplification forced by the struct's shape (no end/width
 * field to split a bucket at a boundary with), not an oversight.
 */
namespace GlanceDaily {

/**
 * One powerd aggregate bucket over some period no wider than 60 minutes.
 * `tMs` is the bucket's start (epoch ms). Step-counter rows carry their
 * per-bucket step delta as `avg` * `count` (i.e. `sum = avg * count`);
 * heart-rate rows carry bpm directly in `avg`/`min`/`max`. Buckets may be
 * any width <= 60 min, may straddle a local day boundary, may be given
 * unsorted, and may have gaps between them; every function here sorts/
 * groups them itself and ignores any bucket with `count <= 0`.
 */
struct Bucket {
    qint64 tMs = 0;
    double min = 0;
    double max = 0;
    double avg = 0;
    int count = 0;
};

/** Per-user configuration the steps/calories glances need. */
struct Settings {
    int stepGoal = 0;        // 0 = automatic (see stepsDetail())
    double bodyFatPct = -1;  // < 0 = unknown
};

/** One contiguous run of a single sleep stage within a night's timeline. */
struct Segment {
    qint64 startMs = 0;
    qint64 endMs = 0;
    QString stage; // "awake" | "light" | "deep" | "rem"
};

/**
 * One recorded sleep session ("night"), normalised from whatever history
 * source supplied it (see nightsFromVariants()). `timeline`, when known,
 * is the night's stage-by-stage runs, oldest segment first.
 */
struct SleepNight {
    qint64 startMs = 0;
    qint64 endMs = 0;
    double totalMin = 0;
    double deepMin = 0;
    double lightMin = 0;
    double remMin = 0;
    double awakeMin = 0;
    QVector<Segment> timeline;
};

/**
 * Tolerantly parses a sleep-history QVariantList as returned by
 * HealthRecordManager::getSleepHistory() into SleepNight values.
 *
 * Each entry's keys: "start_time"/"end_time" (epoch **seconds**, per
 * HealthRecordManager's own payload convention — multiplied by 1000 here
 * to get the epoch-millisecond fields this library otherwise uses
 * throughout), "duration_minutes", "deep_minutes", "light_minutes",
 * "rem_minutes", "awake_minutes" (all missing -> 0). An entry whose
 * resolved start time is <= 0 is dropped (same convention
 * GlanceInsights::workoutsFromVariants() uses for workouts).
 *
 * The optional "stage_timeline" is a list of maps sampled at
 * SleepTracker's fixed 30 s epoch length (SleepTracker::EPOCH_DURATION_MS
 * in src/domain/sleeptracker.cpp), each `{timestamp (epoch ms), stage (int),
 * hr, movement}`. `stage` is SleepTracker::SleepStage (sleeptracker.h):
 * 0 Awake, 1 Light, 2 Deep, 3 REM, mapped here to "awake"/"light"/"deep"/
 * "rem". Entries are sorted by timestamp, then consecutive entries sharing
 * the same stage are merged into one Segment; an entry whose stage falls
 * outside 0..3 is dropped (tolerant of corrupt data) rather than
 * aborting the merge. A run's segment ends at the timestamp of the next
 * run (whatever stage it is), except the very last run, which ends at the
 * night's own `end_time` when that is known and later than the run's
 * start, else at its last epoch's timestamp + 30 s. A night with no
 * "stage_timeline" key (or an empty one) gets an empty `timeline`.
 *
 * The result is sorted newest-first by start time, matching
 * HealthRecordManager::getSleepHistory()'s own ordering.
 */
QVector<SleepNight> nightsFromVariants(const QVariantList &history);

/**
 * The steps glance's detail record: today's count/goal/progress, a
 * rolling 12-hour hourly trend, a 7-day trend, and a 7-day walking-
 * distance estimate that discounts GPS-tracked workout distance.
 *
 * Always available (there is no "last X" selection to fail here: zero
 * steps from zero buckets is itself a valid, if uninteresting, answer).
 * `profile.heightCm` feeds the stride estimate (GlanceMetrics::
 * strideLengthM()); a missing/non-positive height defaults to 175 cm (the
 * documented population default this library uses throughout).
 *
 * Goal rule (first match wins):
 *   1. `settings.stepGoal > 0`         -> that value, goalSource "user".
 *   2. >= 3 of the 6 days before today (the non-today entries of `week`,
 *      below) have at least one qualifying bucket -> goalSource
 *      "adaptive": clamp(round-to-nearest-10(1.10 * mean of those having-
 *      data days' steps), 5000, 15000). Anchoring this to the same 6-day
 *      window already shown in `week` (rather than an unbounded scan of
 *      `stepBuckets`, which has no documented history bound) keeps the
 *      rule well-defined and mirrors caloriesDetail()'s own "prior 6
 *      days" convention.
 *   3. Otherwise -> 7500, goalSource "default" (Lee, I-M. et al. (2019),
 *      "Association of Step Volume and Intensity With All-Cause Mortality
 *      in Older Women", JAMA Intern Med 179(8), and Paluch, A.E. et al.
 *      (2022), "Daily steps and all-cause mortality: a meta-analysis of 15
 *      international cohorts", Lancet Public Health 7(3): all-cause
 *      mortality benefit largely plateaus around 7000-8000 steps/day).
 * `progress` is steps/goal clamped to [0,1].
 *
 * Output shape:
 *   today: { steps, goal, goalSource, progress,
 *            updatedMs (the tMs of the most recent bucket with data today
 *              — the closest available proxy for "when this was last
 *              updated", since Bucket has no end/width field; omitted
 *              when today has no bucket data at all) }
 *   last12h: [ 12 local-hour-aligned entries oldest -> newest, the last
 *              being the current (partial) hour: {t: hour start ms,
 *              steps (that hour's own total), total (cumulative since the
 *              midnight of *that hour's own local day*, defensively
 *              clamped to <= today.steps)}; `steps`/`total` are both
 *              omitted together on an hour with no bucket data. ]
 *   week: [ 7 local-day entries oldest -> newest, last = today (partial):
 *           {t: day start ms, steps (0 on a day with no data), goal (the
 *            same value as today.goal), goalMet (steps >= goal)} ]
 *   weekAvgSteps: mean of `week` steps over the days that have any bucket
 *                 data (0 if none do).
 *   distanceWeek: [ 7 entries, same days as `week`: {t, meters, source}.
 *     Per day: workoutDistanceM = sum of distanceM for that day's walk/
 *     run/hike-type workouts (GlanceInsights::isWalk()/isRun()/isHike());
 *     gpsSteps = workoutDistanceM / strideM; meters = (daySteps -
 *     min(daySteps, gpsSteps)) * strideM + workoutDistanceM; source is
 *     "gps" when the whole distance came from workouts (no stride-based
 *     remainder), "mixed" when both contributed, else "stride". ]
 *   weekAvgDistanceM: the plain mean of distanceWeek's 7 `meters` values
 *     (unlike weekAvgSteps, every day counts here, since a zero-distance
 *     day is itself a meaningful data point for a distance average).
 *   strideM: GlanceMetrics::strideLengthM(effective height).
 *   strideSource: always "height" (the only source this library has).
 *   glance: { value (today.steps as a string), goal, progress }
 */
QVariantMap stepsDetail(const QVector<Bucket> &stepBuckets,
                        const QVector<GlanceInsights::WorkoutRec> &workouts,
                        const GlanceInsights::Profile &profile, const Settings &settings,
                        qint64 nowMs, int utcOffsetSec);

/**
 * The heart-rate glance's detail record: the latest reading, a rolling
 * 12-hour bucket trace, 12 h/24 h min/max, a 7-day min/max/avg/resting
 * trend, and a 24-point half-hourly sparkline.
 *
 * Reason "no-data": no bucket in `hrBuckets` has count > 0 at all (so
 * there is no "latest reading" to report).
 *
 * A day's `resting` heart rate is the lowest 4-hour rolling average of
 * that day's bucket averages (each bucket weighted by its own `count`),
 * requiring at least 3 buckets with data inside the 4 h window for it to
 * count as a candidate — a Garmin/Firstbeat-style definition (as publicly
 * described in Firstbeat's white papers on resting-HR estimation from
 * sparse wrist samples: the lowest sustained multi-hour average, not a
 * single lowest instant, since the watch only samples HR intermittently
 * to save battery). The result is clamped to the physiologically sane
 * [30, 100] bpm range and the key is omitted entirely when no window ever
 * reaches 3 samples (not invented from less evidence than that).
 *
 * Output shape (available == true):
 *   last: { bpm (round of the newest data-bearing bucket's avg), tMs,
 *           ageMin (round((nowMs - tMs)/60000)) }
 *   last12h: [ one entry per non-empty bucket with tMs in
 *              [nowMs-12h, nowMs], oldest -> newest: {t, avg, min, max}
 *              (bucket fields rounded to int) ]
 *   min12, max12, min24, max24: bucket min/max over the 12 h/24 h windows.
 *   week: [ 7 local-day entries oldest -> newest, last = today: a day
 *           with no bucket data is just {t}; otherwise {t, min, max, avg
 *           (count-weighted mean of bucket averages), resting (see
 *           above; omitted when it cannot be computed)} ]
 *   restingAvg7: mean of the known `resting` values across `week`;
 *                omitted when none of the 7 days has one.
 *   glance: { value (last.bpm as a string), unit:"bpm",
 *             sparkline: [24 numbers, the last 12 h as 24 fixed 30-minute
 *               slots oldest -> newest, each the rounded count-weighted
 *               mean bpm of that slot's bucket data, or 0 for an empty
 *               slot], sparkMin, sparkMax (over the sparkline's non-zero
 *               entries; both omitted when every slot is empty) }
 */
QVariantMap heartRateDetail(const QVector<Bucket> &hrBuckets, const GlanceInsights::Profile &profile,
                            qint64 nowMs, int utcOffsetSec);

/**
 * The sleep glance's detail record for the most recent night, scored by
 * GlanceMetrics::sleepScore() ("Bolide Sleep Score v1", see glancemetrics.h
 * section F for its full component breakdown and citations), plus a
 * short recent-nights trend.
 *
 * `nightsNewestFirst` is defensively re-sorted by startMs (descending)
 * regardless of the order it is actually given in, so this function's
 * result never depends on caller ordering.
 *
 * Reason "no-data": the list is empty, or its newest night has
 * `totalMin <= 0`.
 *
 * `inBedMin` (fed to SleepScore as SleepInput::inBedMin) is
 * `(endMs-startMs)/60000` when that elapsed time is >= `totalMin`, else
 * `totalMin + awakeMin` (so a night whose recorded start/end window is
 * implausibly short still yields a sane, if conservative, time-in-bed).
 *
 * `bedtimeDeviationMin` (SleepInput::bedtimeDeviationMin) needs >= 3
 * *other* nights in the list (i.e. the list has >= 4 nights in total) to
 * be computed at all — read literally from the task's "mean ... of the
 * other nights in the list, when >= 3 nights exist": the "nights" whose
 * existence is being counted are those same "other nights", so what must
 * reach 3 is that set, not the list as a whole. Below that it is -1
 * (unknown), and the consistency score component is dropped as per
 * GlanceMetrics::sleepScore()'s own renormalisation rule. When available,
 * each other night's "bedtime" is its local time-of-day in minutes
 * (0..1440) at `startMs`; their mean is a circular mean (mean of
 * sin/cos, since 23:50 and 00:10 are 20 minutes apart, not ~1420); the
 * deviation is the newest night's own bedtime-of-day's circular distance
 * from that mean (0..720 minutes).
 *
 * `restfulness`/`restfulnessLabel` (not part of SleepScore; a parallel,
 * independent read on simply how much of the night was spent awake):
 *   awakeMin <= 20 -> "calm"/"Calm Sleep"
 *   awakeMin <= 45 -> "fair"/"Some Restlessness"
 *   otherwise      -> "restless"/"Restless Sleep"
 *
 * Output shape (available == true):
 *   night: { startMs, endMs, totalMin, inBedMin, deepMin, lightMin,
 *            remMin, awakeMin, score, scoreId, scoreLabel, restfulness,
 *            restfulnessLabel }
 *   components: [ {id, weight, value, available}, ... ] (SleepScore's own
 *               six components, in their declared order)
 *   timeline: [ {startMs, endMs, stage}, ... ] (the newest night's merged
 *              runs; an empty list when that night has none)
 *   hasTimeline: !timeline.isEmpty()
 *   averages: { nights (how many of the up-to-7 most recent nights have
 *               totalMin > 0), totalMin, deepMin, lightMin, remMin,
 *               awakeMin (means over those nights, rounded) }
 *   glance: { score, durationMinutes (round(night.totalMin)) }
 */
QVariantMap sleepDetail(const QVector<SleepNight> &nightsNewestFirst,
                        const GlanceInsights::Profile &profile, qint64 nowMs, int utcOffsetSec);

/**
 * The calories glance's detail record: today's rest/active/total kcal
 * split and end-of-day projection (GlanceMetrics::dayEnergy()), plus a
 * 7-day active-kcal trend.
 *
 * Always available: a missing weight/height/age falls back to this
 * library's documented population defaults (70 kg / 175 cm / 35 years —
 * same defaults as stepsDetail()/lastActivityDetail()) rather than
 * withholding a result, since *some* estimate (even a generic one) is
 * more useful to a glance card than none. `assumedProfile` is set true
 * precisely when weight, height *and* age were all unknown (every input
 * to both BMR formulas had to be defaulted), so the UI can flag the
 * result as a rough, unpersonalised estimate without having to hide it.
 *
 * BMR is GlanceMetrics::bmrKatchMcArdle() (bmrFormula "katch-mcardle")
 * when `settings.bodyFatPct` is in the open interval (0, 100), else
 * GlanceMetrics::bmrMifflinStJeor() (bmrFormula "mifflin-st-jeor").
 *
 * A local day's active kcal is the sum, over that day's workouts, of:
 *   - `calories` when > 0;
 *   - else GlanceMetrics::walkingActiveKcal() of the workout's own
 *     distance for a walk/hike (GlanceInsights::isWalk()/isHike()), or
 *     GlanceMetrics::keytelKcal(avgHr, durationSec/60, ...) when
 *     avgHr > 0;
 *   - else 0 (nothing to estimate from);
 * plus GlanceMetrics::walkingActiveKcal() of that day's *non-workout*
 * steps, i.e. the steps left over after subtracting the steps already
 * "spent" walking/running/hiking that day: workoutStepsEquivalent = (sum
 * of distanceM over that day's walk/run/hike workouts) / strideM;
 * nonWorkoutSteps = max(0, daySteps - workoutStepsEquivalent). This is
 * the documented double-counting rule: without it, a tracked walk's
 * distance would be paid for twice, once as the workout's own calorie
 * estimate and again as plain step-based walking energy for the same
 * steps. The walk/run/hike restriction mirrors stepsDetail()'s own
 * distanceWeek rule, for the same reason (a workout type that doesn't
 * generate "steps" at all, e.g. swimming, must not reduce the step-based
 * estimate).
 *
 * `typicalActiveKcal` (GlanceMetrics::dayEnergy()'s projection baseline)
 * is the mean active kcal over the prior 6 days (today-6..today-1) that
 * have any active kcal > 0, or -1 (unknown) when none do.
 *
 * Output shape:
 *   today: { total, rest, active, projectedTotal, projectedActive, bmr,
 *            bmrFormula }   (GlanceMetrics::DayEnergy fields, rounded to
 *            int except bmrFormula)
 *   week: [ 7 local-day entries oldest -> newest, last = today (partial):
 *           {t, active} ]
 *   weekAvgActive: mean of `week`'s active over the days with active > 0
 *                  (0 if none do).
 *   typicalActive: as above; omitted when unknown.
 *   assumedProfile: see above.
 *   glance: { value (today.total as a string), progress (total/
 *             projectedTotal, clamped [0,1]), projected (projectedTotal) }
 */
QVariantMap caloriesDetail(const QVector<Bucket> &stepBuckets,
                           const QVector<GlanceInsights::WorkoutRec> &workouts,
                           const GlanceInsights::Profile &profile, const Settings &settings,
                           qint64 nowMs, int utcOffsetSec);

/**
 * The last-activity glance's detail record for the single most recent
 * qualifying workout (startMs <= nowMs + 60 s, durationSec > 0 — a
 * future-dated or zero-length entry cannot be "the last activity").
 *
 * Reason "no-data": no workout qualifies.
 *
 * `weekly` sums the *same* workout `type` (an exact, case-sensitive string
 * match against the selected workout's own `type` — this is a specific-
 * category rollup, not the fuzzy isWalk()/isRun()/isHike() classification
 * used elsewhere in this library) from the local Monday 00:00 of the week
 * containing `nowMs` (ISO-8601 week start) through `nowMs` inclusive; the
 * selected workout itself is included whenever its own startMs falls in
 * that range, with no special-casing needed.
 *
 * Output shape (available == true):
 *   workout: { startMs, type, name, durationSec, distanceM,
 *              paceSecPerKm (round(durationSec / (distanceM/1000)), or 0
 *                when distanceM <= 0 or durationSec <= 0),
 *              avgHr, maxHr, calories, ascentM (all rounded to int; 0
 *              means "unknown", these keys are never omitted) }
 *   weekly: { distanceM, count }
 *   glance: { valueLeft ("12.34 km", 2 decimals — same format as the
 *             rest of this codebase's distance display, e.g.
 *             GlanceModel's distanceText()), valueRight
 *             (GlanceMetrics::formatDuration(durationSec)) }
 */
QVariantMap lastActivityDetail(const QVector<GlanceInsights::WorkoutRec> &workouts,
                               const GlanceInsights::Profile &profile, qint64 nowMs,
                               int utcOffsetSec);

/**
 * The readiness glance's detail record ("Bolide Readiness v1",
 * GlanceMetrics::readiness(), whose header holds the formula and its
 * citations), assembled from the three detail records Fitness already
 * computes: the training detail (GlanceInsights::trainingDetail), the
 * sleep detail (sleepDetail) and the heart-rate detail (heartRateDetail).
 * Pure like the rest of this library; "now" is `nowMs`.
 *
 * Inputs, each dropped (never guessed) when its record lacks it:
 *   sleep score        sleep.night.score; only while that night ended no
 *                      more than 36 h before `nowMs`, and it is required
 *   recovery hours     training.recovery.hoursRemaining, when the record
 *                      names a last session (lastSessionStartMs > 0)
 *   ACWR               training.load.acwr, when load.chronic28 > 0
 *   resting-HR delta   today's resting HR (heartRate.week, last entry) minus
 *                      the mean of the earlier days' resting HR; needs today
 *                      and at least 2 earlier days
 *   today's TRIMP      training.load.last7, last entry (0 when unknown)
 *   hours awake        (nowMs - sleep.night.endMs) / 1 h, at least 0
 *
 * Reason "no-sleep": the sleep detail is unavailable or has no end time.
 * Reason "stale-sleep": the newest night ended more than 36 h ago.
 *
 * Output shape (available == true):
 *   score (5..100), id ("poor"|"low"|"moderate"|"high"|"prime"), label,
 *   charge (the morning charge before drains, rounded to 1 decimal),
 *   drain: { training, awake } (points, rounded to 1 decimal),
 *   components: [ {id, weight, value, available}, ... ] (sleep, recovery,
 *               load, resting-hr, in that order),
 *   inputs: { sleepScore, recoveryHours?, acwr?, restingDeltaBpm?,
 *             todayTrimp, hoursAwake } (unknown inputs omitted),
 *   nightEndMs, updatedMs (= nowMs: the value is only as fresh as the
 *   moment Fitness assembled it)
 */
QVariantMap readinessDetail(const QVariantMap &training, const QVariantMap &sleep,
                            const QVariantMap &heartRate, qint64 nowMs);

} // namespace GlanceDaily

#endif // GLANCEDAILY_H
