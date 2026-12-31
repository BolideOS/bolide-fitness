/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef WORKOUTBACKEND_H
#define WORKOUTBACKEND_H

#include <QDBusConnection>
#include <QDBusServiceWatcher>
#include <QJsonArray>
#include <QMap>
#include <QObject>
#include <QString>
#include <QVariantList>

class WorkoutBackend : public QObject
{
    Q_OBJECT

public:
    struct CallResult {
        enum Status {
            Succeeded,
            Rejected,
            Ambiguous,
            Unavailable
        };

        Status status;
        QString error;
        QString response;
        QString stage;

        bool succeeded() const { return status == Succeeded; }
        bool ambiguous() const { return status == Ambiguous; }

        static CallResult result(Status status,
                                 const QString &error = QString(),
                                 const QString &stage = QString())
        {
            CallResult value;
            value.status = status;
            value.error = error;
            value.stage = stage;
            return value;
        }
    };

    explicit WorkoutBackend(QObject *parent = nullptr)
        : QObject(parent)
    {
    }

    ~WorkoutBackend() override = default;

    virtual bool isAvailable() const = 0;
    virtual bool isSimulated() const = 0;
    virtual QString lastError() const = 0;

    virtual CallResult startWorkout(const QString &type,
                                    const QString &policyId) = 0;
    virtual CallResult pauseWorkout() = 0;
    virtual CallResult resumeWorkout() = 0;
    virtual CallResult stopWorkout() = 0;

    virtual bool getWorkoutState(QString &json) = 0;
    // The same state without the past workouts and samples.
    virtual bool getLiveWorkoutState(QString &json)
    {
        return getWorkoutState(json);
    }
    virtual bool getWorkoutProfiles(QString &json) = 0;
    virtual CallResult setWorkoutProfile(const QString &type,
                                         const QString &profileId) = 0;
    virtual bool getProfiles(QString &json) = 0;
    virtual CallResult importWorkout(const QString &payloadJson) = 0;
    virtual bool getRecentWorkoutJson(int limit, QString &json) = 0;
    virtual bool getWorkoutJson(const QString &sessionId,
                                QString &json) = 0;
    virtual bool getWorkoutSamplesJson(
        const QString &sessionId, int offset, int limit,
        QString &json)
    {
        Q_UNUSED(sessionId);
        Q_UNUSED(offset);
        Q_UNUSED(limit);
        Q_UNUSED(json);
        return false;
    }
    virtual CallResult importLegacyHealthBatch(
        const QString &payloadJson)
    {
        Q_UNUSED(payloadJson);
        return CallResult::result(
            CallResult::Unavailable,
            QStringLiteral(
                "Generic health authority is unavailable"),
            QStringLiteral("import_legacy_health"));
    }
    virtual bool getImportedHealthRecord(
        const QString &destinationId, QString &json)
    {
        Q_UNUSED(destinationId);
        Q_UNUSED(json);
        return false;
    }
    virtual bool getImportedHealthRecords(
        const QString &kind, int offset, int limit, QString &json)
    {
        Q_UNUSED(kind);
        Q_UNUSED(offset);
        Q_UNUSED(limit);
        Q_UNUSED(json);
        return false;
    }
    virtual bool requestImportedHealthRecords(
        quint64 requestId,
        const QString &kind, int offset, int limit)
    {
        Q_UNUSED(requestId);
        Q_UNUSED(kind);
        Q_UNUSED(offset);
        Q_UNUSED(limit);
        return false;
    }
    virtual bool requestHealthLatest(
        quint64 requestId,
        const QString &metric, int count)
    {
        Q_UNUSED(requestId);
        Q_UNUSED(metric);
        Q_UNUSED(count);
        return false;
    }
    // Bucketed powerd aggregates ({ts,min,max,avg,count} rows). Replies on
    // healthDataReply(); callers must use request ids that cannot collide
    // with HealthHistoryManager's small counters.
    virtual bool requestHealthAggregated(
        quint64 requestId, const QString &metric,
        qint64 fromMs, qint64 toMs, int bucketMinutes)
    {
        Q_UNUSED(requestId);
        Q_UNUSED(metric);
        Q_UNUSED(fromMs);
        Q_UNUSED(toMs);
        Q_UNUSED(bucketMinutes);
        return false;
    }
    virtual bool requestHealthSummary(quint64 requestId)
    {
        Q_UNUSED(requestId);
        return false;
    }

    bool getAuthoritativeRecentWorkouts(
        int limit, QVariantList &workouts);
    bool getAuthoritativeWorkout(
        const QString &sessionId, QVariantMap &reply);
    static QVariantMap normalizedWorkout(const QVariantMap &workout);
    static QString stableWorkoutIdentity(const QVariantMap &workout);
    static QVariantList decodedWorkoutSamples(
        const QVariantMap &workoutReply);
    static QVariantList decodedGpsSamples(
        const QVariantMap &workoutReply);

    virtual void setStateUpdatesEnabled(bool enabled) = 0;

signals:
    void availabilityChanged(bool available);
    void workoutStateChanged(const QString &json);
    void activeProfileChanged(const QString &id, const QString &name);
    void importedHealthRecordsReply(
        quint64 requestId, bool succeeded,
        const QString &json, const QString &error);
    void healthDataReply(
        quint64 requestId, bool succeeded,
        const QString &json, const QString &error);
    void healthSummaryReply(
        quint64 requestId, bool succeeded,
        const QString &json, const QString &error);
};

