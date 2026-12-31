/*
 * Copyright (C) 2026 BolideOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "glancedaily.h"
#include "glancemetrics.h"

#include <QVariant>
#include <algorithm>
#include <cmath>
#include <limits>

namespace GlanceDaily {

namespace {

using GlanceInsights::Profile;
using GlanceInsights::WorkoutRec;

/* ──────────────────────────── small numeric helpers ─────────────────────── */

inline double clampD(double v, double lo, double hi)
{
    return (v < lo) ? lo : (v > hi) ? hi : v;
}

inline int roundInt(double v)
{
    return static_cast<int>(std::lround(v));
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
 * Local-day/hour bucketing: a fixed signed utcOffsetSec is added before
 * flooring to a day/hour index, with no DST/timezone-database lookups of
 * any kind (see the namespace-level comment in glancedaily.h).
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

qint64 localHourIndex(qint64 ms, int utcOffsetSec)
{
    const qint64 sec = floorDiv(ms, 1000);
    return floorDiv(sec + static_cast<qint64>(utcOffsetSec), 3600);
}

qint64 localHourStartMs(qint64 hourIndex, int utcOffsetSec)
{
    return (hourIndex * 3600 - static_cast<qint64>(utcOffsetSec)) * 1000;
}

/** Local minutes-since-midnight (0..1439) of `ms`. */
double localMinuteOfDay(qint64 ms, int utcOffsetSec)
{
    const qint64 sec = floorDiv(ms, 1000) + static_cast<qint64>(utcOffsetSec);
    const qint64 daySec = sec - floorDiv(sec, 86400) * 86400; // sec mod 86400, in [0,86400)
    return daySec / 60.0;
}

/** Monday=0 .. Sunday=6 weekday number of a local day index (ISO-8601 week
 * start); day index 0 (1970-01-01 UTC) was a Thursday, hence the +3. */
qint64 isoWeekday(qint64 dayIndex)
{
    qint64 w = (dayIndex + 3) % 7;
    if (w < 0)
        w += 7;
    return w;
}

/** The local day index of the Monday 00:00 starting the week containing
 * `dayIndex`. */
qint64 mondayOfWeek(qint64 dayIndex)
{
    return dayIndex - isoWeekday(dayIndex);
}

/* ──────────────────────────── profile defaults ───────────────────────────── */
/* Same documented population defaults used throughout this library: a
 * brand-new profile with nothing filled in still produces a usable (if
 * generic) estimate rather than a degenerate zero. */

double effectiveWeightKg(const Profile &p)
{
    return p.weightKg > 0.0 ? p.weightKg : 70.0;
}

double effectiveHeightCm(const Profile &p)
{
    return p.heightCm > 0.0 ? p.heightCm : 175.0;
}

double effectiveAgeYears(const Profile &p)
{
    return p.ageYears > 0.0 ? p.ageYears : 35.0;
}

/* ───────────────────────────── workout classification ───────────────────── */

bool isWalkRunOrHike(const QString &type)
{
    return GlanceInsights::isWalk(type) || GlanceInsights::isRun(type)
        || GlanceInsights::isHike(type);
}

/* ──────────────────────────────── bucket cleaning ────────────────────────── */

/** Drops buckets with count <= 0 or a start time after `nowMs` (a bucket
 * that starts in the future cannot be real aggregate data). */
QVector<Bucket> validBuckets(const QVector<Bucket> &buckets, qint64 nowMs)
{
    QVector<Bucket> out;
    out.reserve(buckets.size());
    for (const Bucket &b : buckets) {
        if (b.count > 0 && b.tMs <= nowMs)
            out.append(b);
    }
    return out;
}

/* ════════════════════════════ steps helpers ═════════════════════════════ */

struct DaySteps {
    double steps = 0;
    bool hasData = false;
};

/** Per-day step sums for the 7 local days ending today (index 6 = today,
 * index 0 = today-6); buckets outside that window are ignored. */
QVector<DaySteps> buildDaySteps(const QVector<Bucket> &buckets, qint64 todayIdx, int utcOffsetSec)
{
    QVector<DaySteps> days(7);
    for (const Bucket &b : buckets) {
        const qint64 idx = localDayIndex(b.tMs, utcOffsetSec);
        const qint64 offset = todayIdx - idx;
        if (offset < 0 || offset > 6)
            continue;
        DaySteps &d = days[static_cast<int>(6 - offset)];
        d.steps += b.avg * b.count;
        d.hasData = true;
    }
    return days;
}

/* ════════════════════════════ public API ════════════════════════════════ */

} // namespace

