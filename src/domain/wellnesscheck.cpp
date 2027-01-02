/*
 * Copyright (C) 2027 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "domain/wellnesscheck.h"

#include "core/healthrecordmanager.h"
#include "sensors/sensorlabmodel.h"

#include <QDateTime>
#include <QDebug>
#include <QtMath>

#include <algorithm>

namespace {

const QString kMetric = QStringLiteral("wellness_check");
const int kPulseIntervalMs = 1000;
const int kMotionIntervalMs = 100;
const int kPulseStatusGood = 3;  // SensorFW: a pulse was really seen
const double kMinQuality = 0.6;
const int kUsualDays = 30;
const int kReadMs = 15000;

}  // namespace

WellnessCheck::WellnessCheck(QObject *parent)
    : QObject(parent)
{
    connect(&m_tick, &QTimer::timeout, this, &WellnessCheck::onTick);
    m_reading.setSingleShot(true);
    m_reading.setInterval(kReadMs);
    connect(&m_reading, &QTimer::timeout, this, &WellnessCheck::updateHold);
}

WellnessCheck::~WellnessCheck()
{
    setBackend(nullptr);
}

void WellnessCheck::setBackend(SensorLabBackend *backend)
{
    if (m_backend == backend)
        return;
    cancel();
    if (m_backend)
        disconnect(m_backend, nullptr, this, nullptr);
    m_backend = backend;
    if (!backend)
        return;
    connect(backend, &SensorLabBackend::readingAvailable,
            this, &WellnessCheck::onReading);
    connect(backend, &SensorLabBackend::streamStateChanged,
            this, &WellnessCheck::onStreamState);
}

void WellnessCheck::setHealthRecordManager(HealthRecordManager *records)
{
    if (m_records == records)
        return;
    if (m_records)
        disconnect(m_records, nullptr, this, nullptr);
    m_records = records;
    if (!records)
        return;
    connect(records, &HealthRecordManager::importedHealthPrefetchFinished,
            this, [this](const QString &kind, bool succeeded) {
        if (succeeded && kind == QLatin1String("daily_metric"))
            load();
    });
}

void WellnessCheck::setDisplayVisible(bool visible)
{
    m_displayVisible = visible;
    if (!visible)
        cancel();
}

void WellnessCheck::setContext(const QVariantMap &context)
{
    if (m_context == context)
        return;
    m_context = context;
    emit contextChanged();
}

void WellnessCheck::setDurations(int settleMs, int measureMs)
{
    m_settleMs = settleMs;
    m_measureMs = measureMs;
}

QString WellnessCheck::state() const
{
    switch (m_state) {
    case Settling:  return QStringLiteral("settling");
    case Measuring: return QStringLiteral("measuring");
    case Failed:    return QStringLiteral("failed");
    case Idle:      break;
    }
    return QStringLiteral("idle");
}

double WellnessCheck::progress() const
{
    return m_state == Measuring
        ? qBound(0.0, double(m_clock.elapsed()) / m_measureMs, 1.0) : 0.0;
}

int WellnessCheck::secondsLeft() const
{
    return m_state == Measuring
        ? int(std::max<qint64>(0, m_measureMs - m_clock.elapsed() + 500) / 1000)
        : 0;
}

void WellnessCheck::start()
{
    if (isRunning() || !m_displayVisible)
        return;
    if (!m_backend) {
        end(Failed, QStringLiteral("sensor"));
        return;
    }
    m_reading.stop();
    m_livePulse = 0;
    m_failure.clear();
    m_state = Settling;
    m_clock.start();
    m_tick.start(std::min(1000, m_measureMs / 10));
    updateHold();
    emit stateChanged();
    emit ticked();
    m_backend->start(SensorLab::Id::HeartRate, kPulseIntervalMs);
    // The pulse stream may have failed at once.
    if (isRunning())
        m_backend->start(SensorLab::Id::Accelerometer, kMotionIntervalMs);
}

void WellnessCheck::cancel()
{
    m_reading.stop();
    if (isRunning())
        end(Idle);
    else
        updateHold();
}

void WellnessCheck::updateHold()
{
    const bool hold = isRunning() || m_reading.isActive();
    if (m_holdsScreen == hold)
        return;
    m_holdsScreen = hold;
    emit holdsScreenChanged();
}

void WellnessCheck::end(State state, const QString &failure)
{
    m_tick.stop();
    m_state = state;
    m_failure = failure;
    m_readings = 0;
    m_pulses.clear();
    m_motion.clear();
    if (m_backend) {
        m_backend->stop(SensorLab::Id::HeartRate);
        m_backend->stop(SensorLab::Id::Accelerometer);
    }
    if (state == Failed)
        m_reading.start();
    updateHold();
    emit stateChanged();
    emit ticked();
}

void WellnessCheck::onStreamState(const QString &id, int state)
{
    // Without the accelerometer there is still a pulse to report.
    if (isRunning() && id == SensorLab::Id::HeartRate
            && (state == SensorLabBackend::Denied
                || state == SensorLabBackend::Error))
        end(Failed, QStringLiteral("sensor"));
}

void WellnessCheck::onReading(const QString &id, qint64 tsMs,
                              const QVector<double> &channels)
{
    if (!isRunning())
        return;
    if (id == SensorLab::Id::HeartRate && channels.size() >= 2) {
        const bool good = channels[0] > 0.0
            && channels[1] >= kPulseStatusGood;
        m_livePulse = good ? qRound(channels[0]) : 0;
        if (good && m_state == Settling) {
            m_motion.clear();
            m_state = Measuring;
            m_clock.restart();
            m_tick.start();
            emit stateChanged();
        }
        if (m_state == Measuring) {
            ++m_readings;
            if (good)
                m_pulses.append(channels[0]);
        }
        emit ticked();
    } else if (id == SensorLab::Id::Accelerometer && channels.size() >= 3
               && m_state == Measuring) {
        m_motion.append({tsMs, channels[0], channels[1], channels[2]});
    }
}

void WellnessCheck::onTick()
{
    if (m_state == Settling && m_clock.hasExpired(m_settleMs))
        end(Failed, QStringLiteral("pulse"));
    else if (m_state == Measuring && m_clock.hasExpired(m_measureMs))
        finish();
    else
        emit ticked();
}

void WellnessCheck::finish()
{
    const double quality = m_readings > 0
        ? double(m_pulses.size()) / m_readings : 0.0;
    if (m_pulses.size() < 10 || quality < kMinQuality) {
        end(Failed, QStringLiteral("signal"));
        return;
    }
    // The middle value: one wrong reading does not move it.
    std::sort(m_pulses.begin(), m_pulses.end());

    QVariantMap result;
    result[QStringLiteral("atMs")] = QDateTime::currentMSecsSinceEpoch();
    result[QStringLiteral("pulse")] = qRound(m_pulses.at(m_pulses.size() / 2));
    result[QStringLiteral("low")] = qRound(m_pulses.first());
    result[QStringLiteral("high")] = qRound(m_pulses.last());
    result[QStringLiteral("quality")] = qRound(quality * 100.0);
    result[QStringLiteral("still")] =
        qRound(WellnessMetrics::stillness(m_motion) * 100.0);
    result[QStringLiteral("breathing")] =
        qRound(WellnessMetrics::breathing(m_motion).perMinute);
    m_reading.start();
    end(Idle);

    store(result);
    judge(&result);
    m_result = result;
    emit resultChanged();
}

void WellnessCheck::judge(QVariantMap *result) const
{
    const QDate day = QDateTime::fromMSecsSinceEpoch(
        result->value(QStringLiteral("atMs")).toLongLong()).date();
    QVector<double> earlier;
    for (const QVariant &value : m_history) {
        const QVariantMap record = value.toMap();
        const QDate date = QDate::fromString(
            record.value(QStringLiteral("date")).toString(), Qt::ISODate);
        const double pulse = record.value(QStringLiteral("value")).toDouble();
        if (date < day && date >= day.addDays(-kUsualDays) && pulse > 0.0)
            earlier.append(pulse);
    }
    const WellnessMetrics::Usual usual = WellnessMetrics::usual(earlier);
    const double pulse = result->value(QStringLiteral("pulse")).toDouble();
    QString verdict = QStringLiteral("learning");
    if (usual.known) {
        verdict = pulse > usual.high ? QStringLiteral("higher")
            : (pulse < usual.low ? QStringLiteral("lower")
                                 : QStringLiteral("usual"));
    }
    result->insert(QStringLiteral("verdict"), verdict);
    result->insert(QStringLiteral("daysLeft"), usual.daysLeft);
    result->insert(QStringLiteral("usualLow"), qRound(usual.low));
    result->insert(QStringLiteral("usualHigh"), qRound(usual.high));
}

void WellnessCheck::store(const QVariantMap &result)
{
    if (!m_records)
        return;
    const QString date = QDateTime::fromMSecsSinceEpoch(
        result.value(QStringLiteral("atMs")).toLongLong())
            .date().toString(Qt::ISODate);
    QVariantMap payload = result;
    payload[QStringLiteral("date")] = date;
    payload[QStringLiteral("metric_id")] = kMetric;
    payload[QStringLiteral("value")] = result.value(QStringLiteral("pulse"));
    const QVariantMap queued = m_records->enqueueRecord(
        QStringLiteral("daily_metric"),
        date + QLatin1Char(':') + kMetric, payload);
    if (queued.value(QStringLiteral("definitive_failure")).toBool())
        qWarning() << "WellnessCheck: result not kept:"
                   << queued.value(QStringLiteral("error")).toString();
}

void WellnessCheck::load()
{
    if (!m_records)
        return;
    const QDate today = QDate::currentDate();
    QVariantList history;
    if (!m_records->getDailyMetrics(
            kMetric, today.addDays(-2 * kUsualDays), today, history))
        return;
    m_history = history;

    QVariantMap latest = m_result;
    for (const QVariant &value : qAsConst(m_history)) {
        const QVariantMap record = value.toMap();
        if (record.value(QStringLiteral("atMs")).toLongLong()
                < latest.value(QStringLiteral("atMs")).toLongLong())
            continue;
        latest.clear();
        for (const QString &key :
             {QStringLiteral("atMs"), QStringLiteral("pulse"),
              QStringLiteral("low"), QStringLiteral("high"),
              QStringLiteral("quality"), QStringLiteral("still"),
              QStringLiteral("breathing")})
            latest[key] = record.value(key).toLongLong();
    }
    if (latest.isEmpty())
        return;
    judge(&latest);
    if (latest != m_result) {
        m_result = latest;
        emit resultChanged();
    }
}
