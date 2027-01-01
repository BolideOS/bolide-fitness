/*
 * Host-only regression test for the Fitness UI landing directly on a
 * requested page.
 *
 * The real FitnessView.qml and DetailView.qml are loaded (copied next to the
 * stub leaf pages by CMake) against stub QML modules. The stubs record which
 * pages were instantiated so the test can prove the default Workouts folder
 * page, or screen 0 of the target folder, is never built or shown before the
 * requested page.
 */
#include <QtTest>
#include <QQmlEngine>
#include <QQmlIncubator>
#include <QQuickItem>
#include <QQuickView>
#include <QUrl>

#ifndef FITNESSVIEW_TEST_STUB_DIR
#error "FITNESSVIEW_TEST_STUB_DIR must be defined"
#endif
#ifndef FITNESSVIEW_TEST_VIEW_DIR
#error "FITNESSVIEW_TEST_VIEW_DIR must be defined"
#endif
#ifndef FITNESSVIEW_TEST_HOST_QML
#error "FITNESSVIEW_TEST_HOST_QML must be defined"
#endif

// A bare test engine builds nested delegates at once. On the watch the
// shell's asynchronous Loader incubates FitnessView in short slices, so the
// PathView delegates are created later, after the model has arrived. This
// controller reproduces that window.
class SliceIncubation : public QQmlIncubationController
{
public:
    explicit SliceIncubation(QQmlEngine *engine) : m_engine(engine)
    {
        m_engine->setIncubationController(this);
    }
    ~SliceIncubation() override
    {
        m_engine->setIncubationController(nullptr);
    }

    void step()
    {
        if (incubatingObjectCount() > 0)
            incubateFor(0);
    }

private:
    QQmlEngine *m_engine;
};

class FitnessViewNavigationTest : public QObject
{
    Q_OBJECT

private:
    QQuickView *m_view = nullptr;
    QObject *m_runtime = nullptr;

    QQuickItem *host() const { return m_view->rootObject(); }

    QQuickItem *fitnessView() const
    {
        const QObject *loader =
            host()->property("loader").value<QObject *>();
        return loader
            ? loader->property("item").value<QQuickItem *>()
            : nullptr;
    }

    QQuickItem *child(const char *objectName) const
    {
        QQuickItem *view = fitnessView();
        return view
            ? view->findChild<QQuickItem *>(objectName)
            : nullptr;
    }

    // The singleton instance lives inside the engine; read it back through a
    // tiny component so the test observes exactly what the pages saw.
    QObject *runtimeSingleton() const
    {
        QQmlComponent component(m_view->engine());
        component.setData(
            "import QtQuick 2.9\n"
            "import org.bolide.fitness 1.0\n"
            "Item { property var runtime: FitnessRuntime }",
            QUrl());
        QObject *probe = component.create();
        if (!probe)
            return nullptr;
        QObject *runtime = probe->property("runtime").value<QObject *>();
        probe->deleteLater();
        return runtime;
    }

    void openView(const QVariantMap &properties)
    {
        QMetaObject::invokeMethod(
            m_runtime, "reset", Qt::DirectConnection);
        QVERIFY(QMetaObject::invokeMethod(
            host(), "open", Qt::DirectConnection,
            Q_ARG(QVariant, QUrl::fromLocalFile(
                QStringLiteral(FITNESSVIEW_TEST_VIEW_DIR)
                + QStringLiteral("/FitnessView.qml"))),
            Q_ARG(QVariant, properties)));
        QVERIFY(fitnessView());
    }

    void closeView()
    {
        QVERIFY(QMetaObject::invokeMethod(
            host(), "open", Qt::DirectConnection,
            Q_ARG(QVariant, QUrl()),
            Q_ARG(QVariant, QVariantMap())));
    }

    int folderPagesBuilt() const
    {
        return m_runtime->property("folderPagesBuilt").toInt();
    }

    QStringList screensBuilt() const
    {
        return m_runtime->property("screensBuilt").toStringList();
    }

    // Spin the event loop for the whole 200 ms + 200 ms transition window and
    // record whether the folder page was ever visible or the detail view was
    // ever not fully opaque.
    void sampleForOneSecond(
        bool *folderEverVisible, qreal *minDetailOpacity)
    {
        QElapsedTimer timer;
        timer.start();
        while (timer.elapsed() < 1000) {
            QQuickItem *folderView = child("fitnessFolderView");
            QQuickItem *detailView = child("detailView");
            if (folderView && folderView->isVisible()
                    && folderView->opacity() > 0)
                *folderEverVisible = true;
            if (detailView)
                *minDetailOpacity = qMin(
                    *minDetailOpacity, detailView->opacity());
            QTest::qWait(10);
        }
    }

