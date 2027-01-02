/*
 * Copyright (C) 2026 BolideOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "glancemetrics.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace GlanceMetrics {

namespace {

inline double clamp(double v, double lo, double hi)
{
    return (v < lo) ? lo : (v > hi) ? hi : v;
}

/* Linear ramp: 0 below lo, 1 above hi, linear between. Handles lo == hi. */
inline double rampUp(double v, double lo, double hi)
{
    if (hi <= lo)
        return (v >= hi) ? 1.0 : 0.0;
    return clamp((v - lo) / (hi - lo), 0.0, 1.0);
}

/* Linear ramp: 1 below lo, 0 above hi, linear between (the mirror of rampUp). */
inline double rampDown(double v, double lo, double hi)
{
    return 1.0 - rampUp(v, lo, hi);
}

/*
 * The Cooper Institute / ACSM-Heyward six-category VO2max table (see the
 * citation on vo2Rating(), shared with vo2Bands()). Each row is the lower
 * bound (ml/kg/min) of poor/fair/good/excellent/superior for one age/sex
 * group; very-poor's lower bound is always 0.
 */
struct Vo2Row { double poor, fair, good, excellent, superior; };

const Vo2Row &vo2RowFor(int ageYears, bool male)
{
    static const Vo2Row menRows[5] = {
        { 25, 34, 40, 48, 54 }, // 20-29
        { 23, 31, 37, 45, 52 }, // 30-39
        { 20, 28, 34, 42, 50 }, // 40-49
        { 18, 25, 31, 39, 47 }, // 50-59
        { 16, 22, 28, 36, 44 }, // 60+
    };
    static const Vo2Row womenRows[5] = {
        { 21, 29, 35, 41, 47 }, // 20-29
        { 19, 27, 33, 39, 45 }, // 30-39
        { 17, 24, 30, 37, 43 }, // 40-49
        { 15, 21, 27, 34, 40 }, // 50-59
        { 13, 19, 24, 31, 37 }, // 60+
    };

    int ageIdx = 0;
    const int clampedAge = std::max(ageYears, 20);
    if (clampedAge >= 60)
        ageIdx = 4;
    else if (clampedAge >= 50)
        ageIdx = 3;
    else if (clampedAge >= 40)
        ageIdx = 2;
    else if (clampedAge >= 30)
        ageIdx = 1;
    else
        ageIdx = 0;

    return male ? menRows[ageIdx] : womenRows[ageIdx];
}

const char * const kVo2BandIds[6] = {
    "very-poor", "poor", "fair", "good", "excellent", "superior"
};
const char * const kVo2BandLabels[6] = {
    "Very poor", "Poor", "Fair", "Good", "Excellent", "Superior"
};

/* The six lower bounds (ml/kg/min) for one age/sex row, very-poor's being 0. */
void vo2BandLowerBounds(const Vo2Row &row, double (&los)[6])
{
    los[0] = 0.0;
    los[1] = row.poor;
    los[2] = row.fair;
    los[3] = row.good;
    los[4] = row.excellent;
    los[5] = row.superior;
}

/* Trapezoid: 0 at/below zeroLo, 1 across [oneLo, oneHi], 0 at/above zeroHi. */
inline double trapezoid(double v, double zeroLo, double oneLo, double oneHi, double zeroHi)
{
    if (v < oneLo)
        return rampUp(v, zeroLo, oneLo);
    if (v > oneHi)
        return rampDown(v, oneHi, zeroHi);
    return 1.0;
}

} // namespace

/* ───────────────────────── A) Running predictions ──────────────────────── */

double vdotFromRace(double distanceM, double timeSec)
{
    if (distanceM <= 0.0 || timeSec <= 0.0)
        return 0.0;

    // Daniels & Gilbert (1979) VDOT.
    const double t = timeSec / 60.0;
    const double v = distanceM / t;
    const double vo2 = -4.60 + 0.182258 * v + 0.000104 * v * v;
    const double pctMax = 0.8 + 0.1894393 * std::exp(-0.012778 * t)
                         + 0.2989558 * std::exp(-0.1932605 * t);
    if (pctMax <= 0.0)
        return 0.0;
    return vo2 / pctMax;
}

