/*
 * Copyright (C) 2027 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Offscreen load test of the shipped WellnessPage.qml at 320 x 360 with the
 * shipped English texts: every state loads without a QML warning and keeps
 * its texts inside the page at each text size, and leaving the page stops
 * the check. WELLNESS_SHOT_DIR=/some/dir saves a picture of each state.
 */

#include <QFile>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickItemGrabResult>
#include <QQuickView>
#include <QTranslator>
#include <QXmlStreamReader>
#include <QtTest>

#include "domain/wellnesscheck.h"
#include "sensors/sensorlabmodel.h"
#include "quietbackend.h"

namespace {

QtMessageHandler g_previousHandler = nullptr;
QStringList g_problems;
WellnessCheck *g_check = nullptr;

void captureMessages(QtMsgType type, const QMessageLogContext &context,
                     const QString &message)
{
    if (type != QtDebugMsg && type != QtInfoMsg)
        g_problems.append(message);
    g_previousHandler(type, context, message);
}

// The watch's English texts, read from the .ts file.
class Texts : public QTranslator
{
public:
    Texts()
    {
        QFile file(QStringLiteral(WELLNESS_TEST_TS));
        if (!file.open(QIODevice::ReadOnly))
            return;
        QXmlStreamReader xml(&file);
        QString id;
        while (!xml.atEnd()) {
            if (xml.readNext() != QXmlStreamReader::StartElement)
                continue;
            if (xml.name() == QLatin1String("message"))
                id = xml.attributes().value(QLatin1String("id")).toString();
            else if (xml.name() == QLatin1String("translation"))
                m_texts.insert(id, xml.readElementText());
        }
    }
    bool isEmpty() const override { return m_texts.isEmpty(); }
    QString translate(const char *, const char *source, const char *,
                      int) const override
    {
        const auto it = m_texts.constFind(QString::fromLatin1(source));
        return it == m_texts.cend() ? QString() : *it;
    }

private:
    QHash<QString, QString> m_texts;
};

}  // namespace

class WellnessQmlTest : public QObject
{
    Q_OBJECT

private:
    Texts m_texts;
    QuietBackend *m_sim = nullptr;
    WellnessCheck *m_check = nullptr;
    QQuickView *m_view = nullptr;

    QQuickItem *page() const
    {
        return m_view->rootObject()->property("loader").value<QObject *>()
            ->property("item").value<QQuickItem *>();
    }
    static void collect(QQuickItem *root, QList<QQuickItem *> *out)
    {
        for (QQuickItem *child : root->childItems()) {
            out->append(child);
            collect(child, out);
        }
    }
    QQuickItem *item(const char *name) const
    {
        QList<QQuickItem *> all;
        collect(page(), &all);
        for (QQuickItem *i : qAsConst(all))
            if (i->objectName() == QLatin1String(name))
                return i;
        return nullptr;
    }
    QString text(const char *name) const
    {
        QQuickItem *i = item(name);
        return i && i->isVisible() ? i->property("text").toString()
                                   : QString();
    }

    void checkTexts(const QString &name)
    {
        for (const char *tier : {"standard", "large", "extra-large"}) {
            QMetaObject::invokeMethod(
                m_view->rootObject(), "setTextSize", Qt::DirectConnection,
                Q_ARG(QVariant, QString::fromLatin1(tier)));
            QTest::qWait(60);
            const QString dir = qEnvironmentVariable("WELLNESS_SHOT_DIR");
            if (!dir.isEmpty()) {
                const auto grab = m_view->contentItem()->grabToImage();
                QVERIFY(QTest::qWaitFor(
                    [&]() { return !grab->image().isNull(); }, 2000));
                grab->image().save(QStringLiteral("%1/%2-%3.png")
                    .arg(dir, name, QString::fromLatin1(tier)));
            }
            QList<QQuickItem *> all;
            collect(page(), &all);
            for (QQuickItem *i : qAsConst(all)) {
                const QString shown = i->property("text").toString();
                const QVariant painted = i->property("paintedWidth");
                if (!i->isVisible() || shown.isEmpty() || !painted.isValid())
                    continue;
                const QString where = QStringLiteral("%1 %2: '%3'")
                    .arg(name, QString::fromLatin1(tier), shown);
                QVERIFY2(!shown.startsWith(QLatin1String("id-")),
                         qPrintable(where));
                QVERIFY2(painted.toReal() <= i->width() + 1.0,
                         qPrintable(where));
                QVERIFY2(!i->property("truncated").toBool(),
                         qPrintable(where));
                const QRectF box = i->mapRectToItem(
                    page(), QRectF(0, 0, i->width(), i->height()));
                QVERIFY2(box.left() >= 0 && box.right() <= page()->width(),
                         qPrintable(where));
            }
        }
        QMetaObject::invokeMethod(
            m_view->rootObject(), "setTextSize", Qt::DirectConnection,
            Q_ARG(QVariant, QStringLiteral("standard")));
        QVERIFY2(g_problems.isEmpty(), qPrintable(g_problems.join('\n')));
    }