    // A finger drag from y = from to y = to, slow enough not to flick.
    void swipe(int from, int to, int x = 300)
    {
        static QTouchDevice *device = QTest::createTouchDevice();
        QTest::touchEvent(m_view, device).press(0, QPoint(x, from));
        for (int i = 1; i <= 10; ++i) {
            QTest::qWait(16);
            QTest::touchEvent(m_view, device)
                .move(0, QPoint(x, from + (to - from) * i / 10));
        }
        QTest::touchEvent(m_view, device).release(0, QPoint(x, to));
        QTest::qWait(600);
    }

    int selectedFolder() const
    {
        return fitnessView()->property("selectedFolderIndex").toInt();
    }

private slots:
    void initTestCase()
    {
        qputenv("QT_QUICK_BACKEND", "software");
        m_view = new QQuickView;
        m_view->engine()->addImportPath(
            QStringLiteral(FITNESSVIEW_TEST_STUB_DIR));
        m_view->engine()->addImportPath(
            QStringLiteral(FITNESSVIEW_TEST_THEME_DIR));
        m_view->setResizeMode(QQuickView::SizeRootObjectToView);
        m_view->setSource(QUrl::fromLocalFile(
            QStringLiteral(FITNESSVIEW_TEST_HOST_QML)));
        QVERIFY2(m_view->status() == QQuickView::Ready,
                 qPrintable(m_view->errors().value(0).toString()));
        m_view->resize(320, 360);
        m_view->show();
        m_runtime = runtimeSingleton();
        QVERIFY(m_runtime);
    }

    void cleanupTestCase()
    {
        delete m_view;
        m_view = nullptr;
    }

    void cleanup()
    {
        closeView();
        host()->property("loader").value<QObject *>()
            ->setProperty("asynchronous", false);
        QTest::qWait(20);
    }

    void targetPageIsTheFirstPageAndTheFolderPageIsNeverBuilt()
    {
        openView({
            {QStringLiteral("initialPageId"),
             QStringLiteral("steps-history")},
            {QStringLiteral("initialReturnToHost"), true}});

        // Synchronously after creation: the state a first frame would show.
        QCOMPARE(fitnessView()->property("navState").toString(),
                 QStringLiteral("l2"));
        QCOMPARE(fitnessView()->property("activeFolderId").toString(),
                 QStringLiteral("health"));
        QVERIFY(fitnessView()->property("returnToHostOnBack").toBool());
        QCOMPARE(folderPagesBuilt(), 0);

        QQuickItem *folderView = child("fitnessFolderView");
        QQuickItem *detailView = child("detailView");
        QQuickItem *pathView = child("detailScreenPathView");
        QVERIFY(folderView && detailView && pathView);
        QVERIFY(!folderView->isVisible());
        QVERIFY(detailView->isVisible());
        QCOMPARE(detailView->opacity(), 1.0);
        QCOMPARE(pathView->property("currentIndex").toInt(), 4);
        QCOMPARE(screensBuilt().value(0), QStringLiteral("steps-history"));
        QVERIFY2(!screensBuilt().contains(QStringLiteral("body-metrics")),
                 "screen 0 of the folder must not be built first");

        bool folderEverVisible = false;
        qreal minDetailOpacity = 1.0;
        sampleForOneSecond(&folderEverVisible, &minDetailOpacity);
        QVERIFY(!folderEverVisible);
        QCOMPARE(minDetailOpacity, 1.0);
        QCOMPARE(folderPagesBuilt(), 0);
        QCOMPARE(pathView->property("currentIndex").toInt(), 4);
        QCOMPARE(screensBuilt().value(0), QStringLiteral("steps-history"));
        QVERIFY(!screensBuilt().contains(QStringLiteral("body-metrics")));
    }

    void targetScreenIsFullyOpaqueWithoutAFadeIn()
    {
        openView({
            {QStringLiteral("initialPageId"),
             QStringLiteral("heart-rate-history")},
            {QStringLiteral("initialReturnToHost"), true}});
        QQuickItem *pathView = child("detailScreenPathView");
        QVERIFY(pathView);
        QQuickItem *current =
            pathView->property("currentItem").value<QQuickItem *>();
        QVERIFY(current);
        QCOMPARE(current->opacity(), 1.0);
        QCOMPARE(current->scale(), 1.0);
        QVERIFY(current->isVisible());
    }

