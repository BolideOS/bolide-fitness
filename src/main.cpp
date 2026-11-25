/*
 * bolide-fitness – Modular fitness & health application for BolideOS
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QLocale>
#include <QQuickView>
#include <QScreen>
#include <QScopedPointer>

#include <asteroidapp.h>

#include "fitnessruntime.h"

int main(int argc, char *argv[])
{
    if (QLocale().name() == QStringLiteral("C"))
        QLocale::setDefault(QLocale(
            QStringLiteral("en_GB")));
    QScopedPointer<QGuiApplication> app(
        AsteroidApp::application(argc, argv));

    QCommandLineParser commandLine;
    commandLine.addHelpOption();
    commandLine.addOption(QCommandLineOption(
        QStringLiteral("simulate-sensors"),
        QStringLiteral(
            "Use explicitly labeled in-process simulated workout "
            "and sensor data.")));
    commandLine.process(*app);

    BolideFitness::FitnessRuntime runtime(
        BolideFitness::FitnessRuntime::Options::fromEnvironment(
            commandLine.isSet(
                QStringLiteral("simulate-sensors"))));
    if (!runtime.initialize()) {
        qCritical(
            "bolide-fitness: runtime initialization failed");
        return 1;
    }

    QScopedPointer<QQuickView> view(
        AsteroidApp::createView());
    view->setSource(
        BolideFitness::FitnessRuntime::
            standaloneQmlEntryUrl());
    runtime.attachWindow(view.data());
    view->resize(app->primaryScreen()->size());
    view->show();

    return app->exec();
}
