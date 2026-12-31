/*
 * Copyright (C) 2026 BolideOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef GLANCEINSIGHTS_H
#define GLANCEINSIGHTS_H

#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

/**
 * @brief Assembles GlanceMetrics' pure maths into the plain QVariantMap/
 * QVariantList records the watch's Glance detail screens read, over a
 * recent-workouts history.
 *
 * Like GlanceMetrics, every function here is deterministic given its
 * explicit inputs: no QDateTime::currentDateTime(), no timers, no file or
 * D-Bus I/O, no Qt private API. "Now" and local-day boundaries are always
 * derived from the caller-supplied `nowMs` (epoch milliseconds) and
 * `utcOffsetSec` (a fixed signed UTC offset in seconds) by plain integer
 * arithmetic — never from the host's time zone database. This means
 * **no daylight-saving transitions are modelled**: a caller that wants a
 * calendar-correct local day must recompute the offset itself (e.g. once
 * a day, or on a timezone-change notification) and pass the result in;
 * this library only ever applies one fixed offset per call.
 *
 * Distances are metres, durations are seconds, timestamps are epoch
 * milliseconds (qint64) unless documented otherwise. Every function
 * returns a QVariantMap with "v":1 and "available":bool; when the inputs
 * cannot support a useful answer, it instead carries "available":false and
 * a short machine-readable "reason" (e.g. "no-workouts", "no-vo2",
 * "no-hike", "no-hr") — never NaN, infinity, or a crash.
 */
