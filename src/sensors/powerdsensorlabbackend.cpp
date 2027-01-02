/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "sensors/powerdsensorlabbackend.h"

#include <QDBusArgument>
#include <QDBusError>
#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusVariant>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>

namespace {

const QString kPowerdService = QStringLiteral("org.bolideos.powerd");
const QString kPowerdPath = QStringLiteral("/org/bolideos/powerd");
const QString kPowerdInterface =
    QStringLiteral("org.bolideos.powerd.ProfileManager");
const QString kSensorService = QStringLiteral("com.nokia.SensorService");
const QString kSensorManagerPath = QStringLiteral("/SensorManager/");

constexpr int kLeaseTtlMs = 30000;
constexpr int kLeaseRenewMs = 15000;
constexpr int kCallTimeoutMs = 2000;
constexpr int kFailuresBeforeBackoff = 8;
constexpr int kBackoffIntervalMs = 2000;
constexpr int kMinIntervalMs = 50;

struct SensorFwEndpoint {
    const char *id;
    const char *sensorId;
    const char *interface;
    const char *getter;
};

// Same SensorFW ids and interfaces as bolide-powerd's SensorFwBackend.
const SensorFwEndpoint kEndpoints[] = {
    {"accelerometer", "accelerometersensor", "local.AccelerometerSensor",
     "xyz"},
    {"gyroscope", "gyroscopesensor", "local.GyroscopeSensor", "value"},
    {"compass", "compasssensor", "local.CompassSensor", "value"},
    {"heart_rate", "hrmsensor", "local.HrmSensor", "heartRate"},
    {"step_count", "stepcountersensor", "local.StepCounterSensor", "steps"},
    {"barometer", "pressuresensor", "local.PressureSensor", "pressure"},
    {"ambient_light", "alssensor", "local.ALSSensor", "lux"},
};

const SensorFwEndpoint *endpointFor(const QString &id)
{
    for (const SensorFwEndpoint &e : kEndpoints) {
        if (id == QLatin1String(e.id))
            return &e;
    }
    return nullptr;
}

QDBusMessage powerdCall(const QString &method, const QVariantList &args = {})
{
    QDBusMessage msg = QDBusMessage::createMethodCall(
        kPowerdService, kPowerdPath, kPowerdInterface, method);
    msg.setArguments(args);
    msg.setAutoStartService(false);
    return msg;
}

// SensorFW replies are structs such as (t d d d) or ((x) i); the layout is
// board-neutral, so they are flattened to numbers and interpreted per sensor.
void flatten(const QVariant &value, QVector<double> &out)
{
    if (value.userType() == qMetaTypeId<QDBusArgument>()) {
        const QDBusArgument arg = value.value<QDBusArgument>();
        if (arg.currentType() == QDBusArgument::StructureType) {
            arg.beginStructure();
            while (!arg.atEnd())
                flatten(arg.asVariant(), out);
            arg.endStructure();
        }
        return;
    }
    if (value.userType() == qMetaTypeId<QDBusVariant>()) {
        flatten(value.value<QDBusVariant>().variant(), out);
        return;
    }
    if (value.type() == QVariant::String || value.type() == QVariant::Bool)
        return;
    bool ok = false;
    const double d = value.toDouble(&ok);
    if (ok)
        out.append(d);
}

}  // namespace

PowerdSensorLabBackend::PowerdSensorLabBackend(const QDBusConnection &bus,
                                               QObject *parent,
                                               const QString &leasePurpose)
    : SensorLabBackend(parent)
    , m_bus(bus)
    , m_leasePurpose(leasePurpose)
    , m_watcher(kPowerdService, bus, QDBusServiceWatcher::WatchForOwnerChange)
{
    m_renewTimer.setTimerType(Qt::CoarseTimer);
    m_renewTimer.setInterval(kLeaseRenewMs);
    connect(&m_renewTimer, &QTimer::timeout,
            this, &PowerdSensorLabBackend::renewLeases);
    connect(&m_watcher, &QDBusServiceWatcher::serviceOwnerChanged, this,
            [this](const QString &, const QString &, const QString &owner) {
        if (owner.isEmpty()) {
            setOffline(QStringLiteral("Sensor service stopped"));
        } else if (m_known) {
            refresh();
        }
    });
}

PowerdSensorLabBackend::~PowerdSensorLabBackend()
{
    stopAll();
}

