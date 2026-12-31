/*
 * Copyright (C) 2026 BolideOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "glanceinsights.h"
#include "glancemetrics.h"

#include <QVariant>
#include <algorithm>
#include <cmath>
#include <limits>

namespace GlanceInsights {

namespace {

/* ──────────────────────────── small numeric helpers ─────────────────────── */

double round1(double v)
{
    return std::round(v * 10.0) / 10.0;
}

double median(QVector<double> v)
{
    if (v.isEmpty())
        return 0.0;
    std::sort(v.begin(), v.end());
    const int n = v.size();
    if (n % 2 == 1)
        return v.at(n / 2);
    return 0.5 * (v.at(n / 2 - 1) + v.at(n / 2));
}

/** Proper floor division (C++'s `/` truncates toward zero). */
qint64 floorDiv(qint64 a, qint64 b)
{
    qint64 q = a / b;
    const qint64 r = a % b;
    if (r != 0 && ((r < 0) != (b < 0)))
        --q;
    return q;
}

/*
 * Local-day bucketing, see the namespace-level comment in glanceinsights.h:
 * a fixed signed utcOffsetSec is added before flooring to a day index, with
 * no DST/timezone-database lookups of any kind.
 */
qint64 localDayIndex(qint64 ms, int utcOffsetSec)
{
    const qint64 sec = floorDiv(ms, 1000);
    return floorDiv(sec + static_cast<qint64>(utcOffsetSec), 86400);
}

qint64 localDayStartMs(qint64 dayIndex, int utcOffsetSec)
{
    return (dayIndex * 86400 - static_cast<qint64>(utcOffsetSec)) * 1000;
}

/* ──────────────────────────── profile defaults ───────────────────────────── */

double effectiveRestHr(const Profile &p)
{
    return p.restHr > 0.0 ? p.restHr : 60.0;
}

double effectiveMaxHr(const Profile &p)
{
    if (p.maxHr > 0.0)
        return p.maxHr;
    if (p.ageYears <= 0.0)
        return 190.0;
    return 208.0 - 0.7 * p.ageYears; // Tanaka, Monahan & Seals (2001)
}

/* ──────────────────────────── workout classification ────────────────────── */

double perWorkoutVo2(const WorkoutRec &w, double restHr, double maxHr)
{
    return GlanceMetrics::vo2maxFromWorkout(w.type, w.distanceM, w.durationSec,
                                             w.ascentM, w.avgHr, restHr, maxHr);
}

bool hikeQualifies(const WorkoutRec &w)
{
    return isHike(w.type) && (w.distanceM >= 1000.0 || w.durationSec >= 1800.0);
}

/* ─────────────────── "VO2max as of a point in time" helper ──────────────── */

/**
 * The median of the up-to-maxN most recent valid vo2maxFromWorkout()
 * estimates at or before atMs, optionally restricted to a window of
 * windowDays before atMs (windowDays < 0 means unlimited). Also reports
 * the single most-recent workout among those used, for "basis"/"updated"
 * fields. Robust to the input vector not being sorted.
 */
struct Vo2Basis {
    double value = 0;
    bool available = false;
    bool stale = false;
    qint64 basisStartMs = 0;
    qint64 basisEndMs = 0;
    QString basisType;
};

Vo2Basis vo2WindowedAsOf(const QVector<WorkoutRec> &workouts, double restHr, double maxHr,
                         qint64 atMs, double windowDays, int maxN)
{
    struct Candidate {
        qint64 startMs;
        qint64 endMs;
        QString type;
        double value;
    };
    QVector<Candidate> candidates;
    candidates.reserve(workouts.size());

    for (const WorkoutRec &w : workouts) {
        if (w.startMs > atMs)
            continue;
        if (windowDays >= 0.0) {
            const double ageDays = static_cast<double>(atMs - w.startMs) / 86400000.0;
            if (ageDays > windowDays)
                continue;
        }
        const double v = perWorkoutVo2(w, restHr, maxHr);
        if (v <= 0.0)
            continue;
        const qint64 endMs = w.startMs + static_cast<qint64>(w.durationSec * 1000.0);
        candidates.append({w.startMs, endMs, w.type, v});
    }

    Vo2Basis result;
    if (candidates.isEmpty())
        return result;

    std::sort(candidates.begin(), candidates.end(),
              [](const Candidate &a, const Candidate &b) { return a.startMs > b.startMs; });

    const int n = std::min(maxN, candidates.size());
    QVector<double> values;
    values.reserve(n);
    for (int i = 0; i < n; ++i)
        values.append(candidates.at(i).value);

    result.value = median(values);
    result.available = true;
    result.basisStartMs = candidates.at(0).startMs;
    result.basisEndMs = candidates.at(0).endMs;
    result.basisType = candidates.at(0).type;
    return result;
}