    void workoutsTargetNeverBuildsTheFolderPage()
    {
        openView({
            {QStringLiteral("initialPageId"), QStringLiteral("workouts")},
            {QStringLiteral("initialReturnToHost"), true}});
        QCOMPARE(fitnessView()->property("navState").toString(),
                 QStringLiteral("l2"));
        QCOMPARE(fitnessView()->property("activeFolderId").toString(),
                 QStringLiteral("workouts"));
        QCOMPARE(folderPagesBuilt(), 0);
        bool folderEverVisible = false;
        qreal minDetailOpacity = 1.0;
        sampleForOneSecond(&folderEverVisible, &minDetailOpacity);
        QVERIFY(!folderEverVisible);
        QCOMPARE(folderPagesBuilt(), 0);
    }

    void workoutStartTargetOpensThatWorkoutAndReturnsToTheHost()
    {
        openView({
            {QStringLiteral("initialPageId"),
             QStringLiteral("workout-start:hike")},
            {QStringLiteral("initialReturnToHost"), true}});
        const auto showsStartPageFor = [this](const QString &type) {
            return fitnessView()->property("navState").toString()
                    == QLatin1String("l2")
                && fitnessView()->property("activeFolderId").toString()
                    == QLatin1String("workouts")
                && fitnessView()->property("activeWorkoutType").toString()
                    == type
                && fitnessView()->property("returnToHostOnBack").toBool();
        };
        QVERIFY(showsStartPageFor(QStringLiteral("hike")));
        QCOMPARE(folderPagesBuilt(), 0);

        QVERIFY(QMetaObject::invokeMethod(
            fitnessView(), "openGlance", Qt::DirectConnection,
            Q_ARG(QVariant, QStringLiteral("workout-start:yoga")),
            Q_ARG(QVariant, true)));
        QVERIFY(showsStartPageFor(QStringLiteral("yoga")));
    }

    void unknownTargetFallsBackToTheFolderPage()
    {
        openView({
            {QStringLiteral("initialPageId"),
             QStringLiteral("no-such-page")},
            {QStringLiteral("initialReturnToHost"), true}});
        QCOMPARE(fitnessView()->property("navState").toString(),
                 QStringLiteral("l1"));
        QVERIFY(!fitnessView()->property("returnToHostOnBack").toBool());
        QCOMPARE(folderPagesBuilt(), 1);
    }

    void defaultStartStillBuildsTheFolderPageOnce()
    {
        openView({});
        QCOMPARE(fitnessView()->property("navState").toString(),
                 QStringLiteral("l1"));
        QCOMPARE(folderPagesBuilt(), 1);
        QQuickItem *folderView = child("fitnessFolderView");
        QVERIFY(folderView && folderView->isVisible());
    }

    // The Workouts page scrolls, and its list used to keep every swipe, so
    // the other folders could not be reached.
    void swipingPastTheEndOfTheWorkoutsPageOpensTheNextFolder()
    {
        openView({});
        QQuickItem *page = child("workoutFolderPage");
        QVERIFY(page);
        QQuickItem *list = nullptr;
        for (QQuickItem *item : page->childItems()) {
            if (item->inherits("QQuickFlickable"))
                list = item;
        }
        QVERIFY(list);
        // The column gets its height when it is laid out for the first frame.
        QTest::qWait(100);
        const qreal end =
            list->property("contentHeight").toReal() - list->height();
        QVERIFY2(end > 0, "the page must scroll for this test");

        swipe(280, 260);
        QCOMPARE(selectedFolder(), 0);
        list->setProperty("contentY", end);
        swipe(300, 100);
        QCOMPARE(selectedFolder(), 1);
        swipe(100, 300);
        QCOMPARE(selectedFolder(), 0);
        QVERIFY(child("workoutFolderPage"));
    }

    // The swipe also counts as a click, which must not press whatever the
    // new page has under the finger.
    void swipingToTheWorkoutsPageDoesNotPressItsButtons()
    {
        openView({});
        for (int x = 60; x <= 260; x += 100) {
            for (int to = 60; to <= 160; to += 100) {
                fitnessView()->setProperty("selectedFolderIndex", 2);
                QVERIFY(QMetaObject::invokeMethod(
                    fitnessView(), "restoreFolderPosition",
                    Qt::DirectConnection));
                swipe(300, to, x);
                QCOMPARE(selectedFolder(), 0);
                QCOMPARE(fitnessView()->property("navState").toString(),
                         QStringLiteral("l1"));
            }
        }
    }