QVector<SleepNight> nightsFromVariants(const QVariantList &history)
{
    QVector<SleepNight> out;
    out.reserve(history.size());

    for (const QVariant &entry : history) {
        const QVariantMap m = entry.toMap();

        SleepNight n;
        const double startSec = m.value(QStringLiteral("start_time")).toDouble();
        n.startMs = static_cast<qint64>(startSec * 1000.0);
        if (n.startMs <= 0)
            continue;

        const bool hasEnd = m.contains(QStringLiteral("end_time"));
        n.endMs = hasEnd ? static_cast<qint64>(m.value(QStringLiteral("end_time")).toDouble() * 1000.0)
                         : 0;

        n.totalMin = m.value(QStringLiteral("duration_minutes")).toDouble();
        n.deepMin = m.value(QStringLiteral("deep_minutes")).toDouble();
        n.lightMin = m.value(QStringLiteral("light_minutes")).toDouble();
        n.remMin = m.value(QStringLiteral("rem_minutes")).toDouble();
        n.awakeMin = m.value(QStringLiteral("awake_minutes")).toDouble();

        const QVariantList timeline = m.value(QStringLiteral("stage_timeline")).toList();
        if (!timeline.isEmpty()) {
            struct Epoch {
                qint64 tMs;
                int stage;
            };
            QVector<Epoch> epochs;
            epochs.reserve(timeline.size());
            for (const QVariant &e : timeline) {
                const QVariantMap em = e.toMap();
                if (!em.contains(QStringLiteral("timestamp")) || !em.contains(QStringLiteral("stage")))
                    continue;
                const int stage = em.value(QStringLiteral("stage")).toInt();
                if (stage < 0 || stage > 3)
                    continue;
                epochs.append({em.value(QStringLiteral("timestamp")).toLongLong(), stage});
            }
            std::sort(epochs.begin(), epochs.end(),
                      [](const Epoch &a, const Epoch &b) { return a.tMs < b.tMs; });

            static const char *kStageNames[4] = {"awake", "light", "deep", "rem"};
            static const qint64 kEpochMs = 30000; // SleepTracker::EPOCH_DURATION_MS

            int i = 0;
            while (i < epochs.size()) {
                int j = i + 1;
                while (j < epochs.size() && epochs.at(j).stage == epochs.at(i).stage)
                    ++j;
                Segment seg;
                seg.startMs = epochs.at(i).tMs;
                seg.stage = QString::fromLatin1(kStageNames[epochs.at(i).stage]);
                if (j < epochs.size()) {
                    seg.endMs = epochs.at(j).tMs;
                } else if (hasEnd && n.endMs > seg.startMs) {
                    seg.endMs = n.endMs;
                } else {
                    seg.endMs = epochs.at(i).tMs + kEpochMs;
                }
                n.timeline.append(seg);
                i = j;
            }
        }

        out.append(n);
    }

    std::sort(out.begin(), out.end(),
              [](const SleepNight &a, const SleepNight &b) { return a.startMs > b.startMs; });
    return out;
}