/** vo2Detail()'s "current" value: 28-day window, falling back to an
 * unlimited window (marked stale) if nothing recent is found. */
Vo2Basis currentVo2(const QVector<WorkoutRec> &workouts, double restHr, double maxHr, qint64 nowMs)
{
    Vo2Basis primary = vo2WindowedAsOf(workouts, restHr, maxHr, nowMs, 28.0, 5);
    if (primary.available)
        return primary;
    Vo2Basis fallback = vo2WindowedAsOf(workouts, restHr, maxHr, nowMs, -1.0, 5);
    if (fallback.available)
        fallback.stale = true;
    return fallback;
}

/* ──────────────────────────────── week trend ─────────────────────────────── */

QVariantList buildWeek(const QVector<WorkoutRec> &workouts, double restHr, double maxHr,
                       qint64 nowMs, int utcOffsetSec)
{
    const qint64 todayIndex = localDayIndex(nowMs, utcOffsetSec);
    QVariantList week;
    week.reserve(7);
    for (int back = 6; back >= 0; --back) {
        const qint64 idx = todayIndex - back;
        QVariantMap entry;
        entry[QStringLiteral("t")] = localDayStartMs(idx, utcOffsetSec);
        double best = 0.0;
        bool any = false;
        for (const WorkoutRec &w : workouts) {
            if (localDayIndex(w.startMs, utcOffsetSec) != idx)
                continue;
            const double v = perWorkoutVo2(w, restHr, maxHr);
            if (v > 0.0) {
                any = true;
                best = std::max(best, v);
            }
        }
        if (any)
            entry[QStringLiteral("value")] = best;
        week.append(entry);
    }
    return week;
}

/* ──────────────────────────────── hikes list ─────────────────────────────── */

QVariantList buildHikes(const QVector<WorkoutRec> &workouts, double restHr, double maxHr,
                        double currentValue)
{
    QVector<const WorkoutRec *> qualifying;
    for (const WorkoutRec &w : workouts) {
        if (hikeQualifies(w))
            qualifying.append(&w);
    }
    std::sort(qualifying.begin(), qualifying.end(),
              [](const WorkoutRec *a, const WorkoutRec *b) { return a->startMs > b->startMs; });

    QVariantList hikes;
    const int n = std::min(5, qualifying.size());
    hikes.reserve(n);
    for (int i = 0; i < n; ++i) {
        const WorkoutRec &h = *qualifying.at(i);
        const Vo2Basis atHike = vo2WindowedAsOf(workouts, restHr, maxHr, h.startMs, -1.0, 5);
        const double vo2 = atHike.available ? atHike.value : currentValue;
        const GlanceMetrics::HikeInput hikeInput{h.distanceM, h.ascentM, h.ascentM};
        const double predictedSec = GlanceMetrics::hikeTimeSec(hikeInput, vo2);

        QVariantMap entry;
        entry[QStringLiteral("t")] = h.startMs;
        entry[QStringLiteral("name")] = h.name;
        entry[QStringLiteral("distanceM")] = h.distanceM;
        entry[QStringLiteral("ascentM")] = h.ascentM;
        entry[QStringLiteral("durationSec")] = h.durationSec;
        entry[QStringLiteral("vo2")] = round1(vo2);
        entry[QStringLiteral("predictedSec")] = predictedSec;
        entry[QStringLiteral("deltaSec")] = h.durationSec - predictedSec;
        hikes.append(entry);
    }
    return hikes;
}

/* ──────────────────────────── daily load series ──────────────────────────── */