    void tap(const char *name)
    {
        QQuickItem *button = item(name);
        QVERIFY2(button && button->isVisible(), name);
        QTest::qWait(60);
        const QPointF at = button->mapToScene(
            QPointF(button->width() / 2, button->height() / 2));
        QVERIFY2(at.y() < 360, name);
        QTest::mouseClick(m_view, Qt::LeftButton, Qt::NoModifier,
                          at.toPoint());
    }

private slots:
    void initTestCase()
    {
        g_previousHandler = qInstallMessageHandler(captureMessages);
        QVERIFY(!m_texts.isEmpty());
        QVERIFY(QCoreApplication::installTranslator(&m_texts));
        qmlRegisterSingletonType<WellnessCheck>(
            "org.bolide.fitness", 1, 0, "WellnessCheck",
            [](QQmlEngine *, QJSEngine *) -> QObject * { return g_check; });
    }

    void cleanupTestCase() { qInstallMessageHandler(g_previousHandler); }

    void init()
    {
        g_problems.clear();
        m_sim = new QuietBackend;
        m_check = new WellnessCheck;
        m_check->setBackend(m_sim);
        g_check = m_check;
        QQmlEngine::setObjectOwnership(m_check, QQmlEngine::CppOwnership);

        m_view = new QQuickView;
        m_view->engine()->addImportPath(
            QStringLiteral(SENSORSLAB_TEST_STUB_DIR));
        m_view->engine()->addImportPath(
            QStringLiteral(SENSORSLAB_TEST_THEME_DIR));
        m_view->setResizeMode(QQuickView::SizeRootObjectToView);
        m_view->setSource(QUrl::fromLocalFile(
            QStringLiteral(SENSORSLAB_TEST_HOST_QML)));
        QCOMPARE(m_view->status(), QQuickView::Ready);
        m_view->resize(320, 360);
        m_view->show();
        QVERIFY(QTest::qWaitForWindowExposed(m_view));
        m_view->rootObject()->setProperty("routeActive", true);
        QMetaObject::invokeMethod(
            m_view->rootObject(), "open", Qt::DirectConnection,
            Q_ARG(QVariant, QUrl::fromLocalFile(QStringLiteral(
                SENSORSLAB_TEST_VIEW_DIR "/WellnessPage.qml"))));
        QVERIFY(page());
    }

    void cleanup()
    {
        delete m_view;
        delete m_check;
        g_check = nullptr;
        delete m_sim;
    }

    void everyStateFits()
    {
        m_check->setDurations(60000, 60000);
        QVERIFY(!item("wellnessRows")->isVisible());
        checkTexts(QStringLiteral("first"));

        tap("wellnessStart");
        QCOMPARE(m_check->state(), QStringLiteral("settling"));
        checkTexts(QStringLiteral("settling"));

        m_sim->injectReading(SensorLab::Id::HeartRate, 1, {64.0, 3.0});
        QCOMPARE(text("wellnessLivePulse"), QStringLiteral("64"));
        checkTexts(QStringLiteral("measuring"));

        tap("wellnessStop");
        QCOMPARE(m_check->state(), QStringLiteral("idle"));

        m_check->setContext(QVariantMap{
            {QStringLiteral("restingPulse"), 56},
            {QStringLiteral("sleepScore"), 78},
            {QStringLiteral("sleepLabel"), QStringLiteral("Excellent")},
            {QStringLiteral("readiness"), 100},
            {QStringLiteral("readinessLabel"), QStringLiteral("Excellent")}});
        m_check->setDurations(60000, 300);
        m_check->start();
        for (int i = 0; i < 20; ++i)
            m_sim->injectReading(SensorLab::Id::HeartRate, i,
                                 {120.0 + i % 4, 3.0});
        QTRY_COMPARE_WITH_TIMEOUT(text("wellnessPulse"),
                                  QStringLiteral("122"), 3000);
        QVERIFY(item("wellnessRows")->isVisible());
        checkTexts(QStringLiteral("result"));
        item("wellnessFlickable")->setProperty("contentY", 330);
        checkTexts(QStringLiteral("result-rows"));

        // A failed check says why and keeps the older result out of sight.
        m_check->setDurations(200, 300);
        m_check->setBackend(nullptr);
        m_check->start();
        QVERIFY(text("wellnessMessage").contains(QLatin1String("sensor")));
        QVERIFY(!item("wellnessRows")->isVisible());
        checkTexts(QStringLiteral("failed"));
    }

    void leavingThePageStops()
    {
        tap("wellnessStart");
        QVERIFY(m_check->isRunning());
        m_view->rootObject()->setProperty("routeActive", false);
        QVERIFY(!m_check->isRunning());
        QVERIFY(m_sim->running.isEmpty());

        m_view->rootObject()->setProperty("routeActive", true);
        m_check->start();
        QMetaObject::invokeMethod(m_view->rootObject(), "unload",
                                  Qt::DirectConnection);
        QTRY_VERIFY(!m_check->isRunning());
        QVERIFY(m_sim->running.isEmpty());
    }
};

QTEST_MAIN(WellnessQmlTest)
#include "test_wellness_qml.moc"
