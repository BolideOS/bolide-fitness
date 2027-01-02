#include <bolide-fitness/fitnessruntime.h>

#include <QGuiApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QElapsedTimer>
#include <QFont>
#include <QLibrary>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItemGrabResult>
#include <QQuickItem>
#include <QQuickView>
#include <QQuickWindow>
#include <QResource>
#include <QSet>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include <cstdio>

namespace {

bool verifyComponent(
    QQmlEngine &engine, const QUrl &url, const char *label)
{
    QQmlComponent component(
        &engine, url, QQmlComponent::PreferSynchronous);
    QObject *object = component.create();
    if (!object) {
        std::fprintf(
            stderr, "failed to construct %s QML root:\n",
            label);
        for (const QQmlError &error : component.errors())
            std::fprintf(
                stderr, "%s\n",
                qPrintable(error.toString()));
        return false;
    }
    delete object;
    return true;
}

bool loadAsteroidQmlResources(QQmlEngine &engine)
{
    if (QResource(QStringLiteral(
            "org/asteroid/controls/qml/Label.qml"))
            .isValid())
        return true;

    bool loaded = false;
    for (const QString &importPath : engine.importPathList()) {
        const QString pluginPath =
            importPath
            + QStringLiteral(
                "/org/asteroid/controls/"
                "libasteroidcontrolsplugin.so");
        if (!QFileInfo::exists(pluginPath))
            continue;
        QLibrary plugin(pluginPath);
        plugin.setLoadHints(
            QLibrary::ExportExternalSymbolsHint
            | QLibrary::PreventUnloadHint);
        if (plugin.load()) {
            QFunctionPointer initialize =
                plugin.resolve(
                    "qInitResources_resources");
            if (!initialize) {
                initialize = plugin.resolve(
                    "_Z24qInitResources_resourcesv");
            }
            if (!initialize) {
                std::fprintf(
                    stderr,
                    "Asteroid QML resource "
                    "initializer missing: %s\n",
                    qPrintable(pluginPath));
                return false;
            }
            initialize();
            loaded = true;
            break;
        }
        std::fprintf(
            stderr, "%s\n",
            qPrintable(plugin.errorString()));
    }
    return loaded;
}

void processEventsFor(int milliseconds)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < milliseconds) {
        QCoreApplication::processEvents(
            QEventLoop::AllEvents, 25);
    }
}

QQuickItem *findItem(
    QObject *root, const QString &objectName)
{
    if (!root)
        return nullptr;
    return root->findChild<QQuickItem*>(
        objectName,
        Qt::FindChildrenRecursively);
}

QQuickItem *findVisibleItem(
    QObject *root, const QString &objectName)
{
    if (!root)
        return nullptr;
    const QList<QQuickItem*> items =
        root->findChildren<QQuickItem*>(
            objectName,
            Qt::FindChildrenRecursively);
    for (QQuickItem *item : items) {
        if (item->isVisible())
            return item;
    }
    return nullptr;
}

bool createInteractiveRoot(
    QQmlEngine &engine,
    QQmlComponent &component,
    QQuickWindow &window,
    const QByteArray &qml,
    QQuickItem **root)
{
    component.setData(
        qml,
        QUrl(QStringLiteral(
            "qrc:/qml/runtime-click-test.qml")));
    QQuickItem *item =
        qobject_cast<QQuickItem*>(
            component.create());
    if (!item) {
        for (const QQmlError &error :
             component.errors()) {
            std::fprintf(
                stderr, "%s\n",
                qPrintable(error.toString()));
        }
        return false;
    }
    window.resize(320, 360);
    item->setSize(window.size());
    item->setParentItem(
        window.contentItem());
    window.show();
    processEventsFor(800);
    *root = item;
    return window.isVisible();
}

bool clickItem(
    QQuickWindow &window,
    QQuickItem *item)
{
    if (!item || !item->isVisible())
        return false;
    for (QQuickItem *ancestor =
             item->parentItem();
         ancestor;
         ancestor = ancestor->parentItem()) {
        if (!ancestor->property(
                "contentHeight").isValid()
                || ancestor->property(
                    "contentHeight").toDouble()
                    <= ancestor->height())
            continue;
        const QRectF itemRect =
            item->mapRectToItem(
                ancestor,
                item->boundingRect());
        const double contentY =
            ancestor->property(
                "contentY").toDouble();
        const double maximum =
            qMax(
                0.0,
                ancestor->property(
                    "contentHeight").toDouble()
                    - ancestor->height());
        double target = contentY;
        if (itemRect.y() < 0.0)
            target += itemRect.y();
        else if (itemRect.bottom()
                 > ancestor->height())
            target +=
                itemRect.bottom()
                - ancestor->height();
        ancestor->setProperty(
            "contentY",
            qBound(0.0, target, maximum));
        processEventsFor(180);
        break;
    }
    const QPoint point =
        item->mapToScene(
            item->boundingRect().center())
            .toPoint();
    QTest::mouseClick(
        &window,
        Qt::LeftButton,
        Qt::NoModifier,
        point,
        80);
    processEventsFor(400);
    return true;
}

QImage grabItemImage(QQuickItem *item)
{
    const auto grab = item->grabToImage();
    if (!grab)
        return {};
    QEventLoop wait;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(grab.data(), &QQuickItemGrabResult::ready,
                     &wait, &QEventLoop::quit);
    QObject::connect(&timeout, &QTimer::timeout, &wait, &QEventLoop::quit);
    timeout.start(1500);
    wait.exec();
    return grab->image();
}

bool saveWindowScreenshot(
    QQuickWindow &window,
    const QString &fileName)
{
    const QByteArray outputDirectory =
        qgetenv("BOLIDE_FITNESS_SCREENSHOT_DIR");
    if (outputDirectory.isEmpty())
        return true;
    const QString directory =
        QString::fromLocal8Bit(outputDirectory);
    if (!QDir().mkpath(directory))
        return false;
    for (QQuickItem *item :
         window.contentItem()
             ->findChildren<QQuickItem*>(
                 QString(),
                 Qt::FindChildrenRecursively)) {
        if (!item->property(
                "contentY").isValid())
            continue;
        item->setProperty(
            "contentY", 0.0);
    }
    processEventsFor(250);
    QString outputPath =
        QDir(directory).filePath(fileName);
    outputPath.replace(
        QStringLiteral(".png"),
        QStringLiteral(".ppm"));
    const QImage image = grabItemImage(window.contentItem())
        .convertToFormat(QImage::Format_RGB888);
    if (image.isNull()) {
        std::fprintf(
            stderr,
            "Could not capture %s\n",
            qPrintable(fileName));
        return true;
    }
    QFile output(outputPath);
    if (!output.open(QIODevice::WriteOnly
                     | QIODevice::Truncate)) {
        std::fprintf(
            stderr,
            "Could not open screenshot %s\n",
            qPrintable(outputPath));
        return true;
    }
    output.write(
        QByteArrayLiteral("P6\n")
        + QByteArray::number(image.width())
        + QByteArrayLiteral(" ")
        + QByteArray::number(image.height())
        + QByteArrayLiteral("\n255\n"));
    const int rowBytes = image.width() * 3;
    for (int row = 0; row < image.height(); ++row) {
        if (output.write(
                reinterpret_cast<const char*>(
                    image.constScanLine(row)),
                rowBytes) != rowBytes)
            return true;
    }
    return true;
}

bool createUiScaleAccessor(
    QQmlEngine &engine,
    QObject **root,
    QObject **uiScale)
{
    QQmlComponent component(&engine);
    component.setData(
        QByteArrayLiteral(
            "import QtQuick 2.9\n"
            "import org.bolide.ui 1.0\n"
            "QtObject { property var singleton: "
            "UiScale; property real textProbe: "
            "UiScale.textPx(14); "
            "property real controlProbe: "
            "UiScale.controlPx(44) }\n"),
        QUrl(QStringLiteral(
            "qrc:/qml/ui-scale-audit.qml")));
    QObject *instance = component.create();
    if (!instance) {
        for (const QQmlError &error : component.errors())
            std::fprintf(
                stderr, "%s\n",
                qPrintable(error.toString()));
        return false;
    }
    QObject *singleton =
        instance->property("singleton").value<QObject*>();
    if (!singleton) {
        delete instance;
        return false;
    }
    *root = instance;
    *uiScale = singleton;
    return true;
}

bool setUiScaleProfile(
    QObject *uiScale,
    const QString &textSize,
    const QString &controlSize,
    const QString &fontFamily)
{
    return uiScale
        && uiScale->setProperty(
            "textSize", textSize)
        && uiScale->setProperty(
            "controlSize", controlSize)
        && uiScale->setProperty(
            "fontFamily", fontFamily);
}