QVector<double> buildDailyLoadSeries(const QVector<WorkoutRec> &workouts, double restHr,
                                     double maxHr, bool male, qint64 nowMs, int utcOffsetSec,
                                     int days, const WorkoutRec *exclude)
{
    const qint64 todayIndex = localDayIndex(nowMs, utcOffsetSec);
    QVector<double> series(days, 0.0);
    for (const WorkoutRec &w : workouts) {
        if (exclude == &w)
            continue;
        if (w.avgHr <= 0.0)
            continue;
        const qint64 offset = todayIndex - localDayIndex(w.startMs, utcOffsetSec);
        if (offset < 0 || offset >= days)
            continue;
        const double trimp =
            GlanceMetrics::trimpBanister(w.durationSec / 60.0, w.avgHr, restHr, maxHr, male);
        series[static_cast<int>(offset)] += trimp;
    }
    return series;
}

int daysOfHistoryFor(const QVector<WorkoutRec> &workouts, qint64 nowMs, int utcOffsetSec)
{
    if (workouts.isEmpty())
        return 0;
    qint64 oldest = workouts.first().startMs;
    for (const WorkoutRec &w : workouts)
        oldest = std::min(oldest, w.startMs);
    const qint64 todayIdx = localDayIndex(nowMs, utcOffsetSec);
    const qint64 oldestIdx = localDayIndex(oldest, utcOffsetSec);
    return static_cast<int>(todayIdx - oldestIdx) + 1;
}

/* ───────────────────────────── races/predictions ─────────────────────────── */

QVariantMap raceEntry(const char *id, const char *label, double meters, double sec)
{
    QVariantMap m;
    m[QStringLiteral("id")] = QString::fromLatin1(id);
    m[QStringLiteral("label")] = QString::fromLatin1(label);
    m[QStringLiteral("meters")] = meters;
    m[QStringLiteral("sec")] = sec;
    return m;
}

struct RaceDef {
    const char *id;
    const char *label;
    double meters;
};
const RaceDef kRaceDefs[4] = {
    {"5k", "5K", 5000.0},
    {"10k", "10K", 10000.0},
    {"half", "Half", 21097.5},
    {"marathon", "Marathon", 42195.0},
};

/* ──────────────────────────── pushed suggestions ─────────────────────────── */

bool isValidPushedSuggestion(const QVariantMap &s, qint64 nowMs)
{
    if (s.isEmpty())
        return false;
    if (!s.contains(QStringLiteral("v")) || s.value(QStringLiteral("v")).toInt() != 1)
        return false;
    const QString id = s.value(QStringLiteral("id")).toString();
    const QString label = s.value(QStringLiteral("label")).toString();
    if (id.isEmpty() || label.isEmpty())
        return false;
    if (!s.contains(QStringLiteral("issuedMs")))
        return false;
    const qint64 issuedMs = s.value(QStringLiteral("issuedMs")).toLongLong();
    const qint64 ageMs = nowMs - issuedMs;
    if (ageMs < 0 || ageMs > 36LL * 3600LL * 1000LL)
        return false;
    return true;
}

void fallbackSuggestion(const QString &id, QString &label, QString &detail, double &durationMin)
{
    if (id == QLatin1String("base")) {
        label = QStringLiteral("Base run");
        detail = QStringLiteral("Easy aerobic run or hike, conversational pace");
        durationMin = 45;
    } else if (id == QLatin1String("tempo")) {
        label = QStringLiteral("Tempo");
        detail = QStringLiteral("Comfortably hard, 20 min steady");
        durationMin = 40;
    } else if (id == QLatin1String("intervals")) {
        label = QStringLiteral("Intervals");
        detail = QStringLiteral("Short hard efforts with full recovery");
        durationMin = 35;
    } else if (id == QLatin1String("recovery")) {
        label = QStringLiteral("Recovery");
        detail = QStringLiteral("Easy walk or rest");
        durationMin = 20;
    } else { // "none", or any unrecognised id
        label = QStringLiteral("Get moving");
        detail = QStringLiteral("No recent load: start with an easy session");
        durationMin = 30;
    }
}

/* ───────────────── training-effect's HR-zone-minutes estimate ───────────── */

/** Normal(mean, sigma) upper-tail probability P(X > x), via std::erf(). */
double normalUpperTail(double x, double mean, double sigma)
{
    if (sigma <= 0.0)
        return x < mean ? 1.0 : 0.0;
    const double z = (x - mean) / (sigma * std::sqrt(2.0));
    return 0.5 * (1.0 - std::erf(z));
}

} // namespace

