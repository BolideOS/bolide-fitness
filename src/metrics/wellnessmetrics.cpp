/*
 * Copyright (C) 2027 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "metrics/wellnessmetrics.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace WellnessMetrics {

namespace {

constexpr double kMoveMs2 = 1.0;     // change within 1 s that is a movement
constexpr qint64 kWindowMs = 1000;
constexpr qint64 kMaxGapMs = 1500;
constexpr int kRateHz = 5;
constexpr int kMinSamples = 30 * kRateHz;
constexpr int kSmooth = 3;           // 0.6 s
constexpr int kTrend = 12 * kRateHz + 1;
constexpr int kMinLag = 2 * kRateHz;   // 30 per minute
constexpr int kMaxLag = 10 * kRateHz;  // 6 per minute
constexpr double kMinStrength = 0.5;

using Axes = std::array<QVector<double>, 3>;

double axis(const Motion &m, int i)
{
    return i == 0 ? m.x : (i == 1 ? m.y : m.z);
}

// Runs of consecutive still seconds as [first, last] sample indexes.
struct Window {
    int first;
    int last;
    bool still;
};

QVector<Window> windows(const QVector<Motion> &samples)
{
    QVector<Window> out;
    int first = 0;
    while (first < samples.size()) {
        int last = first;
        bool gap = false;
        double lo[3], hi[3];
        for (int a = 0; a < 3; ++a)
            lo[a] = hi[a] = axis(samples[first], a);
        while (last + 1 < samples.size()
               && samples[last + 1].tsMs - samples[first].tsMs < kWindowMs) {
            ++last;
            for (int a = 0; a < 3; ++a) {
                lo[a] = std::min(lo[a], axis(samples[last], a));
                hi[a] = std::max(hi[a], axis(samples[last], a));
            }
        }
        if (last + 1 < samples.size())
            gap = samples[last + 1].tsMs - samples[last].tsMs > kMaxGapMs;
        bool still = !gap;
        for (int a = 0; a < 3; ++a)
            still = still && hi[a] - lo[a] < kMoveMs2;
        out.append({first, last, still});
        first = last + 1;
    }
    return out;
}

QVector<double> movingAverage(const QVector<double> &v, int width)
{
    const int half = width / 2;
    QVector<double> sum(v.size() + 1, 0.0);
    for (int i = 0; i < v.size(); ++i)
        sum[i + 1] = sum[i] + v[i];
    QVector<double> out(v.size());
    for (int i = 0; i < v.size(); ++i) {
        const int a = std::max(0, i - half);
        const int b = std::min(v.size() - 1, i + half);
        out[i] = (sum[b + 1] - sum[a]) / (b - a + 1);
    }
    return out;
}

Axes resampled(const QVector<Motion> &samples, int first, int last)
{
    Axes out;
    const qint64 start = samples[first].tsMs;
    const qint64 end = samples[last].tsMs;
    int i = first;
    for (qint64 t = start; t <= end; t += 1000 / kRateHz) {
        while (i + 1 < last && samples[i + 1].tsMs <= t)
            ++i;
        const Motion &a = samples[i];
        const Motion &b = samples[std::min(i + 1, last)];
        const double f = b.tsMs > a.tsMs
            ? std::min(1.0, double(t - a.tsMs) / double(b.tsMs - a.tsMs)) : 0.0;
        for (int k = 0; k < 3; ++k)
            out[k].append(axis(a, k) + f * (axis(b, k) - axis(a, k)));
    }
    return out;
}

// The movement along the direction in which the watch moved most.
QVector<double> mainDirection(const Axes &v)
{
    double cov[3][3] = {};
    const int n = v[0].size();
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            for (int i = 0; i < n; ++i)
                cov[r][c] += v[r][i] * v[c][i];
    // Start from the strongest axis so the start is never at right angles to
    // the result.
    int strongest = 0;
    for (int a = 1; a < 3; ++a)
        if (cov[a][a] > cov[strongest][strongest])
            strongest = a;
    double d[3] = {cov[0][strongest], cov[1][strongest], cov[2][strongest]};
    for (int step = 0; step < 30; ++step) {
        const double len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len <= 0.0)
            return {};
        for (double &x : d)
            x /= len;
        double next[3] = {};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                next[r] += cov[r][c] * d[c];
        std::copy(next, next + 3, d);
    }
    const double len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len <= 0.0)
        return {};
    QVector<double> out(n);
    for (int i = 0; i < n; ++i)
        out[i] = (v[0][i] * d[0] + v[1][i] * d[1] + v[2][i] * d[2]) / len;
    return out;
}

double correlation(const QVector<double> &v, int lag)
{
    double xy = 0.0, xx = 0.0, yy = 0.0;
    for (int i = 0; i + lag < v.size(); ++i) {
        xy += v[i] * v[i + lag];
        xx += v[i] * v[i];
        yy += v[i + lag] * v[i + lag];
    }
    return xx > 0.0 && yy > 0.0 ? xy / std::sqrt(xx * yy) : 0.0;
}

} // namespace

double stillness(const QVector<Motion> &samples)
{
    const QVector<Window> all = windows(samples);
    if (all.isEmpty())
        return 0.0;
    const auto still = std::count_if(all.cbegin(), all.cend(),
                                     [](const Window &w) { return w.still; });
    return double(still) / all.size();
}

Breathing breathing(const QVector<Motion> &samples)
{
    int bestFirst = 0, bestLast = -1, runFirst = -1;
    const QVector<Window> all = windows(samples);
    for (const Window &w : all) {
        if (!w.still) {
            runFirst = -1;
            continue;
        }
        if (runFirst < 0)
            runFirst = w.first;
        if (bestLast < 0
                || samples[w.last].tsMs - samples[runFirst].tsMs
                    > samples[bestLast].tsMs - samples[bestFirst].tsMs) {
            bestFirst = runFirst;
            bestLast = w.last;
        }
    }
    if (bestLast <= bestFirst)
        return {};

    Axes v = resampled(samples, bestFirst, bestLast);
    if (v[0].size() < kMinSamples)
        return {};
    for (QVector<double> &a : v) {
        a = movingAverage(a, kSmooth);
        const QVector<double> trend = movingAverage(a, kTrend);
        for (int i = 0; i < a.size(); ++i)
            a[i] -= trend[i];
    }
    const QVector<double> s = mainDirection(v);
    if (s.isEmpty())
        return {};

    QVector<double> r(kMaxLag + 2);
    for (int lag = kMinLag - 1; lag <= kMaxLag + 1; ++lag)
        r[lag] = correlation(s, lag);
    const auto isPeak = [&r](int lag) {
        return r[lag] >= r[lag - 1] && r[lag] > r[lag + 1];
    };
    double best = 0.0;
    for (int lag = kMinLag; lag <= kMaxLag; ++lag)
        if (isPeak(lag))
            best = std::max(best, r[lag]);
    if (best < kMinStrength)
        return {};
    // A rhythm also repeats after two and three breaths: take the first
    // peak that is about as good as the best one.
    for (int lag = kMinLag; lag <= kMaxLag; ++lag) {
        if (!isPeak(lag) || r[lag] < 0.85 * best)
            continue;
        const double bend = r[lag - 1] - 2.0 * r[lag] + r[lag + 1];
        const double exact = bend < 0.0
            ? lag + 0.5 * (r[lag - 1] - r[lag + 1]) / bend : lag;
        return {60.0 * kRateHz / exact, r[lag]};
    }
    return {};
}

Usual usual(QVector<double> values)
{
    Usual out;
    out.daysLeft = std::max(0, kUsualMinDays - values.size());
    if (out.daysLeft > 0)
        return out;
    std::sort(values.begin(), values.end());
    const int n = values.size();
    const double median = n % 2 ? values[n / 2]
                                : (values[n / 2 - 1] + values[n / 2]) / 2.0;
    double mean = 0.0, var = 0.0;
    for (double v : qAsConst(values))
        mean += v / n;
    for (double v : qAsConst(values))
        var += (v - mean) * (v - mean) / (n - 1);
    // At least 6 beats each way: that much moves from one day to the next.
    const double half = std::max(6.0, 1.5 * std::sqrt(var));
    out.known = true;
    out.low = median - half;
    out.high = median + half;
    return out;
}

} // namespace WellnessMetrics
