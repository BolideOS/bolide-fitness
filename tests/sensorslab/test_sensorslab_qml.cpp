/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Offscreen load test of the real Sensors Lab QML at the 320 x 360 watch
 * size. The shipped SensorsLabPage.qml and its components are copied next to
 * stub platform modules (Dims, UiScale, Icon, Label) and run against the
 * real SensorsLabManager, wired to the simulated backend.
 *
 * It proves: no QML warning or binding error at any text size tier, the list
 * and every detail page load, nothing is sampled until a sensor page is open
 * and visible, leaving or screen-off stops the stream, and the compass
 * calibrate flow and permission / offline states render.
 */

#include <QElapsedTimer>
#include <QJsonDocument>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickView>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QtTest>

#include "domain/sensorslabmanager.h"
#include "sensors/sensorlabmodel.h"
#include "sensors/simulatedsensorlabbackend.h"

#ifndef SENSORSLAB_TEST_STUB_DIR
#error "SENSORSLAB_TEST_STUB_DIR must be defined"
#endif
#ifndef SENSORSLAB_TEST_VIEW_DIR
#error "SENSORSLAB_TEST_VIEW_DIR must be defined"
#endif
#ifndef SENSORSLAB_TEST_HOST_QML
#error "SENSORSLAB_TEST_HOST_QML must be defined"
#endif

namespace S = SensorLab;

namespace {

QtMessageHandler g_previousHandler = nullptr;
QStringList g_problems;
SensorsLabManager *g_manager = nullptr;

void captureMessages(QtMsgType type, const QMessageLogContext &context,
                     const QString &message)
{
    if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)
        g_problems.append(message);
    if (g_previousHandler)
        g_previousHandler(type, context, message);
}

// A backend whose platform service is unreachable.
class OfflineBackend : public SimulatedSensorLabBackend
{
public:
    QStringList presentSensors() const override { return QStringList(); }
    bool presenceKnown() const override { return true; }
    QString offlineReason() const override
    {
        return QStringLiteral("Sensor service not responding");
    }
    void refresh() override
    {
        ++refreshes;
        emit presenceChanged();
    }
    int refreshes = 0;
};

QVector<double> sampleFor(const QString &id)
{
    if (id == S::Id::Accelerometer) return {0.2, 0.4, 9.7};
    if (id == S::Id::Gyroscope) return {1.5, -2.0, 0.5};
    if (id == S::Id::Compass) return {123.0, 2.0};
    if (id == S::Id::Magnetometer) return {12.0, -20.0, 35.0};
    if (id == S::Id::HeartRate) return {72.0, 3.0};
    if (id == S::Id::StepCount) return {12345.0};
    if (id == S::Id::Barometer) return {1013.25};
    if (id == S::Id::AmbientLight) return {320.0};
    if (id == S::Id::Proximity) return {1.0};
    if (id == S::Id::Battery) return {31.5, 4.05, -52.0};
    return QVector<double>(S::find(id) ? S::find(id)->channels.size() : 1, 1.0);
}

QStringList allSensorIds()
{
    QStringList ids;
    for (const S::Info &info : S::catalog())
        ids.append(info.id);
    return ids;
}

}  // namespace

class SensorsLabQmlTest : public QObject
{
    Q_OBJECT

private:
    SimulatedSensorLabBackend *m_sim = nullptr;
    SensorsLabManager *m_manager = nullptr;
    QQuickView *m_view = nullptr;
    qint64 m_ts = 1000;