QVariantMap stepsDetail(const QVector<Bucket> &stepBuckets, const QVector<WorkoutRec> &workouts,
                        const Profile &profile, const Settings &settings, qint64 nowMs,
                        int utcOffsetSec)
{
    QVariantMap result;
    result[QStringLiteral("v")] = 1;
    result[QStringLiteral("available")] = true;

    const QVector<Bucket> buckets = validBuckets(stepBuckets, nowMs);
    const qint64 todayIdx = localDayIndex(nowMs, utcOffsetSec);
    const QVector<DaySteps> days = buildDaySteps(buckets, todayIdx, utcOffsetSec);

    const int todaySteps = roundInt(days.at(6).steps);

    // ── goal ──
    int goal = 7500;
    QString goalSource = QStringLiteral("default");
    if (settings.stepGoal > 0) {
        goal = settings.stepGoal;
        goalSource = QStringLiteral("user");
    } else {
        int priorCount = 0;
        double priorSum = 0;
        for (int i = 0; i < 6; ++i) {
            if (days.at(i).hasData) {
                ++priorCount;
                priorSum += days.at(i).steps;
            }
        }
        if (priorCount >= 3) {
            const double mean = priorSum / priorCount;
            const double rounded10 = std::round((1.10 * mean) / 10.0) * 10.0;
            goal = roundInt(clampD(rounded10, 5000.0, 15000.0));
            goalSource = QStringLiteral("adaptive");
        }
    }
    const double progress = clampD(static_cast<double>(todaySteps) / goal, 0.0, 1.0);

    // ── today ──
    QVariantMap today;
    today[QStringLiteral("steps")] = todaySteps;
    today[QStringLiteral("goal")] = goal;
    today[QStringLiteral("goalSource")] = goalSource;
    today[QStringLiteral("progress")] = progress;
    {
        bool anyToday = false;
        qint64 updatedMs = 0;
        for (const Bucket &b : buckets) {
            if (localDayIndex(b.tMs, utcOffsetSec) != todayIdx)
                continue;
            if (!anyToday || b.tMs > updatedMs) {
                updatedMs = b.tMs;
                anyToday = true;
            }
        }
        if (anyToday)
            today[QStringLiteral("updatedMs")] = updatedMs;
    }
    result[QStringLiteral("today")] = today;

    // ── last12h ──
    {
        const qint64 curHour = localHourIndex(nowMs, utcOffsetSec);
        QVariantList last12h;
        last12h.reserve(12);
        for (int back = 11; back >= 0; --back) {
            const qint64 hourIdx = curHour - back;
            const qint64 hourStartMs = localHourStartMs(hourIdx, utcOffsetSec);
            const qint64 hourEndMs = hourStartMs + 3600000;

            double hourSteps = 0;
            bool hourHasData = false;
            for (const Bucket &b : buckets) {
                if (b.tMs >= hourStartMs && b.tMs < hourEndMs) {
                    hourSteps += b.avg * b.count;
                    hourHasData = true;
                }
            }

            QVariantMap entry;
            entry[QStringLiteral("t")] = hourStartMs;
            if (hourHasData) {
                entry[QStringLiteral("steps")] = roundInt(hourSteps);

                const qint64 hourDayIdx = localDayIndex(hourStartMs, utcOffsetSec);
                const qint64 dayStartMs = localDayStartMs(hourDayIdx, utcOffsetSec);
                double cumulative = 0;
                for (const Bucket &b : buckets) {
                    if (b.tMs >= dayStartMs && b.tMs < hourEndMs)
                        cumulative += b.avg * b.count;
                }
                int total = roundInt(cumulative);
                total = std::min(total, todaySteps); // defensive safety clamp
                entry[QStringLiteral("total")] = total;
            }
            last12h.append(entry);
        }
        result[QStringLiteral("last12h")] = last12h;
    }

    // ── week / weekAvgSteps ──
    {
        QVariantList week;
        week.reserve(7);
        int sumForAvg = 0;
        int countForAvg = 0;
        for (int pos = 0; pos < 7; ++pos) {
            const qint64 dayIdx = todayIdx - 6 + pos;
            const int steps = roundInt(days.at(pos).steps);
            QVariantMap entry;
            entry[QStringLiteral("t")] = localDayStartMs(dayIdx, utcOffsetSec);
            entry[QStringLiteral("steps")] = steps;
            entry[QStringLiteral("goal")] = goal;
            entry[QStringLiteral("goalMet")] = steps >= goal;
            week.append(entry);
            if (days.at(pos).hasData) {
                sumForAvg += steps;
                ++countForAvg;
            }
        }
        result[QStringLiteral("week")] = week;
        result[QStringLiteral("weekAvgSteps")] = countForAvg > 0 ? sumForAvg / countForAvg : 0;
    }

    // ── distanceWeek / weekAvgDistanceM / stride ──
    {
        const double strideM = GlanceMetrics::strideLengthM(effectiveHeightCm(profile));
        QVariantList distanceWeek;
        distanceWeek.reserve(7);
        double sumMeters = 0;
        for (int pos = 0; pos < 7; ++pos) {
            const qint64 dayIdx = todayIdx - 6 + pos;
            double workoutDistance = 0;
            for (const WorkoutRec &w : workouts) {
                if (w.startMs > nowMs)
                    continue;
                if (localDayIndex(w.startMs, utcOffsetSec) != dayIdx)
                    continue;
                if (isWalkRunOrHike(w.type))
                    workoutDistance += w.distanceM;
            }
            const double daySteps = days.at(pos).steps;
            const double gpsSteps = strideM > 0.0 ? workoutDistance / strideM : 0.0;
            const double strideComponent = (daySteps - std::min(daySteps, gpsSteps)) * strideM;
            const double meters = strideComponent + workoutDistance;

            QString source;
            if (workoutDistance > 0.0 && strideComponent <= 0.0)
                source = QStringLiteral("gps");
            else if (workoutDistance > 0.0 && strideComponent > 0.0)
                source = QStringLiteral("mixed");
            else
                source = QStringLiteral("stride");

            QVariantMap entry;
            entry[QStringLiteral("t")] = localDayStartMs(dayIdx, utcOffsetSec);
            entry[QStringLiteral("meters")] = meters;
            entry[QStringLiteral("source")] = source;
            distanceWeek.append(entry);
            sumMeters += meters;
        }
        result[QStringLiteral("distanceWeek")] = distanceWeek;
        result[QStringLiteral("weekAvgDistanceM")] = sumMeters / 7.0;
        result[QStringLiteral("strideM")] = strideM;
        result[QStringLiteral("strideSource")] = QStringLiteral("height");
    }

    QVariantMap glance;
    glance[QStringLiteral("value")] = QString::number(todaySteps);
    glance[QStringLiteral("goal")] = goal;
    glance[QStringLiteral("progress")] = progress;
    result[QStringLiteral("glance")] = glance;

    return result;
}

