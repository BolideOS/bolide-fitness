/*
 * Pure helpers behind the glance data Fitness publishes to the shell
 * (org.bolideos.Glances). Nothing here samples a sensor, reads the
 * database or starts a timer: each function maps values Fitness already
 * holds onto the additive fields the shell glance layouts read.
 *
 * The goals and the default maximum heart rate are named constants so there
 * is exactly one place to change them (Garmin-style adaptive goals are a
 * later decision).
 */
#pragma once

#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace GlanceModel {

constexpr double kStepsGoal = 10000.0;
constexpr double kCaloriesGoal = 2500.0;
constexpr double kFloorsGoal = 10.0;
// No heart-rate zone configuration exists yet; the shell maps the reading to
// five zones expressed as a percentage of this maximum.
constexpr int kDefaultMaxHeartRate = 190;

// value / goal clamped to 0..1, or -1 when there is no value or goal.
double progress(double value, double goal);

// Heart rate as a percentage of the maximum, or -1 without a reading.
double heartRatePercentOfMax(
    int bpm, int maxHeartRate = kDefaultMaxHeartRate);

// Latest HRV divided by its baseline, or -1 while either is missing (the
// shell then shows "Building baseline" instead of a position).
double hrvRatio(double rmssd, double baseline);

// Sleep stage segments `{stage, color, width}` with widths summing to 1.
// When the summary carries a `stage_timeline` the segments follow the night
// in time order; otherwise they are one proportional block per stage.
// Empty when no sleep is available.
QVariantList sleepSegments(const QVariantMap &sleep);

// "6h 30m", or "--" for a missing duration.
QString durationText(int minutes);

// Distance in kilometres with two decimals, "--" when unknown.
QString distanceText(double meters);

// Items of the dual-icon Health glance: last workout and last night's sleep.
// `since` is the workout's start in epoch seconds (0 when none); the shell
// turns it into "2 h ago" when the list becomes visible, so nothing here
// needs a timer. A missing value is "--".
QVariantList healthItems(
    qint64 lastWorkoutStartSecs, bool sleepAvailable, int sleepMinutes);

} // namespace GlanceModel