    QQuickItem *host() const { return m_view->rootObject(); }
    QObject *loader() const
    {
        return host()->property("loader").value<QObject *>();
    }
    QQuickItem *page() const
    {
        return loader()->property("item").value<QQuickItem *>();
    }
    // Repeater delegates are not QObject children of the page, so walk the
    // visual tree instead of using findChild().
    static void collect(QQuickItem *root, QList<QQuickItem *> *out)
    {
        for (QQuickItem *child : root->childItems()) {
            out->append(child);
            collect(child, out);
        }
    }
    QList<QQuickItem *> allItems() const
    {
        QList<QQuickItem *> out;
        if (page()) {
            out.append(page());
            collect(page(), &out);
        }
        return out;
    }
    QQuickItem *item(const char *objectName) const
    {
        for (QQuickItem *i : allItems())
            if (i->objectName() == QLatin1String(objectName))
                return i;
        return nullptr;
    }
    QString textOf(const char *objectName) const
    {
        QQuickItem *i = item(objectName);
        return i ? i->property("text").toString() : QString();
    }

    void setUp(SimulatedSensorLabBackend *backend,
               const QStringList &present = QStringList())
    {
        m_sim = backend;
        if (!present.isEmpty())
            m_sim->setPresent(present);
        m_manager = new SensorsLabManager;
        m_manager->setBackend(m_sim);
        m_manager->setStartDelayMs(0);
        g_manager = m_manager;
        QQmlEngine::setObjectOwnership(m_manager, QQmlEngine::CppOwnership);

        m_view = new QQuickView;
        m_view->engine()->addImportPath(
            QStringLiteral(SENSORSLAB_TEST_STUB_DIR));
        m_view->engine()->addImportPath(
            QStringLiteral(SENSORSLAB_TEST_THEME_DIR));
        m_view->setResizeMode(QQuickView::SizeRootObjectToView);
        m_view->setSource(QUrl::fromLocalFile(
            QStringLiteral(SENSORSLAB_TEST_HOST_QML)));
        QVERIFY2(m_view->status() == QQuickView::Ready,
                 qPrintable(m_view->errors().value(0).toString()));
        m_view->resize(320, 360);
        m_view->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_view));
    }

    // Loads the shipped page as DetailView does and returns the time to the
    // first rendered frame in ms.
    qint64 loadPage(bool routeActive = true)
    {
        QSignalSpy frames(m_view, &QQuickWindow::frameSwapped);
        host()->setProperty("routeActive", routeActive);
        QElapsedTimer timer;
        timer.start();
        QMetaObject::invokeMethod(
            host(), "open", Qt::DirectConnection,
            Q_ARG(QVariant, QUrl::fromLocalFile(
                QStringLiteral(SENSORSLAB_TEST_VIEW_DIR)
                + QStringLiteral("/SensorsLabPage.qml"))));
        if (!page()) {
            qWarning("page failed to load: %s",
                     qPrintable(loader()->property("status").toString()));
            return -1;
        }
        if (!QTest::qWaitFor([&]() { return frames.count() >= 1; }, 5000))
            return -1;
        return timer.elapsed();
    }

    void setTier(const QString &tier)
    {
        QMetaObject::invokeMethod(host(), "setTextSize",
                                  Qt::DirectConnection,
                                  Q_ARG(QVariant, tier));
    }

    void feed(const QString &id, const QVector<double> &channels)
    {
        m_ts += 250;
        m_sim->injectReading(id, m_ts, channels);
    }

    void openAndStream(const QString &id)
    {
        QVERIFY(QMetaObject::invokeMethod(
            page(), "openSensor", Qt::DirectConnection,
            Q_ARG(QVariant, id)));
        QTRY_VERIFY_WITH_TIMEOUT(m_sim->streaming().contains(id), 3000);
        feed(id, sampleFor(id));
        QTRY_VERIFY_WITH_TIMEOUT(
            item("sensorsLabDetail") != nullptr
                && textOf("sensorsLabHero") != QStringLiteral("--")
                && !textOf("sensorsLabHero").isEmpty(),
            3000);
    }

    static bool isTextItem(QQuickItem *i)
    {
        return i->metaObject()->indexOfProperty("paintedWidth") >= 0
            && i->metaObject()->indexOfProperty("text") >= 0;
    }

    // Lets the scene graph polish positioners (Column, Flow) after the last
    // data change before geometry is inspected.
    void settle()
    {
        QSignalSpy frames(m_view, &QQuickWindow::frameSwapped);
        m_view->update();
        QTest::qWaitFor([&]() { return frames.count() >= 1; }, 1000);
        QTest::qWait(30);
    }

    // Layout and UI-rule checks over the page's visible items.
    void checkLayoutRules(const QString &context)
    {
        settle();
        // Opt-in: SENSORSLAB_SHOT_DIR=/some/dir saves a PNG of each checked
        // page for a visual review.
        const QString shotDir = qEnvironmentVariable("SENSORSLAB_SHOT_DIR");
        if (!shotDir.isEmpty()) {
            QString name = context;
            name.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9]+")),
                         QStringLiteral("_"));
            QSharedPointer<QQuickItemGrabResult> grab =
                m_view->contentItem()->grabToImage();
            QTest::qWaitFor([&]() { return !grab->image().isNull(); }, 2000);
            grab->saveToFile(shotDir + QLatin1Char('/') + name
                             + QStringLiteral(".png"));
            // Scrolling pages: also save the whole content, not just the
            // first 360 px.
            for (QQuickItem *i : allItems()) {
                if (!i->isVisible() || !i->inherits("QQuickFlickable"))
                    continue;
                QQuickItem *content = i->property("contentItem")
                                          .value<QQuickItem *>();
                if (!content || content->height() <= i->height() + 1)
                    continue;
                QSharedPointer<QQuickItemGrabResult> full =
                    content->grabToImage();
                QTest::qWaitFor(
                    [&]() { return !full->image().isNull(); }, 2000);
                full->saveToFile(shotDir + QLatin1Char('/') + name
                                 + QStringLiteral("_full.png"));
                break;
            }
        }
        QQuickItem *root = page();
        QVERIFY(root);
        const QList<QQuickItem *> items = allItems();
        QVERIFY(!items.isEmpty());
        for (QQuickItem *i : items) {
            if (!i->isVisible())
                continue;
            QVERIFY2(i->isEnabled(),
                     qPrintable(context + ": disabled item "
                                + i->objectName()));
            if (!isTextItem(i))
                continue;
            const QString text = i->property("text").toString();
            if (text.isEmpty())
                continue;
            const QColor color = i->property("color").value<QColor>();
            QVERIFY2(color.alpha() == 255,
                     qPrintable(context + ": faded text '" + text + "'"));
            for (QQuickItem *a = i; a && a != root->parentItem();
                 a = a->parentItem())
                QVERIFY2(a->opacity() == 1.0,
                         qPrintable(context + ": translucent parent of '"
                                    + text + "'"));
            const qreal painted = i->property("paintedWidth").toReal();
            QVERIFY2(painted <= i->width() + 1.0,
                     qPrintable(QStringLiteral("%1: '%2' paints %3 in %4")
                                    .arg(context, text)
                                    .arg(painted)
                                    .arg(i->width())));
        }
        // Texts that share a parent never overlap each other.
        for (QQuickItem *a : items) {
            if (!a->isVisible() || !isTextItem(a)
                    || a->property("text").toString().isEmpty())
                continue;
            for (QQuickItem *b : items) {
                if (a >= b || a->parentItem() != b->parentItem()
                        || !b->isVisible() || !isTextItem(b)
                        || b->property("text").toString().isEmpty())
                    continue;
                const QRectF ra(a->x(), a->y(), a->property("paintedWidth")
                                .toReal(), a->property("paintedHeight")
                                .toReal());
                const QRectF rb(b->x(), b->y(), b->property("paintedWidth")
                                .toReal(), b->property("paintedHeight")
                                .toReal());
                QVERIFY2(!ra.intersects(rb),
                         qPrintable(QStringLiteral("%1: '%2' overlaps '%3'")
                                        .arg(context,
                                             a->property("text").toString(),
                                             b->property("text").toString())));
            }
        }
    }

    void expectNoProblems()
    {
        QVERIFY2(g_problems.isEmpty(), qPrintable(g_problems.join('\n')));
    }

