/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef LEGACYMIGRATIONMANAGER_H
#define LEGACYMIGRATIONMANAGER_H

#include <QObject>
#include <QVariantMap>

class Database;
class HealthRecordManager;
class WorkoutBackend;

class LegacyMigrationManager : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QVariantMap status READ status NOTIFY statusChanged)

public:
    explicit LegacyMigrationManager(
        const QString &reportDirectory, QObject *parent = nullptr);

    void setDatabase(Database *database);
    void setWorkoutBackend(WorkoutBackend *backend);
    void setHealthRecordManager(HealthRecordManager *manager);

    QVariantMap status() const { return m_status; }

    Q_INVOKABLE QVariantMap auditSource();
    QVariantMap prepareBatch(
        const QString &kind, int offset, int limit = 100);
    Q_INVOKABLE QVariantMap runNextBatch();

signals:
    void statusChanged();

private:
    bool persistReport(const QVariantMap &report,
                       const QString &filename);
    void setStatus(const QVariantMap &status);
    QVariantMap loadCheckpoint() const;
    QVariantMap importLegacyWorkout(const QVariantMap &row);

    Database *m_database;
    WorkoutBackend *m_backend;
    HealthRecordManager *m_healthRecords;
    QString m_reportDirectory;
    QVariantMap m_status;
    QVariantMap m_checkpoint;
};

#endif