QVariantMap heartRateDetail(const QVector<Bucket> &hrBuckets, const Profile &profile, qint64 nowMs,
                            int utcOffsetSec)
{
    Q_UNUSED(profile);

    QVariantMap result;
    result[QStringLiteral("v")] = 1;

    const QVector<Bucket> buckets = validBuckets(hrBuckets, nowMs);
    if (buckets.isEmpty()) {
        result[QStringLiteral("available")] = false;
        result[QStringLiteral("reason")] = QStringLiteral("no-data");
        return result;
    }
    result[QStringLiteral("available")] = true;

    // ── last ──
    const Bucket *newest = &buckets.first();
    for (const Bucket &b : buckets) {
        if (b.tMs > newest->tMs)
            newest = &b;
    }
    QVariantMap last;
    last[QStringLiteral("bpm")] = roundInt(newest->avg);
    last[QStringLiteral("tMs")] = newest->tMs;
    last[QStringLiteral("ageMin")] = roundInt(static_cast<double>(nowMs - newest->tMs) / 60000.0);
    result[QStringLiteral("last")] = last;

    // ── last12h / min12 / max12 / min24 / max24 ──
    {
        const qint64 win12 = nowMs - 12LL * 3600000LL;
        const qint64 win24 = nowMs - 24LL * 3600000LL;

        QVector<Bucket> in12;
        double min12 = 0, max12 = 0, min24 = 0, max24 = 0;
        bool any12 = false, any24 = false;
        for (const Bucket &b : buckets) {
            if (b.tMs >= win24 && b.tMs <= nowMs) {
                if (!any24) {
                    min24 = b.min;
                    max24 = b.max;
                } else {
                    min24 = std::min(min24, b.min);
                    max24 = std::max(max24, b.max);
                }
                any24 = true;
            }
            if (b.tMs >= win12 && b.tMs <= nowMs) {
                in12.append(b);
                if (!any12) {
                    min12 = b.min;
                    max12 = b.max;
                } else {
                    min12 = std::min(min12, b.min);
                    max12 = std::max(max12, b.max);
                }
                any12 = true;
            }
        }
        std::sort(in12.begin(), in12.end(),
                  [](const Bucket &a, const Bucket &b) { return a.tMs < b.tMs; });

        QVariantList last12h;
        last12h.reserve(in12.size());
        for (const Bucket &b : in12) {
            QVariantMap entry;
            entry[QStringLiteral("t")] = b.tMs;
            entry[QStringLiteral("avg")] = roundInt(b.avg);
            entry[QStringLiteral("min")] = roundInt(b.min);
            entry[QStringLiteral("max")] = roundInt(b.max);
            last12h.append(entry);
        }
        result[QStringLiteral("last12h")] = last12h;

        if (any12) {
            result[QStringLiteral("min12")] = roundInt(min12);
            result[QStringLiteral("max12")] = roundInt(max12);
        }
        if (any24) {
            result[QStringLiteral("min24")] = roundInt(min24);
            result[QStringLiteral("max24")] = roundInt(max24);
        }
    }

    // ── week (min/max/avg/resting per day) ──
    const qint64 todayIdx = localDayIndex(nowMs, utcOffsetSec);
    double restingSum = 0;
    int restingCount = 0;
    {
        QVariantList week;
        week.reserve(7);
        for (int pos = 0; pos < 7; ++pos) {
            const qint64 dayIdx = todayIdx - 6 + pos;
            QVector<Bucket> dayBuckets;
            for (const Bucket &b : buckets) {
                if (localDayIndex(b.tMs, utcOffsetSec) == dayIdx)
                    dayBuckets.append(b);
            }

            QVariantMap entry;
            entry[QStringLiteral("t")] = localDayStartMs(dayIdx, utcOffsetSec);
            if (!dayBuckets.isEmpty()) {
                double dMin = dayBuckets.first().min;
                double dMax = dayBuckets.first().max;
                double weightedSum = 0;
                int weightSum = 0;
                for (const Bucket &b : dayBuckets) {
                    dMin = std::min(dMin, b.min);
                    dMax = std::max(dMax, b.max);
                    weightedSum += b.avg * b.count;
                    weightSum += b.count;
                }
                entry[QStringLiteral("min")] = roundInt(dMin);
                entry[QStringLiteral("max")] = roundInt(dMax);
                entry[QStringLiteral("avg")] = roundInt(weightedSum / weightSum);

                // Resting: lowest 4h rolling (count-weighted) average,
                // requiring >= 3 data-bearing buckets in the window.
                bool haveResting = false;
                double resting = 0;
                for (const Bucket &anchor : dayBuckets) {
                    const qint64 winStart = anchor.tMs;
                    const qint64 winEnd = winStart + 4LL * 3600000LL;
                    double ws = 0;
                    int wc = 0;
                    int bucketsInWindow = 0;
                    for (const Bucket &b : dayBuckets) {
                        if (b.tMs >= winStart && b.tMs < winEnd) {
                            ws += b.avg * b.count;
                            wc += b.count;
                            ++bucketsInWindow;
                        }
                    }
                    if (bucketsInWindow >= 3 && wc > 0) {
                        const double avgInWindow = ws / wc;
                        if (!haveResting || avgInWindow < resting) {
                            resting = avgInWindow;
                            haveResting = true;
                        }
                    }
                }
                if (haveResting) {
                    const int restingClamped = roundInt(clampD(resting, 30.0, 100.0));
                    entry[QStringLiteral("resting")] = restingClamped;
                    restingSum += restingClamped;
                    ++restingCount;
                }
            }
            week.append(entry);
        }
        result[QStringLiteral("week")] = week;
    }
    if (restingCount > 0)
        result[QStringLiteral("restingAvg7")] = roundInt(restingSum / restingCount);

    // ── glance (sparkline: last 12h as 24 half-hour slots) ──
    {
        QVariantList sparkline;
        sparkline.reserve(24);
        int sparkMin = 0, sparkMax = 0;
        bool anySpark = false;
        const qint64 sliceStart = nowMs - 12LL * 3600000LL;
        for (int slot = 0; slot < 24; ++slot) {
            const qint64 segStart = sliceStart + static_cast<qint64>(slot) * 1800000LL;
            const qint64 segEnd = segStart + 1800000LL;
            double ws = 0;
            int wc = 0;
            for (const Bucket &b : buckets) {
                if (b.tMs >= segStart && b.tMs < segEnd) {
                    ws += b.avg * b.count;
                    wc += b.count;
                }
            }
            const int value = wc > 0 ? roundInt(ws / wc) : 0;
            sparkline.append(value);
            if (value > 0) {
                if (!anySpark) {
                    sparkMin = value;
                    sparkMax = value;
                } else {
                    sparkMin = std::min(sparkMin, value);
                    sparkMax = std::max(sparkMax, value);
                }
                anySpark = true;
            }
        }
        QVariantMap glance;
        glance[QStringLiteral("value")] = QString::number(roundInt(newest->avg));
        glance[QStringLiteral("unit")] = QStringLiteral("bpm");
        glance[QStringLiteral("sparkline")] = sparkline;
        if (anySpark) {
            glance[QStringLiteral("sparkMin")] = sparkMin;
            glance[QStringLiteral("sparkMax")] = sparkMax;
        }
        result[QStringLiteral("glance")] = glance;
    }

    return result;
}

