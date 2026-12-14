/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "sensors/sensorlabbackend.h"

// Defined out of line so that the build generates the Qt meta object for the
// header next to this file.
SensorLabBackend::SensorLabBackend(QObject *parent)
    : QObject(parent)
{
}

SensorLabBackend::~SensorLabBackend() = default;