/* ════════════════════════════ public API ════════════════════════════════ */

bool isHike(const QString &type)
{
    return type.contains(QStringLiteral("hik"), Qt::CaseInsensitive);
}

bool isRun(const QString &type)
{
    return type.contains(QStringLiteral("run"), Qt::CaseInsensitive)
        || type.contains(QStringLiteral("trail"), Qt::CaseInsensitive)
        || type.contains(QStringLiteral("treadmill"), Qt::CaseInsensitive);
}

bool isWalk(const QString &type)
{
    return type.contains(QStringLiteral("walk"), Qt::CaseInsensitive);
}

QVector<WorkoutRec> workoutsFromVariants(const QVariantList &recent)
{
    QVector<WorkoutRec> out;
    out.reserve(recent.size());

    for (const QVariant &entry : recent) {
        const QVariantMap m = entry.toMap();
        WorkoutRec w;

        const QVariant startVal =
            m.value(QStringLiteral("startTime"), m.value(QStringLiteral("start_time")));
        const double startRaw = startVal.toDouble();
        w.startMs = (startRaw > 1.0e12) ? static_cast<qint64>(startRaw)
                                        : static_cast<qint64>(startRaw * 1000.0);
        if (w.startMs <= 0)
            continue;

        w.durationSec = m.value(QStringLiteral("duration_seconds"),
                                 m.value(QStringLiteral("elapsed_seconds"),
                                         m.value(QStringLiteral("duration"))))
                            .toDouble();
        w.distanceM =
            m.value(QStringLiteral("distance_m"), m.value(QStringLiteral("distance"))).toDouble();
        w.ascentM = m.value(QStringLiteral("elevation_gain_m"),
                            m.value(QStringLiteral("ascent_m"),
                                    m.value(QStringLiteral("elevationGain"))))
                        .toDouble();
        w.avgHr = m.value(QStringLiteral("avg_hr"), m.value(QStringLiteral("avgHR"))).toDouble();
        w.maxHr = m.value(QStringLiteral("max_hr"), m.value(QStringLiteral("maxHR"))).toDouble();
        w.calories = m.value(QStringLiteral("calories")).toDouble();
        w.type =
            m.value(QStringLiteral("type"), m.value(QStringLiteral("workout_type"))).toString();
        w.name = m.value(QStringLiteral("name")).toString();
        w.sessionId = m.value(QStringLiteral("session_id")).toString();

        out.append(w);
    }

    std::sort(out.begin(), out.end(),
              [](const WorkoutRec &a, const WorkoutRec &b) { return a.startMs > b.startMs; });
    return out;
}

