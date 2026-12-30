/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef BOLIDE_FITNESS_RUNTIME_H
#define BOLIDE_FITNESS_RUNTIME_H

#include <QObject>
#include <QString>
#include <QUrl>

class QQuickWindow;

class WorkoutManager;

namespace BolideFitness {

class FitnessRuntimePrivate;

class FitnessRuntime : public QObject
{
    Q_OBJECT
    Q_DISABLE_COPY(FitnessRuntime)

public:
    struct Options {
        QString configDirectory;
        QString modelDirectory;
        QString dataDirectory;
        QString translationDirectory;
        bool simulateSensors = false;
        bool serialStartup = false;

        static Options fromEnvironment(
            bool simulationEnabled = false);
    };

    explicit FitnessRuntime(
        const Options &options, QObject *parent = nullptr);
    ~FitnessRuntime() override;

    bool initialize();
    void shutdown();

    bool isInitialized() const;
    bool isFirstFramePresented() const;

    static QUrl qmlEntryUrl();
    static QUrl standaloneQmlEntryUrl();
    static QUrl glanceCardQmlEntryUrl();
    static bool registerQmlTypes();

    void attachWindow(QQuickWindow *window);
    Q_INVOKABLE void setDisplayVisible(bool visible);
    Q_INVOKABLE void refreshGlances();
    Q_INVOKABLE void requestGlance(
        const QString &pageId);
    void firstFramePresented();

    WorkoutManager *workoutManager() const;
    bool workoutActive() const;

signals:
    void initialized();
    void firstFrameShown();
    void deferredInitializationComplete();
    void displayVisibleChanged(bool visible);
    void glanceRequested(const QString &pageId);
    void workoutActiveChanged();

private:
    bool loadTranslations();
    void initializeGlanceModels();
    void publishGlanceModels();
    void runDeferredTask();
    void initializeDeferredAudit();
    void updateDisplayVisibility();

    FitnessRuntimePrivate *d_ptr;
    Q_DECLARE_PRIVATE(FitnessRuntime)
};

} // namespace BolideFitness

#endif