bool verifyUiScaleProfile(
    QObject *accessor,
    QObject *uiScale,
    const QString &textSize,
    const QString &controlSize,
    const QString &fontFamily)
{
    if (!accessor || !uiScale
            || uiScale->property(
                "textSize").toString()
                    != textSize
            || uiScale->property(
                "controlSize").toString()
                    != controlSize
            || uiScale->property(
                "fontFamily").toString()
                    != fontFamily)
        return false;
    const double textProbe =
        accessor->property(
            "textProbe").toDouble();
    const double controlProbe =
        accessor->property(
            "controlProbe").toDouble();
    const double expectedText =
        textSize == QStringLiteral("large")
            ? 17.5
            : (textSize
                    == QStringLiteral(
                        "extra-large")
                ? 21.0
                : 14.0);
    const double expectedControl =
        controlSize
                == QStringLiteral("large")
            ? 52.0
            : (controlSize
                    == QStringLiteral(
                        "extra-large")
                ? 60.0
                : 44.0);
    return qAbs(textProbe - expectedText)
                < 0.1
        && qAbs(
            controlProbe - expectedControl)
                < 0.1;
}

QList<QQuickItem*> visibleItems(
    QObject *root)
{
    QList<QQuickItem*> items;
    QSet<QQuickItem*> seen;
    const auto append = [&items, &seen](
        QQuickItem *item) {
        if (!item || seen.contains(item))
            return;
        seen.insert(item);
        items.append(item);
    };
    if (QQuickItem *item =
            qobject_cast<QQuickItem*>(root)) {
        append(item);
    }
    const QList<QQuickItem*> baseItems =
        root->findChildren<QQuickItem*>(
            QString(),
            Qt::FindChildrenRecursively);
    for (QQuickItem *item : baseItems)
        append(item);
    const QList<QQuickItem*> pathAndLoaderItems =
        items;
    for (QQuickItem *item :
         pathAndLoaderItems) {
        if (item->property(
                "currentItem").isValid()) {
            QQuickItem *current =
                item->property(
                    "currentItem")
                    .value<QQuickItem*>();
            append(current);
            if (current) {
                for (QQuickItem *child :
                     current
                         ->findChildren<
                             QQuickItem*>(
                             QString(),
                             Qt::FindChildrenRecursively))
                    append(child);
            }
        }
        if (item->property(
                "item").isValid()) {
            append(
                item->property("item")
                    .value<QQuickItem*>());
        }
    }
    const QList<QQuickItem*> loaderItems =
        items;
    for (QQuickItem *item : loaderItems) {
        if (!item->property("item").isValid())
            continue;
        QQuickItem *loaded =
            item->property("item")
                .value<QQuickItem*>();
        append(loaded);
        if (loaded) {
            for (QQuickItem *child :
                 loaded->findChildren<
                     QQuickItem*>(
                     QString(),
                     Qt::FindChildrenRecursively))
                append(child);
        }
    }
    return items;
}

bool itemIsInViewport(
    const QQuickWindow &window,
    QQuickItem *item,
    QRectF *sceneRect = nullptr)
{
    const QRectF viewport(
        0.0, 0.0,
        window.width(),
        window.height());
    const QRectF bounds =
        item->mapRectToScene(
            item->boundingRect());
    if (sceneRect)
        *sceneRect = bounds;
    return bounds.width() > 0.0
        && bounds.height() > 0.0
        && viewport.contains(
            bounds.center());
}

bool auditVisibleUi(
    QQuickWindow &window,
    QQuickItem *root,
    int minimumControl,
    const QString &fontFamily,
    const QString &route,
    bool requireTouchTarget = true)
{
    bool foundText = false;
    int touchTargets = 0;
    for (QQuickItem *item :
         visibleItems(root)) {
        if (!item->isVisible()
                || !item->isEnabled())
            continue;
        QRectF bounds;
        if (!itemIsInViewport(
                window, item, &bounds))
            continue;

        const QByteArray className =
            item->metaObject()->className();
        if (className.contains("Text")
                || (item->property(
                        "text").isValid()
                    && item->property(
                        "font").isValid())) {
            const QString text =
                item->property(
                    "text").toString();
            if (!text.isEmpty()) {
                foundText = true;
                const QFont font =
                    item->property(
                        "font").value<QFont>();
                if (font.pixelSize() > 0
                        && font.pixelSize() < 14) {
                    std::fprintf(
                        stderr,
                        "Text below 14px on %s: "
                        "%s %dpx '%s'\n",
                        qPrintable(route),
                        className.constData(),
                        font.pixelSize(),
                        qPrintable(text.left(80)));
                    return false;
                }
                if (!fontFamily.isEmpty()
                        && font.family()
                            .compare(
                                fontFamily,
                                Qt::CaseInsensitive)
                            != 0) {
                    std::fprintf(
                        stderr,
                        "Font preference not applied "
                        "on %s: expected %s got %s "
                        "for '%s'\n",
                        qPrintable(route),
                        qPrintable(fontFamily),
                        qPrintable(font.family()),
                        qPrintable(text.left(80)));
                    return false;
                }
                const double implicitHeight =
                    item->property(
                        "implicitHeight").toDouble();
                if (implicitHeight > 0.0
                        && item->height()
                            + 0.75
                                < implicitHeight) {
                    std::fprintf(
                        stderr,
                        "Clipped text on %s: "
                        "'%s' height %.1f "
                        "implicit %.1f\n",
                        qPrintable(route),
                        qPrintable(text.left(80)),
                        item->height(),
                        implicitHeight);
                    return false;
                }
                const int wrapMode =
                    item->property(
                        "wrapMode").toInt();
                const double implicitWidth =
                    item->property(
                        "implicitWidth").toDouble();
                if (wrapMode == 0
                        && implicitWidth
                            > item->width() + 0.75) {
                    std::fprintf(
                        stderr,
                        "Unwrapped clipped text on %s: "
                        "'%s' width %.1f "
                        "implicit %.1f\n",
                        qPrintable(route),
                        qPrintable(text.left(80)),
                        item->width(),
                        implicitWidth);
                    return false;
                }
            }
        }

        const bool isTouchTarget =
            className.contains("MouseArea")
                || className.contains(
                    "IconButton");
        if (isTouchTarget
                && item->property(
                    "enabled").toBool()) {
            ++touchTargets;
            if (item->width()
                    + 0.75 < minimumControl
                    || item->height()
                        + 0.75 < minimumControl) {
                std::fprintf(
                    stderr,
                    "Touch target below %d on %s: "
                    "%s %.1fx%.1f name=%s\n",
                    minimumControl,
                    qPrintable(route),
                    className.constData(),
                    item->width(),
                    item->height(),
                    qPrintable(
                        item->objectName()));
                return false;
            }
        }
    }
    if (!foundText) {
        std::fprintf(
            stderr,
            "No visible text on route %s\n",
            qPrintable(route));
        return false;
    }
    return !requireTouchTarget
        || touchTargets >= 1;
}