QVariantMap vo2Detail(const QVector<WorkoutRec> &workouts, const Profile &profile, qint64 nowMs,
                      int utcOffsetSec)
{
    QVariantMap result;
    result[QStringLiteral("v")] = 1;

    if (workouts.isEmpty()) {
        result[QStringLiteral("available")] = false;
        result[QStringLiteral("reason")] = QStringLiteral("no-workouts");
        return result;
    }

    const double restHr = effectiveRestHr(profile);
    const double maxHr = effectiveMaxHr(profile);
    const int ageYears = static_cast<int>(profile.ageYears);

    const Vo2Basis current = currentVo2(workouts, restHr, maxHr, nowMs);
    if (!current.available) {
        result[QStringLiteral("available")] = false;
        result[QStringLiteral("reason")] = QStringLiteral("no-vo2");
        return result;
    }
    result[QStringLiteral("available")] = true;

    QVariantMap vo2;
    vo2[QStringLiteral("value")] = round1(current.value);
    vo2[QStringLiteral("updatedMs")] = current.basisEndMs;
    vo2[QStringLiteral("basisType")] = current.basisType;
    vo2[QStringLiteral("basisStartMs")] = current.basisStartMs;
    vo2[QStringLiteral("stale")] = current.stale;
    vo2[QStringLiteral("ageYears")] = profile.ageYears;
    vo2[QStringLiteral("male")] = profile.male;
    const GlanceMetrics::Vo2Rating rating =
        GlanceMetrics::vo2Rating(current.value, ageYears, profile.male);
    vo2[QStringLiteral("ratingId")] = rating.id;
    vo2[QStringLiteral("ratingLabel")] = rating.label;
    vo2[QStringLiteral("band")] = rating.band;
    vo2[QStringLiteral("bandCount")] = rating.bandCount;
    vo2[QStringLiteral("fraction")] = rating.fraction;
    QVariantList bandsList;
    for (const GlanceMetrics::Vo2Band &b : GlanceMetrics::vo2Bands(ageYears, profile.male)) {
        QVariantMap bm;
        bm[QStringLiteral("id")] = b.id;
        bm[QStringLiteral("label")] = b.label;
        bm[QStringLiteral("lo")] = b.lo;
        bm[QStringLiteral("hi")] = b.hi;
        bandsList.append(bm);
    }
    vo2[QStringLiteral("bands")] = bandsList;
    result[QStringLiteral("vo2")] = vo2;

    result[QStringLiteral("week")] = buildWeek(workouts, restHr, maxHr, nowMs, utcOffsetSec);

    QVariantMap predictions;
    predictions[QStringLiteral("basis")] = QStringLiteral("vdot");
    predictions[QStringLiteral("vdot")] = round1(current.value);
    const GlanceMetrics::RacePredictions races = GlanceMetrics::predictRaces(current.value);
    QVariantList racesList;
    racesList.append(raceEntry("5k", "5K", 5000.0, races.fiveK));
    racesList.append(raceEntry("10k", "10K", 10000.0, races.tenK));
    racesList.append(raceEntry("half", "Half", 21097.5, races.half));
    racesList.append(raceEntry("marathon", "Marathon", 42195.0, races.marathon));
    predictions[QStringLiteral("races")] = racesList;

    QVariantMap trend;
    const qint64 points[4] = {nowMs - 21LL * 86400000LL, nowMs - 14LL * 86400000LL,
                              nowMs - 7LL * 86400000LL, nowMs};
    for (const RaceDef &def : kRaceDefs) {
        QVariantList series;
        for (qint64 t : points) {
            const Vo2Basis asOf = vo2WindowedAsOf(workouts, restHr, maxHr, t, 28.0, 5);
            if (!asOf.available || asOf.value < 15.0 || asOf.value > 90.0)
                continue;
            const double sec = GlanceMetrics::raceTimeSec(asOf.value, def.meters);
            if (sec <= 0.0)
                continue;
            QVariantMap point;
            point[QStringLiteral("t")] = t;
            point[QStringLiteral("sec")] = sec;
            series.append(point);
        }
        trend[QString::fromLatin1(def.id)] = series;
    }
    predictions[QStringLiteral("trend")] = trend;
    result[QStringLiteral("predictions")] = predictions;

    result[QStringLiteral("hikes")] = buildHikes(workouts, restHr, maxHr, current.value);
    return result;
}

