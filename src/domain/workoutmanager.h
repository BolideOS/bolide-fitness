/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef WORKOUTMANAGER_H
#define WORKOUTMANAGER_H

#include <QElapsedTimer>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QMap>
#include <QVariantList>
#include <QVariantMap>
#include "../core/workoutbackend.h"

class MGConfItem;
class Database;
class HealthRecordManager;
class PluginRegistry;
class QQmlEngine;
class QJSEngine;

/**
 * @brief QML-facing client for the workout state owned by bolide-powerd.
 *
 * A fitness process never owns workout timers, sensor leases, GPS, or workout
 * persistence. Powerd acknowledgements and state snapshots are the only
 * sources that may transition this UI model.
 */
class WorkoutManager : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool active READ active NOTIFY activeChanged)
    Q_PROPERTY(bool paused READ paused NOTIFY pausedChanged)
    // The workout is on its way up: powerd is still switching sensors on.
    Q_PROPERTY(bool starting READ starting NOTIFY startingChanged)
    // "off", "searching", "no_signal", "failed" or "fix"
    Q_PROPERTY(QString gpsState READ gpsState NOTIFY gpsStateChanged)
    Q_PROPERTY(QString workoutType READ workoutType NOTIFY workoutTypeChanged)
    Q_PROPERTY(QString workoutName READ workoutName NOTIFY workoutTypeChanged)
    Q_PROPERTY(QString workoutIcon READ workoutIcon NOTIFY workoutTypeChanged)
    Q_PROPERTY(QString sessionId READ sessionId NOTIFY sessionIdChanged)
    Q_PROPERTY(int elapsedSeconds READ elapsedSeconds NOTIFY elapsedSecondsChanged)
    Q_PROPERTY(int heartRate READ heartRate NOTIFY heartRateChanged)
    // The rate comes from a Bluetooth chest strap, not from the watch.
    Q_PROPERTY(bool heartRateFromStrap READ heartRateFromStrap NOTIFY heartRateChanged)
    Q_PROPERTY(double distance READ distance NOTIFY distanceChanged)
    Q_PROPERTY(double elevationGain READ elevationGain NOTIFY elevationChanged)
    Q_PROPERTY(float currentAltitude READ currentAltitude NOTIFY elevationChanged)
    // Metres, evenly spread over the workout so far.
    Q_PROPERTY(QVariantList elevationHistory READ elevationHistory NOTIFY elevationHistoryChanged)
    Q_PROPERTY(int calories READ calories NOTIFY caloriesChanged)
    Q_PROPERTY(int steps READ steps NOTIFY stepsChanged)
    Q_PROPERTY(double latitude READ latitude NOTIFY positionChanged)
    Q_PROPERTY(double longitude READ longitude NOTIFY positionChanged)
    Q_PROPERTY(float currentPace READ currentPace NOTIFY paceChanged)
    Q_PROPERTY(float currentSpeed READ currentSpeed NOTIFY paceChanged)
    Q_PROPERTY(QVariantList hrHistory READ hrHistory NOTIFY hrHistoryChanged)
    Q_PROPERTY(QString activeProfileId READ activeProfileId NOTIFY activeProfileIdChanged)
    Q_PROPERTY(QVariantMap lastMetrics READ lastMetrics NOTIFY metricsChanged)

    Q_PROPERTY(bool backendAvailable READ backendAvailable NOTIFY backendAvailabilityChanged)
    Q_PROPERTY(bool powerdAvailable READ powerdAvailable NOTIFY backendAvailabilityChanged)
    Q_PROPERTY(bool displayVisible READ displayVisible NOTIFY displayVisibleChanged)
    Q_PROPERTY(bool statePollingActive READ statePollingActive NOTIFY statePollingActiveChanged)
    Q_PROPERTY(bool simulated READ simulated NOTIFY backendModeChanged)
    Q_PROPERTY(bool persistenceAuthoritative READ persistenceAuthoritative NOTIFY persistenceAuthoritativeChanged)
    Q_PROPERTY(bool reconciling READ reconciling NOTIFY reconciliationChanged)
    Q_PROPERTY(bool mutationOffline READ mutationOffline NOTIFY mutationOfflineChanged)
    Q_PROPERTY(bool canMutate READ canMutate NOTIFY canMutateChanged)
    Q_PROPERTY(QString operationState READ operationState NOTIFY operationStateChanged)
    Q_PROPERTY(QString dataSource READ dataSource NOTIFY dataSourceChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY lastErrorChanged)

    Q_PROPERTY(QVariantList workoutTypes READ workoutTypes NOTIFY workoutTypesChanged)
    Q_PROPERTY(QVariantList recentWorkouts READ recentWorkouts NOTIFY recentWorkoutsChanged)
    Q_PROPERTY(QVariantList profileOptions READ availableProfiles NOTIFY profileDataChanged)
    Q_PROPERTY(bool profileDataReady READ profileDataReady NOTIFY profileDataChanged)