    void theAppKeepsTheScreenEdgesOnlyWhileASectionIsOpen()
    {
        QMetaObject::invokeMethod(m_runtime, "reset", Qt::DirectConnection);
        QVERIFY(QMetaObject::invokeMethod(
            host(), "open", Qt::DirectConnection,
            Q_ARG(QVariant, QUrl::fromLocalFile(
                QStringLiteral(FITNESSVIEW_TEST_VIEW_DIR "/main.qml"))),
            Q_ARG(QVariant, QVariantMap())));
        QQuickItem *app = fitnessView();
        QVERIFY(app);
        auto *view = app->findChild<QQuickItem *>("fitnessView");
        QVERIFY(view);
        QCOMPARE(app->property("overridesSystemGestures").toBool(), false);

        QVERIFY(QMetaObject::invokeMethod(
            view, "enterFolder", Qt::DirectConnection,
            Q_ARG(QVariant, QStringLiteral("health"))));
        QCOMPARE(app->property("overridesSystemGestures").toBool(), true);

        // Starts where the shell would otherwise close the app.
        QTest::mousePress(m_view, Qt::LeftButton, {}, {10, 180});
        for (int x = 30; x <= 190; x += 20)
            QTest::mouseMove(m_view, {x, 180});
        QTest::mouseRelease(m_view, Qt::LeftButton, {}, {190, 180});
        QTRY_COMPARE(view->property("navState").toString(),
                     QStringLiteral("l1"));
        QCOMPARE(app->property("overridesSystemGestures").toBool(), false);

        QVERIFY(QMetaObject::invokeMethod(
            view, "enterFolder", Qt::DirectConnection,
            Q_ARG(QVariant, QStringLiteral("health"))));
        QTest::mouseClick(m_view, Qt::LeftButton, {}, {24, 180});
        QTRY_COMPARE(view->property("navState").toString(),
                     QStringLiteral("l1"));
    }

    void leavingTheTargetBuildsTheFolderPageOnDemand()
    {
        openView({
            {QStringLiteral("initialPageId"),
             QStringLiteral("steps-history")},
            {QStringLiteral("initialReturnToHost"), false}});
        QCOMPARE(folderPagesBuilt(), 0);
        QVERIFY(QMetaObject::invokeMethod(
            fitnessView(), "backToL1", Qt::DirectConnection));
        QCOMPARE(fitnessView()->property("navState").toString(),
                 QStringLiteral("l1"));
        QCOMPARE(folderPagesBuilt(), 1);
    }

    void liveGlanceRequestLandsOnTheRequestedScreen()
    {
        openView({});
        QMetaObject::invokeMethod(
            m_runtime, "reset", Qt::DirectConnection);
        QVariant opened;
        QVERIFY(QMetaObject::invokeMethod(
            fitnessView(), "openGlance", Qt::DirectConnection,
            Q_RETURN_ARG(QVariant, opened),
            Q_ARG(QVariant, QStringLiteral("steps-history")),
            Q_ARG(QVariant, true)));
        QVERIFY(opened.toBool());

        // Everything above ran inside one event-loop turn, so no frame can
        // have been rendered between the request and the final state.
        QQuickItem *pathView = child("detailScreenPathView");
        QVERIFY(pathView);
        QCOMPARE(fitnessView()->property("navState").toString(),
                 QStringLiteral("l2"));
        QCOMPARE(pathView->property("currentIndex").toInt(), 4);
        QQuickItem *current =
            pathView->property("currentItem").value<QQuickItem *>();
        QVERIFY(current);
        QCOMPARE(current->opacity(), 1.0);
        QCOMPARE(current->scale(), 1.0);

        QTest::qWait(500);
        QCOMPARE(pathView->property("currentIndex").toInt(), 4);
        QCOMPARE(folderPagesBuilt(), 0);
    }

    void asynchronousIncubationStillCentresTheRequestedScreen_data()
    {
        QTest::addColumn<QString>("pageId");
        QTest::addColumn<int>("index");
        QTest::newRow("steps") << QStringLiteral("steps-history") << 4;
        QTest::newRow("heart-rate")
            << QStringLiteral("heart-rate-history") << 3;
    }

