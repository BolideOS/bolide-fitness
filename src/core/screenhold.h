/*
 * Copyright (C) 2027 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Keeps the screen on while something short is being measured, with one of
 * powerd's display leases. The lease ends by itself after `ttlMs`, so a crash
 * cannot leave the screen on. The side button still turns the screen off.
 */

#ifndef SCREENHOLD_H
#define SCREENHOLD_H

#include <QDBusConnection>
#include <QObject>
#include <QString>

class ScreenHold : public QObject
{
    Q_OBJECT

public:
    ScreenHold(const QDBusConnection &bus, const QString &purpose, int ttlMs,
               QObject *parent = nullptr);
    ~ScreenHold() override;

    void setHeld(bool held);

private:
    void acquire();
    void release();

    QDBusConnection m_bus;
    QString m_purpose;
    int m_ttlMs;
    bool m_held = false;
    bool m_pending = false;
    QString m_leaseId;
};

#endif // SCREENHOLD_H