public:
    static QObject *qmlInstance(QQmlEngine *engine, QJSEngine *scriptEngine);
    static WorkoutManager *instance();

    explicit WorkoutManager(QObject *parent = nullptr);
    ~WorkoutManager() override = default;

    void setWorkoutBackend(WorkoutBackend *backend);
    void setDatabase(Database *database);
    void setHealthRecordManager(HealthRecordManager *manager);
    void setPluginRegistry(PluginRegistry *registry);

    bool active() const { return m_active; }
    bool paused() const { return m_paused; }
    QString workoutType() const { return m_workoutType; }
    QString workoutName() const;
    QString workoutIcon() const;
    QString sessionId() const { return m_sessionId; }
    int elapsedSeconds() const { return m_elapsedSeconds; }
    int heartRate() const { return m_heartRate; }
    bool heartRateFromStrap() const { return m_heartRateFromStrap; }
    double distance() const { return m_distance; }
    double elevationGain() const { return m_elevationGain; }
    float currentAltitude() const { return m_currentAltitude; }
    QVariantList elevationHistory() const { return m_elevationHistory; }
    bool starting() const { return m_starting; }
    QString gpsState() const { return m_gpsState; }
    int calories() const { return m_calories; }
    int steps() const { return m_steps; }
    double latitude() const { return m_latitude; }
    double longitude() const { return m_longitude; }
    float currentPace() const { return m_currentPace; }
    float currentSpeed() const { return m_currentSpeed; }
    QVariantList hrHistory() const { return m_hrHistory; }
    QString activeProfileId() const { return m_activeProfileId; }
    QVariantMap lastMetrics() const { return m_lastMetrics; }

    bool backendAvailable() const;
    bool powerdAvailable() const;
    bool displayVisible() const { return m_displayVisible; }
    bool statePollingActive() const { return m_statePollTimer->isActive(); }
    bool simulated() const;
    bool persistenceAuthoritative() const { return m_persistenceAuthoritative; }
    bool reconciling() const { return m_reconciling; }
    bool mutationOffline() const { return m_mutationOffline; }
    bool canMutate() const;
    QString operationState() const { return m_operationState; }
    QString dataSource() const { return m_dataSource; }
    QString lastError() const { return m_lastError; }

    QVariantList workoutTypes() const;
    QVariantList recentWorkouts() const;
    bool profileDataReady() const { return m_profileDataReady; }

    Q_INVOKABLE bool startWorkout(const QString &type);
    Q_INVOKABLE bool pauseWorkout();
    Q_INVOKABLE bool resumeWorkout();
    Q_INVOKABLE bool stopWorkout();
    Q_INVOKABLE bool refreshWorkoutState(bool liveOnly = false);
    Q_INVOKABLE bool refreshProfileData();

    Q_INVOKABLE void setDisplayVisible(bool visible);
    Q_INVOKABLE QString profileForWorkout(const QString &workoutType);
    Q_INVOKABLE bool setProfileForWorkout(const QString &workoutType,
                                          const QString &profileId);
    Q_INVOKABLE QVariantList availableProfiles();
    Q_INVOKABLE QStringList dataScreensForWorkout(const QString &workoutType);
    Q_INVOKABLE QVariantMap dataScreenDefinition(
        const QString &screenId);

    Q_INVOKABLE QVariantMap userProfile();
    Q_INVOKABLE bool setUserProfile(const QVariantMap &profile);