namespace GlanceInsights {

/**
 * The subset of a user profile these functions need. Missing heart-rate
 * values fall back to population defaults so a brand-new profile still
 * produces a usable (if generic) estimate:
 *   restHr <= 0  -> 60 bpm (a common resting-HR default)
 *   maxHr  <= 0  -> Tanaka, H., Monahan, K.D. & Seals, D.S. (2001),
 *                   "Age-predicted maximal heart rate revisited", J Am
 *                   Coll Cardiol 37(1): 208 - 0.7 * age; ageYears <= 0
 *                   additionally falls back to a flat 190 bpm.
 */
struct Profile {
    double ageYears = 0;
    bool male = true;
    double weightKg = 0;
    double heightCm = 0;
    double restHr = 0;
    double maxHr = 0;
};

/** One recorded workout, normalised from whatever history source supplied it. */
struct WorkoutRec {
    qint64 startMs = 0;
    QString type;
    QString name;
    QString sessionId;  // powerd workout session; empty for older records
    double durationSec = 0;
    double distanceM = 0;
    double ascentM = 0;
    double avgHr = 0;
    double maxHr = 0;
    double calories = 0;
};

/**
 * Tolerantly parses a recent-workouts QVariantList (as returned by e.g.
 * WorkoutManager::recentWorkouts()) into WorkoutRec values, accepting
 * several historical/alternate field-name spellings seen across this
 * codebase's workout sources:
 *   start:     "startTime" else "start_time", both nominally in seconds;
 *              if the raw number found is already > 1e12 it is treated as
 *              already being in milliseconds (a plain `* 1000` would
 *              overflow into the far future), otherwise it is `* 1000`.
 *   duration:  "duration_seconds" else "elapsed_seconds" else "duration".
 *   distance:  "distance_m" else "distance".
 *   ascent:    "elevation_gain_m" else "ascent_m" else "elevationGain".
 *   avgHr:     "avg_hr" else "avgHR".
 *   maxHr:     "max_hr" else "maxHR".
 *   calories:  "calories".
 *   type:      "type" else "workout_type".
 *   name:      "name".
 *   sessionId: "session_id".
 * Records whose resolved start time is <= 0 are dropped. The result is
 * sorted newest-first by start time.
 */
QVector<WorkoutRec> workoutsFromVariants(const QVariantList &recent);

/** True if `type` names a hike (case-insensitive substring "hik"). */
bool isHike(const QString &type);
/** True if `type` names a run (case-insensitive "run"/"trail"/"treadmill"). */
bool isRun(const QString &type);
/** True if `type` names a walk (case-insensitive substring "walk"). */
bool isWalk(const QString &type);

/**
 * The VO2max glance's detail record: current estimate + rating + gauge
 * bands, a 7-day trend-of-daily-bests, race-time predictions and their
 * own 4-week trend, and recent qualifying hikes vs. their predicted times.
 *
 * `workouts` need not be sorted (this function sorts internally where
 * order matters); `profile` supplies age/sex/HR defaults; `nowMs` is the
 * instant "current" is computed as of; `utcOffsetSec` fixes local-day
 * boundaries for the "week" trend (see the namespace-level DST note).
 *
 * Each workout's own VO2max is GlanceMetrics::vo2maxFromWorkout() (valid
 * when > 0); a "current" value is the median of the up-to-5 most recent
 * valid estimates within 28 days of `nowMs`. If none fall in that window,
 * the up-to-5 most recent valid estimates ever are used instead and
 * "stale" is set — this is a documented fallback, not in the original
 * task spec verbatim, chosen so the glance still shows *something* for an
 * inactive user rather than going blank.
 *
 * Reasons: "no-workouts" (empty input), "no-vo2" (workouts exist but none
 * ever yields a valid per-workout estimate).
 *
 * Output shape (available == true):
 *   vo2: { value (1 decimal), updatedMs, basisType, basisStartMs, stale,
 *          ageYears, male, ratingId, ratingLabel, band, bandCount,
 *          fraction, bands: [ {id,label,lo,hi}, ... ] }
 *     -- basisType/basisStartMs/updatedMs describe the single most recent
 *     workout among those used for the "current" median (its type, start
 *     time, and start+duration respectively) — an explicit, documented
 *     choice for what "basis"/"updated" mean, since the task spec names
 *     these fields without pinning down which workout they describe.
 *   week: [ 7 entries oldest -> newest local day ending today:
 *           {t: dayStartMs, value: <that day's best (max) valid estimate>}
 *           -- "value" is simply absent on a day with no valid estimate. ]
 *   predictions: { basis:"vdot", vdot: <the current value>,
 *                  races: [ {id,label,meters,sec}, ... ] (5k/10k/half/marathon,
 *                  via GlanceMetrics::predictRaces()),
 *                  trend: { "5k":[{t,sec},...], "10k":[...], "half":[...],
 *                           "marathon":[...] }
 *     -- 4 weekly points at t = nowMs-21d,-14d,-7d,0, each the VDOT value
 *     "as of" that point (same up-to-5/28-day median rule, anchored at
 *     that point instead of nowMs, with NO stale fallback) converted to a
 *     race time via GlanceMetrics::raceTimeSec(); a point is omitted
 *     entirely when no such estimate exists, or when it falls outside the
 *     [15,90] VDOT range GlanceMetrics::predictRaces() itself accepts. }
 *   hikes: [ up to 5 most recent hikes (isHike(type) and (distanceM >=
 *            1000 or durationSec >= 1800)), newest first:
 *            {t:startMs, name, distanceM, ascentM, durationSec,
 *             vo2: <VO2 "as of" that hike: up-to-5/no-window median at or
 *                   before its start; the overall current value if none>,
 *             predictedSec: GlanceMetrics::hikeTimeSec() for that hike,
 *             deltaSec: durationSec - predictedSec}.
 *            Descent is assumed equal to ascent (an out-and-back/loop
 *            course), since the watch only ever records total ascent. ]
 */
QVariantMap vo2Detail(const QVector<WorkoutRec> &workouts, const Profile &profile,
                      qint64 nowMs, int utcOffsetSec);

/**
 * The training-status glance's detail record: load/ACWR, a weekly focus
 * breakdown and "what's next" suggestion, recovery time, and a compact
 * VO2max/week summary (so this one record covers the whole detail screen
 * without a second vo2Detail() call).
 *
 * Daily load is the sum, per local day, of GlanceMetrics::trimpBanister()
 * over workouts with avgHr > 0 (others cannot contribute a TRIMP and are
 * skipped), built as a 60-day today-first series and summarised by
 * GlanceMetrics::summariseLoad(). `daysOfHistory` is the number of whole
 * local days between the oldest known workout and `nowMs` (inclusive),
 * measured in day-index units so it lines up with the same local-day
 * boundaries as the load series. The VO2max trend fed to
 * GlanceMetrics::trainingStatus() is "current VO2 as of nowMs" minus "VO2
 * as of 28 days ago" (both the strict, non-stale-fallback estimate); it is
 * quiet_NaN() when either side is unavailable.
 *
 * `pushedSuggestion`, if given, is a companion-pushed "what to do next"
 * hint: {v:1, id, label, detail?, durationMin?, issuedMs}. It is honoured
 * (source "microcore") only when v==1, id and label are non-empty, and
 * 0 <= nowMs - issuedMs <= 36h (so neither an expired nor a future-dated
 * hint is used); otherwise a local fallback (source "watch") is derived
 * from the load-focus suggestion.
 *
 * Reason: "no-workouts" (empty input — nothing at all to summarise).
 *
 * Output shape (available == true):
 *   status: { id, label, reason }                  (GlanceMetrics::trainingStatus)
 *   load: { acute7, chronic28, acwr, balance, daysWithLoad, daysSinceLast,
 *           total7 (sum of the last 7 days' load),
 *           optimalLo: chronic28*7*0.8, optimalHi: chronic28*7*1.3
 *             (Gabbett 2016's ACWR "sweet spot" expressed as a 7-day
 *             load-sum range, to plot alongside total7),
 *           last7: [ 7 entries oldest->newest {t:dayStartMs, load} ] }
 *   focus: { lowAerobic, highAerobic, anaerobic (shares, 0..1),
 *            targets: {lowAerobic:0.6, highAerobic:0.3, anaerobic:0.1},
 *            suggestionId, suggestionLabel }       (GlanceMetrics::loadFocus
 *            over the last 28 days' workouts with avgHr > 0; avgHrPctMax
 *            = avgHr / profile's effective maxHr)
 *   next: { source:"watch"|"microcore", id, label, detail, durationMin }
 *   recovery: { hoursRemaining, totalHours (the uncapped 72*(1-e^..) term;
 *               GlanceMetrics::recoveryHoursRemaining() only returns the
 *               clamped `hoursRemaining`, so `totalHours` is recomputed
 *               here from the same formula, duplicated because that
 *               function does not expose it separately),
 *               lastSessionStartMs, lastSessionTrimp,
 *               stateId:"recovered"(hoursRemaining<=0.5h)|"recovering"
 *                       |"extended"(hoursRemaining>48h),
 *               label: "Recovered"/"Recovering as expected"/"Long recovery" }
 *             -- with no HR-bearing workout at all, this is the inert
 *             "Recovered"/0h state (nothing recorded to recover from).
 *   vo2: { value (1 decimal), ratingId, ratingLabel }
 *   week: [ same shape as vo2Detail()'s "week" ]
 */
QVariantMap trainingDetail(const QVector<WorkoutRec> &workouts, const Profile &profile,
                           qint64 nowMs, int utcOffsetSec, const QVariantMap &pushedSuggestion);

/**
 * The training-effect glance's detail record for the newest workout that
 * has both avgHr > 0 and durationSec >= 300 (older/HR-less sessions cannot
 * feed this estimate).
 *
 * Reasons: "no-workouts" (empty input), "no-hr" (workouts exist but none
 * qualifies — the common case being missing heart-rate data).
 *
 * Only average and session-max HR are recorded, not a full HR trace, so
 * minutes spent above 85%/90% of the profile's effective max HR are
 * estimated by treating the session's instantaneous HR as approximately
 * Normal(mean = avgHr, sigma = max(3, (sessionMaxHr - avgHr) / 2)) and
 * integrating that distribution's upper tail — an openly-stated
 * approximation of this codebase's own devising, not a measured
 * distribution or any vendor's algorithm. `sessionMaxHr` is the workout's
 * own recorded maxHr when known (> 0), else the profile's effective maxHr.
 * sessionTrimp uses GlanceMetrics::trimpBanister(); chronicDailyLoad is
 * GlanceMetrics::summariseLoad()'s chronic28 over the usual 60-day daily
 * series with this one workout excluded (so a hard session doesn't skew
 * its own "chronic" baseline). The two minutes are then fed to
 * GlanceMetrics::trainingEffect().
 *
 * Output shape (available == true):
 *   workoutStartMs, workoutName, workoutType, durationSec,
 *   aerobic, anaerobic (both 1 decimal), aerobicLabel, anaerobicLabel,
 *   trimp, minutesAbove85, minutesAbove90,
 *   ageHours (hours since the workout *ended*, i.e. since startMs+durationSec)
 */
QVariantMap trainingEffectDetail(const QVector<WorkoutRec> &workouts, const Profile &profile,
                                 qint64 nowMs, int utcOffsetSec);

/**
 * The endurance/hiking glance's detail record: how today's fitness would
 * change the time for the single most recent qualifying hike's course,
 * versus how long it actually took last time.
 *
 * "course" is the newest hike meeting vo2Detail()'s own hike-qualifying
 * rule (isHike(type) and (distanceM >= 1000 or durationSec >= 1800));
 * `predictedSec` is GlanceMetrics::hikeTimeSec() for that same course at
 * the current VO2max (the same "current" estimate vo2Detail() computes,
 * stale-fallback included); `previousSec` is simply that hike's own
 * recorded durationSec; `deltaSec = predictedSec - previousSec` is
 * negative when today's fitness predicts a *faster* time than last time.
 *
 * Reasons: "no-hike" (no qualifying hike at all), "no-vo2" (a qualifying
 * hike exists but no VO2max estimate is available, ever, to predict with).
 *
 * Output shape (available == true):
 *   course: { t:startMs, name, distanceM, ascentM }
 *   predictedSec, previousSec, deltaSec, vo2 (the current value, 1 decimal)
 *   hikes: [ same list as vo2Detail()'s "hikes" ]
 */
QVariantMap enduranceDetail(const QVector<WorkoutRec> &workouts, const Profile &profile,
                            qint64 nowMs, int utcOffsetSec);

} // namespace GlanceInsights

#endif // GLANCEINSIGHTS_H