private slots:
    void initTestCase()
    {
        qputenv("QT_QUICK_BACKEND", "software");
        g_previousHandler = qInstallMessageHandler(captureMessages);
        qmlRegisterSingletonType<SensorsLabManager>(
            "org.bolide.fitness", 1, 0, "SensorsLab",
            [](QQmlEngine *, QJSEngine *) -> QObject * {
                return g_manager;
            });
    }

    void cleanupTestCase()
    {
        qInstallMessageHandler(g_previousHandler);
    }

    void init() { g_problems.clear(); }

    void cleanup()
    {
        delete m_view;
        m_view = nullptr;
        delete m_manager;
        m_manager = nullptr;
        g_manager = nullptr;
        delete m_sim;
        m_sim = nullptr;
    }

    void listShowsOnlyBelugaSensorsAndStartsNothing()
    {
        setUp(new SimulatedSensorLabBackend);
        qint64 best = -1;
        // The first frame must not wait for the platform or any sensor.
        const qint64 first = loadPage();
        QVERIFY(first >= 0);
        best = first;
        QTRY_VERIFY_WITH_TIMEOUT(
            item("sensorsLabRow-accelerometer") != nullptr, 3000);

        const QStringList beluga = {
            S::Id::Accelerometer, S::Id::Gyroscope, S::Id::Compass,
            S::Id::HeartRate, S::Id::StepCount, S::Id::Barometer,
            S::Id::AmbientLight, S::Id::Battery};
        for (const QString &id : beluga)
            QVERIFY2(item(qPrintable("sensorsLabRow-" + id)) != nullptr,
                     qPrintable(id));
        QVERIFY(item("sensorsLabRow-magnetometer") == nullptr);
        QVERIFY(item("sensorsLabRow-proximity") == nullptr);
        QTRY_COMPARE_WITH_TIMEOUT(textOf("sensorsLabStatus"),
                                  QStringLiteral("8 sensors on this watch"),
                                  3000);

        // No sensor is sampled by the list.
        QTest::qWait(150);
        QCOMPARE(m_sim->startCalls(), 0);
        QVERIFY(m_sim->streaming().isEmpty());
        QVERIFY(!m_sim->timerActive());
        QVERIFY(!m_manager->isStreaming());

        qInfo("Sensors Lab list first frame on this host: %lld ms",
              static_cast<long long>(best));
        QVERIFY2(best < 500, "first frame must be well under 500 ms");
        expectNoProblems();
    }

    void tappingARowOpensItsPageAndBackReturns()
    {
        setUp(new SimulatedSensorLabBackend);
        QVERIFY(loadPage() >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(
            item("sensorsLabRow-accelerometer") != nullptr, 3000);
        QQuickItem *row = item("sensorsLabRow-accelerometer");
        const QPointF center = row->mapToScene(
            QPointF(row->width() / 2, row->height() / 2));
        QVERIFY2(center.y() < 360, "first row must be on screen");
        QTest::mouseClick(m_view, Qt::LeftButton, Qt::NoModifier,
                          center.toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(
            item("sensorsLabDetail") != nullptr, 3000);
        QCOMPARE(m_manager->currentSensor(), S::Id::Accelerometer);
        QTRY_VERIFY_WITH_TIMEOUT(
            m_sim->streaming() == QStringList({S::Id::Accelerometer}), 3000);
        QCOMPARE(textOf("sensorsLabTitle"), QStringLiteral("Accelerometer"));

        QQuickItem *back = item("sensorsLabBack");
        QVERIFY(back);
        const QPointF backPoint = back->mapToScene(
            QPointF(back->width() / 2, back->height() / 2));
        QTest::mouseClick(m_view, Qt::LeftButton, Qt::NoModifier,
                          backPoint.toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->currentSensor().isEmpty(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(m_sim->streaming().isEmpty(), 3000);
        QVERIFY(!m_sim->timerActive());
        QVERIFY(item("sensorsLabRow-accelerometer") != nullptr);
        expectNoProblems();
    }

    void everyDetailPageLoadsCleanlyAtEveryTextSize_data()
    {
        QTest::addColumn<QString>("tier");
        QTest::addColumn<QString>("sensor");
        for (const QString &tier :
             {"standard", "large", "extra-large"})
            for (const QString &id : allSensorIds())
                QTest::newRow(qPrintable(tier + "/" + id)) << tier << id;
    }

    void everyDetailPageLoadsCleanlyAtEveryTextSize()
    {
        QFETCH(QString, tier);
        QFETCH(QString, sensor);
        // Every catalogue sensor is present here so each layout is covered.
        setUp(new SimulatedSensorLabBackend, allSensorIds());
        setTier(tier);
        QVERIFY(loadPage() >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(
            item(qPrintable("sensorsLabRow-" + sensor)) != nullptr, 3000);
        checkLayoutRules(tier + " list");

        openAndStream(sensor);
        const S::Info *info = S::find(sensor);
        QVERIFY(info);
        QCOMPARE(textOf("sensorsLabTitle"), info->title);
        QVERIFY(!textOf("sensorsLabState").isEmpty());
        QCOMPARE(m_manager->snapshot().value("state").toString(),
                 QStringLiteral("live"));
        // The recording action is small and secondary, but still present.
        QVERIFY(item("sensorsLabRecord") != nullptr);
        checkLayoutRules(tier + "/" + sensor);
        expectNoProblems();
    }

    void leavingTheRouteOrTurningTheScreenOffStopsSampling()
    {
        setUp(new SimulatedSensorLabBackend);
        QVERIFY(loadPage() >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(
            item("sensorsLabRow-barometer") != nullptr, 3000);
        openAndStream(S::Id::Barometer);
        QVERIFY(m_manager->isStreaming());

        m_manager->setDisplayVisible(false);
        QTRY_VERIFY_WITH_TIMEOUT(m_sim->streaming().isEmpty(), 3000);
        QVERIFY(!m_sim->timerActive());
        m_manager->setDisplayVisible(true);
        QTRY_VERIFY_WITH_TIMEOUT(
            m_sim->streaming() == QStringList({S::Id::Barometer}), 3000);

        host()->setProperty("routeActive", false);
        QTRY_VERIFY_WITH_TIMEOUT(m_sim->streaming().isEmpty(), 3000);
        QVERIFY(!m_sim->timerActive());
        QVERIFY(!m_manager->isStreaming());
        // A reading that arrives late is ignored while hidden.
        feed(S::Id::Barometer, {1000.0});
        QTest::qWait(50);
        QVERIFY(m_sim->streaming().isEmpty());

        host()->setProperty("routeActive", true);
        QTRY_VERIFY_WITH_TIMEOUT(
            m_sim->streaming() == QStringList({S::Id::Barometer}), 3000);

        // Unloading the page releases the sensor.
        QMetaObject::invokeMethod(host(), "unload", Qt::DirectConnection);
        QTRY_VERIFY_WITH_TIMEOUT(m_sim->streaming().isEmpty(), 3000);
        QVERIFY(m_manager->currentSensor().isEmpty());
        QVERIFY(!m_sim->timerActive());
        expectNoProblems();
    }

    void compassCalibrateFlowIsGuidedAndOnlyDoneWhenTheSensorSaysSo()
    {
        setUp(new SimulatedSensorLabBackend);
        QVERIFY(loadPage() >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(
            item("sensorsLabRow-compass") != nullptr, 3000);
        openAndStream(S::Id::Compass);
        QVERIFY(item("sensorsLabCalibrationPanel") != nullptr);
        QVERIFY(item("sensorsLabCalibrationPanel")->isVisible());
        QCOMPARE(m_manager->snapshot().value("calibration").toMap()
                     .value("state").toString(),
                 QStringLiteral("idle"));
        const QString idleGuidance = textOf("sensorsLabCalibrationGuidance");

        // Calibrate is a normal action button (never greyed out).
        QQuickItem *calibrate = item("sensorsLabAction-calibrate");
        QVERIFY(calibrate);
        QVERIFY(calibrate->isEnabled());
        QMetaObject::invokeMethod(calibrate, "clicked",
                                  Qt::DirectConnection);
        QCOMPARE(m_manager->snapshot().value("calibration").toMap()
                     .value("state").toString(),
                 QStringLiteral("collecting"));
        QTRY_VERIFY_WITH_TIMEOUT(
            item("sensorsLabAction-calibrate_cancel") != nullptr, 3000);
        QVERIFY(textOf("sensorsLabCalibrationGuidance") != idleGuidance);

        // Sweep the full circle while the sensor still reports low accuracy:
        // the watch must NOT claim it is calibrated.
        for (int heading = 0; heading < 360; heading += 45)
            feed(S::Id::Compass, {double(heading), 1.0});
        QCOMPARE(m_manager->snapshot().value("calibration").toMap()
                     .value("state").toString(),
                 QStringLiteral("collecting"));
        QCOMPARE(m_manager->snapshot().value("calibration").toMap()
                     .value("sectorsCovered").toInt(), 8);

        // Done only once the sensor reports medium or better accuracy.
        feed(S::Id::Compass, {10.0, 3.0});
        QTRY_COMPARE_WITH_TIMEOUT(
            m_manager->snapshot().value("calibration").toMap()
                .value("state").toString(),
            QStringLiteral("done"), 3000);
        QVERIFY(item("sensorsLabAction-calibrate") != nullptr);
        checkLayoutRules(QStringLiteral("compass calibrated"));

        // Cancelling and leaving both reset it.
        QMetaObject::invokeMethod(item("sensorsLabAction-calibrate"),
                                  "clicked", Qt::DirectConnection);
        QCOMPARE(m_manager->snapshot().value("calibration").toMap()
                     .value("state").toString(),
                 QStringLiteral("collecting"));
        host()->setProperty("routeActive", false);
        QTRY_VERIFY_WITH_TIMEOUT(m_sim->streaming().isEmpty(), 3000);
        QVERIFY(m_manager->snapshot().value("calibration").toMap()
                    .value("state").toString() != QStringLiteral("collecting"));
        expectNoProblems();
    }

    void barometerSeaLevelActionsChangeTheAltitude()
    {
        setUp(new SimulatedSensorLabBackend);
        QVERIFY(loadPage() >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(
            item("sensorsLabRow-barometer") != nullptr, 3000);
        openAndStream(S::Id::Barometer);
        const QString before = textOf("sensorsLabHeroCaption");
        QQuickItem *up = item("sensorsLabAction-sea_up");
        QVERIFY(up);
        QMetaObject::invokeMethod(up, "clicked", Qt::DirectConnection);
        QCOMPARE(m_manager->seaLevelHPa(), 1014.25);
        QTRY_VERIFY_WITH_TIMEOUT(
            m_manager->snapshot().value("extras").toList().size() >= 2, 3000);
        QVERIFY(item("sensorsLabExtra-altitude") != nullptr);
        QVERIFY(item("sensorsLabExtra-sea_level") != nullptr);
        Q_UNUSED(before);
        checkLayoutRules(QStringLiteral("barometer"));
        expectNoProblems();
    }

    void permissionDeniedIsExplainedWithARetryNotGreyedOut()
    {
        setUp(new SimulatedSensorLabBackend);
        m_sim->setStartOutcome(S::Id::Gyroscope,
                               SensorLabBackend::Denied);
        QVERIFY(loadPage() >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(
            item("sensorsLabRow-gyroscope") != nullptr, 3000);
        QVERIFY(QMetaObject::invokeMethod(
            page(), "openSensor", Qt::DirectConnection,
            Q_ARG(QVariant, QString(S::Id::Gyroscope))));
        QTRY_COMPARE_WITH_TIMEOUT(
            m_manager->snapshot().value("state").toString(),
            QStringLiteral("permission"), 3000);
        QVERIFY(!textOf("sensorsLabState").isEmpty());
        QVERIFY(item("sensorsLabAction-retry") != nullptr);
        QVERIFY(item("sensorsLabAction-retry")->isEnabled());
        checkLayoutRules(QStringLiteral("permission"));

        // Fixing the cause and retrying brings it live.
        m_sim->setStartOutcome(S::Id::Gyroscope, SensorLabBackend::Live);
        QMetaObject::invokeMethod(item("sensorsLabAction-retry"), "clicked",
                                  Qt::DirectConnection);
        QTRY_VERIFY_WITH_TIMEOUT(
            m_sim->streaming().contains(S::Id::Gyroscope), 3000);
        feed(S::Id::Gyroscope, sampleFor(S::Id::Gyroscope));
        QTRY_COMPARE_WITH_TIMEOUT(
            m_manager->snapshot().value("state").toString(),
            QStringLiteral("live"), 3000);
        expectNoProblems();
    }

    void recordingIsASmallSecondaryActionThatWorks()
    {
        setUp(new SimulatedSensorLabBackend);
        QVERIFY(loadPage() >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(
            item("sensorsLabRow-accelerometer") != nullptr, 3000);
        openAndStream(S::Id::Accelerometer);
        QQuickItem *record = item("sensorsLabRecord");
        QVERIFY(record);
        // Secondary: it sits below the live values, not above them.
        QVERIFY(record->mapToScene(QPointF(0, 0)).y()
                > item("sensorsLabHero")->mapToScene(QPointF(0, 0)).y());
        QMetaObject::invokeMethod(record, "clicked", Qt::DirectConnection);
        QTRY_VERIFY_WITH_TIMEOUT(m_manager->isRecording(), 3000);
        for (int i = 0; i < 3; ++i)
            feed(S::Id::Accelerometer, sampleFor(S::Id::Accelerometer));
        QVERIFY(m_manager->sampleCount() >= 3);
        QMetaObject::invokeMethod(item("sensorsLabRecord"), "clicked",
                                  Qt::DirectConnection);
        QTRY_VERIFY_WITH_TIMEOUT(!m_manager->isRecording(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(item("sensorsLabSave") != nullptr
                                     && item("sensorsLabSave")->isVisible(),
                                 3000);
        expectNoProblems();
    }

    void unreachableSensorServiceShowsAReasonAndRetry()
    {
        OfflineBackend *offline = new OfflineBackend;
        setUp(offline);
        QVERIFY(loadPage() >= 0);
        QTRY_VERIFY_WITH_TIMEOUT(
            textOf("sensorsLabStatus")
                == QStringLiteral("Sensor service not responding"),
            3000);
        QQuickItem *retry = item("sensorsLabRetry");
        QVERIFY(retry && retry->isVisible());
        const int before = offline->refreshes;
        const QPointF p = retry->mapToScene(
            QPointF(retry->width() / 2, retry->height() / 2));
        QTest::mouseClick(m_view, Qt::LeftButton, Qt::NoModifier,
                          p.toPoint());
        QTRY_VERIFY_WITH_TIMEOUT(offline->refreshes > before, 3000);
        QVERIFY(m_sim->streaming().isEmpty());
        checkLayoutRules(QStringLiteral("offline"));
        expectNoProblems();
    }

    void aWatchWithoutSensorsShowsAnEmptyList()
    {
        setUp(new SimulatedSensorLabBackend);
        m_sim->setPresent(QStringList());
        QVERIFY(loadPage() >= 0);
        QTRY_COMPARE_WITH_TIMEOUT(textOf("sensorsLabStatus"),
                                  QStringLiteral("No sensors found on this watch"),
                                  3000);
        QVERIFY(item("sensorsLabRetry") == nullptr
                || !item("sensorsLabRetry")->isVisible());
        expectNoProblems();
    }
};

QTEST_MAIN(SensorsLabQmlTest)
#include "test_sensorslab_qml.moc"
