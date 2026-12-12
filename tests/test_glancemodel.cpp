/*
 * test_glancemodel.cpp - Unit tests for the glance data helpers
 * (goals, scale metrics, sleep stage segments, health items).
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <QtTest>
#include <QVariantList>
#include <QVariantMap>
#include "domain/glancemodel.h"

namespace {

QVariantMap epoch(int stage)
{
    return {{QStringLiteral("stage"), stage}};
}

QVariantMap sleepMap(bool available)
{
    return {
        {QStringLiteral("available"), available},
        {QStringLiteral("deep_minutes"), 90},
        {QStringLiteral("light_minutes"), 210},
        {QStringLiteral("rem_minutes"), 60},
        {QStringLiteral("awake_minutes"), 30},
    };
}

} // namespace

class TestGlanceModel : public QObject
{
    Q_OBJECT

private slots:
    void goalsAreNamedConstants()
    {
        QCOMPARE(GlanceModel::kStepsGoal, 10000.0);
        QCOMPARE(GlanceModel::kCaloriesGoal, 2500.0);
        QCOMPARE(GlanceModel::kFloorsGoal, 10.0);
    }

    void progressClampsAndFlagsMissingData()
    {
        QCOMPARE(GlanceModel::progress(5000, GlanceModel::kStepsGoal), 0.5);
        QCOMPARE(GlanceModel::progress(25000, GlanceModel::kStepsGoal), 1.0);
        QCOMPARE(GlanceModel::progress(0, GlanceModel::kStepsGoal), 0.0);
        // No reading or no goal is "no data", not an empty bar.
        QCOMPARE(GlanceModel::progress(-1, GlanceModel::kStepsGoal), -1.0);
        QCOMPARE(GlanceModel::progress(100, 0), -1.0);
    }

    void heartRateIsPercentOfMaximum()
    {
        QCOMPARE(GlanceModel::heartRatePercentOfMax(95), 50.0);
        QCOMPARE(GlanceModel::heartRatePercentOfMax(190), 100.0);
        QCOMPARE(GlanceModel::heartRatePercentOfMax(120, 200), 60.0);
        QCOMPARE(GlanceModel::heartRatePercentOfMax(0), -1.0);
        QCOMPARE(GlanceModel::heartRatePercentOfMax(70, 0), -1.0);
    }

    void hrvNeedsABaseline()
    {
        QCOMPARE(GlanceModel::hrvRatio(60.0, 50.0), 1.2);
        QCOMPARE(GlanceModel::hrvRatio(60.0, 0.0), -1.0);
        QCOMPARE(GlanceModel::hrvRatio(0.0, 50.0), -1.0);
        QCOMPARE(GlanceModel::hrvRatio(0.0, 0.0), -1.0);
    }

    void sleepWithoutDataHasNoSegments()
    {
        QVERIFY(GlanceModel::sleepSegments(QVariantMap()).isEmpty());
        QVERIFY(GlanceModel::sleepSegments(sleepMap(false)).isEmpty());
        // Available but empty minutes must not divide by zero.
        QVariantMap empty = {{QStringLiteral("available"), true}};
        QVERIFY(GlanceModel::sleepSegments(empty).isEmpty());
    }

    void sleepFallsBackToProportionalStages()
    {
        const QVariantList segments =
            GlanceModel::sleepSegments(sleepMap(true));
        QCOMPARE(segments.size(), 4);
        double total = 0.0;
        QStringList stages;
        for (const QVariant &value : segments) {
            const QVariantMap segment = value.toMap();
            total += segment.value(QStringLiteral("width")).toDouble();
            stages << segment.value(QStringLiteral("stage")).toString();
            QVERIFY(segment.value(QStringLiteral("color"))
                        .toString().startsWith(QLatin1Char('#')));
        }
        QCOMPARE(stages,
                 (QStringList{"deep", "light", "rem", "awake"}));
        QVERIFY(qAbs(total - 1.0) < 1e-9);
        QVERIFY(qAbs(segments.first().toMap()
                         .value(QStringLiteral("width")).toDouble()
                     - 90.0 / 390.0) < 1e-9);
    }

    void sleepFollowsTheNightWhenATimelineExists()
    {
        QVariantMap sleep = sleepMap(true);
        // light x2, deep x1, light x1, awake x1: five epochs, four runs.
        sleep[QStringLiteral("stage_timeline")] = QVariantList{
            epoch(1), epoch(1), epoch(2), epoch(1), epoch(0)};
        const QVariantList segments = GlanceModel::sleepSegments(sleep);
        QStringList stages;
        QList<double> widths;
        for (const QVariant &value : segments) {
            const QVariantMap segment = value.toMap();
            stages << segment.value(QStringLiteral("stage")).toString();
            widths << segment.value(QStringLiteral("width")).toDouble();
        }
        QCOMPARE(stages,
                 (QStringList{"light", "deep", "light", "awake"}));
        QVERIFY(qAbs(widths.at(0) - 0.4) < 1e-9);
        QVERIFY(qAbs(widths.at(1) - 0.2) < 1e-9);
    }

    void unknownTimelineStagesFallBackToMinutes()
    {
        QVariantMap sleep = sleepMap(true);
        sleep[QStringLiteral("stage_timeline")] =
            QVariantList{epoch(9), epoch(-1)};
        QCOMPARE(GlanceModel::sleepSegments(sleep).size(), 4);
    }

    void textHelpersUseDashesForMissingValues()
    {
        QCOMPARE(GlanceModel::durationText(390), QStringLiteral("6h 30m"));
        QCOMPARE(GlanceModel::durationText(0), QStringLiteral("--"));
        QCOMPARE(GlanceModel::distanceText(4200.0),
                 QStringLiteral("4.20 km"));
        QCOMPARE(GlanceModel::distanceText(0.0),
                 QStringLiteral("0.00 km"));
        QCOMPARE(GlanceModel::distanceText(-1.0), QStringLiteral("--"));
    }

    void healthItemsHandleMissingWorkoutAndSleep()
    {
        const QVariantList none =
            GlanceModel::healthItems(0, false, 0);
        QCOMPARE(none.size(), 2);
        QVERIFY(!none.at(0).toMap().contains(QStringLiteral("since")));
        for (const QVariant &item : none) {
            const QVariantMap map = item.toMap();
            for (auto it = map.constBegin(); it != map.constEnd(); ++it)
                QVERIFY2(it.value().isValid(), qPrintable(it.key()));
        }
        QCOMPARE(none.at(1).toMap().value(QStringLiteral("value")),
                 QVariant(QStringLiteral("--")));

        const QVariantList both =
            GlanceModel::healthItems(1700000000, true, 390);
        QCOMPARE(both.at(0).toMap()
                     .value(QStringLiteral("since")).toLongLong(),
                 qint64(1700000000));
        QCOMPARE(both.at(1).toMap().value(QStringLiteral("value")),
                 QVariant(QStringLiteral("6h 30m")));
        QCOMPARE(both.at(1).toMap().value(QStringLiteral("icon")),
                 QVariant(QStringLiteral("ios-moon-outline")));
    }
};

QTEST_MAIN(TestGlanceModel)
#include "test_glancemodel.moc"
