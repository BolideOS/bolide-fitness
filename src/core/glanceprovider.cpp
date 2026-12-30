/*
 * Copyright (C) 2026 BolideOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "glanceprovider.h"
#include "variantclean.h"

#include <QDBusConnection>
#include <QDBusError>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDBusServiceWatcher>
#include <QTimer>

#include <algorithm>

GlanceProvider *GlanceProvider::s_instance = nullptr;

GlanceProvider *GlanceProvider::instance()
{
    if (!s_instance)
        s_instance = new GlanceProvider();
    return s_instance;
}

GlanceProvider::GlanceProvider(QObject *parent)
    : QObject(parent)
    , m_shellServiceWatcher(new QDBusServiceWatcher(
          QStringLiteral("org.bolideos.Glances"),
          QDBusConnection::sessionBus(),
          QDBusServiceWatcher::WatchForRegistration,
          this))
    , m_shellPublishTimer(new QTimer(this))
    , m_shellInterface(nullptr)
{
    s_instance = this;
    m_shellPublishTimer->setSingleShot(true);
    m_shellPublishTimer->setInterval(250);
    connect(
        m_shellPublishTimer,
        &QTimer::timeout,
        this,
        &GlanceProvider::publishAllToShell);
    connect(
        m_shellServiceWatcher,
        &QDBusServiceWatcher::serviceRegistered,
        this,
        [this](const QString &) {
            delete m_shellInterface;
            m_shellInterface = nullptr;
            if (!m_shellPublishTimer->isActive())
                m_shellPublishTimer->start();
        });
}

GlanceProvider::~GlanceProvider()
{
    if (s_instance == this)
        s_instance = nullptr;
}

bool GlanceProvider::registerService()
{
    QDBusConnection bus = QDBusConnection::sessionBus();

    if (!bus.registerObject(QStringLiteral("/org/bolide/fitness/Glances"),
                            this,
                            QDBusConnection::ExportAllSlots
                            | QDBusConnection::ExportAllSignals
                            | QDBusConnection::ExportAllProperties)) {
        qWarning("GlanceProvider: failed to register D-Bus object: %s",
                 qPrintable(bus.lastError().message()));
        return false;
    }

    /* Service name is shared with CompanionService (org.bolide.fitness.*) */
    if (!bus.registerService(QStringLiteral("org.bolide.fitness.Glances"))) {
        qWarning("GlanceProvider: failed to register D-Bus service: %s",
                 qPrintable(bus.lastError().message()));
        return false;
    }

    publishAllToShell();
    return true;
}

QVariantList GlanceProvider::allGlances() const
{
    QVariantList list;
    for (auto it = m_glances.constBegin(); it != m_glances.constEnd(); ++it)
        list.append(it.value());
    std::sort(
        list.begin(), list.end(),
        [](const QVariant &left, const QVariant &right) {
            return left.toMap().value(
                       QStringLiteral("sortOrder"), 0)
                       .toInt()
                < right.toMap().value(
                      QStringLiteral("sortOrder"), 0)
                      .toInt();
        });
    return list;
}

QVariantMap GlanceProvider::glance(const QString &screenId) const
{
    return m_glances.value(screenId);
}

void GlanceProvider::updateGlance(const QString &screenId,
                                  const QVariantMap &data)
{
    QVariantMap g = VariantClean::withoutEmpty(data);
    g[QStringLiteral("id")] = screenId;
    if (m_glances.value(screenId) == g)
        return;
    m_glances[screenId] = g;
    emit glanceUpdated(screenId, g);
    emit glancesChanged();

    if (!m_shellPublishTimer->isActive())
        m_shellPublishTimer->start();
}

void GlanceProvider::removeGlance(const QString &screenId)
{
    if (m_glances.remove(screenId) > 0) {
        emit glancesChanged();

        // Tell shell to remove this glance
        if (QDBusInterface *shell = shellInterface())
            shell->asyncCall(
                QStringLiteral("removeGlance"),
                QStringLiteral("org.bolide.fitness"),
                screenId);
    }
}

void GlanceProvider::pushToShell(const QString &screenId,
                                 const QVariantMap &data)
{
    QDBusInterface *shell = shellInterface();
    if (!shell)
        return;

    // Add desktop file so the shell can map this app in the launcher list
    QVariantMap enriched = data;
    enriched[QStringLiteral("desktopFile")] = QStringLiteral("bolide-fitness.desktop");

    shell->asyncCall(
        QStringLiteral("registerGlance"),
        QStringLiteral("org.bolide.fitness"),
        screenId,
        enriched);
}

void GlanceProvider::publishAllToShell()
{
    for (auto it = m_glances.constBegin();
         it != m_glances.constEnd(); ++it) {
        pushToShell(it.key(), it.value());
    }
}

QDBusInterface *GlanceProvider::shellInterface()
{
    if (!m_shellInterface) {
        m_shellInterface = new QDBusInterface(
            QStringLiteral("org.bolideos.Glances"),
            QStringLiteral("/org/bolideos/Glances"),
            QStringLiteral("org.bolideos.Glances"),
            QDBusConnection::sessionBus(),
            this);
    }
    return m_shellInterface->isValid()
        ? m_shellInterface
        : nullptr;
}