QVariantMap sleepDetail(const QVector<SleepNight> &nightsNewestFirst, const Profile &profile,
                        qint64 nowMs, int utcOffsetSec)
{
    Q_UNUSED(profile);
    Q_UNUSED(nowMs);

    QVariantMap result;
    result[QStringLiteral("v")] = 1;

    QVector<SleepNight> nights = nightsNewestFirst;
    std::sort(nights.begin(), nights.end(),
              [](const SleepNight &a, const SleepNight &b) { return a.startMs > b.startMs; });

    if (nights.isEmpty() || nights.first().totalMin <= 0.0) {
        result[QStringLiteral("available")] = false;
        result[QStringLiteral("reason")] = QStringLiteral("no-data");
        return result;
    }
    result[QStringLiteral("available")] = true;

    const SleepNight &newest = nights.first();

    // ── inBedMin ──
    const double elapsedMin = static_cast<double>(newest.endMs - newest.startMs) / 60000.0;
    const double inBedMin =
        (elapsedMin >= newest.totalMin) ? elapsedMin : (newest.totalMin + newest.awakeMin);

    // ── bedtimeDeviationMin: needs >= 3 *other* nights ──
    double bedtimeDeviationMin = -1.0;
    if (nights.size() >= 4) {
        double sx = 0, sy = 0;
        static const double kTwoPi = 6.283185307179586476925286766559;
        for (int i = 1; i < nights.size(); ++i) {
            const double minuteOfDay = localMinuteOfDay(nights.at(i).startMs, utcOffsetSec);
            const double angle = minuteOfDay / 1440.0 * kTwoPi;
            sx += std::cos(angle);
            sy += std::sin(angle);
        }
        const int n = nights.size() - 1;
        const double meanAngle = std::atan2(sy / n, sx / n);
        double meanMinute = meanAngle / kTwoPi * 1440.0;
        if (meanMinute < 0.0)
            meanMinute += 1440.0;

        const double thisMinute = localMinuteOfDay(newest.startMs, utcOffsetSec);
        double diff = std::fabs(thisMinute - meanMinute);
        diff = std::fmod(diff, 1440.0);
        bedtimeDeviationMin = std::min(diff, 1440.0 - diff);
    }

    GlanceMetrics::SleepInput input;
    input.totalMin = newest.totalMin;
    input.inBedMin = inBedMin;
    input.deepMin = newest.deepMin;
    input.remMin = newest.remMin;
    input.lightMin = newest.lightMin;
    input.awakeMin = newest.awakeMin;
    input.needMin = 480;
    input.bedtimeDeviationMin = bedtimeDeviationMin;
    const GlanceMetrics::SleepScore score = GlanceMetrics::sleepScore(input);

    QString restfulness, restfulnessLabel;
    if (newest.awakeMin <= 20.0) {
        restfulness = QStringLiteral("calm");
        restfulnessLabel = QStringLiteral("Calm Sleep");
    } else if (newest.awakeMin <= 45.0) {
        restfulness = QStringLiteral("fair");
        restfulnessLabel = QStringLiteral("Some Restlessness");
    } else {
        restfulness = QStringLiteral("restless");
        restfulnessLabel = QStringLiteral("Restless Sleep");
    }

    QVariantMap night;
    night[QStringLiteral("startMs")] = newest.startMs;
    night[QStringLiteral("endMs")] = newest.endMs;
    night[QStringLiteral("totalMin")] = newest.totalMin;
    night[QStringLiteral("inBedMin")] = inBedMin;
    night[QStringLiteral("deepMin")] = newest.deepMin;
    night[QStringLiteral("lightMin")] = newest.lightMin;
    night[QStringLiteral("remMin")] = newest.remMin;
    night[QStringLiteral("awakeMin")] = newest.awakeMin;
    night[QStringLiteral("score")] = score.score;
    night[QStringLiteral("scoreId")] = score.id;
    night[QStringLiteral("scoreLabel")] = score.label;
    night[QStringLiteral("restfulness")] = restfulness;
    night[QStringLiteral("restfulnessLabel")] = restfulnessLabel;
    result[QStringLiteral("night")] = night;

    QVariantList components;
    for (const GlanceMetrics::SleepComponent &c : score.components) {
        QVariantMap cm;
        cm[QStringLiteral("id")] = c.id;
        cm[QStringLiteral("weight")] = c.weight;
        cm[QStringLiteral("value")] = c.value;
        cm[QStringLiteral("available")] = c.available;
        components.append(cm);
    }
    result[QStringLiteral("components")] = components;

    QVariantList timeline;
    for (const Segment &s : newest.timeline) {
        QVariantMap sm;
        sm[QStringLiteral("startMs")] = s.startMs;
        sm[QStringLiteral("endMs")] = s.endMs;
        sm[QStringLiteral("stage")] = s.stage;
        timeline.append(sm);
    }
    result[QStringLiteral("timeline")] = timeline;
    result[QStringLiteral("hasTimeline")] = !timeline.isEmpty();

    // ── averages over up to the 7 most recent nights with totalMin > 0 ──
    {
        const int n = std::min(7, nights.size());
        int count = 0;
        double sumTotal = 0, sumDeep = 0, sumLight = 0, sumRem = 0, sumAwake = 0;
        for (int i = 0; i < n; ++i) {
            const SleepNight &night2 = nights.at(i);
            if (night2.totalMin <= 0.0)
                continue;
            ++count;
            sumTotal += night2.totalMin;
            sumDeep += night2.deepMin;
            sumLight += night2.lightMin;
            sumRem += night2.remMin;
            sumAwake += night2.awakeMin;
        }
        QVariantMap averages;
        averages[QStringLiteral("nights")] = count;
        averages[QStringLiteral("totalMin")] = count > 0 ? roundInt(sumTotal / count) : 0;
        averages[QStringLiteral("deepMin")] = count > 0 ? roundInt(sumDeep / count) : 0;
        averages[QStringLiteral("lightMin")] = count > 0 ? roundInt(sumLight / count) : 0;
        averages[QStringLiteral("remMin")] = count > 0 ? roundInt(sumRem / count) : 0;
        averages[QStringLiteral("awakeMin")] = count > 0 ? roundInt(sumAwake / count) : 0;
        result[QStringLiteral("averages")] = averages;
    }

    QVariantMap glance;
    glance[QStringLiteral("score")] = score.score;
    glance[QStringLiteral("durationMinutes")] = roundInt(newest.totalMin);
    result[QStringLiteral("glance")] = glance;

    return result;
}