signals:
    void activeChanged();
    void pausedChanged();
    void startingChanged();
    void gpsStateChanged();
    void workoutTypeChanged();
    void sessionIdChanged();
    void elapsedSecondsChanged();
    void heartRateChanged();
    void distanceChanged();
    void elevationChanged();
    void elevationHistoryChanged();
    void caloriesChanged();
    void stepsChanged();
    void positionChanged();
    void paceChanged();
    void hrHistoryChanged();
    void activeProfileIdChanged();
    void metricsChanged();
    void workoutTypesChanged();
    void recentWorkoutsChanged();

    void backendAvailabilityChanged();
    void displayVisibleChanged();
    void statePollingActiveChanged();
    void backendModeChanged();
    void persistenceAuthoritativeChanged();
    void dataSourceChanged();
    void lastErrorChanged();
    void reconciliationChanged();
    void canMutateChanged();
    void mutationOfflineChanged();
    void operationStateChanged();
    void profileDataChanged();

    void workoutError(const QString &error);
    void authoritativeWorkoutCompleted(
        const QString &sessionId, const QVariantMap &summary);

private slots:
    void onStatePoll();
    void onClockTick();
    void onBackendAvailabilityChanged(bool available);
    void onWorkoutStateChanged(const QString &json);
    void onPowerdActiveProfileChanged(const QString &id, const QString &name);

private:
    enum PendingMutation {
        NoPendingMutation,
        PendingStart,
        PendingPause,
        PendingResume,
        PendingStop,
        PendingProfile,
        PendingProfileForStart
    };

    static QVariantList jsonArrayToVariantList(const QJsonArray &array);
    bool ensureBackend(const QString &operation);
    QString resolveProfileForWorkout(
        const QString &workoutType, bool refreshIfNeeded);
    bool parseWorkoutProfiles(
        const QString &json, QMap<QString, QString> &profiles) const;
    bool parseAvailableProfiles(
        const QString &json, QVariantList &profiles) const;
    bool applyWorkoutStateJson(const QString &json);
    void applyAcknowledgedStart(const QString &type, const QString &policyId);
    void applyAcknowledgedPause();
    void applyAcknowledgedResume();
    void applyAcknowledgedStop();
    bool handleMutationResult(
        const WorkoutBackend::CallResult &result,
        PendingMutation pendingMutation,
        const QString &type = QString(),
        const QString &profileId = QString());
    void beginReconciliation(PendingMutation mutation,
                             const QString &type,
                             const QString &profileId);
    void finishReconciliation(bool succeeded);
    bool resolvePendingFromAuthoritativeState();
    void setMutationOffline(bool offline);
    void setOperationState(const QString &state);
    void resetLiveState();
    void setStarting(bool starting);
    void setGpsState(const QString &state);
    void setLastError(const QString &error);
    void updatePolling();
    void publishGlance();
    void clearGlance();

    static WorkoutManager *s_instance;

    WorkoutBackend *m_backend;
    Database *m_database;
    HealthRecordManager *m_healthRecords;
    PluginRegistry *m_pluginRegistry;
    QTimer *m_statePollTimer;
    QTimer *m_clockTimer;
    QElapsedTimer m_sinceElapsedRead;
    qint64 m_elapsedReadMs;
    QElapsedTimer m_lastStateRefresh;
    QMap<QString, QString> m_workoutProfiles;
    QVariantList m_availableProfiles;
    mutable QVariantList m_recentWorkoutsCache;

    bool m_displayVisible;
    bool m_profileDataReady;
    mutable bool m_recentWorkoutsDirty;
    bool m_operationInProgress;
    bool m_reconciling;
    bool m_mutationOffline;
    PendingMutation m_pendingMutation;
    QString m_pendingMutationType;
    QString m_pendingProfileId;
    QString m_pendingSessionId;
    bool m_lastReconciliationSucceeded;
    QString m_operationState;
    bool m_active;
    bool m_paused;
    bool m_starting;
    QString m_gpsState;
    bool m_persistenceAuthoritative;
    QString m_dataSource;
    QString m_sessionId;
    QString m_workoutType;
    QString m_lastError;
    int m_elapsedSeconds;
    int m_heartRate;
    bool m_heartRateFromStrap = false;
    double m_distance;
    double m_elevationGain;
    float m_currentAltitude;
    QVariantList m_elevationHistory;
    int m_calories;
    int m_steps;
    double m_latitude;
    double m_longitude;
    float m_currentPace;
    float m_currentSpeed;
    QVariantList m_hrHistory;
    QString m_activeProfileId;
    QVariantMap m_lastMetrics;
    QVariantList m_powerdHistory;
    QString m_completionCandidateSession;
    QString m_lastCompletedSession;

    MGConfItem *m_glanceTitle;
    MGConfItem *m_glanceValue;
    MGConfItem *m_glanceSubtitle;
    MGConfItem *m_glanceGraph;
    MGConfItem *m_glanceColors;
    MGConfItem *m_glanceTimestamp;
};

#endif
