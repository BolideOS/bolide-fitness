/*
 * Copyright (C) 2026 BolideOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef GLANCEMETRICS_H
#define GLANCEMETRICS_H

#include <QString>
#include <QVector>

/**
 * @brief Pure, dependency-free (Qt Core only) health/fitness maths used by
 * the watch's Glance widgets.
 *
 * Every function is a plain, stateless computation over plain numbers: no
 * QVariantMap, no plugin registration, no I/O. Implausible or missing
 * inputs always produce a documented, inert result (0 / empty label /
 * empty struct) rather than NaN, infinity, or a crash, so a glance card can
 * call these directly on live or stale data without extra guards.
 *
 * Every formula below is a published, open equation; each carries a
 * one-line citation. Nothing here reproduces a vendor's proprietary model
 * (e.g. Firstbeat/Garmin Training Effect or VO2max estimation) — where a
 * glance mirrors a concept popularised by those vendors, the comment says
 * so explicitly and documents this as an open approximation.
 */
namespace GlanceMetrics {

/* ───────────────────────── A) Running predictions ──────────────────────── */

/**
 * Daniels & Gilbert "VDOT" running fitness index from a single race result.
 * Daniels, J. & Gilbert, J. (1979), "Oxygen Power: Performance Tables for
 * Distance Runners".
 *   v (m/min) = distanceM / (timeSec/60)
 *   VO2 (ml/kg/min) = -4.60 + 0.182258 v + 0.000104 v^2
 *   %VO2max = 0.8 + 0.1894393 e^(-0.012778 t) + 0.2989558 e^(-0.1932605 t)
 *     (t in minutes)
 *   VDOT = VO2 / %VO2max
 * Returns 0 for a non-positive distance or time.
 */
double vdotFromRace(double distanceM, double timeSec);

/**
 * Inverse of vdotFromRace(): the race time for a given distance that would
 * produce the given VDOT. vdotFromRace(distanceM, t) is monotonically
 * decreasing in t (slower pace -> lower fitness index), so the inverse is
 * found by bisection over t in [3 min, 12 h], converging to < 0.01 s.
 * Returns 0 for a non-positive vdot or distance.
 */
double raceTimeSec(double vdot, double distanceM);

/**
 * Riegel (1981) power-law race time prediction: "Athletic records and human
 * endurance", American Scientist 69(3).
 *   T2 = T1 * (D2/D1)^exponent, exponent defaults to the commonly used 1.06.
 * Returns 0 for non-positive inputs.
 */
double riegelTimeSec(double knownTimeSec, double knownDistM, double targetDistM,
                      double exponent = 1.06);

/** Predicted race times in seconds for the four classic road distances. */
struct RacePredictions {
    double fiveK = 0;
    double tenK = 0;
    double half = 0;
    double marathon = 0;
};

/**
 * VDOT-based race time predictions (treats vo2max as a VDOT value) for
 * 5000 m, 10000 m, 21097.5 m and 42195 m, per Daniels & Gilbert (1979).
 * Returns all-zero predictions when vo2max is outside the plausible [15,90]
 * VDOT range.
 */
RacePredictions predictRaces(double vo2max);

/** Formats seconds as "m:ss" below one hour, "h:mm:ss" from one hour, or
 * "--" for a non-positive duration. */
QString formatDuration(double sec);

/* ──────────────────── B) VO2max rating by age and sex ───────────────────── */

/** A position on the six-band VO2max fitness scale. band == -1 means "no
 * rating" (e.g. vo2max <= 0). */
struct Vo2Rating {
    QString id;
    QString label;
    int band = -1;
    int bandCount = 6;
    double fraction = 0;
    double lo = 0;
    double hi = 0;
};

/**
 * Classifies a VO2max value (ml/kg/min) into the six-category fitness scale
 * (Very poor / Poor / Fair / Good / Excellent / Superior) using the
 * normative tables by age decade and sex popularised by the Cooper
 * Institute for Aerobics Research and commonly reproduced as derived from
 * ACSM's Guidelines for Exercise Testing and Prescription — the same
 * category layout used by Heyward's Advanced Fitness Assessment and
 * Exercise Prescription and by consumer VO2max calculators (e.g. Apple
 * Watch/Garmin-style breakdowns). Age below 20 is clamped to the 20-29
 * table; 60 and over uses a single "60+" table (the 60-69 row of the
 * source tables). Returns an empty (band == -1) rating for vo2max <= 0.
 */
Vo2Rating vo2Rating(double vo2max, int ageYears, bool male);

/** One band of the six-band VO2max fitness scale: lo/hi are its ml/kg/min
 * bounds (the top band's hi is lo + 10, matching Vo2Rating). */
struct Vo2Band {
    QString id;
    QString label;
    double lo = 0;
    double hi = 0;
};

/**
 * The six age/sex-specific bands vo2Rating() classifies into, as plain
 * data (e.g. for drawing a gauge's tick marks) — same table and citation
 * as vo2Rating(). Unlike Vo2Rating's own band (whose very-poor floor is 0),
 * this gauge-oriented view clamps the very-poor band's floor to 15
 * ml/kg/min, the lower bound of the plausible VO2max range the rest of
 * this library produces/accepts (see vo2maxFromWorkout(), predictRaces()).
 */
QVector<Vo2Band> vo2Bands(int ageYears, bool male);

/* ──── C) VO2max estimate from one workout, hiking-time predictor ───────── */

/**
 * Single-workout VO2max estimate from heart-rate reserve, using the ACSM
 * metabolic equations (ACSM's Guidelines for Exercise Testing and
 * Prescription) and the Swain et al. (1994) %HRR ~= %VO2 reserve
 * relationship ("Relationship of %heart rate reserve and %VO2 reserve in
 * treadmill exercise", Med Sci Sports Exerc 26(1)).
 *   v (m/min) = distanceM / (durationSec/60)
 *   grade g = clamp(ascentM/distanceM, 0, 0.25)
 *   running:  VO2 = 3.5 + 0.2 v + 0.9 v g
 *   walk/hike: VO2 = 3.5 + 0.1 v + 1.8 v g
 *   %HRR = (avgHr - restHr) / (maxHr - restHr)
 *   VO2max = 3.5 + (VO2 - 3.5) / %HRR
 * `type` selects the equation: "run"/"trail-run"/"treadmill" use the
 * running equation; anything else (including "walk"/"hike") uses the
 * walking equation. Returns 0 unless durationSec >= 600, distanceM > 0,
 * restHr >= 30, maxHr > restHr + 20 and 0.40 <= %HRR <= 0.98; the result is
 * clamped to the physiologically plausible [15, 90] range.
 */
double vo2maxFromWorkout(const QString &type, double distanceM, double durationSec,
                          double ascentM, double avgHr, double restHr, double maxHr);

/** A planned hike's distance and net elevation change, all in metres. */
struct HikeInput {
    double distanceM = 0;
    double ascentM = 0;
    double descentM = 0;
};

/**
 * Naismith's rule (Naismith, W.W. 1892, Scottish Mountaineering Club
 * Journal) with Langmuir's descent correction (Langmuir, E. "Mountaincraft
 * and Leadership"), scaled by the hiker's aerobic reserve relative to a
 * documented reference fitness of VO2max 40 ml/kg/min (an explicit,
 * declared assumption, not a published constant — Naismith's "600 m/h
 * ascent, 5 km/h flat" pace is a fit-hillwalker average and is taken here
 * to correspond to that reference fitness).
 *   reserve = clamp((vo2max - 3.5) / (40 - 3.5), 0.5, 1.6)
 *   flatSpeedKmh = 5.0 * (0.85 + 0.15 * reserve)
 *   ascentRateMh = 600 * reserve
 *   descent time = descentM / 1800 h   (Langmuir: 10 min per 300 m)
 *   hours = (distanceM/1000)/flatSpeedKmh + ascentM/ascentRateMh + descentM/1800
 * Returns 0 seconds when distanceM <= 0.
 */
double hikeTimeSec(const HikeInput &h, double vo2max);

/** hikeTimeSec() at the reference fitness (vo2max == 40, reserve == 1). */
double hikeTimeSecReference(const HikeInput &h);

/* ───────────────── D) Training load, status, effect, recovery ──────────── */

/**
 * Banister (1991) TRIMP (TRaining IMPulse): Banister, E.W., "Modeling
 * elite athletic performance", in Physiological Testing of Elite Athletes.
 *   x = clamp((avgHr - restHr) / (maxHr - restHr), 0, 1)
 *   TRIMP = minutes * x * 0.64 e^(1.92 x)              (male)
 *   TRIMP = minutes * x * 0.86 e^(1.67 x)              (female)
 * Returns 0 for non-positive minutes or an implausible HR reserve
 * (maxHr <= restHr).
 */
double trimpBanister(double minutes, double avgHr, double restHr, double maxHr, bool male);

/** Rolling acute/chronic training-load summary for one athlete-day. */
struct LoadSummary {
    double acute7 = 0;
    double chronic28 = 0;
    double acwr = 0;
    double balance = 0;
    int daysWithLoad = 0;
    int daysSinceLast = -1;
};

/**
 * Summarises a daily TRIMP/load series into the rolling-average
 * acute:chronic workload ratio (ACWR) of Gabbett, T.J. (2016), "The
 * training-injury prevention paradox", Br J Sports Med 50(5), plus a
 * training-stress-balance analogue (chronic - acute).
 * dailyLoadTodayFirst[0] is today, [i] is i days ago; entries beyond the
 * vector's length are treated as 0. acute7/chronic28 are means over the
 * first 7/28 days (zero-padded); daysWithLoad counts only days > 0 within
 * that 28-day window; daysSinceLast is the index of the first non-zero
 * entry anywhere in the vector (-1 if none, so a long run of inactivity is
 * detected even past day 28). acwr is 0 when chronic28 <= 0.
 */
LoadSummary summariseLoad(const QVector<double> &dailyLoadTodayFirst);

/** A categorical training-status verdict with a short human-readable reason. */
struct StatusResult {
    QString id;
    QString label;
    QString reason;
};

/**
 * Categorises training status from a LoadSummary, an optional 28-day
 * VO2max trend delta (ml/kg/min; pass quiet_NaN() when unknown) and the
 * athlete's total days of recorded history. Thresholds follow Gabbett
 * (2016)'s ACWR "sweet spot" of 0.8-1.3 and "danger zone" of > 1.5.
 * Evaluated in this order (first match wins):
 *   1. no-status:    daysOfHistory < 7, or both acute7 and chronic28 are 0
 *                    (not enough data to judge a ratio at all).
 *   2. detraining:   daysSinceLast >= 10 (long layoff), or chronic28 > 0
 *                    and acwr < 0.5 (load has collapsed from baseline).
 *   3. overreaching: acwr > 1.5.
 *   4. acwr in (1.3, 1.5]: unproductive if the trend is known and falling,
 *      else productive (high load, fitness not yet confirmed gained).
 *   5. acwr in [1.0, 1.3]: unproductive if the trend is known and falling
 *      by more than 0.5 ml/kg/min, else productive.
 *   6. acwr in [0.8, 1.0): productive if the trend is known and rising by
 *      at least 0.3 ml/kg/min, else maintaining.
 *   7. acwr in [0.5, 0.8): recovery if daysSinceLast < 7 (an easy week
 *      right after training), else maintaining (a sustained low, but not
 *      collapsed, load with no very recent session — not called out by the
 *      spec this follows, so it is folded into "maintaining" here).
 *   8. Anything else left over (chronic28 <= 0 with some acute load, so
 *      acwr == 0 but rule 1's "both zero" no-status test does not apply)
 *      also falls back to maintaining, for the same reason as above.
 * "Peaking" is intentionally not implemented: it needs race-day/taper
 * context this function is not given.
 */
StatusResult trainingStatus(const LoadSummary &l, double vo2TrendDelta, int daysOfHistory);

/** An open approximation of aerobic/anaerobic "training effect", 0-5. */
struct TrainingEffect {
    double aerobic = 0;
    double anaerobic = 0;
    QString aerobicLabel;
    QString anaerobicLabel;
};

/**
 * Open, EPOC/TRIMP-based approximation of the aerobic/anaerobic "training
 * effect" concept publicised by Firstbeat/Garmin — this is not their
 * proprietary model, just an openly documented approximation with the same
 * 0-5 scale and band labels.
 *   aerobic = 5 (1 - e^(-sessionTrimp / (2 * max(chronicDailyLoad, 25))))
 *   w = (minutesAbove85PctHrMax - minutesAbove90PctHrMax) * 0.5
 *       + minutesAbove90PctHrMax * 1.0
 *   anaerobic = 5 (1 - e^(-w / 6))
 * Both are clamped to [0, 5] (rounding to one decimal is left to the
 * caller/UI). Labels per band, as publicly described for this scale: < 1
 * "No benefit", < 2 "Minor", < 3 "Maintaining", < 4 "Improving", < 5
 * "Highly improving", >= 5 "Overreaching".
 */
TrainingEffect trainingEffect(double sessionTrimp, double chronicDailyLoad,
                               double minutesAbove85PctHrMax, double minutesAbove90PctHrMax);

/**
 * Heuristic recovery-time estimate, calibrated to the commonly cited
 * 24-72 h post-session recovery guidance (e.g. ACSM's Guidelines for
 * Exercise Testing and Prescription on recovery from vigorous exercise) —
 * not a measured physiological time constant.
 *   total = 72 (1 - e^(-lastSessionTrimp / (4 * max(chronicDailyLoad, 25)))) hours
 *   remaining = clamp(total - hoursSinceSession, 0, 96)
 */
double recoveryHoursRemaining(double lastSessionTrimp, double chronicDailyLoad,
                               double hoursSinceSession);

/** One workout's load and average intensity, for loadFocus(). */
struct WorkoutLoad {
    double trimp = 0;
    double avgHrPctMax = 0;
};

/** Where recent training load has gone, and what it is missing. */
struct LoadFocus {
    double lowAerobic = 0;
    double highAerobic = 0;
    double anaerobic = 0;
    QString suggestionId;
    QString suggestionLabel;
};

/**
 * Classifies the last 28 days of workouts by %HRmax of each session's
 * average HR (< 0.70 low aerobic, 0.70-0.85 high aerobic, > 0.85
 * anaerobic), sums TRIMP per bucket and normalises to shares of the total.
 * Target shares are the 80/20-ish "polarised"/pyramidal training
 * distribution of Seiler, S. (2010), "What is best practice for training
 * intensity and duration distribution in endurance athletes?", Int J
 * Sports Physiol Perform 5(3): 0.60 low aerobic / 0.30 high aerobic / 0.10
 * anaerobic. The suggestion names the bucket with the largest shortfall
 * (target - actual): low -> "base", high -> "tempo", anaerobic ->
 * "intervals"; "none" when total load is 0; "recovery" when every bucket
 * is within 0.05 of its target (already balanced).
 */
LoadFocus loadFocus(const QVector<WorkoutLoad> &last28Days);

/* ───────────────────────── E) Steps, distance, energy ───────────────────── */

/**
 * Walking stride length from standing height, using the widely used
 * ~0.413 * height step-length ratio (see e.g. Hatano, Y. (1993), "Use of
 * the pedometer for promoting daily walking exercise", and common
 * pedometer-firmware practice built on it). Returns 0 for heightCm <= 0.
 */
double strideLengthM(double heightCm);

/**
 * Basal metabolic rate, Mifflin, M.D. et al. (1990), "A new predictive
 * equation for resting energy expenditure in healthy individuals", Am J
 * Clin Nutr 51(2): 10 w + 6.25 h - 5 a + (5 for men, -161 for women)
 * kcal/day.
 */
double bmrMifflinStJeor(double weightKg, double heightCm, double ageYears, bool male);

/**
 * Basal metabolic rate from lean body mass, Katch, F.I. & McArdle, W.D.,
 * "Nutrition, Weight Control, and Exercise": 370 + 21.6 * LBM(kg) kcal/day.
 * Returns 0 when weightKg <= 0 or bodyFatPct is outside [0, 100).
 */
double bmrKatchMcArdle(double weightKg, double bodyFatPct);

/**
 * Keytel, L.R. et al. (2005), "Prediction of energy expenditure from heart
 * rate monitoring during submaximal exercise", J Sports Sci 23(3), gross
 * energy expenditure:
 *   male:   kcal/min = (-55.0969 + 0.6309 hr + 0.1988 w + 0.2017 a) / 4.184
 *   female: kcal/min = (-20.4022 + 0.4472 hr - 0.1263 w + 0.074  a) / 4.184
 * Result (kcal/min * minutes) is floored at 0.
 */
double keytelKcal(double hrBpm, double minutes, double weightKg, double ageYears, bool male);

/**
 * Net level-walking energy cost, ACSM/Margaria walking economy of
 * ~0.5 kcal per kg of body weight per km: 0.5 * weightKg * distanceKm.
 */
double walkingActiveKcal(double distanceKm, double weightKg);

/** A day's rest/active energy split and end-of-day projection, in kcal. */
struct DayEnergy {
    double rest = 0;
    double active = 0;
    double total = 0;
    double projectedActive = 0;
    double projectedTotal = 0;
};

/**
 * Splits a day's energy into accrued rest/active kcal and projects the
 * likely end-of-day total from the fraction of the day elapsed so far.
 * This projection is a simple heuristic, not a measured quantity:
 *   rest = bmrKcalPerDay * clamp(secondsSinceMidnight / 86400, 0, 1)
 *   total = rest + activeKcalSoFar
 * The waking window is taken as 06:00-22:00 (16 h); once at least a
 * quarter of it has elapsed, active energy is extrapolated linearly
 * across it:
 *   wakingElapsed = clamp((secondsSinceMidnight - 21600) / 57600, 0, 1)
 *   projectedActive = wakingElapsed >= 0.25
 *       ? max(activeKcalSoFar, activeKcalSoFar / wakingElapsed)
 *       : (typicalActiveKcal >= 0 ? max(activeKcalSoFar, typicalActiveKcal)
 *                                 : activeKcalSoFar)
 * When a typical active-energy baseline is known (>= 0), the projection is
 * additionally capped at 3x that baseline (but never below what has
 * already been accrued), to keep an early, noisy extrapolation sane.
 *   projectedTotal = bmrKcalPerDay + projectedActive
 * Pass typicalActiveKcal < 0 when no baseline is known.
 */
DayEnergy dayEnergy(double bmrKcalPerDay, double secondsSinceMidnight,
                     double activeKcalSoFar, double typicalActiveKcal);

/* ───────────────── F) Sleep score ("Bolide Sleep Score v1") ────────────── */

/** One night's raw sleep measurements, all in minutes. */
struct SleepInput {
    double totalMin = 0;
    double inBedMin = 0;     // 0 = unknown
    double deepMin = 0;
    double remMin = 0;
    double lightMin = 0;
    double awakeMin = 0;     // time awake during the night
    double needMin = 480;
    double bedtimeDeviationMin = -1;  // -1 = unknown
};

/** One weighted component of the sleep score, for UI breakdowns. */
struct SleepComponent {
    QString id;
    double weight = 0;
    double value = 0;        // 0..1
    bool available = false;
};

/** The composite "Bolide Sleep Score v1" (0-100) and its components. */
struct SleepScore {
    int score = 0;
    QString id;
    QString label;
    QVector<SleepComponent> components;
};

/**
 * "Bolide Sleep Score v1": a 0-100 composite built from six weighted
 * components, each clamped to 0..1. Sources: Ohayon, M. et al. (2017),
 * "National Sleep Foundation's sleep quality recommendations: first
 * report", Sleep Health 3(1) for the quality-indicator shape (efficiency,
 * awakenings/WASO, consistency); AASM/NSF publicly described duration and
 * sleep-stage-share ranges for the duration/deep/REM bands; and
 * MicroCore's own WellnessScore.recoveryScore sleep-duration rule (reused
 * verbatim here) so the phone app and the watch agree on that component:
 *   duration   (0.35): totalMin <= needMin ? totalMin/needMin
 *                       : clamp(1 - (totalMin-needMin)/240, 0, 1)
 *   efficiency (0.20): e = totalMin/inBedMin; 0 at e<=0.65, 1 at e>=0.95,
 *                       linear between. Unavailable when inBedMin <= 0.
 *   deep       (0.15): share = deepMin/totalMin; 1 inside 13-23%, linear
 *                       down to 0 at 3% and at 35%. No upper limit when the
 *                       sensor has no REM stage (remMin <= 0).
 *   rem        (0.15): share = remMin/totalMin; 1 inside 20-25%, linear
 *                       down to 0 at 5% and at 40%. Unavailable when
 *                       remMin <= 0.
 *   waso       (0.10): awakeMin <= 20 -> 1, >= 90 -> 0, linear between.
 *   consistency(0.05): bedtimeDeviationMin <= 30 -> 1, >= 120 -> 0, linear
 *                       between. Unavailable when bedtimeDeviationMin < 0.
 * score = round(100 * sum(weight*value over available components) /
 *                     sum(weight over available components))
 * i.e. unavailable components are dropped and the rest renormalised (the
 * same convention MicroCore's WellnessScore uses). Returns score 0 and an
 * empty id/label when totalMin <= 0. Labels (Garmin's public sleep-score
 * bands): >= 90 "Excellent", >= 80 "Good", >= 60 "Fair", else "Poor".
 */
SleepScore sleepScore(const SleepInput &s);

/* ───────────────── G) Readiness ("Bolide Readiness v1") ───────────────── */

/** What the readiness estimate is computed from; -1 marks "unknown". */
struct ReadinessInput {
    double sleepScore = -1;              // last night's sleepScore(), 0-100
    double recoveryHoursRemaining = -1;  // recoveryHoursRemaining()
    double acwr = -1;                    // LoadSummary::acwr, needs chronic28 > 0
    bool hasRestingHrDelta = false;
    double restingHrDelta = 0;           // bpm above (+) / below (-) own baseline
    double todayTrimp = 0;               // Banister TRIMP since local midnight
    double hoursAwake = 0;               // hours since the last sleep ended
};

/** One weighted component of the readiness charge, for UI breakdowns. */
struct ReadinessComponent {
    QString id;
    double weight = 0;
    double value = 0;                    // 0..1
    bool available = false;
};

/** The "Bolide Readiness v1" estimate (5-100) and how it was reached. */
struct Readiness {
    int score = 0;
    QString id;
    QString label;
    double charge = 0;                   // morning charge, before today's drain
    double trainingDrain = 0;            // points used by today's training
    double awakeDrain = 0;               // points used by the hours awake
    QVector<ReadinessComponent> components;
};

/**
 * "Bolide Readiness v1": a Body-Battery-style 0-100 "charge" that starts
 * from how recovered the body is after the night and is drained by today's
 * training and by the hours awake. It is an original synthesis for BolideOS
 * from public work, not Garmin/Firstbeat's proprietary model (which
 * publishes no constants; see READINESS_RESEARCH.md). It uses no HRV: this
 * hardware exposes only BPM, so no beat-to-beat data exists to compute it.
 *
 * Morning charge = 100 * sum(w*v) / sum(w) over the available components:
 *   sleep      (0.45): v = sleepScore / 100 (required; without it the
 *                       result is inert). Sleep is the dominant recovery
 *                       driver in every public readiness model (Oura,
 *                       Whoop, Fitbit contributor lists).
 *   recovery   (0.25): v = 1 - clamp(recoveryHoursRemaining / 72, 0, 1),
 *                       the same 24-72 h recovery estimate the Training
 *                       Status page shows (recoveryHoursRemaining()).
 *   load       (0.15): ACWR as freshness, Gabbett, T.J. (2016) "The
 *                       training-injury prevention paradox", Br J Sports
 *                       Med 50(5): v = 1 up to 0.8 (the sweet spot's lower
 *                       edge), falling linearly to 0.6 at 1.3 (its upper
 *                       edge) and to 0 at 1.8 (well above the 1.5 "danger
 *                       zone"). Unavailable when acwr < 0 or the athlete
 *                       has no load history.
 *   restingHr  (0.15): v = 1 when today's resting HR is at or below the
 *                       athlete's own baseline, falling linearly to 0 at
 *                       +8 bpm; a rise of 3-5 bpm is the usual fatigue /
 *                       illness flag, Buchheit, M. (2014) "Monitoring
 *                       training status with HR measures: do all roads lead
 *                       to Rome?", Front Physiol 5:73. Unavailable unless
 *                       hasRestingHrDelta.
 * Training drain = min(50, 0.25 * todayTrimp): a 60 min run at 75% of heart
 * rate reserve is about 120 TRIMP (Banister, E.W. 1991) and costs about 30
 * points. Awake drain = 1.5 * clamp(hoursAwake, 0, 16) points, at most 24.
 * score = clamp(round(charge - training drain - awake drain), 5, 100); the
 * 5-100 range is the one Garmin documents for Body Battery. Every constant
 * (weights, 72 h, 0.8/1.3/1.8, 8 bpm, 0.25, 50, 1.5) is a design choice to
 * tune against real nights, not a literature value.
 * Labels share the bands of the shell's Readiness glance: < 25 "Poor", < 50
 * "Low", < 75 "Moderate", < 90 "High", else "Prime" (ids lower-case).
 * Returns score 0 and an empty id/label when sleepScore < 0.
 */
Readiness readiness(const ReadinessInput &in);

} // namespace GlanceMetrics

#endif // GLANCEMETRICS_H
