/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * PowerdSensorLabBackend against fake org.bolideos.powerd and
 * com.nokia.SensorService services on a private session bus (run under
 * dbus-run-session). It proves the lease protocol, that nothing keeps running
 * after stop(), and that failures surface as states instead of hanging.
 */

#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusVirtualObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTimer>
#include <QtTest>

#include "sensors/powerdsensorlabbackend.h"
#include "sensors/sensorlabmodel.h"

namespace S = SensorLab;

namespace {

const char kPowerdPath[] = "/org/bolideos/powerd";
const char kSensorPath[] = "/SensorManager";

// Serves both fake services from one bus connection and records every call.
class FakeServices : public QDBusVirtualObject
{
public:
    FakeServices()
        : m_bus(QDBusConnection::connectToBus(QDBusConnection::SessionBus,
                                              QStringLiteral("fake-services")))
    {
    }

    ~FakeServices() override
    {
        // Requests still queued here refer to the connection.
        m_bus.unregisterObject(QString::fromLatin1(kPowerdPath));
        m_bus.unregisterObject(QString::fromLatin1(kSensorPath),
                               QDBusConnection::UnregisterTree);
        QCoreApplication::sendPostedEvents(this);
        QDBusConnection::disconnectFromBus(QStringLiteral("fake-services"));
    }

    bool registerAll()
    {
        return m_bus.isConnected()
            && m_bus.registerVirtualObject(
                   QString::fromLatin1(kPowerdPath), this,
                   QDBusConnection::SingleNode)
            && m_bus.registerVirtualObject(
                   QString::fromLatin1(kSensorPath), this,
                   QDBusConnection::SubPath);
    }
    bool claimPowerd()
    {
        return m_bus.registerService(QStringLiteral("org.bolideos.powerd"));
    }
    void dropPowerd()
    {
        m_bus.unregisterService(QStringLiteral("org.bolideos.powerd"));
    }
    bool claimSensorFw()
    {
        return m_bus.registerService(QStringLiteral("com.nokia.SensorService"));
    }

    QString introspect(const QString &) const override { return QString(); }

    bool handleMessage(const QDBusMessage &msg,
                       const QDBusConnection &connection) override
    {
        const QString member = msg.member();
        m_calls.append(member);
        if (msg.path().startsWith(QLatin1String(kSensorPath)))
            return handleSensor(msg, connection);

        if (member == QLatin1String("GetAvailableSensors")) {
            QJsonArray array;
            for (const QString &name : sensors) {
                QJsonObject o;
                o["name"] = name;
                o["active_grants"] = 0;
                array.append(o);
            }
            reply(connection, msg,
                  QString::fromUtf8(QJsonDocument(array).toJson()));
        } else if (member == QLatin1String("GetBatteryHealth")) {
            QJsonObject o;
            if (batteryPresent) {
                o["voltage_mv"] = 4000;
                o["temperature_deci"] = 315;
                o["current_ma"] = -50;
            }
            reply(connection, msg,
                  QString::fromUtf8(QJsonDocument(o).toJson()));
        } else if (member == QLatin1String("AcquireSensorLease")) {
            acquires.append(msg.arguments());
            if (denyLease) {
                connection.send(msg.createErrorReply(
                    QDBusError::AccessDenied, QStringLiteral("not allowed")));
            } else if (refuseLease) {
                reply(connection, msg, QString());
            } else {
                const QString id = QStringLiteral("lease-%1").arg(++m_nextLease);
                activeLeases.insert(id);
                if (leaseDelayMs > 0) {
                    const QDBusMessage copy = msg;
                    const QDBusConnection conn = connection;
                    QTimer::singleShot(leaseDelayMs, [this, copy, conn, id]() {
                        reply(conn, copy, id);
                    });
                } else {
                    reply(connection, msg, id);
                }
            }
        } else if (member == QLatin1String("RenewSensorLease")) {
            renewed.append(msg.arguments().value(0).toString());
            reply(connection, msg, renewResult);
            renewResult = true;
        } else if (member == QLatin1String("ReleaseSensorLease")) {
            const QString id = msg.arguments().value(0).toString();
            released.append(id);
            activeLeases.remove(id);
            reply(connection, msg, true);
        } else {
            connection.send(msg.createErrorReply(
                QDBusError::UnknownMethod, member));
        }
        return true;
    }

    int callCount(const QString &member) const
    {
        return m_calls.count(member);
    }