QVariantMap caloriesDetail(const QVector<Bucket> &stepBuckets, const QVector<WorkoutRec> &workouts,
                           const Profile &profile, const Settings &settings, qint64 nowMs,
                           int utcOffsetSec)
{
    QVariantMap result;
    result[QStringLiteral("v")] = 1;
    result[QStringLiteral("available")] = true;

    const double weightKg = effectiveWeightKg(profile);
    const double heightCm = effectiveHeightCm(profile);
    const double ageYears = effectiveAgeYears(profile);
    const bool assumedProfile = profile.weightKg <= 0.0 && profile.heightCm <= 0.0
        && profile.ageYears <= 0.0;
    result[QStringLiteral("assumedProfile")] = assumedProfile;

    QString bmrFormula;
    double bmr;
    if (settings.bodyFatPct > 0.0 && settings.bodyFatPct < 100.0) {
        bmr = GlanceMetrics::bmrKatchMcArdle(weightKg, settings.bodyFatPct);
        bmrFormula = QStringLiteral("katch-mcardle");
    } else {
        bmr = GlanceMetrics::bmrMifflinStJeor(weightKg, heightCm, ageYears, profile.male);
        bmrFormula = QStringLiteral("mifflin-st-jeor");
    }

    const QVector<Bucket> buckets = validBuckets(stepBuckets, nowMs);
    const qint64 todayIdx = localDayIndex(nowMs, utcOffsetSec);
    const QVector<DaySteps> days = buildDaySteps(buckets, todayIdx, utcOffsetSec);
    const double strideM = GlanceMetrics::strideLengthM(heightCm);

    QVector<double> dailyActive(7, 0.0);
    for (int pos = 0; pos < 7; ++pos) {
        const qint64 dayIdx = todayIdx - 6 + pos;
        double activeFromWorkouts = 0;
        double workoutStepDistance = 0;
        for (const WorkoutRec &w : workouts) {
            if (w.durationSec <= 0.0 || w.startMs > nowMs + 60000)
                continue;
            if (localDayIndex(w.startMs, utcOffsetSec) != dayIdx)
                continue;

            double thisActive = 0;
            if (w.calories > 0.0) {
                thisActive = w.calories;
            } else if (GlanceInsights::isWalk(w.type) || GlanceInsights::isHike(w.type)) {
                thisActive = GlanceMetrics::walkingActiveKcal(w.distanceM / 1000.0, weightKg);
            } else if (w.avgHr > 0.0) {
                thisActive = GlanceMetrics::keytelKcal(w.avgHr, w.durationSec / 60.0, weightKg,
                                                        ageYears, profile.male);
            }
            activeFromWorkouts += thisActive;

            if (isWalkRunOrHike(w.type))
                workoutStepDistance += w.distanceM;
        }

        const double daySteps = days.at(pos).steps;
        const double workoutStepsEquivalent = strideM > 0.0 ? workoutStepDistance / strideM : 0.0;
        const double nonWorkoutSteps = std::max(0.0, daySteps - workoutStepsEquivalent);
        const double nonWorkoutKm = nonWorkoutSteps * strideM / 1000.0;
        const double activeFromSteps = GlanceMetrics::walkingActiveKcal(nonWorkoutKm, weightKg);

        dailyActive[pos] = activeFromWorkouts + activeFromSteps;
    }

    double typicalActiveKcal = -1.0;
    {
        int count = 0;
        double sum = 0;
        for (int pos = 0; pos < 6; ++pos) {
            if (dailyActive.at(pos) > 0.0) {
                ++count;
                sum += dailyActive.at(pos);
            }
        }
        if (count > 0)
            typicalActiveKcal = sum / count;
    }

    const qint64 todayStartMs = localDayStartMs(todayIdx, utcOffsetSec);
    const double secondsSinceMidnight = static_cast<double>(nowMs - todayStartMs) / 1000.0;
    const GlanceMetrics::DayEnergy de =
        GlanceMetrics::dayEnergy(bmr, secondsSinceMidnight, dailyActive.at(6), typicalActiveKcal);

    QVariantMap today;
    today[QStringLiteral("total")] = roundInt(de.total);
    today[QStringLiteral("rest")] = roundInt(de.rest);
    today[QStringLiteral("active")] = roundInt(de.active);
    today[QStringLiteral("projectedTotal")] = roundInt(de.projectedTotal);
    today[QStringLiteral("projectedActive")] = roundInt(de.projectedActive);
    today[QStringLiteral("bmr")] = roundInt(bmr);
    today[QStringLiteral("bmrFormula")] = bmrFormula;
    result[QStringLiteral("today")] = today;

    QVariantList week;
    week.reserve(7);
    int sumForAvg = 0;
    int countForAvg = 0;
    for (int pos = 0; pos < 7; ++pos) {
        const qint64 dayIdx = todayIdx - 6 + pos;
        const int active = roundInt(dailyActive.at(pos));
        QVariantMap entry;
        entry[QStringLiteral("t")] = localDayStartMs(dayIdx, utcOffsetSec);
        entry[QStringLiteral("active")] = active;
        week.append(entry);
        if (dailyActive.at(pos) > 0.0) {
            sumForAvg += active;
            ++countForAvg;
        }
    }
    result[QStringLiteral("week")] = week;
    result[QStringLiteral("weekAvgActive")] = countForAvg > 0 ? sumForAvg / countForAvg : 0;
    if (typicalActiveKcal >= 0.0)
        result[QStringLiteral("typicalActive")] = roundInt(typicalActiveKcal);

    QVariantMap glance;
    glance[QStringLiteral("value")] = QString::number(roundInt(de.total));
    glance[QStringLiteral("progress")] =
        de.projectedTotal > 0.0 ? clampD(de.total / de.projectedTotal, 0.0, 1.0) : 0.0;
    glance[QStringLiteral("projected")] = roundInt(de.projectedTotal);
    result[QStringLiteral("glance")] = glance;

    return result;
}

