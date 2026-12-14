/*
 * Copyright (C) 2026 BolideOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#ifndef GLANCERECORDS_H
#define GLANCERECORDS_H

#include "glanceinsights.h"

#include <QString>
#include <QVariantMap>
#include <QVector>

/**
 * @brief Turns the detail maps of GlanceInsights / GlanceDaily into the flat
 * glance record fields the shell's Glance cards read.
 *
 * A glance record is {title, value, unit, label, icon, color, progress,
 * visualization, route...} (assembled by FitnessRuntime::publishGlanceModels)
 * plus these additive extras. Every function is pure: no clock, no I/O, no
 * timers; the same detail map always gives the same record. The detail map
 * itself is attached as `detail` (versioned, `v`:1) so the multi-page
 * detail screens read the same data the glance was drawn from.
 *
 * Gaps are expressed by omitting keys (an invalid QVariant cannot cross
 * D-Bus). An unavailable detail gives value "--", `hasBaseline` false and a
 * short `reasonText` the glance shows instead of a reading.
 */
namespace GlanceRecords {

struct Record {
    QString value = QStringLiteral("--");
    QString unit;
    QString label;
    double progress = -1.0;
    QVariantMap extras;
};

/** VO2 max row: rounded value, rating, personal `bands`, `predictionText`
 *  ("5k 21:22"), `updatedMs`. Source: vo2Detail(). */
Record vo2max(const QVariantMap &detail);

/** Training Status row: the status label is the value. Source:
 *  trainingDetail(). */
Record trainingStatus(const QVariantMap &detail);

/** Training Effect row: aerobic is the primary reading (`metric`), the
 *  anaerobic score rides along in `anaerobicText`. Source:
 *  trainingEffectDetail(). */
Record trainingEffect(const QVariantMap &detail);

/** Endurance row: predicted time of the last hike's course (`valueLeft`) and
 *  its change against that hike (`valueRight`, e.g. "-4 min"). Source:
 *  enduranceDetail(). */
Record endurance(const QVariantMap &detail);

/** Recovery Time row (hours until recovered). Source: the `recovery` part of
 *  trainingDetail(). */
Record recoveryTime(const QVariantMap &trainingDetail);

/** Readiness row ("Bolide Readiness v1"): the 5-100 score is the value and
 *  the `metric` the shell reads against its bands, `updatedMs` is when the
 *  value was computed. Source: GlanceDaily::readinessDetail(). */
Record readiness(const QVariantMap &detail);

/** "-4 min", "+1 h 05 min", "On par" for a change of `deltaSec` seconds
 *  (negative = faster). */
QString deltaText(double deltaSec);

/** The workout-derived glances of one refresh. */
struct DetailSet {
    Record vo2max;
    Record trainingStatus;
    Record trainingEffect;
    Record endurance;
    Record recoveryTime;
};

/**
 * Builds the GlanceInsights profile from the stored user-profile map (string
 * values; keys age, gender, weight_kg, height_cm, optional resting_hr and
 * max_hr). Missing or non-positive fields take the Settings defaults (30 y,
 * male, 70 kg, 175 cm); `*assumed` reports whether any default was used.
 */
GlanceInsights::Profile profileFromVariants(const QVariantMap &stored, bool *assumed = nullptr);

/**
 * Like profileFromVariants() but leaves unknown age/weight/height at 0, so
 * GlanceDaily can apply its own population defaults and report
 * `assumedProfile` itself.
 */
GlanceInsights::Profile rawProfileFromVariants(const QVariantMap &stored);

/** Computes every workout-derived glance. `pushedSuggestion` is a MicroCore
 *  `push_workout_suggestion` payload, or empty. Deterministic. */
DetailSet compute(const QVector<GlanceInsights::WorkoutRec> &workouts,
                  const GlanceInsights::Profile &profile, qint64 nowMs, int utcOffsetSec,
                  const QVariantMap &pushedSuggestion = QVariantMap());

/**
 * Key of everything compute() depends on, at hour resolution: equal keys
 * give equal DetailSets, so the caller recomputes only when it changes. The
 * hour bucket keeps relative values (recovery hours, "x h ago") fresh
 * without a timer.
 */
QString fingerprint(const QVector<GlanceInsights::WorkoutRec> &workouts,
                    const GlanceInsights::Profile &profile, qint64 nowMs, int utcOffsetSec,
                    const QVariantMap &pushedSuggestion = QVariantMap());

} // namespace GlanceRecords

#endif // GLANCERECORDS_H
