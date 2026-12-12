/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <QtTest>

#include "core/workoutbackend.h"
#include "domain/healthsummarymanager.h"

#include <QTimer>

class FakeSummaryBackend : public WorkoutBackend
{
    Q_OBJECT

public:
    explicit FakeSummaryBackend(QObject *parent = nullptr)
        : WorkoutBackend(parent)
    {
    }

    bool available = true;
    bool fail = false;
    bool malformed = false;
    int calls = 0;

    bool isAvailable() const override { return available; }
    bool isSimulated() const override { return false; }
    QString lastError() const override
    {
        return QStringLiteral("summary unavailable");
    }

    CallResult startWorkout(
        const QString &, const QString &) override
    {
        return CallResult::result(CallResult::Unavailable);
    }
    CallResult pauseWorkout() override
    {
        return CallResult::result(CallResult::Unavailable);
    }
    CallResult resumeWorkout() override
    {
        return CallResult::result(CallResult::Unavailable);
    }
    CallResult stopWorkout() override
    {
        return CallResult::result(CallResult::Unavailable);
    }
    bool getWorkoutState(QString &) override { return false; }
    bool getWorkoutProfiles(QString &) override { return false; }
    CallResult setWorkoutProfile(
        const QString &, const QString &) override
    {
        return CallResult::result(CallResult::Unavailable);
    }
    bool getProfiles(QString &) override { return false; }
    CallResult importWorkout(const QString &) override
    {
        return CallResult::result(CallResult::Unavailable);
    }
    bool getRecentWorkoutJson(
        int, QString &) override
    {
        return false;
    }
    bool getWorkoutJson(
        const QString &, QString &) override
    {
        return false;
    }
    void setStateUpdatesEnabled(bool) override
    {
    }

    bool requestHealthSummary(quint64 requestId) override
    {
        ++calls;
        const QString json =
            malformed
                ? QStringLiteral("{bad")
                : QStringLiteral(
                    "{\"version\":1,\"available\":true,"
                    "\"steps\":{\"available\":true,"
                    "\"total\":457},"
                    "\"heart_rate\":{\"available\":true,"
                    "\"bpm\":71},"
                    "\"activity\":{\"available\":true,"
                    "\"recent_steps\":457,"
                    "\"state\":\"active\","
                    "\"confidence\":0.8},"
                    "\"sleep\":{\"available\":true,"
                    "\"duration_minutes\":458,"
                    "\"deep_minutes\":88,"
                    "\"light_minutes\":244,"
                    "\"rem_minutes\":104,"
                    "\"awake_minutes\":22,"
                    "\"quality_score\":82}}");
        QTimer::singleShot(
            0, this, [this, requestId, json]() {
                if (fail)
                    emit healthSummaryReply(
                        requestId, false, QString(),
                        QStringLiteral(
                            "summary unavailable"));
                else
                    emit healthSummaryReply(
                        requestId, true, json, QString());
            });
        return true;
    }
};

class TestHealthSummaryManager : public QObject
{
    Q_OBJECT

private slots:
    void refreshesOnceAndExposesAuthoritativeValues()
    {
        FakeSummaryBackend backend;
        HealthSummaryManager manager;
        manager.setWorkoutBackend(&backend);

        manager.refresh();
        QTRY_COMPARE(
            manager.status(),
            QStringLiteral("ready"));
        QCOMPARE(backend.calls, 1);
        QCOMPARE(manager.dailySteps(), 457);
        QCOMPARE(manager.heartRate(), 71);
        QCOMPARE(manager.recentSteps(), 457);
        QCOMPARE(
            manager.activityState(),
            QStringLiteral("active"));
        QCOMPARE(manager.sleep().value(
            QStringLiteral("rem_minutes")).toInt(), 104);

        manager.refresh();
        QCOMPARE(backend.calls, 1);
        manager.refresh(true);
        QTRY_COMPARE(backend.calls, 2);
    }

    void errorsNeverBecomeSuccessShapedData()
    {
        FakeSummaryBackend backend;
        HealthSummaryManager manager;
        manager.setWorkoutBackend(&backend);

        backend.fail = true;
        manager.refresh(true);
        QTRY_COMPARE(
            manager.status(),
            QStringLiteral("unavailable"));
        QVERIFY(!manager.available());
        QVERIFY(manager.summary().isEmpty());

        backend.fail = false;
        backend.malformed = true;
        manager.refresh(true);
        QTRY_COMPARE(
            manager.status(),
            QStringLiteral("invalid"));
        QVERIFY(manager.summary().isEmpty());
    }
};

QTEST_MAIN(TestHealthSummaryManager)
#include "test_healthsummarymanager.moc"
