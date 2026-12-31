/*
 * test_glancerecords.cpp - Unit tests for GlanceRecords, the glue that turns
 * the GlanceInsights detail maps into the flat glance record fields.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <QtTest>
#include <cmath>

#include "metrics/glanceinsights.h"
#include "metrics/glancemetrics.h"
#include "metrics/glancerecords.h"

using namespace GlanceInsights;

namespace {

constexpr qint64 kDayMs = 24LL * 3600 * 1000;
constexpr qint64 kNowMs = 1780000000000LL;

Profile profile()
{
    Profile p;
    p.ageYears = 35;
    p.male = true;
    p.weightKg = 72;
    p.heightCm = 178;
    return p;
}

WorkoutRec workout(qint64 startMs, const QString &type, double durationSec,
                   double distanceM, double ascentM, double avgHr, double maxHr)
{
    WorkoutRec w;
    w.startMs = startMs;
    w.type = type;
    w.name = type;
    w.durationSec = durationSec;
    w.distanceM = distanceM;
    w.ascentM = ascentM;
    w.avgHr = avgHr;
    w.maxHr = maxHr;
    return w;
}

QVector<WorkoutRec> history()
{
    QVector<WorkoutRec> list;
    list.append(workout(kNowMs - 1 * kDayMs, QStringLiteral("run"), 1800, 5000, 20, 158, 176));
    list.append(workout(kNowMs - 3 * kDayMs, QStringLiteral("hike"), 7200, 9000, 450, 128, 150));
    list.append(workout(kNowMs - 6 * kDayMs, QStringLiteral("run"), 2400, 7000, 30, 150, 170));
    list.append(workout(kNowMs - 9 * kDayMs, QStringLiteral("hike"), 8000, 10000, 500, 125, 148));
    return list;
}

// Every value must be marshallable over D-Bus: valid, finite.
bool marshallable(const QVariant &v)
{
    if (!v.isValid())
        return false;
    if (v.type() == QVariant::Double)
        return std::isfinite(v.toDouble());
    if (v.type() == QVariant::Map) {
        const QVariantMap m = v.toMap();
        for (auto it = m.constBegin(); it != m.constEnd(); ++it) {
            if (!marshallable(it.value()))
                return false;
        }
    } else if (v.type() == QVariant::List) {
        const QVariantList l = v.toList();
        for (const QVariant &e : l) {
            if (!marshallable(e))
                return false;
        }
    }
    return true;
}

bool recordMarshallable(const GlanceRecords::Record &r)
{
    return marshallable(QVariant(r.extras));
}

} // namespace

class TestGlanceRecords : public QObject
{
    Q_OBJECT

private slots:
    void vo2RecordCarriesValueBandsPredictionAndDetail()
    {
        const QVariantMap d = vo2Detail(history(), profile(), kNowMs, 0);
        QVERIFY(d.value(QStringLiteral("available")).toBool());
        const GlanceRecords::Record r = GlanceRecords::vo2max(d);

        const double exact = d.value(QStringLiteral("vo2")).toMap()
                                 .value(QStringLiteral("value")).toDouble();
        QCOMPARE(r.value, QString::number(std::lround(exact)));
        QCOMPARE(r.unit, QStringLiteral("ml/kg/min"));
        QVERIFY(!r.label.isEmpty());
        QCOMPARE(r.extras.value(QStringLiteral("metric")).toDouble(), exact);
        QVERIFY(r.extras.value(QStringLiteral("hasBaseline")).toBool());
        QCOMPARE(r.extras.value(QStringLiteral("bands")).toList().size(), 6);
        QVERIFY(r.extras.value(QStringLiteral("predictionText")).toString()
                    .startsWith(QStringLiteral("5k ")));
        QVERIFY(r.extras.value(QStringLiteral("updatedMs")).toLongLong() > 0);
        QCOMPARE(r.extras.value(QStringLiteral("detail")).toMap(), d);
        QVERIFY(recordMarshallable(r));
    }

    void vo2PredictionIsTheFiveKilometreTime()
    {
        const QVariantMap d = vo2Detail(history(), profile(), kNowMs, 0);
        const GlanceRecords::Record r = GlanceRecords::vo2max(d);
        const QVariantList races = d.value(QStringLiteral("predictions")).toMap()
                                       .value(QStringLiteral("races")).toList();
        QCOMPARE(races.first().toMap().value(QStringLiteral("id")).toString(),
                 QStringLiteral("5k"));
        const double sec = races.first().toMap().value(QStringLiteral("sec")).toDouble();
        QCOMPARE(r.extras.value(QStringLiteral("predictionText")).toString(),
                 QStringLiteral("5k ") + GlanceMetrics::formatDuration(sec));
    }

    void unavailableDetailsGiveHonestEmptyRecords()
    {
        const QVector<WorkoutRec> none;
        const struct {
            GlanceRecords::Record r;
            QString text;
        } cases[] = {
            {GlanceRecords::vo2max(vo2Detail(none, profile(), kNowMs, 0)),
             QStringLiteral("No workouts yet")},
            {GlanceRecords::trainingStatus(trainingDetail(none, profile(), kNowMs, 0, {})),
             QStringLiteral("No workouts yet")},
            {GlanceRecords::trainingEffect(trainingEffectDetail(none, profile(), kNowMs, 0)),
             QStringLiteral("No workouts yet")},
            {GlanceRecords::endurance(enduranceDetail(none, profile(), kNowMs, 0)),
             QStringLiteral("No hikes yet")},
        };
        for (const auto &c : cases) {
            QCOMPARE(c.r.value, QStringLiteral("--"));
            QCOMPARE(c.r.extras.value(QStringLiteral("hasBaseline")).toBool(), false);
            QCOMPARE(c.r.extras.value(QStringLiteral("reasonText")).toString(), c.text);
            QVERIFY(recordMarshallable(c.r));
        }
    }

    void trainingEffectWithoutHeartRateSaysSo()
    {
        QVector<WorkoutRec> list;
        list.append(workout(kNowMs - kDayMs, QStringLiteral("run"), 1800, 5000, 0, 0, 0));
        const GlanceRecords::Record r =
            GlanceRecords::trainingEffect(trainingEffectDetail(list, profile(), kNowMs, 0));
        QCOMPARE(r.value, QStringLiteral("--"));
        QCOMPARE(r.extras.value(QStringLiteral("reasonText")).toString(),
                 QStringLiteral("No heart rate"));
    }

    void enduranceWithoutHikeSaysSo()
    {
        QVector<WorkoutRec> list;
        list.append(workout(kNowMs - kDayMs, QStringLiteral("run"), 1800, 5000, 0, 150, 170));
        const GlanceRecords::Record r =
            GlanceRecords::endurance(enduranceDetail(list, profile(), kNowMs, 0));
        QCOMPARE(r.value, QStringLiteral("--"));
        QCOMPARE(r.extras.value(QStringLiteral("reasonText")).toString(),
                 QStringLiteral("No hikes yet"));
    }

    void trainingStatusValueIsTheStatusLabel()
    {
        const QVariantMap d = trainingDetail(history(), profile(), kNowMs, 0, {});
        QVERIFY(d.value(QStringLiteral("available")).toBool());
        const GlanceRecords::Record r = GlanceRecords::trainingStatus(d);
        const QVariantMap status = d.value(QStringLiteral("status")).toMap();
        QCOMPARE(r.value, status.value(QStringLiteral("label")).toString());
        QCOMPARE(r.label, status.value(QStringLiteral("reason")).toString());
        QCOMPARE(r.extras.value(QStringLiteral("statusId")), status.value(QStringLiteral("id")));
        QVERIFY(recordMarshallable(r));
    }

    void trainingEffectShowsBothScores()
    {
        const QVariantMap d = trainingEffectDetail(history(), profile(), kNowMs, 0);
        QVERIFY(d.value(QStringLiteral("available")).toBool());
        const GlanceRecords::Record r = GlanceRecords::trainingEffect(d);
        const double aerobic = d.value(QStringLiteral("aerobic")).toDouble();
        const double anaerobic = d.value(QStringLiteral("anaerobic")).toDouble();
        QCOMPARE(r.value, QString::number(aerobic, 'f', 1));
        QCOMPARE(r.extras.value(QStringLiteral("aerobicText")).toString(),
                 QStringLiteral("Aerobic ") + QString::number(aerobic, 'f', 1));
        QCOMPARE(r.extras.value(QStringLiteral("anaerobicText")).toString(),
                 QStringLiteral("Anaerobic ") + QString::number(anaerobic, 'f', 1));
        QCOMPARE(r.extras.value(QStringLiteral("metric")).toDouble(), aerobic);
        QVERIFY(recordMarshallable(r));
    }

    void enduranceShowsPredictedTimeAndChange()
    {
        const QVariantMap d = enduranceDetail(history(), profile(), kNowMs, 0);
        QVERIFY(d.value(QStringLiteral("available")).toBool());
        const GlanceRecords::Record r = GlanceRecords::endurance(d);
        QCOMPARE(r.extras.value(QStringLiteral("valueLeft")).toString(),
                 GlanceMetrics::formatDuration(d.value(QStringLiteral("predictedSec")).toDouble()));
        QCOMPARE(r.extras.value(QStringLiteral("valueRight")).toString(),
                 GlanceRecords::deltaText(d.value(QStringLiteral("deltaSec")).toDouble()));
        QVERIFY(recordMarshallable(r));
    }

    void readinessShowsTheScoreAndWhenItWasComputed()
    {
        QVariantMap d;
        d[QStringLiteral("v")] = 1;
        d[QStringLiteral("available")] = true;
        d[QStringLiteral("score")] = 71;
        d[QStringLiteral("label")] = QStringLiteral("Moderate");
        d[QStringLiteral("updatedMs")] = kNowMs;
        const GlanceRecords::Record r = GlanceRecords::readiness(d);
        QCOMPARE(r.value, QStringLiteral("71"));
        QCOMPARE(r.unit, QStringLiteral("/ 100"));
        QCOMPARE(r.label, QStringLiteral("Moderate"));
        QCOMPARE(r.progress, 0.71);
        QCOMPARE(r.extras.value(QStringLiteral("metric")).toDouble(), 71.0);
        QVERIFY(r.extras.value(QStringLiteral("hasBaseline")).toBool());
        QCOMPARE(r.extras.value(QStringLiteral("updatedMs")).toLongLong(), kNowMs);
        QCOMPARE(r.extras.value(QStringLiteral("detail")).toMap(), d);
        QVERIFY(recordMarshallable(r));
    }

    void readinessWithoutRecentSleepSaysSo()
    {
        QVariantMap none;
        none[QStringLiteral("v")] = 1;
        none[QStringLiteral("available")] = false;
        none[QStringLiteral("reason")] = QStringLiteral("no-sleep");
        const GlanceRecords::Record r = GlanceRecords::readiness(none);
        QCOMPARE(r.value, QStringLiteral("--"));
        QCOMPARE(r.label, QStringLiteral("No sleep yet"));
        QVERIFY(!r.extras.value(QStringLiteral("hasBaseline")).toBool());
        QCOMPARE(r.extras.value(QStringLiteral("metric")).toDouble(), -1.0);
        QVERIFY(recordMarshallable(r));

        none[QStringLiteral("reason")] = QStringLiteral("stale-sleep");
        QCOMPARE(GlanceRecords::readiness(none).label, QStringLiteral("No recent sleep"));
    }

    void recoveryTimeMapsTheRecoveryState()
    {
        const QVariantMap d = trainingDetail(history(), profile(), kNowMs, 0, {});
        const GlanceRecords::Record r = GlanceRecords::recoveryTime(d);
        const QVariantMap rec = d.value(QStringLiteral("recovery")).toMap();
        const double hours = rec.value(QStringLiteral("hoursRemaining")).toDouble();
        const QString left = r.extras.value(QStringLiteral("valueLeft")).toString();
        QCOMPARE(left, (hours > 0.5 ? QString::number(std::lround(hours))
                                    : QStringLiteral("0")) + QStringLiteral(" h"));
        QVERIFY(!r.extras.value(QStringLiteral("valueRight")).toString().isEmpty());
    }

    void deltaTextRoundsAndSigns()
    {
        using GlanceRecords::deltaText;
        QCOMPARE(deltaText(0), QStringLiteral("On par"));
        QCOMPARE(deltaText(29), QStringLiteral("On par"));
        QCOMPARE(deltaText(-29), QStringLiteral("On par"));
        QCOMPARE(deltaText(-240), QStringLiteral("-4 min"));
        QCOMPARE(deltaText(190), QStringLiteral("+3 min"));
        QCOMPARE(deltaText(-30), QStringLiteral("-1 min"));
        QCOMPARE(deltaText(3900), QStringLiteral("+1 h 05 min"));
        QCOMPARE(deltaText(-7200), QStringLiteral("-2 h 00 min"));
    }

    void profileParsesStoredStringsAndFlagsDefaults()
    {
        QVariantMap stored;
        stored[QStringLiteral("age")] = QStringLiteral("41");
        stored[QStringLiteral("gender")] = QStringLiteral("female");
        stored[QStringLiteral("weight_kg")] = QStringLiteral("61.5");
        stored[QStringLiteral("height_cm")] = 168;
        bool assumed = true;
        const Profile p = GlanceRecords::profileFromVariants(stored, &assumed);
        QCOMPARE(p.ageYears, 41.0);
        QCOMPARE(p.male, false);
        QCOMPARE(p.weightKg, 61.5);
        QCOMPARE(p.heightCm, 168.0);
        QCOMPARE(assumed, false);

        // Nothing stored: the Settings defaults, flagged as assumed.
        const Profile d = GlanceRecords::profileFromVariants(QVariantMap(), &assumed);
        QCOMPARE(d.ageYears, 30.0);
        QCOMPARE(d.weightKg, 70.0);
        QCOMPARE(d.heightCm, 175.0);
        QCOMPARE(d.male, true);
        QCOMPARE(assumed, true);

        // Garbage or non-positive values never reach the formulas.
        stored[QStringLiteral("weight_kg")] = QStringLiteral("abc");
        stored[QStringLiteral("age")] = QStringLiteral("-3");
        const Profile g = GlanceRecords::profileFromVariants(stored, &assumed);
        QCOMPARE(g.weightKg, 70.0);
        QCOMPARE(g.ageYears, 30.0);
        QCOMPARE(assumed, true);
    }

    void rawProfileKeepsUnknownFieldsAtZero()
    {
        const Profile none = GlanceRecords::rawProfileFromVariants(QVariantMap());
        QCOMPARE(none.ageYears, 0.0);
        QCOMPARE(none.weightKg, 0.0);
        QCOMPARE(none.heightCm, 0.0);
        QCOMPARE(none.male, true);

        QVariantMap stored;
        stored[QStringLiteral("age")] = QStringLiteral("41");
        stored[QStringLiteral("gender")] = QStringLiteral("Female");
        stored[QStringLiteral("weight_kg")] = QStringLiteral("-5");
        stored[QStringLiteral("height_cm")] = 168;
        const Profile p = GlanceRecords::rawProfileFromVariants(stored);
        QCOMPARE(p.ageYears, 41.0);
        QCOMPARE(p.male, false);
        QCOMPARE(p.weightKg, 0.0);
        QCOMPARE(p.heightCm, 168.0);
    }

    void computeBundlesEveryWorkoutGlance()
    {
        const GlanceRecords::DetailSet set =
            GlanceRecords::compute(history(), profile(), kNowMs, 0);
        QVERIFY(set.vo2max.extras.value(QStringLiteral("hasBaseline")).toBool());
        QVERIFY(set.trainingStatus.value != QStringLiteral("--"));
        QVERIFY(set.trainingEffect.value != QStringLiteral("--"));
        QVERIFY(set.endurance.value != QStringLiteral("--"));
        QVERIFY(set.recoveryTime.extras.contains(QStringLiteral("valueLeft")));

        // A pushed suggestion reaches the training detail's `next` block.
        QVariantMap pushed;
        pushed[QStringLiteral("v")] = 1;
        pushed[QStringLiteral("id")] = QStringLiteral("long-easy");
        pushed[QStringLiteral("label")] = QStringLiteral("Long easy run");
        pushed[QStringLiteral("issuedMs")] = kNowMs - 3600000;
        const GlanceRecords::DetailSet withPush =
            GlanceRecords::compute(history(), profile(), kNowMs, 0, pushed);
        const QVariantMap next = withPush.trainingStatus.extras.value(QStringLiteral("detail"))
                                     .toMap().value(QStringLiteral("next")).toMap();
        QCOMPARE(next.value(QStringLiteral("source")).toString(), QStringLiteral("microcore"));
        QCOMPARE(next.value(QStringLiteral("id")).toString(), QStringLiteral("long-easy"));
    }

    void fingerprintChangesOnlyWithItsInputs()
    {
        const QVector<WorkoutRec> list = history();
        const QString base = GlanceRecords::fingerprint(list, profile(), kNowMs, 0);
        QCOMPARE(GlanceRecords::fingerprint(list, profile(), kNowMs, 0), base);
        // Same hour: same key, so the 1 Hz workout updates never recompute.
        QCOMPARE(GlanceRecords::fingerprint(list, profile(), kNowMs + 59 * 60000LL, 0)
                     .section(QLatin1Char('|'), 1),
                 base.section(QLatin1Char('|'), 1));
        QVERIFY(GlanceRecords::fingerprint(list, profile(), kNowMs + 3600000LL, 0) != base);
        QVERIFY(GlanceRecords::fingerprint(list, profile(), kNowMs, 3600) != base);

        Profile heavier = profile();
        heavier.weightKg += 5;
        QVERIFY(GlanceRecords::fingerprint(list, heavier, kNowMs, 0) != base);

        QVector<WorkoutRec> longer = list;
        longer[0].durationSec += 60;
        QVERIFY(GlanceRecords::fingerprint(longer, profile(), kNowMs, 0) != base);
        QVector<WorkoutRec> fewer = list;
        fewer.removeLast();
        QVERIFY(GlanceRecords::fingerprint(fewer, profile(), kNowMs, 0) != base);
        QVector<WorkoutRec> identified = list;
        identified[0].sessionId = QStringLiteral("s");
        QVERIFY(GlanceRecords::fingerprint(identified, profile(), kNowMs, 0) != base);

        QVariantMap pushed;
        pushed[QStringLiteral("id")] = QStringLiteral("x");
        QVERIFY(GlanceRecords::fingerprint(list, profile(), kNowMs, 0, pushed) != base);
    }
};

QTEST_APPLESS_MAIN(TestGlanceRecords)
#include "test_glancerecords.moc"
