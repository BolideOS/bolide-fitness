/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef WORKOUTIMPORTMANAGER_H
#define WORKOUTIMPORTMANAGER_H

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

class WorkoutImportSpool;
class WorkoutBackend;

/**
 * Durable, non-authoritative companion import outbox.
 *
 * Entries are removed only after powerd returns an authoritative idempotent
 * acknowledgement. Pending and failed entries remain readable/exportable.
 */
class WorkoutImportManager : public QObject
{
    Q_OBJECT

public:
    explicit WorkoutImportManager(QObject *parent = nullptr);

    void setSpool(WorkoutImportSpool *spool);
    void setWorkoutBackend(WorkoutBackend *backend);

    Q_INVOKABLE QVariantMap enqueueWorkout(
        const QVariantMap &workout, const QVariantList &samples);
    Q_INVOKABLE QVariantMap replayPendingImports(int limit = 100);
    QVariantList pendingWorkouts(int limit = 100);
    QVariantMap queuedWorkout(qint64 recordId);
    QVariantList queuedWorkoutSamples(qint64 recordId);
    bool markGadgetbridgeSynced(qint64 recordId);

    int pendingCount();

signals:
    void importStateChanged(const QString &idempotencyKey,
                            const QString &state);
    void workoutImported(const QString &sessionId,
                         const QVariantMap &workout);

private slots:
    void onBackendAvailabilityChanged(bool available);

private:
    QVariantMap replayOne(qint64 queueId);
    QString idempotencyKeyFor(const QString &payloadJson,
                              const QVariantMap &workout) const;

    WorkoutImportSpool *m_spool;
    WorkoutBackend *m_backend;
};

#endif
