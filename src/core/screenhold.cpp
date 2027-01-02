/*
 * Copyright (C) 2027 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "core/screenhold.h"

#include <QDBusMessage>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDebug>
#include <QJsonDocument>
#include <QJsonObject>

namespace {

// Turning the screen on can take powerd a moment.
constexpr int kCallTimeoutMs = 5000;

QDBusMessage powerdCall(const QString &method, const QVariantList &args)
{
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.bolideos.powerd"),
        QStringLiteral("/org/bolideos/powerd"),
        QStringLiteral("org.bolideos.powerd.ProfileManager"), method);
    msg.setArguments(args);
    msg.setAutoStartService(false);
    return msg;
}

}  // namespace

ScreenHold::ScreenHold(const QDBusConnection &bus, const QString &purpose,
                       int ttlMs, QObject *parent)
    : QObject(parent)
    , m_bus(bus)
    , m_purpose(purpose)
    , m_ttlMs(ttlMs)
{
}

ScreenHold::~ScreenHold()
{
    release();
}

void ScreenHold::setHeld(bool held)
{
    if (m_held == held)
        return;
    m_held = held;
    // A request on its way settles itself when the answer is in.
    if (m_pending)
        return;
    if (held)
        acquire();
    else
        release();
}

void ScreenHold::acquire()
{
    m_pending = true;
    auto *watcher = new QDBusPendingCallWatcher(
        m_bus.asyncCall(
            powerdCall(QStringLiteral("AcquireDisplayInputLease"),
                       {m_purpose, m_ttlMs}),
            kCallTimeoutMs),
        this);
    connect(watcher, &QDBusPendingCallWatcher::finished,
            this, [this](QDBusPendingCallWatcher *done) {
        done->deleteLater();
        m_pending = false;
        const QDBusPendingReply<QString> reply = *done;
        if (reply.isError()) {
            qWarning() << "ScreenHold:" << reply.error().message();
            return;
        }
        m_leaseId = QJsonDocument::fromJson(reply.value().toUtf8())
                        .object().value(QStringLiteral("lease_id")).toString();
        if (!m_held)
            release();
    });
}

void ScreenHold::release()
{
    if (m_leaseId.isEmpty())
        return;
    m_bus.asyncCall(powerdCall(QStringLiteral("ReleaseDisplayInputLease"),
                               {m_leaseId}),
                    kCallTimeoutMs);
    m_leaseId.clear();
}