double raceTimeSec(double vdot, double distanceM)
{
    if (vdot <= 0.0 || distanceM <= 0.0)
        return 0.0;

    // vdotFromRace(distanceM, t) is monotonically decreasing in t, so bisect.
    double lo = 180.0;      // 3 min
    double hi = 12.0 * 3600.0; // 12 h
    const double vLo = vdotFromRace(distanceM, lo);
    const double vHi = vdotFromRace(distanceM, hi);
    if (vdot >= vLo)
        return lo;
    if (vdot <= vHi)
        return hi;

    for (int i = 0; i < 100 && (hi - lo) > 0.005; ++i) {
        const double mid = 0.5 * (lo + hi);
        const double vMid = vdotFromRace(distanceM, mid);
        if (vMid > vdot)
            lo = mid;
        else
            hi = mid;
    }
    return 0.5 * (lo + hi);
}

double riegelTimeSec(double knownTimeSec, double knownDistM, double targetDistM, double exponent)
{
    if (knownTimeSec <= 0.0 || knownDistM <= 0.0 || targetDistM <= 0.0)
        return 0.0;

    // Riegel (1981): T2 = T1 * (D2/D1)^exponent.
    return knownTimeSec * std::pow(targetDistM / knownDistM, exponent);
}

RacePredictions predictRaces(double vo2max)
{
    RacePredictions r;
    if (vo2max < 15.0 || vo2max > 90.0)
        return r;

    r.fiveK = raceTimeSec(vo2max, 5000.0);
    r.tenK = raceTimeSec(vo2max, 10000.0);
    r.half = raceTimeSec(vo2max, 21097.5);
    r.marathon = raceTimeSec(vo2max, 42195.0);
    return r;
}