QVariantMap trainingDetail(const QVector<WorkoutRec> &workouts, const Profile &profile,
                           qint64 nowMs, int utcOffsetSec, const QVariantMap &pushedSuggestion)
{
    QVariantMap result;
    result[QStringLiteral("v")] = 1;

    if (workouts.isEmpty()) {
        result[QStringLiteral("available")] = false;
        result[QStringLiteral("reason")] = QStringLiteral("no-workouts");
        return result;
    }
    result[QStringLiteral("available")] = true;

    const double restHr = effectiveRestHr(profile);
    const double maxHr = effectiveMaxHr(profile);
    const int ageYears = static_cast<int>(profile.ageYears);

    const QVector<double> series60 =
        buildDailyLoadSeries(workouts, restHr, maxHr, profile.male, nowMs, utcOffsetSec, 60, nullptr);
    const GlanceMetrics::LoadSummary load = GlanceMetrics::summariseLoad(series60);
    const int history = daysOfHistoryFor(workouts, nowMs, utcOffsetSec);

    double vo2TrendDelta = std::numeric_limits<double>::quiet_NaN();
    {
        const Vo2Basis nowBasis = vo2WindowedAsOf(workouts, restHr, maxHr, nowMs, 28.0, 5);
        const Vo2Basis pastBasis =
            vo2WindowedAsOf(workouts, restHr, maxHr, nowMs - 28LL * 86400000LL, 28.0, 5);
        if (nowBasis.available && pastBasis.available)
            vo2TrendDelta = nowBasis.value - pastBasis.value;
    }
    const GlanceMetrics::StatusResult status =
        GlanceMetrics::trainingStatus(load, vo2TrendDelta, history);
    QVariantMap statusMap;
    statusMap[QStringLiteral("id")] = status.id;
    statusMap[QStringLiteral("label")] = status.label;
    statusMap[QStringLiteral("reason")] = status.reason;
    result[QStringLiteral("status")] = statusMap;

    double total7 = 0.0;
    for (int i = 0; i < 7 && i < series60.size(); ++i)
        total7 += series60.at(i);
    QVariantMap loadMap;
    loadMap[QStringLiteral("acute7")] = load.acute7;
    loadMap[QStringLiteral("chronic28")] = load.chronic28;
    loadMap[QStringLiteral("acwr")] = load.acwr;
    loadMap[QStringLiteral("balance")] = load.balance;
    loadMap[QStringLiteral("daysWithLoad")] = load.daysWithLoad;
    loadMap[QStringLiteral("daysSinceLast")] = load.daysSinceLast;
    loadMap[QStringLiteral("total7")] = total7;
    loadMap[QStringLiteral("optimalLo")] = load.chronic28 * 7.0 * 0.8;
    loadMap[QStringLiteral("optimalHi")] = load.chronic28 * 7.0 * 1.3;
    QVariantList last7;
    const qint64 todayIndex = localDayIndex(nowMs, utcOffsetSec);
    for (int back = 6; back >= 0; --back) {
        QVariantMap entry;
        entry[QStringLiteral("t")] = localDayStartMs(todayIndex - back, utcOffsetSec);
        entry[QStringLiteral("load")] = (back < series60.size()) ? series60.at(back) : 0.0;
        last7.append(entry);
    }
    loadMap[QStringLiteral("last7")] = last7;
    result[QStringLiteral("load")] = loadMap;

    QVector<GlanceMetrics::WorkoutLoad> loads28;
    for (const WorkoutRec &w : workouts) {
        if (w.avgHr <= 0.0)
            continue;
        const qint64 offset = todayIndex - localDayIndex(w.startMs, utcOffsetSec);
        if (offset < 0 || offset >= 28)
            continue;
        const double trimp =
            GlanceMetrics::trimpBanister(w.durationSec / 60.0, w.avgHr, restHr, maxHr, profile.male);
        GlanceMetrics::WorkoutLoad wl;
        wl.trimp = trimp;
        wl.avgHrPctMax = (maxHr > 0.0) ? (w.avgHr / maxHr) : 0.0;
        loads28.append(wl);
    }
    const GlanceMetrics::LoadFocus focus = GlanceMetrics::loadFocus(loads28);
    QVariantMap focusMap;
    focusMap[QStringLiteral("lowAerobic")] = focus.lowAerobic;
    focusMap[QStringLiteral("highAerobic")] = focus.highAerobic;
    focusMap[QStringLiteral("anaerobic")] = focus.anaerobic;
    QVariantMap targets;
    targets[QStringLiteral("lowAerobic")] = 0.6;
    targets[QStringLiteral("highAerobic")] = 0.3;
    targets[QStringLiteral("anaerobic")] = 0.1;
    focusMap[QStringLiteral("targets")] = targets;
    focusMap[QStringLiteral("suggestionId")] = focus.suggestionId;
    focusMap[QStringLiteral("suggestionLabel")] = focus.suggestionLabel;
    result[QStringLiteral("focus")] = focusMap;

    QVariantMap next;
    if (isValidPushedSuggestion(pushedSuggestion, nowMs)) {
        next[QStringLiteral("source")] = QStringLiteral("microcore");
        next[QStringLiteral("id")] = pushedSuggestion.value(QStringLiteral("id")).toString();
        next[QStringLiteral("label")] = pushedSuggestion.value(QStringLiteral("label")).toString();
        next[QStringLiteral("detail")] = pushedSuggestion.value(QStringLiteral("detail")).toString();
        next[QStringLiteral("durationMin")] =
            pushedSuggestion.value(QStringLiteral("durationMin")).toDouble();
    } else {
        QString label;
        QString detail;
        double durationMin = 0;
        fallbackSuggestion(focus.suggestionId, label, detail, durationMin);
        next[QStringLiteral("source")] = QStringLiteral("watch");
        next[QStringLiteral("id")] = focus.suggestionId;
        next[QStringLiteral("label")] = label;
        next[QStringLiteral("detail")] = detail;
        next[QStringLiteral("durationMin")] = durationMin;
    }
    result[QStringLiteral("next")] = next;

    QVariantMap recovery;
    const WorkoutRec *lastSession = nullptr;
    for (const WorkoutRec &w : workouts) {
        if (w.avgHr <= 0.0)
            continue;
        if (!lastSession || w.startMs > lastSession->startMs)
            lastSession = &w;
    }
    if (lastSession) {
        const double trimp = GlanceMetrics::trimpBanister(lastSession->durationSec / 60.0,
                                                            lastSession->avgHr, restHr, maxHr,
                                                            profile.male);
        const double hoursSince =
            static_cast<double>(nowMs - lastSession->startMs) / 3600000.0;
        const double chronicForTotal = std::max(load.chronic28, 25.0);
        const double totalHours = 72.0 * (1.0 - std::exp(-trimp / (4.0 * chronicForTotal)));
        const double hoursRemaining =
            GlanceMetrics::recoveryHoursRemaining(trimp, load.chronic28, hoursSince);
        QString stateId;
        QString label;
        if (hoursRemaining <= 0.5) {
            stateId = QStringLiteral("recovered");
            label = QStringLiteral("Recovered");
        } else if (hoursRemaining > 48.0) {
            stateId = QStringLiteral("extended");
            label = QStringLiteral("Long recovery");
        } else {
            stateId = QStringLiteral("recovering");
            label = QStringLiteral("Recovering as expected");
        }
        recovery[QStringLiteral("hoursRemaining")] = hoursRemaining;
        recovery[QStringLiteral("totalHours")] = totalHours;
        recovery[QStringLiteral("lastSessionStartMs")] = lastSession->startMs;
        recovery[QStringLiteral("lastSessionTrimp")] = trimp;
        recovery[QStringLiteral("stateId")] = stateId;
        recovery[QStringLiteral("label")] = label;
    } else {
        recovery[QStringLiteral("hoursRemaining")] = 0.0;
        recovery[QStringLiteral("totalHours")] = 0.0;
        recovery[QStringLiteral("lastSessionStartMs")] = qint64(0);
        recovery[QStringLiteral("lastSessionTrimp")] = 0.0;
        recovery[QStringLiteral("stateId")] = QStringLiteral("recovered");
        recovery[QStringLiteral("label")] = QStringLiteral("Recovered");
    }
    result[QStringLiteral("recovery")] = recovery;

    const Vo2Basis current = currentVo2(workouts, restHr, maxHr, nowMs);
    QVariantMap vo2Map;
    vo2Map[QStringLiteral("value")] = current.available ? round1(current.value) : 0.0;
    const GlanceMetrics::Vo2Rating rating =
        GlanceMetrics::vo2Rating(current.available ? current.value : 0.0, ageYears, profile.male);
    vo2Map[QStringLiteral("ratingId")] = rating.id;
    vo2Map[QStringLiteral("ratingLabel")] = rating.label;
    result[QStringLiteral("vo2")] = vo2Map;
    result[QStringLiteral("week")] = buildWeek(workouts, restHr, maxHr, nowMs, utcOffsetSec);

    return result;
}