    QStringList sensors = {
        "accelerometer", "ambient_light", "barometer", "compass",
        "gyroscope", "heart_rate", "step_count"};
    bool batteryPresent = true;
    bool refuseLease = false;
    bool denyLease = false;
    bool failSensorFw = false;
    bool renewResult = true;
    int leaseDelayMs = 0;
    QSet<QString> activeLeases;
    QStringList released;
    QStringList renewed;
    QList<QVariantList> acquires;

private:
    template <typename T>
    static void reply(const QDBusConnection &c, const QDBusMessage &msg,
                      const T &value)
    {
        c.send(msg.createReply(QVariant::fromValue(value)));
    }

    bool handleSensor(const QDBusMessage &msg, const QDBusConnection &c)
    {
        if (failSensorFw) {
            c.send(msg.createErrorReply(QDBusError::ServiceUnknown,
                                        QStringLiteral("down")));
            return true;
        }
        const QString path = msg.path();
        QDBusArgument arg;
        if (path.endsWith(QLatin1String("accelerometersensor"))) {
            arg.beginStructure();  // (t x y z), milli-g
            arg << quint64(1) << qint32(0) << qint32(0) << qint32(1000);
            arg.endStructure();
        } else if (path.endsWith(QLatin1String("compasssensor"))) {
            arg.beginStructure();  // (t degrees raw corrected level)
            arg << quint64(1) << qint32(90) << qint32(88) << qint32(90)
                << qint32(2);
            arg.endStructure();
        } else if (path.endsWith(QLatin1String("hrmsensor"))) {
            arg.beginStructure();  // ((status) bpm)
            arg.beginStructure();
            arg << qlonglong(3);
            arg.endStructure();
            arg << quint32(72);
            arg.endStructure();
        } else if (path.endsWith(QLatin1String("pressuresensor"))) {
            arg.beginStructure();  // (t pascals)
            arg << quint64(1) << quint32(101325);
            arg.endStructure();
        } else {
            c.send(msg.createErrorReply(QDBusError::UnknownObject, path));
            return true;
        }
        QDBusMessage r = msg.createReply();
        r << QVariant::fromValue(arg);
        c.send(r);
        return true;
    }

    QDBusConnection m_bus;
    QStringList m_calls;
    int m_nextLease = 0;
};

}  // namespace

