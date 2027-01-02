/*
 * Copyright (C) 2027 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <QSet>

#include "sensors/simulatedsensorlabbackend.h"

// Only injected readings count: the simulated sensor has its own timer.
class QuietBackend : public SimulatedSensorLabBackend
{
public:
    void start(const QString &id, int) override { running.insert(id); }
    void stop(const QString &id) override { running.remove(id); }
    QSet<QString> running;
};