int PowerdSensorLabBackend::leaseCount() const
{
    int n = 0;
    for (const Stream *s : m_streams)
        n += s->leaseId.isEmpty() ? 0 : 1;
    return n;
}

bool PowerdSensorLabBackend::timersActive() const
{
    if (m_renewTimer.isActive())
        return true;
    for (const Stream *s : m_streams) {
        if (s->poll && s->poll->isActive())
            return true;
    }
    return false;
}

QVector<double> PowerdSensorLabBackend::convertReading(
    const QString &id, const QVector<double> &flat,
    SensorLab::AccelUnitDetector *accel)
{
    namespace S = SensorLab::Id;
    if (id == S::Accelerometer && flat.size() >= 4) {
        double x = flat[1], y = flat[2], z = flat[3];
        SensorLab::AccelUnitDetector local;
        SensorLab::AccelUnitDetector *d = accel ? accel : &local;
        d->observe(x, y, z);
        const double f = d->toMs2();
        return {x * f, y * f, z * f};
    }
    if (id == S::Gyroscope && flat.size() >= 4)
        return {flat[1] / 1000.0, flat[2] / 1000.0, flat[3] / 1000.0};
    if (id == S::Compass && flat.size() >= 5)
        return {flat[1], flat[4]};
    if (id == S::HeartRate && flat.size() >= 2)
        return {flat[1], flat[0]};
    if (id == S::StepCount && flat.size() >= 2)
        return {flat[1]};
    if (id == S::Barometer && flat.size() >= 2) {
        // SensorFW reports pascals; accept hPa from boards that already do.
        const double p = flat[1];
        return {p > 2000.0 ? p / 100.0 : p};
    }
    if (id == S::AmbientLight && flat.size() >= 2)
        return {flat[1]};
    return {};
}

// ── Presence ────────────────────────────────────────────────────────────────

void PowerdSensorLabBackend::setOffline(const QString &reason)
{
    const QStringList ids = m_streams.keys();
    for (const QString &id : ids)
        failStream(id, Error, reason);
    m_known = true;
    m_present.clear();
    m_offlineReason = reason;
    emit presenceChanged();
}

void PowerdSensorLabBackend::refresh()
{
    const quint64 token = ++m_refreshToken;
    auto *call = new QDBusPendingCallWatcher(
        m_bus.asyncCall(powerdCall(QStringLiteral("GetAvailableSensors")),
                        kCallTimeoutMs),
        this);
    connect(call, &QDBusPendingCallWatcher::finished, this,
            [this, token](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        if (token != m_refreshToken)
            return;
        const QDBusPendingReply<QString> reply = *w;
        if (reply.isError()) {
            setOffline(QStringLiteral("Sensor service not responding"));
            return;
        }
        QStringList present;
        const QJsonArray array =
            QJsonDocument::fromJson(reply.value().toUtf8()).array();
        for (const QJsonValue &v : array) {
            const QString powerdName =
                v.toObject().value(QStringLiteral("name")).toString();
            for (const SensorLab::Info &info : SensorLab::catalog()) {
                if (!info.powerdName.isEmpty()
                        && info.powerdName == powerdName
                        && endpointFor(info.id))
                    present.append(info.id);
            }
        }
        auto *battery = new QDBusPendingCallWatcher(
            m_bus.asyncCall(powerdCall(QStringLiteral("GetBatteryHealth")),
                            kCallTimeoutMs),
            this);
        connect(battery, &QDBusPendingCallWatcher::finished, this,
                [this, token, present](QDBusPendingCallWatcher *bw) mutable {
            bw->deleteLater();
            if (token != m_refreshToken)
                return;
            const QDBusPendingReply<QString> breply = *bw;
            if (!breply.isError()) {
                const QJsonObject obj =
                    QJsonDocument::fromJson(breply.value().toUtf8()).object();
                if (obj.contains(QStringLiteral("voltage_mv")))
                    present.append(SensorLab::Id::Battery);
            }
            m_present = SensorLab::orderedPresent(present);
            m_known = true;
            m_offlineReason.clear();
            emit presenceChanged();
        });
    });
}

// ── Streaming ───────────────────────────────────────────────────────────────

PowerdSensorLabBackend::Stream *PowerdSensorLabBackend::streamFor(
    const QString &id, quint64 token) const
{
    Stream *s = m_streams.value(id, nullptr);
    return (s && s->token == token) ? s : nullptr;
}