bool verifyPrimaryRouteVisible(
    QQuickWindow &window,
    QQuickItem *root,
    const QString &pageId)
{
    QString objectName;
    if (pageId == QStringLiteral("workouts"))
        objectName = QStringLiteral(
            "allWorkoutsPage");
    else if (pageId
                 == QStringLiteral(
                     "sleep-overview"))
        objectName = QStringLiteral(
            "sleepPage");
    else if (pageId
                 == QStringLiteral(
                     "body-metrics"))
        objectName = QStringLiteral(
            "bodyMetricsPage");
    else if (pageId
                 == QStringLiteral("readiness"))
        objectName = QStringLiteral(
            "readinessPage");
    else if (pageId
                 == QStringLiteral("trends"))
        objectName = QStringLiteral(
            "trendsPage");
    else if (pageId
                 == QStringLiteral(
                     "heart-rate-history"))
        objectName = QStringLiteral(
            "healthHistoryPage-hr");
    else if (pageId
                 == QStringLiteral(
                     "steps-history"))
        objectName = QStringLiteral(
            "healthHistoryPage-steps");
    else if (pageId
                 == QStringLiteral(
                     "wellness-check"))
        objectName = QStringLiteral(
            "wellnessPage");
    else if (pageId
                 == QStringLiteral(
                     "sensors-lab-detail"))
        objectName = QStringLiteral(
            "sensorsLabPage");
    else if (pageId
                 == QStringLiteral(
                     "settings-detail"))
        objectName = QStringLiteral(
            "fitnessSettingsPage");
    if (objectName.isEmpty())
        return true;
    const auto candidates = visibleItems(root);
    if (pageId == QLatin1String("heart-rate-history")
            || pageId == QLatin1String("steps-history")) {
        const QRectF viewport(0, 0, window.width(), window.height());
        for (auto *candidate : candidates) {
            if (candidate->objectName().startsWith(QLatin1String("detailScreenLoader-"))
                    && candidate->isVisible() && candidate->parentItem()
                    && !candidate->parentItem()->property("currentScreen").toBool()
                    && candidate->mapRectToScene(candidate->boundingRect()).intersects(viewport)) {
                std::fprintf(stderr, "Adjacent detail visible over %s: %s\n",
                             qPrintable(pageId), qPrintable(candidate->objectName()));
                return false;
            }
        }
    }
    QQuickItem *item = nullptr;
    for (QQuickItem *candidate : candidates) {
        if (candidate->objectName()
                != objectName)
            continue;
        if (!item)
            item = candidate;
        QRectF candidateRect;
        if (!candidate->isVisible()
                || !itemIsInViewport(window, candidate, &candidateRect))
            continue;

        QStringList glanceLabels;
        if (pageId == QLatin1String("readiness")) {
            glanceLabels << QStringLiteral("readinessScoreValue");
        } else if (pageId == QLatin1String("heart-rate-history")
                   || pageId == QLatin1String("steps-history")) {
            glanceLabels << QStringLiteral("healthHistoryMetricLabel-hr")
                         << QStringLiteral("healthHistoryMetricLabel-steps")
                         << QStringLiteral("healthHistorySummaryCaption");
        }
        // Repeater delegates belong to the visual tree, not the QObject tree.
        QList<QQuickItem *> pageItems{candidate};
        for (int i = 0; i < pageItems.size(); ++i)
            pageItems.append(pageItems.at(i)->childItems());
        for (const QString &labelName : glanceLabels) {
            QQuickItem *label = nullptr;
            for (auto *pageItem : pageItems) {
                if (pageItem->objectName() == labelName && pageItem->isVisible()) {
                    label = pageItem;
                    break;
                }
            }
            if (!label) {
                std::fprintf(stderr, "Missing visible glance text on %s: %s\n",
                             qPrintable(pageId), qPrintable(labelName));
                return false;
            }
            const int pixels = label->property("font").value<QFont>().pixelSize();
            if (pixels < 18 || label->property("truncated").toBool()) {
                std::fprintf(stderr, "Unreadable glance text on %s (%d px): %s\n",
                             qPrintable(pageId), pixels,
                             qPrintable(labelName));
                return false;
            }
            const auto bounds = label->mapRectToScene(label->boundingRect());
            if (bounds.left() < -0.5 || bounds.right() > window.width() + 0.5) {
                std::fprintf(stderr, "Glance text extends beyond the watch on %s: %s\n",
                             qPrintable(pageId), qPrintable(labelName));
                return false;
            }
        }
        return true;
    }
    QRectF sceneRect;
    if (item)
        sceneRect =
            item->mapRectToScene(
                item->boundingRect());
    std::fprintf(
        stderr,
        "Primary content is not visible for "
        "route %s (%s): item=%p visible=%d "
        "rect=%.1f,%.1f,%.1f,%.1f\n",
        qPrintable(pageId),
        qPrintable(objectName),
        item,
        item ? item->isVisible() : false,
        sceneRect.x(),
        sceneRect.y(),
        sceneRect.width(),
        sceneRect.height());
    return false;
}

bool auditVisibleScrollRange(
    QQuickWindow &window,
    QQuickItem *root,
    int minimumControl,
    const QString &fontFamily,
    const QString &route,
    bool requireTouchTarget = true)
{
    QList<QQuickItem*> flickables;
    for (QQuickItem *item : visibleItems(root)) {
        if (!item->isVisible()
                || !item->property(
                    "contentHeight").isValid())
            continue;
        if (!itemIsInViewport(window, item))
            continue;
        flickables.append(item);
    }
    if (flickables.isEmpty())
        return auditVisibleUi(
            window, root, minimumControl,
            fontFamily, route,
            requireTouchTarget);

    for (QQuickItem *flickable :
         flickables) {
        const double maximum =
            qMax(
                0.0,
                flickable->property(
                    "contentHeight").toDouble()
                    - flickable->height());
        const double original =
            flickable->property(
                "contentY").toDouble();
        const double positions[] = {
            0.0, maximum * 0.5, maximum
        };
        for (double position :
             positions) {
            flickable->setProperty(
                "contentY", position);
            processEventsFor(120);
            const QString positionRoute =
                route + QStringLiteral(" y=")
                + QString::number(
                    qRound(position));
            if (!auditVisibleUi(
                    window, root,
                    minimumControl,
                    fontFamily,
                    positionRoute,
                    requireTouchTarget))
                return false;
        }
        flickable->setProperty(
            "contentY", original);
        processEventsFor(120);
    }
    return true;
}

bool injectLongTextAudit(
    QQuickWindow &window,
    QQuickItem *root,
    int minimumControl,
    const QString &fontFamily,
    const QString &route)
{
    for (QQuickItem *item :
         visibleItems(root)) {
        if (!item->isVisible()
                || !item->property(
                    "text").isValid()
                || !item->property(
                    "font").isValid()
                || !itemIsInViewport(
                    window, item)
                || item->width()
                    < window.width() * 0.3)
            continue;
        const QString original =
            item->property("text").toString();
        if (original.trimmed().isEmpty())
            continue;
        item->setProperty(
            "text",
            original
                + QStringLiteral(
                    " — extended translated "
                    "label for adaptive wrapping"));
        processEventsFor(160);
        const bool valid =
            auditVisibleScrollRange(
                window, root,
                minimumControl,
                fontFamily,
                route
                    + QStringLiteral(
                        " long-label"));
        item->setProperty("text", original);
        processEventsFor(120);
        return valid;
    }
    return true;
}

bool verifyStepPlotPixels(QQuickItem *chart)
{
    const QImage image = grabItemImage(chart);
    if (image.isNull()) {
        std::fprintf(stderr, "Could not capture step chart pixels\n");
        return false;
    }

    const qreal scale = image.width() / chart->width();
    const qreal left = chart->property("leftInset").toReal();
    const qreal right = left + chart->property("plotWidth").toReal();
    bool hasBars = false;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QRgb pixel = image.pixel(x, y);
            if (qGreen(pixel) < 140 || qGreen(pixel) <= qRed(pixel) + 40
                    || qGreen(pixel) <= qBlue(pixel) + 60)
                continue;
            hasBars = true;
            if (x + 1 < left * scale || x > right * scale + 1) {
                std::fprintf(stderr, "Step bar extends outside the plot at column %d\n", x);
                return false;
            }
        }
    }
    if (!hasBars)
        std::fprintf(stderr, "Step chart did not render any bars\n");
    return hasBars;
}

bool verifyHistoryChartFixture(
    QQmlEngine &engine,
    int minimumControl,
    const QString &fontFamily,
    const QString &profileName)
{
    const QStringList metrics = {
        QStringLiteral("hr"),
        QStringLiteral("steps")
    };
    for (const QString &metric : metrics) {
        QQuickWindow window;
        QQmlComponent component(&engine);
        QQuickItem *fixture = nullptr;
        const QByteArray qml = QByteArrayLiteral(
            "import QtQuick 2.9\n"
            "import org.asteroid.controls 1.0\n"
            "import org.bolide.ui 1.0\n"
            "import \"components\"\n"
            "Item {\n"
            "  width: 320\n"
            "  height: 360\n"
            "  Rectangle { anchors.fill: parent; "
            "color: \"#000000\" }\n"
            "  AdaptiveLabel {\n"
            "    id: fixtureTitle\n"
            "    objectName: \"historyChartFixtureTitle\"\n"
            "    anchors {\n"
            "      top: parent.top\n"
            "      left: parent.left\n"
            "      right: parent.right\n"
            "      margins: Dims.w(4)\n"
            "    }\n"
            "    text: \"Persisted history chart\"\n"
            "    basePixelSize: 18\n"
            "    font.bold: true\n"
            "    color: \"white\"\n"
            "    wrapMode: Text.Wrap\n"
            "    horizontalAlignment: Text.AlignHCenter\n"
            "  }\n"
            "  HealthHistoryChart {\n"
            "    objectName: \"historyChartFixture\"\n"
            "    anchors {\n"
            "      horizontalCenter: "
            "parent.horizontalCenter\n"
            "      top: fixtureTitle.bottom\n"
            "      topMargin: Dims.h(2)\n"
            "      bottom: parent.bottom\n"
            "      bottomMargin: Dims.h(3)\n"
            "    }\n"
            "    width: parent.width * 0.88\n"
            "  }\n"
            "}\n");
        if (!createInteractiveRoot(
                engine, component, window,
                qml, &fixture))
            return false;
        QQuickItem *chart =
            findVisibleItem(
                fixture,
                QStringLiteral(
                    "historyChartFixture"));
        if (!chart) {
            delete fixture;
            return false;
        }

        const qint64 firstTimestamp =
            Q_INT64_C(1760000000000);
        QVariantList samples;
        samples.append(QVariantMap{
            {QStringLiteral("ts"),
             firstTimestamp},
            {QStringLiteral("value"),
             metric == QLatin1String("hr")
                 ? 72.0
                 : 19.0}});
        samples.append(QVariantMap{
            {QStringLiteral("ts"),
             firstTimestamp
                 + (metric
                         == QLatin1String("hr")
                     ? 10
                     : 5)
                     * 60
                     * 1000},
            {QStringLiteral("value"),
             metric == QLatin1String("hr")
                 ? 78.0
                 : 31.0}});
        samples.append(QVariantMap{
            {QStringLiteral("ts"),
             firstTimestamp
                 + 50 * 60 * 1000},
            {QStringLiteral("value"),
             metric == QLatin1String("hr")
                 ? 75.0
                 : 8.0}});

        QVariantList events;
        events.append(QVariantMap{
            {QStringLiteral("ts"),
             firstTimestamp + 20 * 60 * 1000},
            {QStringLiteral("event_type"),
             QStringLiteral("miss")},
            {QStringLiteral("value"), 0.0}});
        if (metric == QLatin1String("steps")) {
            events.append(QVariantMap{
                {QStringLiteral("ts"),
                 firstTimestamp
                     + 35 * 60 * 1000},
                {QStringLiteral("event_type"),
                 QStringLiteral("reset")},
                {QStringLiteral("value"), 1.0}});
        }
        QVariantList gaps;
        gaps.append(QVariantMap{
            {QStringLiteral("from_ts"),
             firstTimestamp
                 + (metric
                         == QLatin1String("hr")
                     ? 10
                     : 5)
                     * 60
                     * 1000},
            {QStringLiteral("to_ts"),
             firstTimestamp + 50 * 60 * 1000},
            {QStringLiteral("duration_ms"),
             metric == QLatin1String("hr")
                 ? 40 * 60 * 1000
                 : 45 * 60 * 1000}});

        chart->setProperty("metric", metric);
        chart->setProperty("samples", samples);
        chart->setProperty("events", events);
        chart->setProperty("gaps", gaps);
        chart->setProperty(
            "expectedIntervalMs",
            metric == QLatin1String("hr")
                ? 10 * 60 * 1000
                : 5 * 60 * 1000);
        processEventsFor(400);

        QQuickItem *canvas =
            findVisibleItem(
                fixture,
                QStringLiteral(
                    "healthHistoryCanvas"));
        if (!chart->property(
                    "geometryValid").toBool()
                || !canvas
                || qAbs(canvas->width()
                        - chart->width()) > 0.5
                || qAbs(canvas->height()
                        - chart->height()) > 0.5
                || !itemIsInViewport(
                    window, chart)
                || (metric == QLatin1String("steps")
                    && !verifyStepPlotPixels(chart))
                || !auditVisibleUi(
                    window, fixture,
                    minimumControl,
                    fontFamily,
                    profileName
                        + QStringLiteral(
                            "/history-chart/")
                        + metric,
                    false)
                || !saveWindowScreenshot(
                    window,
                    QStringLiteral(
                        "fitness-history-chart-")
                        + profileName
                        + QStringLiteral("-")
                        + metric
                        + QStringLiteral(".png"))) {
            std::fprintf(
                stderr,
                "History chart geometry failed: "
                "profile=%s metric=%s valid=%d "
                "chart=%.1fx%.1f plot=%.1fx%.1f "
                "canvas=%p\n",
                qPrintable(profileName),
                qPrintable(metric),
                chart->property(
                    "geometryValid").toBool(),
                chart->width(),
                chart->height(),
                chart->property(
                    "plotWidth").toDouble(),
                chart->property(
                    "plotHeight").toDouble(),
                canvas);
            delete fixture;
            return false;
        }
        delete fixture;
    }
    return true;
}

} // namespace

