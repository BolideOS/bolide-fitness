/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "healthsummarymanager.h"

#include "core/workoutbackend.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

namespace {

const qint64 CACHE_MS = 30000;

} // namespace

HealthSummaryManager::HealthSummaryManager(QObject *parent)
    : QObject(parent)
    , m_backend(nullptr)
    , m_loading(false)
    , m_status(QStringLiteral("idle"))
    , m_nextRequestId(0)
    , m_pendingRequestId(0)
    , m_fetchedAtMs(0)
{
}

void HealthSummaryManager::setWorkoutBackend(
    WorkoutBackend *backend)
{
    if (m_backend == backend)
        return;
    if (m_backend)
        disconnect(m_backend, nullptr, this, nullptr);
    m_backend = backend;
    m_pendingRequestId = 0;
    m_fetchedAtMs = 0;
    if (m_loading) {
        m_loading = false;
        emit loadingChanged();
    }
    if (!m_backend) {
        m_summary.clear();
        emit summaryChanged();
        publishStatus(
            QStringLiteral("unavailable"),
            QStringLiteral(
                "Powerd health summary is unavailable"));
        return;
    }
    connect(
        m_backend, &WorkoutBackend::availabilityChanged,
        this,
        &HealthSummaryManager::
            onBackendAvailabilityChanged);
    connect(
        m_backend, &WorkoutBackend::healthSummaryReply,
        this,
        &HealthSummaryManager::onHealthSummaryReply);
}

bool HealthSummaryManager::available() const
{
    return (m_status == QLatin1String("ready")
            || m_status == QLatin1String("empty"))
        && !m_summary.isEmpty();
}

int HealthSummaryManager::heartRate() const
{
    return m_summary.value(
        QStringLiteral("heart_rate"))
        .toMap()
        .value(QStringLiteral("bpm"))
        .toInt();
}

int HealthSummaryManager::dailySteps() const
{
    return m_summary.value(
        QStringLiteral("steps"))
        .toMap()
        .value(QStringLiteral("total"))
        .toInt();
}

int HealthSummaryManager::recentSteps() const
{
    return m_summary.value(
        QStringLiteral("activity"))
        .toMap()
        .value(QStringLiteral("recent_steps"))
        .toInt();
}

QString HealthSummaryManager::activityState() const
{
    return m_summary.value(
        QStringLiteral("activity"))
        .toMap()
        .value(
            QStringLiteral("state"),
            QStringLiteral("unknown"))
        .toString();
}

double HealthSummaryManager::activityConfidence() const
{
    return m_summary.value(
        QStringLiteral("activity"))
        .toMap()
        .value(QStringLiteral("confidence"))
        .toDouble();
}

QVariantMap HealthSummaryManager::sleep() const
{
    return m_summary.value(
        QStringLiteral("sleep")).toMap();
}

void HealthSummaryManager::refresh(bool force)
{
    if (m_loading)
        return;
    const qint64 nowMs =
        QDateTime::currentMSecsSinceEpoch();
    if (!force && cacheIsFresh(nowMs))
        return;
    if (!m_backend
            || !m_backend->isAvailable()) {
        m_summary.clear();
        emit summaryChanged();
        publishStatus(
            QStringLiteral("unavailable"),
            QStringLiteral(
                "Powerd health summary is unavailable"));
        return;
    }

    const quint64 requestId = ++m_nextRequestId;
    m_pendingRequestId = requestId;
    setLoading(true);
    publishStatus(
        QStringLiteral("loading"),
        QStringLiteral(
            "Reading persisted health summary..."));
    if (!m_backend->requestHealthSummary(requestId)) {
        m_pendingRequestId = 0;
        setLoading(false);
        publishStatus(
            QStringLiteral("unavailable"),
            m_backend->lastError().isEmpty()
                ? QStringLiteral(
                    "Powerd health summary is unavailable")
                : m_backend->lastError());
    }
}

void HealthSummaryManager::onBackendAvailabilityChanged(
    bool available)
{
    if (available)
        return;
    m_pendingRequestId = 0;
    m_fetchedAtMs = 0;
    setLoading(false);
    m_summary.clear();
    emit summaryChanged();
    publishStatus(
        QStringLiteral("unavailable"),
        QStringLiteral(
            "Powerd health summary is unavailable"));
}

void HealthSummaryManager::onHealthSummaryReply(
    quint64 requestId, bool succeeded,
    const QString &json, const QString &error)
{
    if (requestId != m_pendingRequestId)
        return;
    m_pendingRequestId = 0;
    setLoading(false);
    if (!succeeded) {
        m_summary.clear();
        emit summaryChanged();
        publishStatus(
            QStringLiteral("unavailable"),
            error.isEmpty()
                ? QStringLiteral(
                    "Powerd health summary is unavailable")
                : error);
        return;
    }

    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(
            json.toUtf8(), &parseError);
    if (parseError.error != QJsonParseError::NoError
            || !document.isObject()) {
        m_summary.clear();
        emit summaryChanged();
        publishStatus(
            QStringLiteral("invalid"),
            QStringLiteral(
                "Powerd returned an invalid health summary"));
        return;
    }
    const QVariantMap parsed =
        document.object().toVariantMap();
    const QString topLevelError =
        parsed.value(QStringLiteral("error")).toString();
    if (parsed.value(QStringLiteral("version")).toInt() == 1
            && !parsed.value(
                QStringLiteral("available")).toBool()
            && !topLevelError.isEmpty()) {
        m_summary.clear();
        m_fetchedAtMs =
            QDateTime::currentMSecsSinceEpoch();
        emit summaryChanged();
        publishStatus(
            QStringLiteral("unavailable"), topLevelError);
        return;
    }
    if (parsed.value(QStringLiteral("version")).toInt() != 1
            || !parsed.value(
                QStringLiteral("steps")).canConvert<QVariantMap>()
            || !parsed.value(
                QStringLiteral("heart_rate")).canConvert<QVariantMap>()
            || !parsed.value(
                QStringLiteral("activity")).canConvert<QVariantMap>()
            || !parsed.value(
                QStringLiteral("sleep")).canConvert<QVariantMap>()) {
        m_summary.clear();
        emit summaryChanged();
        publishStatus(
            QStringLiteral("invalid"),
            QStringLiteral(
                "Powerd returned an incomplete health summary"));
        return;
    }

    m_summary = parsed;
    m_fetchedAtMs =
        QDateTime::currentMSecsSinceEpoch();
    emit summaryChanged();
    publishStatus(
        parsed.value(
            QStringLiteral("available")).toBool()
            ? QStringLiteral("ready")
            : QStringLiteral("empty"),
        parsed.value(
            QStringLiteral("available")).toBool()
            ? QStringLiteral(
                "Persisted powerd health summary loaded")
            : QStringLiteral(
                "No persisted health summary yet"));
}

void HealthSummaryManager::publishStatus(
    const QString &status, const QString &message)
{
    if (m_status != status) {
        m_status = status;
        emit statusChanged();
    }
    if (m_statusMessage != message) {
        m_statusMessage = message;
        emit statusMessageChanged();
    }
}

void HealthSummaryManager::setLoading(bool loading)
{
    if (m_loading == loading)
        return;
    m_loading = loading;
    emit loadingChanged();
}

bool HealthSummaryManager::cacheIsFresh(
    qint64 nowMs) const
{
    return m_fetchedAtMs > 0
        && nowMs >= m_fetchedAtMs
        && nowMs - m_fetchedAtMs < CACHE_MS;
}
