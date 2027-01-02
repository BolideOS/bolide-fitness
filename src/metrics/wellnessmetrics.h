/*
 * Copyright (C) 2027 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * The arithmetic of the one minute wellness check: how still the arm was,
 * the breathing rate seen by the accelerometer while the watch hand rests on
 * the stomach or chest, and how a pulse compares with the person's own
 * earlier checks. Pure functions.
 */

#ifndef WELLNESSMETRICS_H
#define WELLNESSMETRICS_H

#include <QVector>
#include <QtGlobal>

namespace WellnessMetrics {

struct Motion {
    qint64 tsMs = 0;
    double x = 0.0;  // m/s2
    double y = 0.0;
    double z = 0.0;
};

struct Breathing {
    double perMinute = 0.0;  // 0 = no clear breathing rhythm
    double strength = 0.0;   // how regular the rhythm was, 0..1
};

struct Usual {
    bool known = false;
    int daysLeft = 0;  // days with a check still needed until `known`
    double low = 0.0;
    double high = 0.0;
};

constexpr int kUsualMinDays = 3;

// Share (0..1) of the one second windows without an arm movement.
double stillness(const QVector<Motion> &samples);

// 6 to 30 breaths per minute, from the longest still stretch of at least
// 30 s. Reports 0 when the rhythm is not clear: no number beats a wrong one.
Breathing breathing(const QVector<Motion> &samples);

// The usual range from one value per earlier day.
Usual usual(QVector<double> values);

} // namespace WellnessMetrics

#endif // WELLNESSMETRICS_H
