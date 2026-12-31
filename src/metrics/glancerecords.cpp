/*
 * Copyright (C) 2026 BolideOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "glancerecords.h"

#include "glancemetrics.h"

#include <QVariantList>

#include <cmath>

namespace GlanceRecords {

namespace {

QString reasonText(const QString &reason)
{
    if (reason == QLatin1String("no-hr"))
        return QStringLiteral("No heart rate");
    if (reason == QLatin1String("no-vo2"))
        return QStringLiteral("No VO2 estimate");
    if (reason == QLatin1String("no-hike"))
        return QStringLiteral("No hikes yet");
    if (reason == QLatin1String("no-sleep"))
        return QStringLiteral("No sleep yet");
    if (reason == QLatin1String("stale-sleep"))
        return QStringLiteral("No recent sleep");
    return QStringLiteral("No workouts yet");
}

// The shared "nothing to show" record: baseline missing, the reason as the
// third line, the detail attached so the detail screen can say why.
Record unavailable(const QVariantMap &detail)
{
    Record r;
    r.label = reasonText(detail.value(QStringLiteral("reason")).toString());
    r.extras[QStringLiteral("metric")] = -1.0;
    r.extras[QStringLiteral("hasBaseline")] = false;
    r.extras[QStringLiteral("reasonText")] = r.label;
    if (!detail.isEmpty())
        r.extras[QStringLiteral("detail")] = detail;
    return r;
}

bool usable(const QVariantMap &detail)
{
    return detail.value(QStringLiteral("available")).toBool();
}

QString oneDecimal(double v)
{
    return QString::number(v, 'f', 1);
}

} // namespace

QString deltaText(double deltaSec)
{
    const long total = std::lround(std::fabs(deltaSec));
    if (total < 30)
        return QStringLiteral("On par");
    const QString sign = deltaSec < 0 ? QStringLiteral("-") : QStringLiteral("+");
    const long minutes = (total + 30) / 60;
    if (minutes < 60)
        return QStringLiteral("%1%2 min").arg(sign).arg(minutes);
    return QStringLiteral("%1%2 h %3 min")
        .arg(sign).arg(minutes / 60).arg(minutes % 60, 2, 10, QLatin1Char('0'));
}

Record vo2max(const QVariantMap &detail)
{
    if (!usable(detail))
        return unavailable(detail);
    const QVariantMap vo2 = detail.value(QStringLiteral("vo2")).toMap();
    const double value = vo2.value(QStringLiteral("value")).toDouble();
    if (value <= 0)
        return unavailable(detail);

    Record r;
    r.value = QString::number(std::lround(value));
    r.unit = QStringLiteral("ml/kg/min");
    r.label = vo2.value(QStringLiteral("ratingLabel")).toString();
    r.progress = vo2.value(QStringLiteral("fraction")).toDouble();
    r.extras[QStringLiteral("metric")] = value;
    r.extras[QStringLiteral("hasBaseline")] = true;
    r.extras[QStringLiteral("bands")] = vo2.value(QStringLiteral("bands"));
    r.extras[QStringLiteral("updatedMs")] = vo2.value(QStringLiteral("updatedMs"));
    r.extras[QStringLiteral("detail")] = detail;

    const QVariantList races = detail.value(QStringLiteral("predictions"))
                                   .toMap().value(QStringLiteral("races")).toList();
    for (const QVariant &race : races) {
        const QVariantMap m = race.toMap();
        if (m.value(QStringLiteral("id")).toString() == QLatin1String("5k")) {
            const double sec = m.value(QStringLiteral("sec")).toDouble();
            if (sec > 0) {
                r.extras[QStringLiteral("predictionText")] =
                    QStringLiteral("5k ") + GlanceMetrics::formatDuration(sec);
            }
            break;
        }
    }
    return r;
}

Record trainingStatus(const QVariantMap &detail)
{
    if (!usable(detail))
        return unavailable(detail);
    const QVariantMap status = detail.value(QStringLiteral("status")).toMap();
    const QString label = status.value(QStringLiteral("label")).toString();
    if (label.isEmpty())
        return unavailable(detail);

    Record r;
    r.value = label;
    r.label = status.value(QStringLiteral("reason")).toString();
    r.extras[QStringLiteral("statusId")] = status.value(QStringLiteral("id"));
    r.extras[QStringLiteral("detail")] = detail;
    return r;
}

Record trainingEffect(const QVariantMap &detail)
{
    if (!usable(detail))
        return unavailable(detail);
    const double aerobic = detail.value(QStringLiteral("aerobic")).toDouble();
    const double anaerobic = detail.value(QStringLiteral("anaerobic")).toDouble();

    Record r;
    r.value = oneDecimal(aerobic);
    r.label = detail.value(QStringLiteral("aerobicLabel")).toString();
    r.progress = qBound(0.0, aerobic / 5.0, 1.0);
    r.extras[QStringLiteral("metric")] = aerobic;
    r.extras[QStringLiteral("hasBaseline")] = true;
    r.extras[QStringLiteral("aerobicText")] =
        QStringLiteral("Aerobic ") + oneDecimal(aerobic);
    r.extras[QStringLiteral("anaerobicText")] =
        QStringLiteral("Anaerobic ") + oneDecimal(anaerobic);
    const double ended = detail.value(QStringLiteral("workoutStartMs")).toDouble()
        + detail.value(QStringLiteral("durationSec")).toDouble() * 1000.0;
    r.extras[QStringLiteral("updatedMs")] = static_cast<qint64>(ended);
    r.extras[QStringLiteral("detail")] = detail;
    return r;
}

Record endurance(const QVariantMap &detail)
{
    if (!usable(detail))
        return unavailable(detail);
    const double predicted = detail.value(QStringLiteral("predictedSec")).toDouble();
    if (predicted <= 0)
        return unavailable(detail);
    const double delta = detail.value(QStringLiteral("deltaSec")).toDouble();

    Record r;
    r.value = GlanceMetrics::formatDuration(predicted);
    r.label = QStringLiteral("vs last hike");
    r.extras[QStringLiteral("valueLeft")] = r.value;
    r.extras[QStringLiteral("valueRight")] = deltaText(delta);
    r.extras[QStringLiteral("detail")] = detail;
    return r;
}

Record recoveryTime(const QVariantMap &trainingDetail)
{
    if (!usable(trainingDetail))
        return unavailable(trainingDetail);
    const QVariantMap rec = trainingDetail.value(QStringLiteral("recovery")).toMap();
    if (rec.isEmpty())
        return unavailable(trainingDetail);
    const double hours = rec.value(QStringLiteral("hoursRemaining")).toDouble();

    Record r;
    const QString state = rec.value(QStringLiteral("stateId")).toString();
    r.label = state == QLatin1String("recovered") ? QStringLiteral("Recovered")
        : state == QLatin1String("extended") ? QStringLiteral("Long recovery")
        : QStringLiteral("Recovering");
    r.value = hours > 0.5 ? QString::number(std::lround(hours)) : QStringLiteral("0");
    r.unit = QStringLiteral("h");
    r.extras[QStringLiteral("valueLeft")] = r.value + QStringLiteral(" h");
    r.extras[QStringLiteral("valueRight")] = r.label;
    return r;
}

Record readiness(const QVariantMap &detail)
{
    if (!usable(detail))
        return unavailable(detail);
    const int score = detail.value(QStringLiteral("score")).toInt();
    if (score <= 0)
        return unavailable(detail);

    Record r;
    r.value = QString::number(score);
    r.unit = QStringLiteral("/ 100");
    r.label = detail.value(QStringLiteral("label")).toString();
    r.progress = qBound(0.0, score / 100.0, 1.0);
    r.extras[QStringLiteral("metric")] = static_cast<double>(score);
    r.extras[QStringLiteral("hasBaseline")] = true;
    r.extras[QStringLiteral("updatedMs")] = detail.value(QStringLiteral("updatedMs"));
    r.extras[QStringLiteral("detail")] = detail;
    return r;
}

GlanceInsights::Profile profileFromVariants(const QVariantMap &stored, bool *assumed)
{
    bool used = false;
    const auto positive = [&](const char *key, double fallback) {
        // QVariant converts the stored strings as well as plain numbers.
        const double v = stored.value(QLatin1String(key)).toDouble();
        if (v > 0)
            return v;
        used = true;
        return fallback;
    };
    GlanceInsights::Profile p;
    p.ageYears = positive("age", 30.0);
    p.weightKg = positive("weight_kg", 70.0);
    p.heightCm = positive("height_cm", 175.0);
    const QString gender = stored.value(QStringLiteral("gender")).toString().toLower();
    if (gender.isEmpty())
        used = true;
    p.male = gender != QLatin1String("female");
    // Optional measured values; 0 lets GlanceInsights derive them (Tanaka).
    p.restHr = stored.value(QStringLiteral("resting_hr")).toDouble();
    p.maxHr = stored.value(QStringLiteral("max_hr")).toDouble();
    if (assumed)
        *assumed = used;
    return p;
}

GlanceInsights::Profile rawProfileFromVariants(const QVariantMap &stored)
{
    const auto positive = [&](const char *key) {
        const double v = stored.value(QLatin1String(key)).toDouble();
        return v > 0 ? v : 0.0;
    };
    GlanceInsights::Profile p;
    p.ageYears = positive("age");
    p.weightKg = positive("weight_kg");
    p.heightCm = positive("height_cm");
    p.male = stored.value(QStringLiteral("gender")).toString().toLower() != QLatin1String("female");
    p.restHr = positive("resting_hr");
    p.maxHr = positive("max_hr");
    return p;
}

DetailSet compute(const QVector<GlanceInsights::WorkoutRec> &workouts,
                  const GlanceInsights::Profile &profile, qint64 nowMs, int utcOffsetSec,
                  const QVariantMap &pushedSuggestion)
{
    const QVariantMap training =
        GlanceInsights::trainingDetail(workouts, profile, nowMs, utcOffsetSec, pushedSuggestion);
    DetailSet set;
    set.vo2max = vo2max(GlanceInsights::vo2Detail(workouts, profile, nowMs, utcOffsetSec));
    set.trainingStatus = trainingStatus(training);
    set.trainingEffect = trainingEffect(
        GlanceInsights::trainingEffectDetail(workouts, profile, nowMs, utcOffsetSec));
    set.endurance = endurance(
        GlanceInsights::enduranceDetail(workouts, profile, nowMs, utcOffsetSec));
    set.recoveryTime = recoveryTime(training);
    return set;
}

QString fingerprint(const QVector<GlanceInsights::WorkoutRec> &workouts,
                    const GlanceInsights::Profile &profile, qint64 nowMs, int utcOffsetSec,
                    const QVariantMap &pushedSuggestion)
{
    QString key = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8")
                      .arg(nowMs / 3600000)
                      .arg(utcOffsetSec)
                      .arg(profile.ageYears)
                      .arg(profile.male)
                      .arg(profile.weightKg)
                      .arg(profile.heightCm)
                      .arg(profile.restHr)
                      .arg(profile.maxHr);
    for (const GlanceInsights::WorkoutRec &w : workouts) {
        key += QStringLiteral("|%1,%2,%3,%4,%5,%6,%7,%8")
                   .arg(w.startMs)
                   .arg(w.type)
                   .arg(w.durationSec)
                   .arg(w.distanceM)
                   .arg(w.ascentM)
                   .arg(w.avgHr)
                   .arg(w.maxHr)
                   .arg(w.sessionId);
    }
    if (!pushedSuggestion.isEmpty()) {
        key += QStringLiteral("|s,%1,%2,%3")
                   .arg(pushedSuggestion.value(QStringLiteral("id")).toString())
                   .arg(pushedSuggestion.value(QStringLiteral("issuedMs")).toLongLong())
                   .arg(pushedSuggestion.value(QStringLiteral("durationMin")).toInt());
    }
    return key;
}

} // namespace GlanceRecords