void PowerdSensorLabBackend::start(const QString &id, int intervalMs)
{
    if (m_streams.contains(id))
        return;
    const SensorLab::Info *info = SensorLab::find(id);
    if (!info || (m_known && !m_present.contains(id))) {
        emit streamStateChanged(id, Error,
                                QStringLiteral("Not available on this watch"));
        return;
    }
    auto *s = new Stream;
    s->id = id;
    s->token = m_nextToken++;
    s->intervalMs = std::max(kMinIntervalMs,
                             intervalMs > 0 ? intervalMs : info->intervalMs);
    m_streams.insert(id, s);
    emit streamStateChanged(id, Starting, QString());
    if (info->powerdName.isEmpty())
        beginPolling(s);
    else
        acquireLease(s);
}

void PowerdSensorLabBackend::acquireLease(Stream *s)
{
    const SensorLab::Info *info = SensorLab::find(s->id);
    const QString id = s->id;
    const quint64 token = s->token;
    auto *call = new QDBusPendingCallWatcher(
        m_bus.asyncCall(
            powerdCall(QStringLiteral("AcquireSensorLease"),
                       {info->powerdName, s->intervalMs, m_leasePurpose,
                        kLeaseTtlMs}),
            kCallTimeoutMs),
        this);
    connect(call, &QDBusPendingCallWatcher::finished, this,
            [this, id, token](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        const QDBusPendingReply<QString> reply = *w;
        Stream *cur = streamFor(id, token);
        if (reply.isError()) {
            if (cur) {
                const bool denied =
                    reply.error().type() == QDBusError::AccessDenied;
                failStream(id, denied ? Denied : Error,
                           denied ? QStringLiteral("Not permitted")
                                  : QStringLiteral("Sensor service offline"));
            }
            return;
        }
        const QString lease = reply.value();
        if (!cur) {
            // Stopped while the request was in flight.
            if (!lease.isEmpty())
                releaseLease(lease);
            return;
        }
        if (lease.isEmpty()) {
            failStream(id, Denied,
                       QStringLiteral("The power service refused access"));
            return;
        }
        cur->leaseId = lease;
        updateRenewTimer();
        beginPolling(cur);
    });
}

void PowerdSensorLabBackend::beginPolling(Stream *s)
{
    if (s->poll)
        return;
    s->poll = new QTimer(this);
    s->poll->setTimerType(Qt::CoarseTimer);
    s->poll->setInterval(s->intervalMs);
    const QString id = s->id;
    const quint64 token = s->token;
    connect(s->poll, &QTimer::timeout, this, [this, id, token]() {
        Stream *cur = streamFor(id, token);
        if (!cur)
            return;
        if (cur->id == SensorLab::Id::Battery)
            pollBattery(cur);
        else
            pollSensor(cur);
    });
    s->poll->start();
    if (id == SensorLab::Id::Battery)
        pollBattery(s);
    else
        pollSensor(s);
}

void PowerdSensorLabBackend::pollSensor(Stream *s)
{
    const SensorFwEndpoint *endpoint = endpointFor(s->id);
    if (!endpoint || s->inFlight)
        return;
    s->inFlight = true;
    QDBusMessage msg = QDBusMessage::createMethodCall(
        kSensorService,
        kSensorManagerPath + QLatin1String(endpoint->sensorId),
        QLatin1String(endpoint->interface), QLatin1String(endpoint->getter));
    msg.setAutoStartService(false);
    const QString id = s->id;
    const quint64 token = s->token;
    auto *call = new QDBusPendingCallWatcher(
        m_bus.asyncCall(msg, kCallTimeoutMs), this);
    connect(call, &QDBusPendingCallWatcher::finished, this,
            [this, id, token](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        Stream *cur = streamFor(id, token);
        if (!cur)
            return;
        cur->inFlight = false;
        QVector<double> channels;
        QString problem;
        if (w->isError()) {
            problem = w->error().message();
        } else {
            QVector<double> flat;
            const QList<QVariant> args = w->reply().arguments();
            for (const QVariant &v : args)
                flatten(v, flat);
            channels = convertReading(id, flat, &cur->accel);
            if (channels.isEmpty())
                problem = QStringLiteral("Unexpected sensor reply");
        }
        if (channels.isEmpty()) {
            if (++cur->failures == kFailuresBeforeBackoff) {
                // Back off so a missing SensorFW is not polled at full rate.
                cur->live = false;
                if (cur->poll)
                    cur->poll->setInterval(
                        std::max(cur->intervalMs, kBackoffIntervalMs));
                emit streamStateChanged(
                    id, Error,
                    QStringLiteral("No data from the sensor service"));
            }
            return;
        }
        if (cur->failures >= kFailuresBeforeBackoff && cur->poll)
            cur->poll->setInterval(cur->intervalMs);
        cur->failures = 0;
        if (!cur->live) {
            cur->live = true;
            emit streamStateChanged(id, Live, QString());
        }
        emit readingAvailable(id, QDateTime::currentMSecsSinceEpoch(),
                              channels);
    });
}