class PowerdWorkoutBackend : public WorkoutBackend
{
    Q_OBJECT

public:
    explicit PowerdWorkoutBackend(QObject *parent = nullptr);
    ~PowerdWorkoutBackend() override;

    bool isAvailable() const override { return m_available; }
    bool isSimulated() const override { return false; }
    QString lastError() const override { return m_lastError; }

    CallResult startWorkout(const QString &type,
                            const QString &policyId) override;
    CallResult pauseWorkout() override;
    CallResult resumeWorkout() override;
    CallResult stopWorkout() override;

    bool getWorkoutState(QString &json) override;
    bool getLiveWorkoutState(QString &json) override;
    bool getWorkoutProfiles(QString &json) override;
    CallResult setWorkoutProfile(const QString &type,
                                 const QString &profileId) override;
    bool getProfiles(QString &json) override;
    CallResult importWorkout(const QString &payloadJson) override;
    bool getRecentWorkoutJson(int limit, QString &json) override;
    bool getWorkoutJson(const QString &sessionId, QString &json) override;
    bool getWorkoutSamplesJson(
        const QString &sessionId, int offset, int limit,
        QString &json) override;
    CallResult importLegacyHealthBatch(
        const QString &payloadJson) override;
    bool getImportedHealthRecord(
        const QString &destinationId, QString &json) override;
    bool getImportedHealthRecords(
        const QString &kind, int offset, int limit,
        QString &json) override;
    bool requestImportedHealthRecords(
        quint64 requestId,
        const QString &kind, int offset, int limit) override;
    bool requestHealthLatest(
        quint64 requestId,
        const QString &metric, int count) override;
    bool requestHealthAggregated(
        quint64 requestId, const QString &metric,
        qint64 fromMs, qint64 toMs, int bucketMinutes) override;
    bool requestHealthSummary(quint64 requestId) override;

    void setStateUpdatesEnabled(bool enabled) override;

private slots:
    void onServiceRegistered(const QString &service);
    void onServiceUnregistered(const QString &service);
    void onWorkoutStateChanged(const QString &json);
    void onActiveProfileChanged(const QString &id, const QString &name);

private:
    void refreshInterface();
    void disconnectStateSignals();
    void connectStateSignals();
    void setAvailable(bool available, const QString &error = QString());
    CallResult callBool(const QString &method,
                        const QVariantList &arguments = QVariantList());
    CallResult callString(const QString &method, QString &result,
                          const QVariantList &arguments = QVariantList());
    bool getString(const QString &method, QString &result,
                   const QVariantList &arguments = QVariantList());

    QDBusConnection m_bus;
    QDBusServiceWatcher m_serviceWatcher;
    bool m_available;
    bool m_stateUpdatesEnabled;
    bool m_stateSignalsConnected;
    QString m_lastError;
};

class SimulatedWorkoutBackend : public WorkoutBackend
{
    Q_OBJECT

public:
    explicit SimulatedWorkoutBackend(QObject *parent = nullptr);

    bool isAvailable() const override { return true; }
    bool isSimulated() const override { return true; }
    QString lastError() const override { return m_lastError; }

    CallResult startWorkout(const QString &type,
                            const QString &policyId) override;
    CallResult pauseWorkout() override;
    CallResult resumeWorkout() override;
    CallResult stopWorkout() override;

    bool getWorkoutState(QString &json) override;
    bool getWorkoutProfiles(QString &json) override;
    CallResult setWorkoutProfile(const QString &type,
                                 const QString &profileId) override;
    bool getProfiles(QString &json) override;
    CallResult importWorkout(const QString &payloadJson) override;
    bool getRecentWorkoutJson(int limit, QString &json) override;
    bool getWorkoutJson(const QString &sessionId, QString &json) override;
    bool getWorkoutSamplesJson(
        const QString &sessionId, int offset, int limit,
        QString &json) override;
    CallResult importLegacyHealthBatch(
        const QString &payloadJson) override;
    bool getImportedHealthRecord(
        const QString &destinationId, QString &json) override;
    bool getImportedHealthRecords(
        const QString &kind, int offset, int limit,
        QString &json) override;
    bool requestHealthLatest(
        quint64 requestId,
        const QString &metric, int count) override;
    bool requestHealthAggregated(
        quint64 requestId, const QString &metric,
        qint64 fromMs, qint64 toMs, int bucketMinutes) override;
    bool requestHealthSummary(quint64 requestId) override;

    void setStateUpdatesEnabled(bool enabled) override;

private:
    qint64 elapsedMilliseconds() const;
    QString buildStateJson() const;
    void emitState();

    bool m_active;
    bool m_paused;
    bool m_stateUpdatesEnabled;
    qint64 m_sessionStartMs;
    qint64 m_elapsedBeforeResumeMs;
    QString m_sessionId;
    QString m_workoutType;
    QString m_profileId;
    QString m_lastError;
    QMap<QString, QString> m_workoutProfiles;
    QJsonArray m_recentWorkouts;
};

#endif