QVariantMap trainingEffectDetail(const QVector<WorkoutRec> &workouts, const Profile &profile,
                                 qint64 nowMs, int utcOffsetSec)
{
    QVariantMap result;
    result[QStringLiteral("v")] = 1;

    if (workouts.isEmpty()) {
        result[QStringLiteral("available")] = false;
        result[QStringLiteral("reason")] = QStringLiteral("no-workouts");
        return result;
    }

    const WorkoutRec *chosen = nullptr;
    for (const WorkoutRec &w : workouts) {
        if (w.avgHr <= 0.0 || w.durationSec < 300.0)
            continue;
        if (!chosen || w.startMs > chosen->startMs)
            chosen = &w;
    }
    if (!chosen) {
        result[QStringLiteral("available")] = false;
        result[QStringLiteral("reason")] = QStringLiteral("no-hr");
        return result;
    }
    result[QStringLiteral("available")] = true;

    const double restHr = effectiveRestHr(profile);
    const double maxHr = effectiveMaxHr(profile);
    const double durationMin = chosen->durationSec / 60.0;
    const double sessionTrimp =
        GlanceMetrics::trimpBanister(durationMin, chosen->avgHr, restHr, maxHr, profile.male);

    const double sessionMaxHr = chosen->maxHr > 0.0 ? chosen->maxHr : maxHr;
    const double sigma = std::max(3.0, (sessionMaxHr - chosen->avgHr) / 2.0);
    const double minutesAbove85 = durationMin * normalUpperTail(0.85 * maxHr, chosen->avgHr, sigma);
    const double minutesAbove90 = durationMin * normalUpperTail(0.90 * maxHr, chosen->avgHr, sigma);

    const QVector<double> series60 = buildDailyLoadSeries(
        workouts, restHr, maxHr, profile.male, nowMs, utcOffsetSec, 60, chosen);
    const double chronicDailyLoad = GlanceMetrics::summariseLoad(series60).chronic28;

    const GlanceMetrics::TrainingEffect effect = GlanceMetrics::trainingEffect(
        sessionTrimp, chronicDailyLoad, minutesAbove85, minutesAbove90);

    result[QStringLiteral("workoutStartMs")] = chosen->startMs;
    result[QStringLiteral("workoutName")] = chosen->name;
    result[QStringLiteral("workoutType")] = chosen->type;
    result[QStringLiteral("durationSec")] = chosen->durationSec;
    result[QStringLiteral("aerobic")] = round1(effect.aerobic);
    result[QStringLiteral("anaerobic")] = round1(effect.anaerobic);
    result[QStringLiteral("aerobicLabel")] = effect.aerobicLabel;
    result[QStringLiteral("anaerobicLabel")] = effect.anaerobicLabel;
    result[QStringLiteral("trimp")] = sessionTrimp;
    result[QStringLiteral("minutesAbove85")] = minutesAbove85;
    result[QStringLiteral("minutesAbove90")] = minutesAbove90;
    const qint64 endMs = chosen->startMs + static_cast<qint64>(chosen->durationSec * 1000.0);
    result[QStringLiteral("ageHours")] = static_cast<double>(nowMs - endMs) / 3600000.0;
    return result;
}