QVariantMap lastActivityDetail(const QVector<WorkoutRec> &workouts, const Profile &profile,
                               qint64 nowMs, int utcOffsetSec)
{
    Q_UNUSED(profile);

    QVariantMap result;
    result[QStringLiteral("v")] = 1;

    const WorkoutRec *newest = nullptr;
    for (const WorkoutRec &w : workouts) {
        if (w.durationSec <= 0.0 || w.startMs > nowMs + 60000)
            continue;
        if (!newest || w.startMs > newest->startMs)
            newest = &w;
    }
    if (!newest) {
        result[QStringLiteral("available")] = false;
        result[QStringLiteral("reason")] = QStringLiteral("no-data");
        return result;
    }
    result[QStringLiteral("available")] = true;

    QVariantMap workout;
    workout[QStringLiteral("startMs")] = newest->startMs;
    workout[QStringLiteral("type")] = newest->type;
    workout[QStringLiteral("name")] = newest->name;
    workout[QStringLiteral("durationSec")] = roundInt(newest->durationSec);
    workout[QStringLiteral("distanceM")] = newest->distanceM;
    const int pace = (newest->distanceM > 0.0 && newest->durationSec > 0.0)
        ? roundInt(newest->durationSec / (newest->distanceM / 1000.0))
        : 0;
    workout[QStringLiteral("paceSecPerKm")] = pace;
    workout[QStringLiteral("avgHr")] = roundInt(newest->avgHr);
    workout[QStringLiteral("maxHr")] = roundInt(newest->maxHr);
    workout[QStringLiteral("calories")] = roundInt(newest->calories);
    workout[QStringLiteral("ascentM")] = roundInt(newest->ascentM);
    workout[QStringLiteral("sessionId")] = newest->sessionId;
    result[QStringLiteral("workout")] = workout;

    QVector<const WorkoutRec *> recent;
    for (const WorkoutRec &w : workouts) {
        if (w.durationSec > 0.0 && w.startMs <= nowMs + 60000)
            recent.append(&w);
    }
    std::sort(recent.begin(), recent.end(), [](const WorkoutRec *a, const WorkoutRec *b) {
        return a->startMs > b->startMs;
    });
    QVariantList history;
    for (int i = 0; i < recent.size() && i < 8; ++i) {
        QVariantMap entry;
        entry[QStringLiteral("startMs")] = recent[i]->startMs;
        entry[QStringLiteral("type")] = recent[i]->type;
        entry[QStringLiteral("name")] = recent[i]->name;
        entry[QStringLiteral("durationSec")] = roundInt(recent[i]->durationSec);
        entry[QStringLiteral("distanceM")] = recent[i]->distanceM;
        entry[QStringLiteral("avgHr")] = roundInt(recent[i]->avgHr);
        entry[QStringLiteral("sessionId")] = recent[i]->sessionId;
        history.append(entry);
    }
    result[QStringLiteral("history")] = history;

    const qint64 todayIdx = localDayIndex(nowMs, utcOffsetSec);
    const qint64 mondayIdx = mondayOfWeek(todayIdx);
    const qint64 weekStartMs = localDayStartMs(mondayIdx, utcOffsetSec);

    double weeklyDistance = 0;
    int weeklyCount = 0;
    for (const WorkoutRec &w : workouts) {
        if (w.durationSec <= 0.0)
            continue;
        if (w.type != newest->type)
            continue;
        if (w.startMs < weekStartMs || w.startMs > nowMs)
            continue;
        weeklyDistance += w.distanceM;
        ++weeklyCount;
    }
    QVariantMap weekly;
    weekly[QStringLiteral("distanceM")] = weeklyDistance;
    weekly[QStringLiteral("count")] = weeklyCount;
    result[QStringLiteral("weekly")] = weekly;

    QVariantMap glance;
    glance[QStringLiteral("valueLeft")] =
        QStringLiteral("%1 km").arg(newest->distanceM / 1000.0, 0, 'f', 2);
    glance[QStringLiteral("valueRight")] = GlanceMetrics::formatDuration(newest->durationSec);
    result[QStringLiteral("glance")] = glance;

    return result;
}