class TestPowerdBackend : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        if (qEnvironmentVariableIsEmpty("DBUS_SESSION_BUS_ADDRESS"))
            QSKIP("needs a private session bus (dbus-run-session)");
    }

    void offlineWhenPowerdIsAbsent()
    {
        PowerdSensorLabBackend backend(QDBusConnection::sessionBus());
        QVERIFY(!backend.presenceKnown());
        QSignalSpy spy(&backend, &SensorLabBackend::presenceChanged);
        backend.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 4000);
        QVERIFY(backend.presenceKnown());
        QVERIFY(backend.presentSensors().isEmpty());
        QVERIFY(!backend.offlineReason().isEmpty());
        QCOMPARE(backend.leaseCount(), 0);
        QVERIFY(!backend.timersActive());
    }

    void presenceComesFromPowerd()
    {
        FakeServices fake;
        QVERIFY(fake.registerAll());
        QVERIFY(fake.claimPowerd());
        PowerdSensorLabBackend backend(QDBusConnection::sessionBus());
        QSignalSpy spy(&backend, &SensorLabBackend::presenceChanged);
        backend.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 4000);
        QVERIFY(backend.offlineReason().isEmpty());
        // Catalogue order, plus the battery gauge. No magnetometer or
        // proximity: the board did not report them.
        QCOMPARE(backend.presentSensors(),
                 QStringList({S::Id::Accelerometer, S::Id::Gyroscope,
                              S::Id::Compass, S::Id::HeartRate,
                              S::Id::StepCount, S::Id::Barometer,
                              S::Id::AmbientLight, S::Id::Battery}));

        fake.sensors = QStringList(QStringLiteral("accelerometer"));
        fake.batteryPresent = false;
        backend.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 4000);
        QCOMPARE(backend.presentSensors(),
                 QStringList({S::Id::Accelerometer}));
    }

    void leaseLifecycleAndNothingRunsAfterStop()
    {
        FakeServices fake;
        QVERIFY(fake.registerAll());
        QVERIFY(fake.claimPowerd());
        QVERIFY(fake.claimSensorFw());
        PowerdSensorLabBackend backend(QDBusConnection::sessionBus());
        QSignalSpy states(&backend, &SensorLabBackend::streamStateChanged);
        QSignalSpy readings(&backend, &SensorLabBackend::readingAvailable);
        QCOMPARE(backend.leaseCount(), 0);
        QVERIFY(!backend.timersActive());

        backend.start(S::Id::Accelerometer, 60);
        QTRY_VERIFY_WITH_TIMEOUT(readings.count() >= 2, 4000);

        QCOMPARE(fake.acquires.size(), 1);
        const QVariantList args = fake.acquires.first();
        QCOMPARE(args.at(0).toString(), QStringLiteral("accelerometer"));
        QCOMPARE(args.at(1).toInt(), 60);
        QCOMPARE(args.at(2).toString(), QStringLiteral("sensors-lab"));
        QVERIFY(args.at(3).toInt() > 0 && args.at(3).toInt() <= 86400000);
        QCOMPARE(fake.activeLeases.size(), 1);
        QCOMPARE(backend.leaseCount(), 1);
        QVERIFY(backend.timersActive());

        // States: Starting, then Live once the first reading arrived.
        QCOMPARE(states.first().at(1).toInt(), int(SensorLabBackend::Starting));
        bool live = false;
        for (const QList<QVariant> &s : states)
            live = live || s.at(1).toInt() == int(SensorLabBackend::Live);
        QVERIFY(live);

        // milli-g is converted to m/s².
        const QVector<double> v =
            readings.first().at(2).value<QVector<double>>();
        QCOMPARE(v.size(), 3);
        QVERIFY(qAbs(v[2] - S::kStandardGravity) < 1e-6);

        backend.stop(S::Id::Accelerometer);
        QCOMPARE(backend.leaseCount(), 0);
        QVERIFY(!backend.timersActive());
        QTRY_COMPARE_WITH_TIMEOUT(fake.released.size(), 1, 2000);
        QVERIFY(fake.activeLeases.isEmpty());

        // Nothing polls any more.
        const int settled = fake.callCount(QStringLiteral("xyz"));
        QTest::qWait(300);
        QCOMPARE(fake.callCount(QStringLiteral("xyz")), settled);
    }

    void convertsEachSensorFwReplyShape()
    {
        FakeServices fake;
        QVERIFY(fake.registerAll());
        QVERIFY(fake.claimPowerd());
        QVERIFY(fake.claimSensorFw());
        PowerdSensorLabBackend backend(QDBusConnection::sessionBus());
        QSignalSpy readings(&backend, &SensorLabBackend::readingAvailable);

        struct Case { QString id; QVector<double> expected; };
        const QList<Case> cases = {
            {S::Id::Compass, {90.0, 2.0}},
            {S::Id::HeartRate, {72.0, 3.0}},
            {S::Id::Barometer, {1013.25}},
        };
        for (const Case &c : cases) {
            readings.clear();
            backend.start(c.id, 60);
            QTRY_VERIFY_WITH_TIMEOUT(readings.count() >= 1, 4000);
            QCOMPARE(readings.first().at(2).value<QVector<double>>(),
                     c.expected);
            backend.stop(c.id);
        }
        QCOMPARE(backend.leaseCount(), 0);
        QVERIFY(!backend.timersActive());
    }

    void batteryTakesNoLease()
    {
        FakeServices fake;
        QVERIFY(fake.registerAll());
        QVERIFY(fake.claimPowerd());
        PowerdSensorLabBackend backend(QDBusConnection::sessionBus());
        QSignalSpy readings(&backend, &SensorLabBackend::readingAvailable);
        backend.start(S::Id::Battery, 100);
        QTRY_VERIFY_WITH_TIMEOUT(readings.count() >= 1, 4000);
        QCOMPARE(readings.first().at(2).value<QVector<double>>(),
                 QVector<double>({31.5, 4.0, -50.0}));
        QCOMPARE(fake.callCount(QStringLiteral("AcquireSensorLease")), 0);
        QCOMPARE(backend.leaseCount(), 0);
        backend.stop(S::Id::Battery);
        QVERIFY(!backend.timersActive());
    }

    void refusedLeaseIsReportedAsDenied()
    {
        FakeServices fake;
        QVERIFY(fake.registerAll());
        QVERIFY(fake.claimPowerd());
        fake.refuseLease = true;
        PowerdSensorLabBackend backend(QDBusConnection::sessionBus());
        QSignalSpy states(&backend, &SensorLabBackend::streamStateChanged);
        backend.start(S::Id::Gyroscope, 100);
        QTRY_VERIFY_WITH_TIMEOUT(states.count() >= 2, 4000);
        QCOMPARE(states.last().at(1).toInt(), int(SensorLabBackend::Denied));
        QVERIFY(!states.last().at(2).toString().isEmpty());
        QCOMPARE(backend.leaseCount(), 0);
        QVERIFY(!backend.timersActive());
    }

    void accessDeniedErrorIsReportedAsDenied()
    {
        FakeServices fake;
        QVERIFY(fake.registerAll());
        QVERIFY(fake.claimPowerd());
        fake.denyLease = true;
        PowerdSensorLabBackend backend(QDBusConnection::sessionBus());
        QSignalSpy states(&backend, &SensorLabBackend::streamStateChanged);
        backend.start(S::Id::Gyroscope, 100);
        QTRY_VERIFY_WITH_TIMEOUT(states.count() >= 2, 4000);
        QCOMPARE(states.last().at(1).toInt(), int(SensorLabBackend::Denied));
        QVERIFY(!backend.timersActive());
    }

    void leaseGrantedAfterStopIsReleased()
    {
        FakeServices fake;
        QVERIFY(fake.registerAll());
        QVERIFY(fake.claimPowerd());
        fake.leaseDelayMs = 150;
        PowerdSensorLabBackend backend(QDBusConnection::sessionBus());
        QSignalSpy readings(&backend, &SensorLabBackend::readingAvailable);
        backend.start(S::Id::Gyroscope, 100);
        backend.stop(S::Id::Gyroscope);  // before powerd answered
        QTRY_COMPARE_WITH_TIMEOUT(fake.released.size(), 1, 3000);
        QVERIFY(fake.activeLeases.isEmpty());
        QCOMPARE(readings.count(), 0);
        QCOMPARE(backend.leaseCount(), 0);
        QVERIFY(!backend.timersActive());
    }

    void leaseIsRenewedAndReacquiredWhenItExpired()
    {
        FakeServices fake;
        QVERIFY(fake.registerAll());
        QVERIFY(fake.claimPowerd());
        QVERIFY(fake.claimSensorFw());
        PowerdSensorLabBackend backend(QDBusConnection::sessionBus());
        backend.setLeaseRenewIntervalMs(120);
        backend.start(S::Id::Accelerometer, 100);
        QTRY_VERIFY_WITH_TIMEOUT(!fake.renewed.isEmpty(), 4000);
        QCOMPARE(fake.renewed.first(), QStringLiteral("lease-1"));
        QCOMPARE(fake.acquires.size(), 1);

        fake.renewResult = false;  // powerd lost the lease (restart)
        QTRY_COMPARE_WITH_TIMEOUT(fake.acquires.size(), 2, 4000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.leaseCount(), 1, 2000);
        backend.stop(S::Id::Accelerometer);
        QVERIFY(!backend.timersActive());
    }

    void silentSensorFwBacksOffAndReportsAnError()
    {
        FakeServices fake;
        QVERIFY(fake.registerAll());
        QVERIFY(fake.claimPowerd());
        QVERIFY(fake.claimSensorFw());
        fake.failSensorFw = true;
        PowerdSensorLabBackend backend(QDBusConnection::sessionBus());
        QSignalSpy states(&backend, &SensorLabBackend::streamStateChanged);
        backend.start(S::Id::Accelerometer, 50);
        QTRY_VERIFY_WITH_TIMEOUT(
            states.count() >= 2
                && states.last().at(1).toInt() == int(SensorLabBackend::Error),
            6000);
        // Backed off: no longer polling at the sensor interval.
        const int settled = fake.callCount(QStringLiteral("xyz"));
        QTest::qWait(300);
        QVERIFY(fake.callCount(QStringLiteral("xyz")) - settled <= 1);
        backend.stop(S::Id::Accelerometer);
        QVERIFY(!backend.timersActive());
    }

    void powerdDisappearingStopsStreamsAndGoesOffline()
    {
        FakeServices fake;
        QVERIFY(fake.registerAll());
        QVERIFY(fake.claimPowerd());
        QVERIFY(fake.claimSensorFw());
        PowerdSensorLabBackend backend(QDBusConnection::sessionBus());
        QSignalSpy presence(&backend, &SensorLabBackend::presenceChanged);
        backend.refresh();
        QTRY_COMPARE_WITH_TIMEOUT(presence.count(), 1, 4000);

        QSignalSpy readings(&backend, &SensorLabBackend::readingAvailable);
        backend.start(S::Id::Accelerometer, 60);
        QTRY_VERIFY_WITH_TIMEOUT(readings.count() >= 1, 4000);

        QSignalSpy states(&backend, &SensorLabBackend::streamStateChanged);
        fake.dropPowerd();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.offlineReason().isEmpty(), 4000);
        QVERIFY(backend.presentSensors().isEmpty());
        QCOMPARE(backend.leaseCount(), 0);
        QVERIFY(!backend.timersActive());
        QVERIFY(states.count() >= 1);
        QCOMPARE(states.last().at(1).toInt(), int(SensorLabBackend::Error));

        // powerd comes back: the next refresh makes the sensors reappear.
        QVERIFY(fake.claimPowerd());
        QTRY_VERIFY_WITH_TIMEOUT(backend.offlineReason().isEmpty(), 4000);
        QVERIFY(!backend.presentSensors().isEmpty());
    }
};

QTEST_MAIN(TestPowerdBackend)
#include "test_sensorslab_powerd.moc"