QString formatDuration(double sec)
{
    if (sec <= 0.0)
        return QStringLiteral("--");

    const qint64 total = static_cast<qint64>(sec + 0.5);
    const qint64 hours = total / 3600;
    const qint64 minutes = (total % 3600) / 60;
    const qint64 secs = total % 60;

    if (hours > 0) {
        return QStringLiteral("%1:%2:%3").arg(hours)
            .arg(minutes, 2, 10, QLatin1Char('0'))
            .arg(secs, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2").arg(minutes).arg(secs, 2, 10, QLatin1Char('0'));
}

/* ──────────────────── B) VO2max rating by age and sex ───────────────────── */

Vo2Rating vo2Rating(double vo2max, int ageYears, bool male)
{
    Vo2Rating rating;
    if (vo2max <= 0.0)
        return rating;

    // Cooper Institute for Aerobics Research normative VO2max categories by
    // age and sex, as reproduced in ACSM's Guidelines for Exercise Testing
    // and Prescription and in Heyward's Advanced Fitness Assessment and
    // Exercise Prescription; this is the same six-band (Very poor / Poor /
    // Fair / Good / Excellent / Superior) layout used by consumer VO2max
    // calculators (see vo2RowFor() above for the table itself, shared with
    // vo2Bands()).
    double los[6];
    vo2BandLowerBounds(vo2RowFor(ageYears, male), los);

    int band = 0;
    for (int i = 5; i >= 0; --i) {
        if (vo2max >= los[i]) {
            band = i;
            break;
        }
    }
    const double lo = los[band];
    const double hi = (band == 5) ? (lo + 10.0) : los[band + 1];

    rating.id = QString::fromLatin1(kVo2BandIds[band]);
    rating.label = QString::fromLatin1(kVo2BandLabels[band]);
    rating.band = band;
    rating.bandCount = 6;
    rating.lo = lo;
    rating.hi = hi;
    const double withinBand = (hi > lo) ? clamp((vo2max - lo) / (hi - lo), 0.0, 1.0) : 1.0;
    rating.fraction = clamp((band + withinBand) / 6.0, 0.0, 1.0);
    return rating;
}

QVector<Vo2Band> vo2Bands(int ageYears, bool male)
{
    double los[6];
    vo2BandLowerBounds(vo2RowFor(ageYears, male), los);
    // Unlike vo2Rating() (whose very-poor band covers any positive value
    // down to 0), vo2Bands() is meant for display alongside the library's
    // other VO2max outputs, which only ever produce values in the
    // physiologically plausible [15, 90] range (see vo2maxFromWorkout() and
    // predictRaces()); its very-poor band's floor is clamped to that 15.
    los[0] = 15.0;

    QVector<Vo2Band> bands;
    bands.reserve(6);
    for (int i = 0; i < 6; ++i) {
        Vo2Band b;
        b.id = QString::fromLatin1(kVo2BandIds[i]);
        b.label = QString::fromLatin1(kVo2BandLabels[i]);
        b.lo = los[i];
        b.hi = (i == 5) ? (los[i] + 10.0) : los[i + 1];
        bands.append(b);
    }
    return bands;
}

/* ──── C) VO2max estimate from one workout, hiking-time predictor ───────── */

double vo2maxFromWorkout(const QString &type, double distanceM, double durationSec,
                          double ascentM, double avgHr, double restHr, double maxHr)
{
    if (durationSec < 600.0 || distanceM <= 0.0 || restHr < 30.0 || maxHr <= restHr + 20.0)
        return 0.0;

    const double hrReserve = maxHr - restHr;
    const double pctHRR = (avgHr - restHr) / hrReserve;
    if (pctHRR < 0.40 || pctHRR > 0.98)
        return 0.0;

    // ACSM metabolic equations (ACSM's Guidelines for Exercise Testing and
    // Prescription) for running vs. walking/hiking energy cost.
    const double v = distanceM / (durationSec / 60.0);
    const double grade = clamp(ascentM / distanceM, 0.0, 0.25);

    const QString t = type.toLower();
    double vo2;
    if (t == QLatin1String("run") || t == QLatin1String("trail-run")
        || t == QLatin1String("treadmill")) {
        vo2 = 3.5 + 0.2 * v + 0.9 * v * grade;
    } else {
        vo2 = 3.5 + 0.1 * v + 1.8 * v * grade;
    }

    // Swain et al. (1994): %HRR approximates %VO2 reserve.
    const double vo2max = 3.5 + (vo2 - 3.5) / pctHRR;
    return clamp(vo2max, 15.0, 90.0);
}

double hikeTimeSec(const HikeInput &h, double vo2max)
{
    if (h.distanceM <= 0.0)
        return 0.0;

    // Naismith's rule + Langmuir's descent correction, scaled by aerobic
    // reserve relative to a documented reference fitness of VO2max 40.
    const double reserve = clamp((vo2max - 3.5) / (40.0 - 3.5), 0.5, 1.6);
    const double flatSpeedKmh = 5.0 * (0.85 + 0.15 * reserve);
    const double ascentRateMh = 600.0 * reserve;

    double hours = (h.distanceM / 1000.0) / flatSpeedKmh;
    if (h.ascentM > 0.0)
        hours += h.ascentM / ascentRateMh;
    if (h.descentM > 0.0)
        hours += h.descentM / 1800.0; // Langmuir: 10 min per 300 m descent.

    return hours * 3600.0;
}

double hikeTimeSecReference(const HikeInput &h)
{
    return hikeTimeSec(h, 40.0);
}

/* ───────────────── D) Training load, status, effect, recovery ──────────── */

double trimpBanister(double minutes, double avgHr, double restHr, double maxHr, bool male)
{
    if (minutes <= 0.0 || maxHr <= restHr)
        return 0.0;

    // Banister (1991) TRIMP.
    const double x = clamp((avgHr - restHr) / (maxHr - restHr), 0.0, 1.0);
    const double k = male ? 0.64 * std::exp(1.92 * x) : 0.86 * std::exp(1.67 * x);
    return minutes * x * k;
}

LoadSummary summariseLoad(const QVector<double> &dailyLoadTodayFirst)
{
    LoadSummary s;

    double sum7 = 0.0;
    double sum28 = 0.0;
    for (int i = 0; i < 28; ++i) {
        const double v = (i < dailyLoadTodayFirst.size()) ? dailyLoadTodayFirst.at(i) : 0.0;
        if (i < 7)
            sum7 += v;
        sum28 += v;
        if (v > 0.0)
            ++s.daysWithLoad;
    }
    s.acute7 = sum7 / 7.0;
    s.chronic28 = sum28 / 28.0;
    s.acwr = (s.chronic28 > 0.0) ? (s.acute7 / s.chronic28) : 0.0;
    s.balance = s.chronic28 - s.acute7;

    s.daysSinceLast = -1;
    for (int i = 0; i < dailyLoadTodayFirst.size(); ++i) {
        if (dailyLoadTodayFirst.at(i) > 0.0) {
            s.daysSinceLast = i;
            break;
        }
    }
    return s;
}

StatusResult trainingStatus(const LoadSummary &l, double vo2TrendDelta, int daysOfHistory)
{
    const bool trendKnown = !std::isnan(vo2TrendDelta);
    const double acwr = l.acwr;

    if (daysOfHistory < 7 || (l.chronic28 <= 0.0 && l.acute7 <= 0.0)) {
        return { QStringLiteral("no-status"), QStringLiteral("No status"),
                 QStringLiteral("Not enough training history yet") };
    }

    if (l.daysSinceLast >= 10 || (l.chronic28 > 0.0 && acwr < 0.5)) {
        const QString reason = (l.daysSinceLast >= 10)
            ? QStringLiteral("No training logged for %1 days").arg(l.daysSinceLast)
            : QStringLiteral("Load ratio %1 is well below your usual training")
                  .arg(acwr, 0, 'f', 2);
        return { QStringLiteral("detraining"), QStringLiteral("Detraining"), reason };
    }

    if (acwr > 1.5) {
        return { QStringLiteral("overreaching"), QStringLiteral("Overreaching"),
                 QStringLiteral("Load ratio %1 is in the high-risk zone").arg(acwr, 0, 'f', 2) };
    }

    if (acwr > 1.3) {
        const bool falling = trendKnown && vo2TrendDelta < 0.0;
        return falling
            ? StatusResult{ QStringLiteral("unproductive"), QStringLiteral("Unproductive"),
                             QStringLiteral("Load ratio %1 is high and fitness is falling")
                                 .arg(acwr, 0, 'f', 2) }
            : StatusResult{ QStringLiteral("productive"), QStringLiteral("Productive"),
                             QStringLiteral("Load ratio %1 is high and fitness is holding")
                                 .arg(acwr, 0, 'f', 2) };
    }

    if (acwr >= 1.0) {
        const bool falling = trendKnown && vo2TrendDelta < -0.5;
        return falling
            ? StatusResult{ QStringLiteral("unproductive"), QStringLiteral("Unproductive"),
                             QStringLiteral("Load ratio %1 with a falling fitness trend")
                                 .arg(acwr, 0, 'f', 2) }
            : StatusResult{ QStringLiteral("productive"), QStringLiteral("Productive"),
                             QStringLiteral("Load ratio %1 and stable training load")
                                 .arg(acwr, 0, 'f', 2) };
    }

    if (acwr >= 0.8) {
        const bool rising = trendKnown && vo2TrendDelta >= 0.3;
        return rising
            ? StatusResult{ QStringLiteral("productive"), QStringLiteral("Productive"),
                             QStringLiteral("Load ratio %1 and rising fitness")
                                 .arg(acwr, 0, 'f', 2) }
            : StatusResult{ QStringLiteral("maintaining"), QStringLiteral("Maintaining"),
                             QStringLiteral("Load ratio %1, steady training")
                                 .arg(acwr, 0, 'f', 2) };
    }

    if (acwr >= 0.5) {
        if (l.daysSinceLast >= 0 && l.daysSinceLast < 7) {
            return { QStringLiteral("recovery"), QStringLiteral("Recovery"),
                      QStringLiteral("Easy load %1 days after your last session")
                          .arg(l.daysSinceLast) };
        }
        return { QStringLiteral("maintaining"), QStringLiteral("Maintaining"),
                  QStringLiteral("Load ratio %1, steady training").arg(acwr, 0, 'f', 2) };
    }

    // acwr == 0 with chronic28 <= 0 but some acute load: not enough chronic
    // baseline to judge a ratio, but rule 1 only fires when both are zero.
    return { QStringLiteral("maintaining"), QStringLiteral("Maintaining"),
              QStringLiteral("Not enough history yet to judge a load ratio") };
}

TrainingEffect trainingEffect(double sessionTrimp, double chronicDailyLoad,
                               double minutesAbove85PctHrMax, double minutesAbove90PctHrMax)
{
    TrainingEffect e;

    const double chronic = std::max(chronicDailyLoad, 25.0);
    e.aerobic = clamp(5.0 * (1.0 - std::exp(-sessionTrimp / (2.0 * chronic))), 0.0, 5.0);

    const double w = (minutesAbove85PctHrMax - minutesAbove90PctHrMax) * 0.5
                    + minutesAbove90PctHrMax * 1.0;
    e.anaerobic = clamp(5.0 * (1.0 - std::exp(-w / 6.0)), 0.0, 5.0);

    auto bandLabel = [](double v) -> QString {
        if (v < 1.0) return QStringLiteral("No benefit");
        if (v < 2.0) return QStringLiteral("Minor");
        if (v < 3.0) return QStringLiteral("Maintaining");
        if (v < 4.0) return QStringLiteral("Improving");
        if (v < 5.0) return QStringLiteral("Highly improving");
        return QStringLiteral("Overreaching");
    };
    e.aerobicLabel = bandLabel(e.aerobic);
    e.anaerobicLabel = bandLabel(e.anaerobic);
    return e;
}

double recoveryHoursRemaining(double lastSessionTrimp, double chronicDailyLoad,
                               double hoursSinceSession)
{
    const double chronic = std::max(chronicDailyLoad, 25.0);
    const double total = 72.0 * (1.0 - std::exp(-lastSessionTrimp / (4.0 * chronic)));
    return clamp(total - hoursSinceSession, 0.0, 96.0);
}

LoadFocus loadFocus(const QVector<WorkoutLoad> &last28Days)
{
    LoadFocus f;

    double low = 0.0, high = 0.0, anaerobic = 0.0;
    for (const WorkoutLoad &w : last28Days) {
        if (w.trimp <= 0.0)
            continue;
        if (w.avgHrPctMax < 0.70)
            low += w.trimp;
        else if (w.avgHrPctMax <= 0.85)
            high += w.trimp;
        else
            anaerobic += w.trimp;
    }

    const double total = low + high + anaerobic;
    if (total <= 0.0) {
        f.suggestionId = QStringLiteral("none");
        f.suggestionLabel = QStringLiteral("No data");
        return f;
    }

    f.lowAerobic = low / total;
    f.highAerobic = high / total;
    f.anaerobic = anaerobic / total;

    // Seiler (2010) polarised/pyramidal target distribution.
    const double targetLow = 0.60, targetHigh = 0.30, targetAnaerobic = 0.10;
    const double deficitLow = targetLow - f.lowAerobic;
    const double deficitHigh = targetHigh - f.highAerobic;
    const double deficitAnaerobic = targetAnaerobic - f.anaerobic;

    if (deficitLow < 0.05 && deficitHigh < 0.05 && deficitAnaerobic < 0.05) {
        f.suggestionId = QStringLiteral("recovery");
        f.suggestionLabel = QStringLiteral("Recovery");
        return f;
    }

    if (deficitLow >= deficitHigh && deficitLow >= deficitAnaerobic) {
        f.suggestionId = QStringLiteral("base");
        f.suggestionLabel = QStringLiteral("Base training");
    } else if (deficitHigh >= deficitAnaerobic) {
        f.suggestionId = QStringLiteral("tempo");
        f.suggestionLabel = QStringLiteral("Tempo training");
    } else {
        f.suggestionId = QStringLiteral("intervals");
        f.suggestionLabel = QStringLiteral("Interval training");
    }
    return f;
}

/* ───────────────────────── E) Steps, distance, energy ───────────────────── */

double strideLengthM(double heightCm)
{
    if (heightCm <= 0.0)
        return 0.0;
    return 0.413 * (heightCm / 100.0);
}

double bmrMifflinStJeor(double weightKg, double heightCm, double ageYears, bool male)
{
    if (weightKg <= 0.0 || heightCm <= 0.0 || ageYears <= 0.0)
        return 0.0;
    return 10.0 * weightKg + 6.25 * heightCm - 5.0 * ageYears + (male ? 5.0 : -161.0);
}

double bmrKatchMcArdle(double weightKg, double bodyFatPct)
{
    if (weightKg <= 0.0 || bodyFatPct < 0.0 || bodyFatPct >= 100.0)
        return 0.0;
    const double lbm = weightKg * (1.0 - bodyFatPct / 100.0);
    return 370.0 + 21.6 * lbm;
}

double keytelKcal(double hrBpm, double minutes, double weightKg, double ageYears, bool male)
{
    if (hrBpm <= 0.0 || minutes <= 0.0 || weightKg <= 0.0 || ageYears <= 0.0)
        return 0.0;

    const double kcalPerMin = male
        ? (-55.0969 + 0.6309 * hrBpm + 0.1988 * weightKg + 0.2017 * ageYears) / 4.184
        : (-20.4022 + 0.4472 * hrBpm - 0.1263 * weightKg + 0.074 * ageYears) / 4.184;

    return std::max(0.0, kcalPerMin * minutes);
}

double walkingActiveKcal(double distanceKm, double weightKg)
{
    if (distanceKm <= 0.0 || weightKg <= 0.0)
        return 0.0;
    return 0.5 * weightKg * distanceKm;
}

DayEnergy dayEnergy(double bmrKcalPerDay, double secondsSinceMidnight,
                     double activeKcalSoFar, double typicalActiveKcal)
{
    DayEnergy d;
    const double dayFraction = clamp(secondsSinceMidnight / 86400.0, 0.0, 1.0);
    d.rest = bmrKcalPerDay * dayFraction;
    d.active = activeKcalSoFar;
    d.total = d.rest + d.active;

    // Waking window 06:00-22:00 (16 h); extrapolate linearly once at least
    // a quarter of it has elapsed, else fall back to a known typical value.
    const double wakingElapsed = clamp((secondsSinceMidnight - 21600.0) / 57600.0, 0.0, 1.0);
    double projectedActive;
    if (wakingElapsed >= 0.25) {
        projectedActive = std::max(d.active, d.active / wakingElapsed);
    } else if (typicalActiveKcal >= 0.0) {
        projectedActive = std::max(d.active, typicalActiveKcal);
    } else {
        projectedActive = d.active;
    }

    if (typicalActiveKcal >= 0.0) {
        const double cap = 3.0 * typicalActiveKcal;
        projectedActive = std::max(d.active, std::min(projectedActive, cap));
    }

    d.projectedActive = projectedActive;
    d.projectedTotal = bmrKcalPerDay + projectedActive;
    return d;
}

/* ───────────────── F) Sleep score ("Bolide Sleep Score v1") ────────────── */

SleepScore sleepScore(const SleepInput &s)
{
    SleepScore result;
    if (s.totalMin <= 0.0)
        return result;

    const double needMin = (s.needMin > 0.0) ? s.needMin : 480.0;

    QVector<SleepComponent> comps;

    SleepComponent duration;
    duration.id = QStringLiteral("duration");
    duration.weight = 0.35;
    duration.available = true;
    // MicroCore WellnessScore.recoveryScore sleep-duration rule, reused
    // verbatim so phone and watch agree.
    duration.value = (s.totalMin <= needMin)
        ? clamp(s.totalMin / needMin, 0.0, 1.0)
        : clamp(1.0 - (s.totalMin - needMin) / 240.0, 0.0, 1.0);
    comps.append(duration);

    SleepComponent efficiency;
    efficiency.id = QStringLiteral("efficiency");
    efficiency.weight = 0.20;
    efficiency.available = s.inBedMin > 0.0;
    if (efficiency.available) {
        const double e = s.totalMin / s.inBedMin;
        efficiency.value = rampUp(e, 0.65, 0.95);
    }
    comps.append(efficiency);

    SleepComponent deep;
    deep.id = QStringLiteral("deep");
    deep.weight = 0.15;
    deep.available = true;
    // Without a REM stage the sensor sorts sleep into two bins only, so a
    // large deep share says nothing bad about the night.
    deep.value = s.remMin > 0.0
        ? trapezoid(s.deepMin / s.totalMin, 0.03, 0.13, 0.23, 0.35)
        : rampUp(s.deepMin / s.totalMin, 0.03, 0.13);
    comps.append(deep);

    SleepComponent rem;
    rem.id = QStringLiteral("rem");
    rem.weight = 0.15;
    // No REM at all is a sensor that has no such stage, not a bad night.
    rem.available = s.remMin > 0.0;
    rem.value = trapezoid(s.remMin / s.totalMin, 0.05, 0.20, 0.25, 0.40);
    comps.append(rem);

    SleepComponent waso;
    waso.id = QStringLiteral("waso");
    waso.weight = 0.10;
    waso.available = true;
    waso.value = rampDown(s.awakeMin, 20.0, 90.0);
    comps.append(waso);

    SleepComponent consistency;
    consistency.id = QStringLiteral("consistency");
    consistency.weight = 0.05;
    consistency.available = s.bedtimeDeviationMin >= 0.0;
    if (consistency.available)
        consistency.value = rampDown(s.bedtimeDeviationMin, 30.0, 120.0);
    comps.append(consistency);

    double weightSum = 0.0;
    double weightedValue = 0.0;
    for (const SleepComponent &c : comps) {
        if (!c.available)
            continue;
        weightSum += c.weight;
        weightedValue += c.weight * c.value;
    }

    result.components = comps;
    result.score = (weightSum > 0.0)
        ? static_cast<int>(std::lround(100.0 * weightedValue / weightSum))
        : 0;
    result.score = static_cast<int>(clamp(result.score, 0.0, 100.0));

    if (result.score >= 90) {
        result.id = QStringLiteral("excellent");
        result.label = QStringLiteral("Excellent");
    } else if (result.score >= 80) {
        result.id = QStringLiteral("good");
        result.label = QStringLiteral("Good");
    } else if (result.score >= 60) {
        result.id = QStringLiteral("fair");
        result.label = QStringLiteral("Fair");
    } else {
        result.id = QStringLiteral("poor");
        result.label = QStringLiteral("Poor");
    }
    return result;
}

/* ───────────────── G) Readiness ("Bolide Readiness v1") ───────────────── */

Readiness readiness(const ReadinessInput &in)
{
    Readiness result;
    if (!std::isfinite(in.sleepScore) || in.sleepScore < 0.0)
        return result;

    QVector<ReadinessComponent> comps;

    ReadinessComponent sleep;
    sleep.id = QStringLiteral("sleep");
    sleep.weight = 0.45;
    sleep.available = true;
    sleep.value = clamp(in.sleepScore / 100.0, 0.0, 1.0);
    comps.append(sleep);

    ReadinessComponent recovery;
    recovery.id = QStringLiteral("recovery");
    recovery.weight = 0.25;
    recovery.available = in.recoveryHoursRemaining >= 0.0;
    if (recovery.available)
        recovery.value = 1.0 - clamp(in.recoveryHoursRemaining / 72.0, 0.0, 1.0);
    comps.append(recovery);

    ReadinessComponent load;
    load.id = QStringLiteral("load");
    load.weight = 0.15;
    load.available = in.acwr >= 0.0;
    if (load.available) {
        // Freshness from ACWR: flat to the sweet spot's lower edge, 0.6 at its
        // upper edge, 0 well past the 1.5 "danger zone".
        load.value = (in.acwr <= 0.8)
            ? 1.0
            : (in.acwr <= 1.3)
                ? 1.0 - 0.4 * (in.acwr - 0.8) / 0.5
                : clamp(0.6 - 0.6 * (in.acwr - 1.3) / 0.5, 0.0, 1.0);
    }
    comps.append(load);

    ReadinessComponent restingHr;
    restingHr.id = QStringLiteral("resting-hr");
    restingHr.weight = 0.15;
    restingHr.available = in.hasRestingHrDelta && std::isfinite(in.restingHrDelta);
    if (restingHr.available)
        restingHr.value = rampDown(in.restingHrDelta, 0.0, 8.0);
    comps.append(restingHr);

    double weightSum = 0.0;
    double weightedValue = 0.0;
    for (const ReadinessComponent &c : comps) {
        if (!c.available)
            continue;
        weightSum += c.weight;
        weightedValue += c.weight * c.value;
    }

    result.components = comps;
    result.charge = 100.0 * weightedValue / weightSum;
    result.trainingDrain =
        std::isfinite(in.todayTrimp) ? clamp(0.25 * in.todayTrimp, 0.0, 50.0) : 0.0;
    result.awakeDrain =
        std::isfinite(in.hoursAwake) ? 1.5 * clamp(in.hoursAwake, 0.0, 16.0) : 0.0;
    result.score = static_cast<int>(std::lround(clamp(
        result.charge - result.trainingDrain - result.awakeDrain, 5.0, 100.0)));

    if (result.score >= 90) {
        result.id = QStringLiteral("prime");
        result.label = QStringLiteral("Prime");
    } else if (result.score >= 75) {
        result.id = QStringLiteral("high");
        result.label = QStringLiteral("High");
    } else if (result.score >= 50) {
        result.id = QStringLiteral("moderate");
        result.label = QStringLiteral("Moderate");
    } else if (result.score >= 25) {
        result.id = QStringLiteral("low");
        result.label = QStringLiteral("Low");
    } else {
        result.id = QStringLiteral("poor");
        result.label = QStringLiteral("Poor");
    }
    return result;
}

} // namespace GlanceMetrics