int main(int argc, char *argv[])
{
    QTemporaryDir isolatedConfig;
    if (!isolatedConfig.isValid())
        return 1;
    qputenv(
        "XDG_CONFIG_HOME",
        QDir(isolatedConfig.path())
            .filePath(QStringLiteral("config"))
            .toLocal8Bit());
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QUICK_BACKEND", "software");
    const QByteArray mockQmlPath =
        QByteArrayLiteral(
            BOLIDE_FITNESS_TEST_QML_DIR);
    const QByteArray currentQmlPath =
        qgetenv("QML2_IMPORT_PATH");
    qputenv(
        "QML2_IMPORT_PATH",
        currentQmlPath.isEmpty()
            ? mockQmlPath
            : mockQmlPath + ':'
                + currentQmlPath);
    QGuiApplication app(argc, argv);
    const QString auditTextSize =
        QString::fromLocal8Bit(
            qgetenv(
                "BOLIDE_FITNESS_UI_TEXT_SIZE"))
            .trimmed();
    const QString auditControlSize =
        QString::fromLocal8Bit(
            qgetenv(
                "BOLIDE_FITNESS_UI_CONTROL_SIZE"))
            .trimmed();
    const QString auditFontFamily =
        QString::fromLocal8Bit(
            qgetenv(
                "BOLIDE_FITNESS_UI_FONT_FAMILY"))
            .trimmed();
    const QString selectedTextSize =
        auditTextSize.isEmpty()
            ? QStringLiteral("standard")
            : auditTextSize;
    const QString selectedControlSize =
        auditControlSize.isEmpty()
            ? QStringLiteral("standard")
            : auditControlSize;
    const int selectedControlMinimum =
        selectedControlSize
                == QStringLiteral("extra-large")
            ? 60
            : (selectedControlSize
                    == QStringLiteral("large")
               ? 52
               : 44);
    const QString auditProfileName =
        selectedTextSize
        + QStringLiteral("-")
        + selectedControlSize;
    app.setProperty(
        "bolideFitnessTestTextSize",
        selectedTextSize);
    app.setProperty(
        "bolideFitnessTestControlSize",
        selectedControlSize);
    app.setProperty(
        "bolideFitnessTestFontFamily",
        auditFontFamily);

    app.setApplicationName(
        QStringLiteral("embedded-shell-consumer"));
    const QByteArray originalDataDirectory =
        qgetenv("BOLIDE_FITNESS_DATA_DIR");
    qunsetenv("BOLIDE_FITNESS_DATA_DIR");
    const BolideFitness::FitnessRuntime::Options defaults =
        BolideFitness::FitnessRuntime::Options::
            fromEnvironment();
    const QString expectedDataDirectory =
        QStandardPaths::writableLocation(
            QStandardPaths::GenericDataLocation)
        + QStringLiteral("/bolide-fitness");
    if (defaults.dataDirectory != expectedDataDirectory)
        return 1;
    if (!originalDataDirectory.isNull()) {
        qputenv(
            "BOLIDE_FITNESS_DATA_DIR",
            originalDataDirectory);
    }

    QTemporaryDir dataDirectory;
    if (!dataDirectory.isValid())
        return 2;

    BolideFitness::FitnessRuntime::Options options =
        BolideFitness::FitnessRuntime::Options::
            fromEnvironment();
    options.dataDirectory = dataDirectory.path();
    options.simulateSensors =
        !qEnvironmentVariableIsSet(
            "BOLIDE_FITNESS_RUNTIME_PROBE_REAL");
    BolideFitness::FitnessRuntime runtime(options);
    if (!runtime.initialize())
        return 3;

    if (BolideFitness::FitnessRuntime::qmlEntryUrl()
            != QUrl(QStringLiteral(
                "qrc:/qml/FitnessView.qml")))
        return 4;
    if (BolideFitness::FitnessRuntime::
            standaloneQmlEntryUrl()
            != QUrl(QStringLiteral(
                "qrc:/qml/main.qml")))
        return 5;
    if (!QResource(QStringLiteral(
            "qml/FitnessView.qml")).isValid())
        return 6;
    if (!QResource(QStringLiteral(
            "qml/main.qml")).isValid())
        return 7;
    if (BolideFitness::FitnessRuntime::
            glanceCardQmlEntryUrl()
            != QUrl(QStringLiteral(
                "qrc:/qml/components/"
                "FitnessGlanceCard.qml"))
            || !QResource(QStringLiteral(
                "qml/components/"
                "FitnessGlanceCard.qml")).isValid())
        return 8;

    QPointer<QObject> workoutSingleton;
    QPointer<QObject> runtimeSingleton;
    QVariantList initialGlances;
    QPointer<QObject> healthHistorySingleton;
    {
        QQmlEngine engine;
        QQmlComponent registrationComponent(&engine);
        registrationComponent.setData(
            QByteArrayLiteral(
                "import QtQuick 2.9\n"
                "import org.bolide.fitness 1.0\n"
                "Item { property var managers: [\n"
                "WorkoutManager, SleepTracker, ReadinessScore, "
                "BodyMetrics, HealthHistory, TrendsManager, ExportManager, "
                "SensorsLab, WellnessCheck, MLRegistry, GadgetbridgeSync, "
                "LegacyMigration, ScreenRegistry, "
                "GlanceProvider, FitnessRuntime]\n"
                "property int workoutTypeCount: "
                "WorkoutManager.workoutTypes.length\n"
                "property int folderCount: "
                "ScreenRegistry.folderCount\n"
                "property int pinnedWorkoutCount: "
                "ScreenRegistry.pinnedWorkouts.length\n"
                "property var glanceModels: "
                "GlanceProvider.glances\n}\n"),
            QUrl(QStringLiteral(
                "qrc:/qml/runtime-consumer.qml")));
        QObject *registrationRoot =
            registrationComponent.create();
        if (!registrationRoot) {
            for (const QQmlError &error :
                 registrationComponent.errors()) {
                std::fprintf(
                    stderr, "%s\n",
                    qPrintable(error.toString()));
            }
            return 9;
        }
        const QVariantList managers =
            registrationRoot->property(
                "managers").toList();
        if (managers.size() != 14) {
            delete registrationRoot;
            return 10;
        }
        for (const QVariant &manager : managers) {
            QObject *object = manager.value<QObject*>();
            if (!object) {
                delete registrationRoot;
                return 11;
            }
        }
        if (registrationRoot->property(
                "workoutTypeCount").toInt() != 11
                || registrationRoot->property(
                    "folderCount").toInt() < 5
                || registrationRoot->property(
                    "pinnedWorkoutCount").toInt()
                    < 3) {
            delete registrationRoot;
            return 12;
        }
        initialGlances =
            registrationRoot->property(
                "glanceModels").toList();
        if (initialGlances.size() < 20) {
            delete registrationRoot;
            return 13;
        }
        workoutSingleton =
            managers.first().value<QObject*>();
        runtimeSingleton =
            managers.last().value<QObject*>();
        healthHistorySingleton =
            managers.at(4).value<QObject*>();
        delete registrationRoot;
    }
    if (workoutSingleton.isNull())
        return 14;
    QSet<QString> glanceIds;
    for (const QVariant &value : initialGlances) {
        const QVariantMap glance = value.toMap();
        const QString id =
            glance.value(
                QStringLiteral("id")).toString();
        const QString pageId =
            glance.value(
                QStringLiteral("pageId")).toString();
        if (id.isEmpty()
                || pageId.isEmpty()
                || glanceIds.contains(id)
                || !glance.contains(
                    QStringLiteral("cardUrl")))
            return 15;
        glanceIds.insert(id);
    }
    const QStringList expectedGlanceIds = {
        QStringLiteral("heart-rate"),
        QStringLiteral("activity"),
        QStringLiteral("hrv-status"),
        QStringLiteral("recent-activity"),
        QStringLiteral("respiration"),
        QStringLiteral("sensors-lab"),
        QStringLiteral("sleep"),
        QStringLiteral("steps"),
        QStringLiteral("stress"),
        QStringLiteral("training-readiness"),
        QStringLiteral("training-status"),
        QStringLiteral("wellness"),
        QStringLiteral("altitude"),
        QStringLiteral("body-battery"),
        QStringLiteral("calories"),
        QStringLiteral("distance"),
        QStringLiteral("endurance"),
        QStringLiteral("floors-climbed"),
        QStringLiteral("recovery-time")
    };
    for (const QString &id : expectedGlanceIds) {
        if (!glanceIds.contains(id))
            return 16;
    }
    QVariantMap heartRateGlance;
    QVariantMap stepsGlance;
    for (const QVariant &glanceValue :
         initialGlances) {
        const QVariantMap glance =
            glanceValue.toMap();
        if (glance.value(
                QStringLiteral("id")).toString()
                == QStringLiteral(
                    "heart-rate"))
            heartRateGlance = glance;
        else if (glance.value(
                     QStringLiteral("id")).toString()
                     == QStringLiteral(
                         "steps"))
            stepsGlance = glance;
    }
    if (heartRateGlance.value(
            QStringLiteral("pageId")).toString()
            != QStringLiteral(
                "heart-rate-history")
            || heartRateGlance.value(
                QStringLiteral("route"))
                .toMap()
                .value(QStringLiteral("metric"))
                .toString()
                != QStringLiteral("hr")
            || stepsGlance.value(
                QStringLiteral("pageId")).toString()
                != QStringLiteral(
                    "steps-history")
            || stepsGlance.value(
                QStringLiteral("route"))
                .toMap()
                .value(QStringLiteral("metric"))
                .toString()
                != QStringLiteral("steps"))
        return 16;
    const bool realRuntimeProbe =
        qEnvironmentVariableIsSet(
            "BOLIDE_FITNESS_RUNTIME_PROBE_REAL");
    if (realRuntimeProbe) {
        if (workoutSingleton
                ->property("simulated").toBool())
            return 17;
        for (const QVariant &value : initialGlances) {
            const QVariantMap glance =
                value.toMap();
            const QString displayValue =
                glance.value(
                    QStringLiteral("value"))
                    .toString();
            if (displayValue
                    == QStringLiteral("--")
                    && glance.value(
                        QStringLiteral("available"))
                        .toBool())
                return 18;
        }
    }

    {
        QQmlEngine engine;
        if (!loadAsteroidQmlResources(engine))
            return 17;
        if (!verifyComponent(
                engine,
                BolideFitness::FitnessRuntime::
                    qmlEntryUrl(),
                "embedded"))
            return 18;
        if (!verifyComponent(
                engine,
                BolideFitness::FitnessRuntime::
                    standaloneQmlEntryUrl(),
                "standalone"))
            return 19;
        if (!verifyComponent(
                engine,
                BolideFitness::FitnessRuntime::
                    glanceCardQmlEntryUrl(),
                "glance card"))
            return 20;
        if (!verifyComponent(
                engine,
                QUrl(QStringLiteral(
                    "qrc:/qml/ReadinessPage.qml")),
                "readiness page"))
            return 21;
    }

    if (qtTrId("id-sleep") != QStringLiteral("Sleep"))
        return 18;

    if (app.arguments().contains(QStringLiteral("--history-chart-only"))) {
        QQmlEngine engine;
        if (!loadAsteroidQmlResources(engine))
            return 22;
        QObject *accessor = nullptr;
        QObject *uiScale = nullptr;
        const bool passed = createUiScaleAccessor(engine, &accessor, &uiScale)
            && setUiScaleProfile(uiScale, selectedTextSize, selectedControlSize, auditFontFamily)
            && verifyHistoryChartFixture(engine, selectedControlMinimum, auditFontFamily, auditProfileName);
        delete accessor;
        return passed ? 0 : 22;
    }

    {
        QQuickView view;
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(320, 360);
        view.setSource(
            BolideFitness::FitnessRuntime::qmlEntryUrl());
        runtime.attachWindow(&view);
        view.show();
        processEventsFor(1000);
        QQuickItem *root = view.rootObject();
        if (!root
                || root->objectName()
                    != QStringLiteral("fitnessView"))
            return 16;
        QQuickItem *workoutPage =
            findItem(root, QStringLiteral(
                "workoutFolderPage"));
        QObject *pinnedRepeater =
            root->findChild<QObject*>(
                QStringLiteral(
                    "pinnedWorkoutRepeater"),
                Qt::FindChildrenRecursively);
        if (!workoutPage
                || !pinnedRepeater
                || pinnedRepeater->property(
                    "count").toInt() < 3)
            return 17;
        QObject *uiScaleAccessor = nullptr;
        QObject *uiScale = nullptr;
        if (!createUiScaleAccessor(
                *view.engine(),
                &uiScaleAccessor,
                &uiScale)
                || !setUiScaleProfile(
                    uiScale,
                    selectedTextSize,
                    selectedControlSize,
                    auditFontFamily)) {
            delete uiScaleAccessor;
            return 17;
        }
        processEventsFor(300);
        if (!verifyUiScaleProfile(
                uiScaleAccessor,
                uiScale,
                selectedTextSize,
                selectedControlSize,
                auditFontFamily)) {
            delete uiScaleAccessor;
            return 17;
        }
        QQuickItem *folderTitle =
            findVisibleItem(
                root, QStringLiteral(
                    "workoutFolderTitle"));
        QQuickItem *controlProbe =
            findItem(
                root,
                QStringLiteral(
                    "detailBackTarget"));
        if (!folderTitle
                || !controlProbe) {
            delete uiScaleAccessor;
            return 17;
        }
        const int initialTextPixels =
            folderTitle->property("font")
                .value<QFont>().pixelSize();
        const double initialControlHeight =
            controlProbe->width();
        const QString reactiveTextSize =
            selectedTextSize
                    == QStringLiteral(
                        "extra-large")
                ? QStringLiteral("standard")
                : QStringLiteral("extra-large");
        const QString reactiveControlSize =
            selectedControlSize
                    == QStringLiteral(
                        "extra-large")
                ? QStringLiteral("standard")
                : QStringLiteral("extra-large");
        if (!setUiScaleProfile(
                uiScale,
                reactiveTextSize,
                reactiveControlSize,
                auditFontFamily)) {
            delete uiScaleAccessor;
            return 17;
        }
        processEventsFor(300);
        const int reactiveTextPixels =
            folderTitle->property("font")
                .value<QFont>().pixelSize();
        const double reactiveControlHeight =
            controlProbe->width();
        if (reactiveTextPixels
                    == initialTextPixels
                || qAbs(
                    reactiveControlHeight
                    - initialControlHeight)
                    < 0.75) {
            std::fprintf(
                stderr,
                "Live UiScale update did not "
                "propagate: text %d->%d "
                "target %.1f->%.1f\n",
                initialTextPixels,
                reactiveTextPixels,
                initialControlHeight,
                reactiveControlHeight);
            delete uiScaleAccessor;
            return 17;
        }
        if (!setUiScaleProfile(
                uiScale,
                selectedTextSize,
                selectedControlSize,
                auditFontFamily)) {
            delete uiScaleAccessor;
            return 17;
        }
        processEventsFor(300);
        if (!auditVisibleScrollRange(
                view, root,
                selectedControlMinimum,
                auditFontFamily,
                auditProfileName
                    + QStringLiteral(
                        "/workouts"))) {
            delete uiScaleAccessor;
            return 17;
        }
        const QStringList hostHistoryPages = {
            QStringLiteral(
                "heart-rate-history"),
            QStringLiteral(
                "steps-history")
        };
        for (int pageIndex = 0;
             pageIndex
                 < hostHistoryPages.size();
             ++pageIndex) {
            const QString pageId =
                hostHistoryPages.at(pageIndex);
            QSignalSpy backRequested(
                root,
                SIGNAL(glanceBackRequested()));
            QVariant opened;
            if (!QMetaObject::invokeMethod(
                    root, "openGlance",
                    Qt::DirectConnection,
                    Q_RETURN_ARG(
                        QVariant, opened),
                    Q_ARG(
                        QVariant,
                        QVariant(pageId)),
                    Q_ARG(
                        QVariant,
                        QVariant(true)))
                    || !opened.toBool()) {
                std::fprintf(
                    stderr,
                    "Host history route failed to "
                    "open: page=%s accepted=%d\n",
                    qPrintable(pageId),
                    opened.toBool());
                delete uiScaleAccessor;
                return 18;
            }
            processEventsFor(500);
            QQuickItem *historyDetail =
                findVisibleItem(
                    root,
                    QStringLiteral(
                        "detailView"));
            const QString expectedMetric =
                pageIndex == 0
                    ? QStringLiteral("hr")
                    : QStringLiteral("steps");
            if (!historyDetail
                    || root->property(
                        "navState").toString()
                        != QStringLiteral("l2")
                    || historyDetail->property(
                        "currentScreenIndex")
                        .toInt()
                        != pageIndex + 3
                    || !verifyPrimaryRouteVisible(
                        view, root, pageId)
                    || healthHistorySingleton
                        .isNull()
                    || healthHistorySingleton
                        ->property(
                            "metric").toString()
                        != expectedMetric
                    || !healthHistorySingleton
                        ->property(
                            "active").toBool()) {
                std::fprintf(
                    stderr,
                    "Host history route not "
                    "loaded: page=%s nav=%s "
                    "screen=%d history=%p "
                    "metric=%s active=%d\n",
                    qPrintable(pageId),
                    qPrintable(root->property(
                        "navState").toString()),
                    historyDetail
                        ? historyDetail->property(
                            "currentScreenIndex")
                            .toInt()
                        : -1,
                    findVisibleItem(
                        root,
                        QStringLiteral(
                            "healthHistoryPage-")
                            + expectedMetric),
                    qPrintable(
                        healthHistorySingleton
                            .isNull()
                            ? QString()
                            : healthHistorySingleton
                                ->property(
                                    "metric")
                            .toString()),
                    healthHistorySingleton
                        && healthHistorySingleton
                            ->property(
                            "active").toBool());
                for (QQuickItem *candidate :
                     visibleItems(root)) {
                    if (!candidate->objectName()
                            .startsWith(
                                QStringLiteral(
                                    "healthHistoryPage-")))
                        continue;
                    const QRectF candidateRect =
                        candidate->mapRectToScene(
                            candidate
                                ->boundingRect());
                    QQuickItem *candidateParent =
                        candidate->parentItem();
                    std::fprintf(
                        stderr,
                        "  page=%s visible=%d "
                        "screen=%s active=%d "
                        "rect=%.1f,%.1f %.1fx%.1f "
                        "parent=%s parentActive=%d "
                        "loaderStatus=%d\n",
                        qPrintable(
                            candidate->objectName()),
                        candidate->isVisible(),
                        qPrintable(
                            candidate->property(
                                "screenMetric")
                                .toString()),
                        candidate->property(
                            "routeActive").toBool(),
                        candidateRect.x(),
                        candidateRect.y(),
                        candidateRect.width(),
                        candidateRect.height(),
                        candidateParent
                            ? qPrintable(
                                candidateParent
                                    ->objectName())
                            : "",
                        candidateParent
                            ? candidateParent
                                ->property(
                                    "routeActive")
                                .toBool()
                            : false,
                        candidateParent
                            ? candidateParent
                                ->property(
                                    "status").toInt()
                            : -1);
                }
                return 18;
            }
            if (!QMetaObject::invokeMethod(
                    historyDetail,
                    "requestBack",
                    Qt::DirectConnection)
                    || backRequested.count()
                        != 1
                    || root->property(
                        "navState").toString()
                        != QStringLiteral("l2")
                    || root->property(
                        "returnToHostOnBack")
                        .toBool()
                    || healthHistorySingleton
                        .isNull()
                    || !healthHistorySingleton
                        ->property(
                            "active").toBool())
            {
                std::fprintf(
                    stderr,
                    "Host history Back failed: "
                    "page=%s signal=%lld nav=%s "
                    "return=%d\n",
                    qPrintable(pageId),
                    static_cast<long long>(
                        backRequested.count()),
                    qPrintable(root->property(
                        "navState").toString()),
                    root->property(
                        "returnToHostOnBack")
                        .toBool());
                return 18;
            }

            if (!QMetaObject::invokeMethod(
                    runtimeSingleton,
                    "requestGlance",
                    Qt::DirectConnection,
                    Q_ARG(QString, pageId)))
            {
                std::fprintf(
                    stderr,
                    "Legacy history route "
                    "invocation failed: page=%s\n",
                    qPrintable(pageId));
                return 18;
            }
            processEventsFor(500);
            historyDetail =
                findVisibleItem(
                    root,
                    QStringLiteral(
                        "detailView"));
            if (!historyDetail
                    || !QMetaObject::
                        invokeMethod(
                            historyDetail,
                            "requestBack",
                            Qt::DirectConnection))
            {
                std::fprintf(
                    stderr,
                    "Legacy history Back "
                    "invocation failed: page=%s\n",
                    qPrintable(pageId));
                return 18;
            }
            processEventsFor(300);
            if (root->property(
                        "navState").toString()
                        != QStringLiteral("l1")
                    || backRequested.count()
                        != 1
                    || healthHistorySingleton
                        .isNull()
                    || healthHistorySingleton
                        ->property(
                            "active").toBool())
            {
                std::fprintf(
                    stderr,
                    "Legacy history Back failed: "
                    "page=%s signal=%lld nav=%s "
                    "detail=%p\n",
                    qPrintable(pageId),
                    static_cast<long long>(
                        backRequested.count()),
                    qPrintable(root->property(
                        "navState").toString()),
                    historyDetail);
                return 18;
            }
        }
        struct GlanceRoute {
            const char *pageId;
            const char *folderId;
            int screenIndex;
        };
        const GlanceRoute glanceRoutes[] = {
            {"sleep-overview", "sleep", 0},
            {"body-metrics", "health", 0},
            {"readiness", "health", 1},
            {"trends", "health", 2},
            {"heart-rate-history",
             "health", 3},
            {"steps-history",
             "health", 4},
            {"wellness-check",
             "wellness", 0},
            {"sensors-lab-detail",
             "sensors-lab", 0},
            {"settings-detail", "settings", 0}
        };
        for (const GlanceRoute &route : glanceRoutes) {
            if (!runtimeSingleton
                    || !QMetaObject::invokeMethod(
                        runtimeSingleton,
                        "requestGlance",
                        Qt::DirectConnection,
                        Q_ARG(
                            QString,
                            QString::fromLatin1(
                                route.pageId))))
                return 17;
            processEventsFor(500);
            QQuickItem *detail =
                findItem(root, QStringLiteral(
                    "detailView"));
            if (root->property(
                    "activeFolderId").toString()
                        != QString::fromLatin1(
                            route.folderId)
                    || !detail
                    || detail->property(
                        "currentScreenIndex").toInt()
                        != route.screenIndex) {
                std::fprintf(
                    stderr,
                    "Glance route failed: page=%s "
                    "nav=%s folder=%s screen=%d "
                    "detailVisible=%d pending=%s\n",
                    route.pageId,
                    qPrintable(root->property(
                        "navState").toString()),
                    qPrintable(root->property(
                        "activeFolderId").toString()),
                    detail
                        ? detail->property(
                            "currentScreenIndex")
                            .toInt()
                        : -1,
                    detail
                        ? detail->isVisible()
                        : false,
                    detail
                        ? qPrintable(
                            detail->property(
                                "pendingScreenId")
                                .toString())
                        : "");
                return 18;
            }
            if (!auditVisibleScrollRange(
                    view, root,
                    selectedControlMinimum,
                    auditFontFamily,
                    auditProfileName
                        + QStringLiteral("/")
                        + QString::fromLatin1(
                            route.pageId))) {
                delete uiScaleAccessor;
                return 18;
            }
            if (route.pageId
                        == QLatin1String(
                            "heart-rate-history")
                    || route.pageId
                        == QLatin1String(
                            "steps-history")) {
                const QString metric =
                    route.pageId
                            == QLatin1String(
                                "heart-rate-history")
                        ? QStringLiteral("hr")
                        : QStringLiteral("steps");
                if (!verifyPrimaryRouteVisible(
                            view, root,
                            QString::fromLatin1(
                                route.pageId))
                        || healthHistorySingleton
                            .isNull()
                        || healthHistorySingleton
                            ->property(
                                "metric").toString()
                            != metric)
                    return 18;
            }
            if (!verifyPrimaryRouteVisible(
                    view, root,
                    QString::fromLatin1(
                        route.pageId))) {
                delete uiScaleAccessor;
                return 18;
            }
        }

        QSet<QString> auditedPageIds;
        for (const QVariant &value :
             initialGlances) {
            const QVariantMap glance =
                value.toMap();
            const QString glanceId =
                glance.value(
                    QStringLiteral("id")).toString();
            const QString pageId =
                glance.value(
                    QStringLiteral("pageId")).toString();
            if (!runtimeSingleton
                    || pageId.isEmpty()
                    || !QMetaObject::invokeMethod(
                        runtimeSingleton,
                        "requestGlance",
                        Qt::DirectConnection,
                        Q_ARG(QString, pageId)))
                return 18;
            processEventsFor(400);
            if (root->property(
                    "navState").toString()
                    != QStringLiteral("l2")) {
                std::fprintf(
                    stderr,
                    "Glance %s did not reach L2: "
                    "page=%s\n",
                    qPrintable(glanceId),
                    qPrintable(pageId));
                return 18;
            }
            if (!verifyPrimaryRouteVisible(
                    view, root, pageId))
                return 18;
            const QString routeName =
                auditProfileName
                + QStringLiteral("/")
                + glanceId;
            if (!auditVisibleScrollRange(
                    view, root,
                    selectedControlMinimum,
                    auditFontFamily,
                    routeName))
                return 18;
            if (!auditedPageIds.contains(
                    pageId)) {
                auditedPageIds.insert(pageId);
                if (!injectLongTextAudit(
                        view, root,
                        selectedControlMinimum,
                        auditFontFamily,
                        routeName
                            + QStringLiteral(
                                "/long")))
                    return 18;
            }
            if (!saveWindowScreenshot(
                    view,
                    QStringLiteral(
                        "adaptive-")
                        + auditProfileName
                        + QStringLiteral("-")
                        + glanceId
                        + QStringLiteral(".png")))
                return 18;
        }

        if (!QMetaObject::invokeMethod(
                root, "backToL1",
                Qt::DirectConnection))
            return 19;
        processEventsFor(700);
        if (!saveWindowScreenshot(
                view, QStringLiteral(
                    "fitness-workouts.png")))
            return 17;
        QQuickItem *pinnedHike = nullptr;
        if (!QMetaObject::invokeMethod(
                pinnedRepeater, "itemAt",
                Qt::DirectConnection,
                Q_RETURN_ARG(
                    QQuickItem*, pinnedHike),
                Q_ARG(int, 2)))
            return 17;
        QQuickItem *workoutPageBack =
            findItem(
                root, QStringLiteral(
                    "workoutFolderPage"));
        if (!clickItem(view, pinnedHike)
                || root->property(
                    "activeWorkoutType").toString()
                    != QStringLiteral("hike")
                || !findVisibleItem(
                    root, QStringLiteral(
                        "workoutStartPage"))) {
            std::fprintf(
                stderr,
                "Pinned Hike tap failed: "
                "item=%p visible=%d "
                "page=%p "
                "pageVisible=%d nav=%s type=%s "
                "folder=%d pins=%d\n",
                pinnedHike,
                pinnedHike
                    ? pinnedHike->isVisible()
                    : false,
                workoutPageBack,
                workoutPageBack
                    ? workoutPageBack->isVisible()
                    : false,
                qPrintable(root->property(
                    "navState").toString()),
                qPrintable(root->property(
                    "activeWorkoutType")
                    .toString()),
                root->property(
                    "selectedFolderIndex").toInt(),
                pinnedRepeater->property(
                    "count").toInt());
            return 17;
        }
        if (!auditVisibleScrollRange(
                view, root,
                selectedControlMinimum,
                auditFontFamily,
                QStringLiteral(
                    "pinned-hike-start")))
            return 17;
        if (!QMetaObject::invokeMethod(
                root, "backToL1",
                Qt::DirectConnection))
            return 17;
        processEventsFor(700);

        if (qEnvironmentVariableIsSet(
                "BOLIDE_FITNESS_RUNTIME_PROBE_REAL")) {
            processEventsFor(1000);
            std::fprintf(
                stderr,
                "real backend available=%d "
                "lastError=%s\n",
                workoutSingleton
                    ->property("powerdAvailable")
                    .toBool(),
                qPrintable(workoutSingleton
                    ->property("lastError")
                    .toString()));
        }

        if (!QMetaObject::invokeMethod(
                root, "enterAllWorkouts",
                Qt::DirectConnection))
            return 17;
        processEventsFor(500);
        if (root->property("navState").toString()
                != QStringLiteral("l2")
                || root->property(
                    "activeWorkoutType").toString()
                    != QString())
            return 17;
        if (!findItem(root, QStringLiteral(
                "allWorkoutsPage")))
            return 18;
        QObject *workoutTypeRepeater =
            root->findChild<QObject*>(
                QStringLiteral(
                    "workoutTypeRepeater"),
                Qt::FindChildrenRecursively);
        if (!workoutTypeRepeater
                || workoutTypeRepeater->property(
                    "count").toInt() != 11)
            return 18;
        if (!saveWindowScreenshot(
                view, QStringLiteral(
                    "fitness-all-workouts.png")))
            return 19;

        QQuickItem *runRow = nullptr;
        if (!QMetaObject::invokeMethod(
                workoutTypeRepeater, "itemAt",
                Qt::DirectConnection,
                Q_RETURN_ARG(
                    QQuickItem*, runRow),
                Q_ARG(int, 0)))
            return 23;
        if (!clickItem(view, runRow)
                || root->property(
                    "activeWorkoutType").toString()
                    != QStringLiteral(
                        "outdoor_run"))
            return 23;
        if (!QMetaObject::invokeMethod(
                root, "backToL1",
                Qt::DirectConnection))
            return 23;
        processEventsFor(300);

        if (!QMetaObject::invokeMethod(
                root, "enterWorkoutStart",
                Qt::DirectConnection,
                Q_ARG(
                    QVariant,
                    QVariant(
                        QStringLiteral("hike")))))
            return 23;
        processEventsFor(500);
        if (root->property(
                "activeWorkoutType").toString().isEmpty()
                || !findItem(root, QStringLiteral(
                    "workoutStartPage")))
            return 19;
        if (!saveWindowScreenshot(
                view, QStringLiteral(
                    "fitness-hike-start.png")))
            return 20;

        QQuickItem *settingsButton =
            findVisibleItem(
                root, QStringLiteral(
                    "workoutSettingsButton"));
        if (!clickItem(
                view, settingsButton))
            return 20;
        processEventsFor(500);
        if (!findItem(root, QStringLiteral(
                    "workoutSettingsPage"))) {
            auto *startPage = findVisibleItem(
                root, QStringLiteral("workoutStartPage"));
            std::fprintf(
                stderr,
                "Workout settings did not load: "
                "active=%s page=%p show=%d\n",
                qPrintable(root->property(
                    "activeWorkoutType").toString()),
                startPage,
                startPage
                    ? startPage->property(
                        "showSettings").toBool()
                    : false);
            for (QObject *child :
                 root->findChildren<QObject*>(
                     QString(),
                     Qt::FindChildrenRecursively)) {
                if (!QString::fromLatin1(
                        child->metaObject()->className())
                        .contains(QStringLiteral(
                            "Loader")))
                    continue;
                std::fprintf(
                    stderr,
                    "Loader: active=%d status=%d "
                    "source=%s item=%p\n",
                    child->property("active").toBool(),
                    child->property("status").toInt(),
                    qPrintable(child->property(
                        "source").toString()),
                    child->property("item")
                        .value<QObject*>());
            }
            return 21;
        }
        if (!saveWindowScreenshot(
                view, QStringLiteral(
                    "fitness-hike-settings.png")))
            return 22;
        if (!auditVisibleScrollRange(
                view, root,
                selectedControlMinimum,
                auditFontFamily,
                QStringLiteral(
                    "hike-settings")))
            return 22;

        QQuickItem *detailView =
            findVisibleItem(
                root, QStringLiteral(
                    "detailView"));
        if (!detailView
                || !QMetaObject::invokeMethod(
                    detailView, "requestBack",
                    Qt::DirectConnection))
            return 22;
        processEventsFor(300);
        auto *returnedStartPage = findVisibleItem(
            root, QStringLiteral("workoutStartPage"));
        if (!returnedStartPage
                || returnedStartPage->property(
                    "showSettings").toBool()
                || root->property(
                    "navState").toString()
                    != QStringLiteral("l2")) {
            std::fprintf(stderr, "Workout Settings Back did not restore the start page\n");
            return 22;
        }

        if (!QMetaObject::invokeMethod(
                root, "backToL1",
                Qt::DirectConnection)
                || root->property("navState").toString()
                    != QStringLiteral("l1")
                || root->property(
                    "selectedFolderIndex").toInt() != 0)
            return 23;

        if (!QMetaObject::invokeMethod(
                root, "enterWorkoutStart",
                Qt::DirectConnection,
                Q_ARG(QVariant,
                      QVariant(
                          QStringLiteral("hike")))))
            return 24;
        processEventsFor(500);
        QQuickItem *reopenedStartPage =
            findVisibleItem(root, QStringLiteral(
                "workoutStartPage"));
        if (reopenedStartPage)
            reopenedStartPage->setProperty(
                "showSettings", false);
        processEventsFor(250);
        if (realRuntimeProbe) {
            QQuickItem *realStartButton =
                findVisibleItem(
                    root, QStringLiteral(
                        "workoutStartButton"));
            if (!realStartButton
                    || workoutSingleton
                        ->property(
                            "simulated").toBool()
                    || workoutSingleton
                        ->property(
                            "canMutate").toBool())
                return 30;
        } else {
            QQuickItem *startButton =
                findVisibleItem(root, QStringLiteral(
                    "workoutStartButton"));
            if (!clickItem(view, startButton)) {
                std::fprintf(
                    stderr,
                    "Start button unavailable: "
                    "nav=%s page=%p pageVisible=%d "
                    "button=%p visible=%d canMutate=%d\n",
                    qPrintable(root->property(
                        "navState").toString()),
                    reopenedStartPage,
                    reopenedStartPage
                        ? reopenedStartPage
                            ->isVisible()
                        : false,
                    startButton,
                    startButton
                        ? startButton->isVisible()
                        : false,
                    workoutSingleton
                        ->property("canMutate")
                        .toBool());
                return 24;
            }
            processEventsFor(1000);
            if (!workoutSingleton
                    ->property("active").toBool()
                    || root->property(
                        "navState").toString()
                        != QStringLiteral("workout"))
                return 25;
            if (!findItem(root, QStringLiteral(
                    "workoutActivePage")))
                return 26;
            QQuickItem *dataView =
                findItem(root, QStringLiteral(
                    "workoutDataScreensView"));
            if (!dataView
                    || dataView->property("count")
                        .toInt() != 4)
                return 27;
            for (int screenIndex = 0;
                 screenIndex < 4;
                 ++screenIndex) {
                dataView->setProperty(
                    "currentIndex", screenIndex);
                processEventsFor(500);
                if (!auditVisibleScrollRange(
                        view, root,
                        selectedControlMinimum,
                        auditFontFamily,
                        QStringLiteral(
                            "active-screen-")
                            + QString::number(
                                screenIndex)))
                    return 28;
                if (!saveWindowScreenshot(
                        view,
                        QStringLiteral(
                            "adaptive-active-")
                            + QString::number(
                                screenIndex)
                            + QStringLiteral(
                                ".png")))
                    return 28;
            }
            QQuickItem *pauseButton =
                findVisibleItem(
                    root,
                    QStringLiteral(
                        "workoutPauseButton"));
            if (!clickItem(
                    view, pauseButton)
                    || !workoutSingleton
                        ->property(
                            "paused").toBool())
                return 29;
            if (!clickItem(
                    view, pauseButton)
                    || workoutSingleton
                        ->property(
                            "paused").toBool())
                return 29;
            if (!saveWindowScreenshot(
                    view, QStringLiteral(
                        "fitness-hike-active.png")))
                return 28;
        }
        delete uiScaleAccessor;
    }

    {
        QQmlEngine engine;
        if (!loadAsteroidQmlResources(engine))
            return 22;
        QObject *uiScaleAccessor = nullptr;
        QObject *uiScale = nullptr;
        if (!createUiScaleAccessor(
                engine,
                &uiScaleAccessor,
                &uiScale)
                || !setUiScaleProfile(
                    uiScale,
                    selectedTextSize,
                    selectedControlSize,
                    auditFontFamily)) {
            delete uiScaleAccessor;
            return 22;
        }
        if (!verifyHistoryChartFixture(
                engine,
                selectedControlMinimum,
                auditFontFamily,
                auditProfileName)) {
            delete uiScaleAccessor;
            return 22;
        }

        QQuickWindow window;
        QQmlComponent cardComponent(
            &engine,
            BolideFitness::FitnessRuntime::
                glanceCardQmlEntryUrl(),
            QQmlComponent::PreferSynchronous);
        QQuickItem *card =
            qobject_cast<QQuickItem*>(
                cardComponent.create());
        if (!card)
            return 23;
        QVariantMap readinessGlance;
        for (const QVariant &value : initialGlances) {
            const QVariantMap glance =
                value.toMap();
            if (glance.value(
                    QStringLiteral("id")).toString()
                    == QStringLiteral(
                        "training-readiness")) {
                readinessGlance = glance;
                break;
            }
        }
        if (readinessGlance.isEmpty()) {
            delete card;
            return 24;
        }
        card->setProperty(
            "glanceData", readinessGlance);
        window.resize(320, 360);
        card->setSize(window.size());
        card->setParentItem(window.contentItem());
        window.show();
        processEventsFor(500);
        if (!verifyUiScaleProfile(
                uiScaleAccessor,
                uiScale,
                selectedTextSize,
                selectedControlSize,
                auditFontFamily))
            return 25;
        if (!auditVisibleUi(
                window, card,
                selectedControlMinimum,
                auditFontFamily,
                QStringLiteral(
                    "standalone-training-readiness-card"))
                || !injectLongTextAudit(
                    window, card,
                    selectedControlMinimum,
                    auditFontFamily,
                    QStringLiteral(
                        "standalone-training-readiness-card")))
            return 25;
        if (!saveWindowScreenshot(
                window, QStringLiteral(
                    "fitness-readiness-glance.png"))) {
            delete card;
            return 25;
        }
        delete card;

        {
            QQuickWindow window;
            QQmlComponent component(&engine);
            QQuickItem *wrapper = nullptr;
            const QByteArray qml = QByteArrayLiteral(
                "import QtQuick 2.9\n"
                "Item {\n"
                "  id: app\n"
                "  width: 320\n"
                "  height: 360\n"
                "  property string entered: \"\"\n"
                "  function enterAllWorkouts() { "
                "entered = \"all\" }\n"
                "  Loader {\n"
                "    anchors.fill: parent\n"
                "    property var folderData: "
                "({ id: \"workouts\", type: \"workout\" })\n"
                "    source: "
                "\"qrc:/qml/WorkoutFolderPage.qml\"\n"
                "  }\n"
                "}\n");
            if (!createInteractiveRoot(
                    engine, component, window, qml,
                    &wrapper))
                return 26;
            QQuickItem *button =
                findItem(wrapper, QStringLiteral(
                    "allWorkoutsButton"));
            if (!clickItem(window, button)
                    || wrapper->property(
                        "entered").toString()
                        != QStringLiteral("all"))
                return 27;
            delete wrapper;
        }

        {
            QQuickWindow window;
            QQmlComponent component(&engine);
            QQuickItem *wrapper = nullptr;
            const QByteArray qml = QByteArrayLiteral(
                "import QtQuick 2.9\n"
                "Item {\n"
                "  id: app\n"
                "  width: 320\n"
                "  height: 360\n"
                "  property string selected: \"\"\n"
                "  function enterWorkoutStart(type) { "
                "selected = type }\n"
                "  Loader {\n"
                "    anchors.fill: parent\n"
                "    source: "
                "\"qrc:/qml/AllWorkoutsPage.qml\"\n"
                "  }\n"
                "}\n");
            if (!createInteractiveRoot(
                    engine, component, window, qml,
                    &wrapper))
                return 28;
            QQuickItem *page =
                findItem(wrapper, QStringLiteral(
                    "allWorkoutsPage"));
            if (!page)
                return 25;
            delete wrapper;
        }

        {
            QQuickWindow window;
            QQmlComponent component(&engine);
            QQuickItem *wrapper = nullptr;
            const QByteArray qml = QByteArrayLiteral(
                "import QtQuick 2.9\n"
                "Item {\n"
                "  id: app\n"
                "  width: 320\n"
                "  height: 360\n"
                "  property string activeWorkoutType: "
                "\"hike\"\n"
                "  Loader {\n"
                "    anchors.fill: parent\n"
                "    source: "
                "\"qrc:/qml/WorkoutStartPage.qml\"\n"
                "  }\n"
                "}\n");
            if (!createInteractiveRoot(
                    engine, component, window, qml,
                    &wrapper))
                return 27;
            QQuickItem *settingsButton =
                findItem(wrapper, QStringLiteral(
                    "workoutSettingsButton"));
            if (!clickItem(window, settingsButton)
                    || !findItem(wrapper, QStringLiteral(
                        "workoutSettingsPage")))
                return 28;
            delete wrapper;
        }
        delete uiScaleAccessor;
    }

    runtime.shutdown();
    return 0;
}