QVariantMap readinessDetail(const QVariantMap &training, const QVariantMap &sleep,
                            const QVariantMap &heartRate, qint64 nowMs)
{
    QVariantMap result;
    result[QStringLiteral("v")] = 1;
    result[QStringLiteral("available")] = false;

    const auto round1 = [](double x) { return std::round(x * 10.0) / 10.0; };

    const QVariantMap night = sleep.value(QStringLiteral("night")).toMap();
    const qint64 nightEndMs = night.value(QStringLiteral("endMs")).toLongLong();
    if (!sleep.value(QStringLiteral("available")).toBool() || nightEndMs <= 0
        || !night.contains(QStringLiteral("score"))) {
        result[QStringLiteral("reason")] = QStringLiteral("no-sleep");
        return result;
    }
    if (nowMs - nightEndMs > 36LL * 3600000LL) {
        result[QStringLiteral("reason")] = QStringLiteral("stale-sleep");
        return result;
    }

    GlanceMetrics::ReadinessInput in;
    in.sleepScore = night.value(QStringLiteral("score")).toDouble();
    in.hoursAwake = std::max(0.0, static_cast<double>(nowMs - nightEndMs) / 3600000.0);

    QVariantMap inputs;
    inputs[QStringLiteral("sleepScore")] = in.sleepScore;

    if (training.value(QStringLiteral("available")).toBool()) {
        const QVariantMap recovery = training.value(QStringLiteral("recovery")).toMap();
        if (recovery.value(QStringLiteral("lastSessionStartMs")).toLongLong() > 0
            && recovery.contains(QStringLiteral("hoursRemaining"))) {
            in.recoveryHoursRemaining =
                std::max(0.0, recovery.value(QStringLiteral("hoursRemaining")).toDouble());
            inputs[QStringLiteral("recoveryHours")] = round1(in.recoveryHoursRemaining);
        }
        const QVariantMap load = training.value(QStringLiteral("load")).toMap();
        if (load.value(QStringLiteral("chronic28")).toDouble() > 0.0) {
            in.acwr = std::max(0.0, load.value(QStringLiteral("acwr")).toDouble());
            inputs[QStringLiteral("acwr")] = std::round(in.acwr * 100.0) / 100.0;
        }
        const QVariantList last7 = load.value(QStringLiteral("last7")).toList();
        if (!last7.isEmpty()) {
            in.todayTrimp = std::max(
                0.0, last7.last().toMap().value(QStringLiteral("load")).toDouble());
        }
    }
    inputs[QStringLiteral("todayTrimp")] = round1(in.todayTrimp);
    inputs[QStringLiteral("hoursAwake")] = round1(in.hoursAwake);

    // Resting HR: today against the mean of the earlier days of the week.
    const QVariantList week = heartRate.value(QStringLiteral("week")).toList();
    if (heartRate.value(QStringLiteral("available")).toBool() && week.size() >= 3) {
        const QVariantMap today = week.last().toMap();
        double earlierSum = 0.0;
        int earlierCount = 0;
        for (int i = 0; i < week.size() - 1; ++i) {
            const QVariantMap day = week.at(i).toMap();
            if (day.contains(QStringLiteral("resting"))) {
                earlierSum += day.value(QStringLiteral("resting")).toDouble();
                ++earlierCount;
            }
        }
        if (today.contains(QStringLiteral("resting")) && earlierCount >= 2) {
            in.hasRestingHrDelta = true;
            in.restingHrDelta =
                today.value(QStringLiteral("resting")).toDouble() - earlierSum / earlierCount;
            inputs[QStringLiteral("restingDeltaBpm")] = round1(in.restingHrDelta);
        }
    }

    const GlanceMetrics::Readiness r = GlanceMetrics::readiness(in);
    if (r.id.isEmpty()) {
        result[QStringLiteral("reason")] = QStringLiteral("no-sleep");
        return result;
    }

    result[QStringLiteral("available")] = true;
    result[QStringLiteral("score")] = r.score;
    result[QStringLiteral("id")] = r.id;
    result[QStringLiteral("label")] = r.label;
    result[QStringLiteral("charge")] = round1(r.charge);
    QVariantMap drain;
    drain[QStringLiteral("training")] = round1(r.trainingDrain);
    drain[QStringLiteral("awake")] = round1(r.awakeDrain);
    result[QStringLiteral("drain")] = drain;
    QVariantList components;
    for (const GlanceMetrics::ReadinessComponent &c : r.components) {
        QVariantMap cm;
        cm[QStringLiteral("id")] = c.id;
        cm[QStringLiteral("weight")] = c.weight;
        cm[QStringLiteral("value")] = c.available ? std::round(c.value * 1000.0) / 1000.0 : 0.0;
        cm[QStringLiteral("available")] = c.available;
        components.append(cm);
    }
    result[QStringLiteral("components")] = components;
    result[QStringLiteral("inputs")] = inputs;
    result[QStringLiteral("nightEndMs")] = nightEndMs;
    result[QStringLiteral("updatedMs")] = nowMs;
    return result;
}

} // namespace GlanceDaily