    // The shell creates the view through an asynchronous Loader. The PathView
    // then receives its model after the requested screen was already known,
    // and its model reset must not drop the index and leave the screen
    // half-way between two slots.
    void asynchronousIncubationStillCentresTheRequestedScreen()
    {
        QFETCH(QString, pageId);
        QFETCH(int, index);
        const QVariantMap properties{
            {QStringLiteral("initialPageId"), pageId},
            {QStringLiteral("initialReturnToHost"), true}};
        QMetaObject::invokeMethod(
            m_runtime, "reset", Qt::DirectConnection);
        host()->property("loader").value<QObject *>()
            ->setProperty("asynchronous", true);
        QVERIFY(QMetaObject::invokeMethod(
            host(), "open", Qt::DirectConnection,
            Q_ARG(QVariant, QUrl::fromLocalFile(
                QStringLiteral(FITNESSVIEW_TEST_VIEW_DIR)
                + QStringLiteral("/FitnessView.qml"))),
            Q_ARG(QVariant, properties)));
        QTRY_VERIFY_WITH_TIMEOUT(child("detailScreenPathView"), 5000);
        QQuickItem *pathView = child("detailScreenPathView");
        QTest::qWait(500);

        QCOMPARE(pathView->property("currentIndex").toInt(), index);
        QQuickItem *current =
            pathView->property("currentItem").value<QQuickItem *>();
        QVERIFY(current);
        QVERIFY(current->isVisible());
        QCOMPARE(current->opacity(), 1.0);
        // The current screen sits on the middle slot of the path.
        QCOMPARE(current->y() + current->height() / 2,
                 pathView->height() / 2);
    }

    // PathView.positionViewAtIndex() derives the index from the delegates it
    // has already built and falls back to 0 when there are none. With the
    // delegates incubated in slices the requested screen must still win.
    void slicedIncubationStillCentresTheRequestedScreen_data()
    {
        QTest::addColumn<QString>("pageId");
        QTest::addColumn<int>("index");
        QTest::newRow("steps") << QStringLiteral("steps-history") << 4;
        QTest::newRow("heart-rate")
            << QStringLiteral("heart-rate-history") << 3;
    }

    void slicedIncubationStillCentresTheRequestedScreen()
    {
        QFETCH(QString, pageId);
        QFETCH(int, index);
        const QVariantMap properties{
            {QStringLiteral("initialPageId"), pageId},
            {QStringLiteral("initialReturnToHost"), true}};
        SliceIncubation incubation(m_view->engine());
        QMetaObject::invokeMethod(
            m_runtime, "reset", Qt::DirectConnection);
        host()->property("loader").value<QObject *>()
            ->setProperty("asynchronous", true);
        QVERIFY(QMetaObject::invokeMethod(
            host(), "open", Qt::DirectConnection,
            Q_ARG(QVariant, QUrl::fromLocalFile(
                QStringLiteral(FITNESSVIEW_TEST_VIEW_DIR)
                + QStringLiteral("/FitnessView.qml"))),
            Q_ARG(QVariant, properties)));

        QElapsedTimer timer;
        timer.start();
        bool sawPathView = false;
        while (timer.elapsed() < 3000) {
            incubation.step();
            QTest::qWait(1);
            QQuickItem *view = child("detailScreenPathView");
            if (!view)
                continue;
            sawPathView = true;
            if (incubation.incubatingObjectCount() == 0
                    && view->property("currentItem").value<QQuickItem *>())
                break;
        }
        QVERIFY(sawPathView);
        QTest::qWait(300);

        QQuickItem *pathView = child("detailScreenPathView");
        QVERIFY(pathView);
        QCOMPARE(pathView->property("currentIndex").toInt(), index);
        QQuickItem *current =
            pathView->property("currentItem").value<QQuickItem *>();
        QVERIFY(current);
        QVERIFY(current->isVisible());
        QCOMPARE(current->opacity(), 1.0);
        QCOMPARE(current->y() + current->height() / 2,
                 pathView->height() / 2);
        QVERIFY(screensBuilt().contains(pageId));
    }

    void scrollingStillDimsAndAnimatesNeighbours()
    {
        openView({
            {QStringLiteral("initialPageId"),
             QStringLiteral("steps-history")},
            {QStringLiteral("initialReturnToHost"), true}});
        QTest::qWait(100);
        QQuickItem *pathView = child("detailScreenPathView");
        QVERIFY(pathView);
        QQuickItem *previous =
            pathView->property("currentItem").value<QQuickItem *>();
        QVERIFY(previous);
        QCOMPARE(previous->opacity(), 1.0);

        pathView->setProperty("currentIndex", 3);
        QTest::qWait(60);
        // Part-way through the 200 ms animation: neither snapped nor done.
        QVERIFY2(previous->opacity() < 1.0 && previous->opacity() > 0.3,
                 qPrintable(QString::number(previous->opacity())));
        QTest::qWait(400);
        QCOMPARE(previous->opacity(), 0.3);
    }
};

QTEST_MAIN(FitnessViewNavigationTest)
#include "test_fitnessview_navigation.moc"