QVariantMap enduranceDetail(const QVector<WorkoutRec> &workouts, const Profile &profile,
                            qint64 nowMs, int utcOffsetSec)
{
    QVariantMap result;
    result[QStringLiteral("v")] = 1;

    const WorkoutRec *course = nullptr;
    for (const WorkoutRec &w : workouts) {
        if (!hikeQualifies(w))
            continue;
        if (!course || w.startMs > course->startMs)
            course = &w;
    }
    if (!course) {
        result[QStringLiteral("available")] = false;
        result[QStringLiteral("reason")] = QStringLiteral("no-hike");
        return result;
    }

    const double restHr = effectiveRestHr(profile);
    const double maxHr = effectiveMaxHr(profile);
    const Vo2Basis current = currentVo2(workouts, restHr, maxHr, nowMs);
    if (!current.available) {
        result[QStringLiteral("available")] = false;
        result[QStringLiteral("reason")] = QStringLiteral("no-vo2");
        return result;
    }
    result[QStringLiteral("available")] = true;

    const GlanceMetrics::HikeInput hikeInput{course->distanceM, course->ascentM, course->ascentM};
    const double predictedSec = GlanceMetrics::hikeTimeSec(hikeInput, current.value);
    const double previousSec = course->durationSec;

    QVariantMap courseMap;
    courseMap[QStringLiteral("t")] = course->startMs;
    courseMap[QStringLiteral("name")] = course->name;
    courseMap[QStringLiteral("distanceM")] = course->distanceM;
    courseMap[QStringLiteral("ascentM")] = course->ascentM;
    result[QStringLiteral("course")] = courseMap;
    result[QStringLiteral("predictedSec")] = predictedSec;
    result[QStringLiteral("previousSec")] = previousSec;
    result[QStringLiteral("deltaSec")] = predictedSec - previousSec;
    result[QStringLiteral("vo2")] = round1(current.value);
    result[QStringLiteral("hikes")] = buildHikes(workouts, restHr, maxHr, current.value);
    return result;
}

} // namespace GlanceInsights