void PowerdSensorLabBackend::pollBattery(Stream *s)
{
    if (s->inFlight)
        return;
    s->inFlight = true;
    const QString id = s->id;
    const quint64 token = s->token;
    auto *call = new QDBusPendingCallWatcher(
        m_bus.asyncCall(powerdCall(QStringLiteral("GetBatteryHealth")),
                        kCallTimeoutMs),
        this);
    connect(call, &QDBusPendingCallWatcher::finished, this,
            [this, id, token](QDBusPendingCallWatcher *w) {
        w->deleteLater();
        Stream *cur = streamFor(id, token);
        if (!cur)
            return;
        cur->inFlight = false;
        const QDBusPendingReply<QString> reply = *w;
        if (reply.isError()) {
            failStream(id, Error, QStringLiteral("Sensor service offline"));
            return;
        }
        const QJsonObject obj =
            QJsonDocument::fromJson(reply.value().toUtf8()).object();
        const double mv = obj.value(QStringLiteral("voltage_mv")).toDouble();
        if (mv <= 0)
            return;  // the gauge has not produced a reading yet
        if (!cur->live) {
            cur->live = true;
            emit streamStateChanged(id, Live, QString());
        }
        emit readingAvailable(
            id, QDateTime::currentMSecsSinceEpoch(),
            {obj.value(QStringLiteral("temperature_deci")).toDouble() / 10.0,
             mv / 1000.0,
             obj.value(QStringLiteral("current_ma")).toDouble()});
    });
}

// ── Lease upkeep and teardown ───────────────────────────────────────────────

void PowerdSensorLabBackend::updateRenewTimer()
{
    if (leaseCount() > 0) {
        if (!m_renewTimer.isActive())
            m_renewTimer.start();
    } else {
        m_renewTimer.stop();
    }
}

void PowerdSensorLabBackend::renewLeases()
{
    for (Stream *s : m_streams) {
        if (s->leaseId.isEmpty())
            continue;
        const QString id = s->id;
        const quint64 token = s->token;
        auto *call = new QDBusPendingCallWatcher(
            m_bus.asyncCall(
                powerdCall(QStringLiteral("RenewSensorLease"),
                           {s->leaseId, kLeaseTtlMs}),
                kCallTimeoutMs),
            this);
        connect(call, &QDBusPendingCallWatcher::finished, this,
                [this, id, token](QDBusPendingCallWatcher *w) {
            w->deleteLater();
            const QDBusPendingReply<bool> reply = *w;
            Stream *cur = streamFor(id, token);
            if (!cur || reply.isError() || reply.value())
                return;
            // The lease expired (for example powerd restarted): take a new one.
            cur->leaseId.clear();
            acquireLease(cur);
        });
    }
}

void PowerdSensorLabBackend::releaseLease(const QString &leaseId)
{
    m_bus.asyncCall(powerdCall(QStringLiteral("ReleaseSensorLease"),
                               {leaseId}),
                    kCallTimeoutMs);
}

void PowerdSensorLabBackend::dropStream(const QString &id, bool emitStopped)
{
    Stream *s = m_streams.take(id);
    if (!s)
        return;
    if (s->poll) {
        s->poll->stop();
        s->poll->deleteLater();
    }
    if (!s->leaseId.isEmpty())
        releaseLease(s->leaseId);
    delete s;
    updateRenewTimer();
    if (emitStopped)
        emit streamStateChanged(id, Stopped, QString());
}

void PowerdSensorLabBackend::failStream(const QString &id, int state,
                                        const QString &text)
{
    dropStream(id, false);
    emit streamStateChanged(id, state, text);
}

void PowerdSensorLabBackend::stop(const QString &id)
{
    dropStream(id, true);
}

void PowerdSensorLabBackend::stopAll()
{
    const QStringList ids = m_streams.keys();
    for (const QString &id : ids)
        dropStream(id, true);
    m_renewTimer.stop();
}
