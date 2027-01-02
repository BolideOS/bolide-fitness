/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "fitnessruntime.h"

#include "companion/companionservice.h"
#include "companion/gadgetbridgesync.h"
#include "companion/metricsbroadcaster.h"
#include "core/database.h"
#include "core/glanceprovider.h"
#include "core/healthrecordmanager.h"
#include "core/healthrecordspool.h"
#include "core/metricsengine.h"
#include "core/pluginregistry.h"
#include "core/screenhold.h"
#include "core/screenregistry.h"
#include "core/sensorservice.h"
#include "core/workoutbackend.h"
#include "core/workoutimportmanager.h"
#include "core/workoutimportspool.h"
#include "domain/bodymetrics.h"
#include "domain/glancemodel.h"
#include "domain/healthhistorymanager.h"
#include "domain/healthsummarymanager.h"
#include "domain/legacymigrationmanager.h"
#include "domain/readinessscore.h"
#include "domain/sensorslabmanager.h"
#include "domain/wellnesscheck.h"
#include "domain/sleeptracker.h"
#include "domain/trendsmanager.h"
#include "domain/workoutmanager.h"
#include "export/exportmanager.h"
#include "metrics/glancedaily.h"
#include "metrics/glanceinsights.h"
#include "metrics/glancerecords.h"
#include "ml/builtinmodels.h"
#include "ml/mlregistry.h"
#include "sensors/powerdsensorlabbackend.h"
#include "sensors/simulatedsensorlabbackend.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QPointer>
#include <QQuickWindow>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QTranslator>
#include <QtQml>

#include <functional>
#include <memory>

namespace {

bool environmentFlag(const char *name)
{
    const QString value =
        QString::fromLocal8Bit(qgetenv(name))
            .trimmed().toLower();
    return value == QStringLiteral("1")
        || value == QStringLiteral("true")
        || value == QStringLiteral("yes");
}

QString environmentPath(
    const char *name, const QString &fallback)
{
    const QByteArray value = qgetenv(name);
    return value.isEmpty()
        ? fallback
        : QString::fromLocal8Bit(value);
}

QString fitnessDataDirectory()
{
    const QString root =
        QStandardPaths::writableLocation(
            QStandardPaths::GenericDataLocation);
    return QDir(root).filePath(
        QStringLiteral("bolide-fitness"));
}

QString elapsedGlanceValue(int seconds)
{
    const int hours = seconds / 3600;
    const int minutes = (seconds % 3600) / 60;
    const int remainder = seconds % 60;
    return hours > 0
        ? QString::asprintf(
            "%d:%02d:%02d",
            hours, minutes, remainder)
        : QString::asprintf(
            "%d:%02d", minutes, remainder);
}

QObject *qmlSingletonObject(QObject *object)
{
    if (object) {
        QQmlEngine::setObjectOwnership(
            object, QQmlEngine::CppOwnership);
    }
    return object;
}

class StartupTrace
{
public:
    StartupTrace()
        : m_enabled(
            environmentFlag(
                "BOLIDE_FITNESS_STARTUP_TRACE"))
    {
        if (m_enabled) {
            m_timer.start();
            qInfo().noquote()
                << "FitnessStartup phase=main_entered total_ms=0";
        }
    }

    void mark(const QString &phase)
    {
        if (!m_enabled)
            return;
        const qint64 elapsed = m_timer.elapsed();
        qInfo().noquote()
            << QStringLiteral(
                "FitnessStartup phase=%1 delta_ms=%2 total_ms=%3")
                .arg(phase)
                .arg(elapsed - m_last)
                .arg(elapsed);
        m_last = elapsed;
    }

private:
    bool m_enabled;
    QElapsedTimer m_timer;
    qint64 m_last = 0;
};

} // namespace

namespace BolideFitness {

class FitnessRuntimePrivate
{
public:
    struct DeferredTask {
        QString name;
        std::function<void()> run;
    };

    explicit FitnessRuntimePrivate(
        FitnessRuntime *owner,
        const FitnessRuntime::Options &options)
        : q_ptr(owner)
        , options(options)
        , database(new Database(owner))
        , metricsEngine(new MetricsEngine(owner))
        , registry(new PluginRegistry(owner))
        , healthRecords(new HealthRecordManager(owner))
        , sleepTracker(new SleepTracker(owner))
        , readinessScore(new ReadinessScore(owner))
        , bodyMetrics(new BodyMetrics(owner))
        , healthHistory(new HealthHistoryManager(owner))
        , healthSummary(new HealthSummaryManager(owner))
        , trendsManager(new TrendsManager(owner))
        , exportManager(new ExportManager(owner))
        , sensorsLab(new SensorsLabManager(owner))
        , wellnessCheck(new WellnessCheck(owner))
        , mlRegistry(new MLRegistry(owner))
        , metricsBroadcaster(new MetricsBroadcaster(owner))
        , companionService(new CompanionService(owner))
        , workoutImports(new WorkoutImportManager(owner))
        , gadgetbridgeSync(new GadgetbridgeSync(owner))
        , deferredTimer(new QTimer(owner))
        , liveGlanceTimer(new QTimer(owner))
        , translator(new QTranslator(owner))
        , workoutManager(WorkoutManager::instance())
        , screenRegistry(ScreenRegistry::instance())
        , glanceProvider(GlanceProvider::instance())
    {
        deferredTimer->setInterval(0);
        deferredTimer->setSingleShot(false);
    }

    FitnessRuntime *const q_ptr;
    FitnessRuntime::Options options;
    StartupTrace trace;

    Database *database;
    MetricsEngine *metricsEngine;
    PluginRegistry *registry;
    SensorService *sensorService = nullptr;
    WorkoutBackend *workoutBackend = nullptr;
    HealthRecordSpool *healthSpool = nullptr;
    WorkoutImportSpool *workoutSpool = nullptr;
    LegacyMigrationManager *legacyMigration = nullptr;
    HealthRecordManager *healthRecords;

    SleepTracker *sleepTracker;
    ReadinessScore *readinessScore;
    BodyMetrics *bodyMetrics;
    HealthHistoryManager *healthHistory;
    HealthSummaryManager *healthSummary;
    TrendsManager *trendsManager;
    ExportManager *exportManager;
    SensorsLabManager *sensorsLab;
    SensorLabBackend *sensorsLabBackend = nullptr;
    WellnessCheck *wellnessCheck;
    SensorLabBackend *wellnessBackend = nullptr;
    MLRegistry *mlRegistry;
    MetricsBroadcaster *metricsBroadcaster;
    CompanionService *companionService;
    WorkoutImportManager *workoutImports;
    GadgetbridgeSync *gadgetbridgeSync;

    QTimer *deferredTimer;
    QTimer *liveGlanceTimer;
    QTranslator *translator;
    QVector<DeferredTask> deferredTasks;
    std::function<void()> idleGadgetbridgeInitialization;
    int deferredTaskIndex = 0;
    QPointer<QQuickWindow> window;
    WorkoutManager *workoutManager;
    ScreenRegistry *screenRegistry;
    GlanceProvider *glanceProvider;

    bool initialized = false;
    bool firstFrameSeen = false;
    bool shuttingDown = false;
    bool translatorInstalled = false;
    bool displayRequested = false;
    bool effectiveDisplayVisible = false;
    bool glanceModelsInitialized = false;
    bool authorityClientsInitialized = false;
    bool healthDataInitialized = false;
    bool glanceRefreshRequested = false;
    bool gadgetbridgeInitializationAttempted = false;

    // Workout-derived glances (VO2 max, Training Status/Effect, Endurance,
    // Recovery Time). Recomputed only when GlanceRecords::fingerprint()
    // changes, so the 1 Hz updates during a workout cost a hash compare,
    // and the stored profile is re-read on refreshGlances() only.
    QString glanceDetailKey;
    GlanceRecords::DetailSet glanceDetail;
    QVariantMap glanceProfileStored;
    bool glanceProfileDirty = true;
    // Newest MicroCore `push_workout_suggestion` payload; stays empty until
    // the watch-side inbox consumer lands (see GLANCE_DETAILS.md).
    QVariantMap pushedWorkoutSuggestion;

    // Day-to-day glances (steps, heart rate, sleep, calories, last
    // activity). Their inputs are powerd aggregates (30 min buckets, the
    // last 8 days; fetched on demand only, see requestGlanceAggregates())
    // and the sleep history; the detail maps are rebuilt only when
    // glanceDailyKey changes (minute resolution), never per sample.
    QVector<GlanceDaily::Bucket> glanceStepBuckets;
    QVector<GlanceDaily::Bucket> glanceHrBuckets;
    QVector<GlanceDaily::SleepNight> glanceNights;
    quint64 glanceAggregateGeneration = 0;
    quint64 glanceNightsGeneration = 0;
    qint64 glanceAggregateFetchedMs = 0;
    bool glanceStepsPending = false;
    bool glanceHrPending = false;
    bool glanceNightsDirty = true;
    QString glanceDailyKey;
    QVariantMap glanceStepsDetail;
    QVariantMap glanceHeartRateDetail;
    QVariantMap glanceSleepDetail;
    QVariantMap glanceReadinessDetail;
    QVariantMap glanceCaloriesDetail;
    QVariantMap glanceLastActivityDetail;
};

namespace {

// Request ids of the glance aggregates: far above the small counters the
// other health readers use, so their replies are never mistaken for ours
// (and ours are ignored by them).
constexpr quint64 kGlanceStepsRequest = (1ULL << 48) + 1;
constexpr quint64 kGlanceHrRequest = (1ULL << 48) + 2;
constexpr qint64 kGlanceAggregateWindowMs = 8LL * 24 * 3600 * 1000;
constexpr qint64 kGlanceAggregateMinAgeMs = 30LL * 1000;
constexpr int kGlanceBucketMinutes = 30;
constexpr int kGlanceSleepDays = 14;

// powerd GetHealthDataAggregated rows: [{ts,min,max,avg,count}], ts in ms.
QVector<GlanceDaily::Bucket> bucketsFromJson(const QString &json)
{
    QVector<GlanceDaily::Bucket> buckets;
    QJsonParseError error;
    const QJsonDocument document =
        QJsonDocument::fromJson(json.toUtf8(), &error);
    if (error.error != QJsonParseError::NoError
            || !document.isArray())
        return buckets;
    const QJsonArray rows = document.array();
    buckets.reserve(rows.size());
    for (const QJsonValue &row : rows) {
        const QJsonObject object = row.toObject();
        GlanceDaily::Bucket bucket;
        bucket.tMs = static_cast<qint64>(
            object.value(QStringLiteral("ts")).toDouble());
        bucket.min = object.value(QStringLiteral("min")).toDouble();
        bucket.max = object.value(QStringLiteral("max")).toDouble();
        bucket.avg = object.value(QStringLiteral("avg")).toDouble();
        bucket.count = object.value(QStringLiteral("count")).toInt();
        if (bucket.tMs > 0 && bucket.count > 0)
            buckets.append(bucket);
    }
    return buckets;
}

// Asks powerd for the step and heart-rate aggregates behind the day-to-day
// glance details. Called only when the glances are demanded
// (refreshGlances(), a fresh health summary), at most every 30 s and never
// while a request is in flight: no timer, no polling.
void requestGlanceAggregates(FitnessRuntimePrivate *d, bool force)
{
    if (!d->workoutBackend || !d->authorityClientsInitialized
            || d->glanceStepsPending || d->glanceHrPending)
        return;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (!force && d->glanceAggregateFetchedMs > 0
            && nowMs >= d->glanceAggregateFetchedMs
            && nowMs - d->glanceAggregateFetchedMs
                < kGlanceAggregateMinAgeMs)
        return;
    const qint64 fromMs = nowMs - kGlanceAggregateWindowMs;
    d->glanceAggregateFetchedMs = nowMs;
    d->glanceStepsPending = d->workoutBackend->requestHealthAggregated(
        kGlanceStepsRequest, QStringLiteral("steps"),
        fromMs, nowMs, kGlanceBucketMinutes);
    d->glanceHrPending = d->workoutBackend->requestHealthAggregated(
        kGlanceHrRequest, QStringLiteral("hr"),
        fromMs, nowMs, kGlanceBucketMinutes);
}

// The sleep history behind the sleep detail: the same authoritative +
// legacy merge the companion service serves. getSleepHistory() reads the
// imported-record cache only (a stale cache starts an async prefetch, whose
// completion marks the nights dirty again).
void reloadGlanceNights(FitnessRuntimePrivate *d)
{
    QVariantList authoritative;
    d->healthRecords->getSleepHistory(kGlanceSleepDays, authoritative);
    const QVariantList legacy =
        d->database->getSleepHistory(kGlanceSleepDays);
    d->glanceNights = GlanceDaily::nightsFromVariants(
        HealthRecordManager::mergeSleepHistory(authoritative, legacy));
    d->glanceNightsDirty = false;
    ++d->glanceNightsGeneration;
}

// What the wellness page shows beside its own result.
QVariantMap wellnessContext(const QVariantMap &sleep,
                            const QVariantMap &readiness,
                            const QVariantMap &heartRate)
{
    QVariantMap context;
    // Readiness exists only when last night is recent enough, so it also
    // decides whether "last night" still means last night.
    if (readiness.value(QStringLiteral("available")).toBool()) {
        const QVariantMap night =
            sleep.value(QStringLiteral("night")).toMap();
        context[QStringLiteral("sleepScore")] =
            night.value(QStringLiteral("score")).toInt();
        context[QStringLiteral("sleepLabel")] =
            night.value(QStringLiteral("scoreLabel"));
        context[QStringLiteral("readiness")] =
            readiness.value(QStringLiteral("score")).toInt();
        context[QStringLiteral("readinessLabel")] =
            readiness.value(QStringLiteral("label"));
    }
    const int resting =
        heartRate.value(QStringLiteral("restingAvg7")).toInt();
    if (resting > 0)
        context[QStringLiteral("restingPulse")] = resting;
    return context;
}

} // namespace

FitnessRuntimePrivate *fitnessRuntimePrivate = nullptr;
FitnessRuntime *fitnessRuntimeInstance = nullptr;
bool fitnessQmlRegistered = false;

FitnessRuntime::Options FitnessRuntime::Options::fromEnvironment(
    bool simulationEnabled)
{
    Options options;
    options.configDirectory = environmentPath(
        "BOLIDE_FITNESS_CONFIG_DIR",
        QStringLiteral("/usr/share/bolide-fitness/configs"));
    options.modelDirectory = environmentPath(
        "BOLIDE_FITNESS_MODEL_DIR",
        QStringLiteral("/usr/share/bolide-fitness/models"));
    options.dataDirectory = environmentPath(
        "BOLIDE_FITNESS_DATA_DIR",
        fitnessDataDirectory());
    options.translationDirectory = environmentPath(
        "BOLIDE_FITNESS_TRANSLATION_DIR",
        QStringLiteral("/usr/share/translations"));
    options.simulateSensors =
        simulationEnabled
        || environmentFlag(
            "BOLIDE_FITNESS_SIMULATE");
    options.serialStartup = environmentFlag(
        "BOLIDE_FITNESS_STARTUP_SERIAL_MODE");
    return options;
}

FitnessRuntime::FitnessRuntime(
    const Options &options, QObject *parent)
    : QObject(parent)
    , d_ptr(new FitnessRuntimePrivate(this, options))
{
}

FitnessRuntime::~FitnessRuntime()
{
    shutdown();
    delete d_ptr;
}

bool FitnessRuntime::initialize()
{
    Q_D(FitnessRuntime);
    if (d->initialized)
        return true;
    if (fitnessRuntimeInstance
            && fitnessRuntimeInstance != this) {
        qWarning()
            << "BolideFitness: only one FitnessRuntime may be initialized per process";
        return false;
    }
    fitnessRuntimeInstance = this;
    fitnessRuntimePrivate = d;

    loadTranslations();

    if (d->options.dataDirectory.isEmpty())
        d->options.dataDirectory = fitnessDataDirectory();
    QDir().mkpath(d->options.dataDirectory);

    if (d->options.simulateSensors) {
        d->sensorService = new SensorService(true, this);
        d->sensorService->initialize();
    }
    if (!d->database->openLegacySource(d->options.dataDirectory)) {
        qWarning("bolide-fitness: failed to open a legacy database in %s",
                 qPrintable(d->options.dataDirectory));
    }
    if (!d->registry->loadConfigs(
            d->options.configDirectory)) {
        qCritical().noquote()
            << "FitnessRuntime: workout/screen config loading failed in"
            << d->options.configDirectory;
        if (fitnessRuntimeInstance == this)
            fitnessRuntimeInstance = nullptr;
        if (fitnessRuntimePrivate == d)
            fitnessRuntimePrivate = nullptr;
        return false;
    }
    d->registry->registerBuiltinMetrics(d->metricsEngine);
    if (!d->screenRegistry->loadLayout(
            d->options.configDirectory,
            d->options.dataDirectory)) {
        qCritical().noquote()
            << "FitnessRuntime: navigation config loading failed in"
            << d->options.configDirectory;
        if (fitnessRuntimeInstance == this)
            fitnessRuntimeInstance = nullptr;
        if (fitnessRuntimePrivate == d)
            fitnessRuntimePrivate = nullptr;
        return false;
    }
    d->trace.mark(QStringLiteral("config_and_layout"));

    connect(d->workoutManager, &WorkoutManager::activeChanged,
            this, &FitnessRuntime::workoutActiveChanged,
            Qt::UniqueConnection);
    d->workoutManager->setDatabase(d->database);
    d->workoutManager->setHealthRecordManager(
        d->healthRecords);
    d->workoutManager->setPluginRegistry(d->registry);

    d->healthSpool = new HealthRecordSpool(
        d->options.dataDirectory
            + QStringLiteral(
                "/pending-health-records-v1"),
        this);
    d->workoutSpool = new WorkoutImportSpool(
        d->options.dataDirectory
            + QStringLiteral(
                "/pending-workout-imports-v1"),
        this);
    d->legacyMigration = new LegacyMigrationManager(
        d->options.dataDirectory
            + QStringLiteral("/legacy-migration-v1"),
        this);

    const auto initializeWorkoutBackend = [this]() {
        Q_D(FitnessRuntime);
        if (d->workoutBackend)
            return;
        d->workoutBackend = d->options.simulateSensors
            ? static_cast<WorkoutBackend*>(
                new SimulatedWorkoutBackend(this))
            : static_cast<WorkoutBackend*>(
                new PowerdWorkoutBackend(this));
        d->workoutManager->setWorkoutBackend(
            d->workoutBackend);
    };
    if (d->options.serialStartup
            || d->options.simulateSensors)
        initializeWorkoutBackend();
    d->trace.mark(QStringLiteral("workout_authority"));

    const auto initializeAuthorityClients =
        [initializeWorkoutBackend, this]() {
            Q_D(FitnessRuntime);
            if (d->authorityClientsInitialized)
                return;
            initializeWorkoutBackend();
            d->healthRecords->setSpool(
                d->healthSpool);
            d->healthRecords->setWorkoutBackend(
                d->workoutBackend);
            d->healthHistory->setWorkoutBackend(
                d->workoutBackend);
            d->healthSummary->setWorkoutBackend(
                d->workoutBackend);
            d->workoutImports->setSpool(
                d->workoutSpool);
            d->workoutImports->setWorkoutBackend(
                d->workoutBackend);
            d->legacyMigration->setDatabase(
                d->database);
            d->legacyMigration->setWorkoutBackend(
                d->workoutBackend);
            d->legacyMigration->setHealthRecordManager(
                d->healthRecords);
            connect(
                d->workoutBackend,
                &WorkoutBackend::healthDataReply,
                this,
                [this](
                    quint64 requestId, bool succeeded,
                    const QString &json, const QString &) {
                    Q_D(FitnessRuntime);
                    const bool steps =
                        requestId == kGlanceStepsRequest;
                    if (!steps && requestId != kGlanceHrRequest)
                        return;
                    // A failed read keeps the last buckets: the details
                    // then show older numbers rather than nothing.
                    if (succeeded) {
                        (steps ? d->glanceStepBuckets
                               : d->glanceHrBuckets) =
                            bucketsFromJson(json);
                        ++d->glanceAggregateGeneration;
                    }
                    (steps ? d->glanceStepsPending
                           : d->glanceHrPending) = false;
                    publishGlanceModels();
                });
            connect(
                d->healthRecords,
                &HealthRecordManager::importedHealthPrefetchFinished,
                this,
                [this](
                    const QString &kind, bool succeeded,
                    const QString &) {
                    if (!succeeded
                            || kind != QLatin1String("sleep_session"))
                        return;
                    d_ptr->glanceNightsDirty = true;
                    publishGlanceModels();
                });
            d->authorityClientsInitialized = true;
        };
    const auto initializeHealthData =
        [initializeAuthorityClients, this]() {
            Q_D(FitnessRuntime);
            if (d->healthDataInitialized)
                return;
            initializeAuthorityClients();
            d->sleepTracker->setDatabase(
                d->database);
            d->sleepTracker->setHealthRecordManager(
                d->healthRecords);
            d->readinessScore->setDatabase(
                d->database);
            d->readinessScore->setHealthRecordManager(
                d->healthRecords);
            d->readinessScore->setSleepTracker(
                d->sleepTracker);
            d->readinessScore->setPersistencePolicy(
                ReadinessScore::ReadOnlyPersistence);
            d->bodyMetrics->setDatabase(
                d->database);
            d->bodyMetrics->setHealthRecordManager(
                d->healthRecords);
            d->trendsManager->setHealthRecordManager(
                d->healthRecords);
            d->trendsManager->setDatabase(
                d->database);
            // Simulated checks stay out of the real history.
            if (!d->options.simulateSensors)
                d->wellnessCheck->setHealthRecordManager(d->healthRecords);
            if (d->options.simulateSensors) {
                d->sleepTracker->setSensorService(
                    d->sensorService);
                d->bodyMetrics->setSensorService(
                    d->sensorService);
            }
            connect(
                d->sleepTracker,
                &SleepTracker::morningAnalysisComplete,
                d->readinessScore,
                &ReadinessScore::recompute,
                Qt::UniqueConnection);
            d->healthDataInitialized = true;

            auto pendingKinds =
                std::make_shared<QSet<QString>>(
                    QSet<QString>{
                        QStringLiteral("sleep_session"),
                        QStringLiteral("daily_metric")});
            auto initialHydrationComplete =
                std::make_shared<bool>(false);
            connect(
                d->healthRecords,
                &HealthRecordManager::importedHealthPrefetchFinished,
                this,
                [d, pendingKinds, initialHydrationComplete](
                    const QString &kind, bool succeeded,
                    const QString &error) {
                    Q_UNUSED(succeeded);
                    Q_UNUSED(error);
                    if (!*initialHydrationComplete) {
                        pendingKinds->remove(kind);
                        if (!pendingKinds->isEmpty())
                            return;
                        *initialHydrationComplete = true;
                    } else if (kind
                            != QLatin1String("sleep_session")
                            && kind
                            != QLatin1String("daily_metric")) {
                        return;
                    }
                    d->sleepTracker->loadLastNight();
                    if (kind == QLatin1String("daily_metric")
                            || *initialHydrationComplete) {
                        d->readinessScore->loadToday();
                        d->bodyMetrics->loadDailyMetrics();
                    }
                    d->trace.mark(
                        QStringLiteral(
                            "health_data_hydrated"));
                });
            d->healthRecords->prefetchImportedHealthRecords(
                pendingKinds->values());
            if (d->glanceRefreshRequested)
                d->healthSummary->refresh();
        };
    d->idleGadgetbridgeInitialization =
        [initializeAuthorityClients, this]() {
            initializeAuthorityClients();
            d_ptr->gadgetbridgeSync->setDatabase(
                d_ptr->database);
            d_ptr->gadgetbridgeSync->setExportManager(
                d_ptr->exportManager);
            d_ptr->gadgetbridgeSync->setHealthRecordManager(
                d_ptr->healthRecords);
            d_ptr->gadgetbridgeSync->setWorkoutBackend(
                d_ptr->workoutBackend);
            d_ptr->gadgetbridgeSync->setWorkoutImportManager(
                d_ptr->workoutImports);
            d_ptr->gadgetbridgeSync->initialize();
        };
    initializeGlanceModels();

    d->deferredTasks.append({
        QStringLiteral("profile_data"),
        [initializeWorkoutBackend, this]() {
            initializeWorkoutBackend();
            d_ptr->workoutManager->refreshProfileData();
        }
    });
    d->deferredTasks.append({
        QStringLiteral("authority_clients"),
        [initializeAuthorityClients]() {
            initializeAuthorityClients();
        }
    });
    d->deferredTasks.append({
        QStringLiteral("health_data"),
        [initializeHealthData]() {
            initializeHealthData();
        }
    });
    d->deferredTasks.append({
        QStringLiteral("analytics_plugins"),
        [this]() {
            d_ptr->exportManager->setDatabase(
                d_ptr->database);
            d_ptr->exportManager->registerBuiltins();
            // The lab reads sensors through a board backend: a
            // simulation for dev runs, powerd on a watch. Nothing is
            // sampled until a sensor page is open; this only asks which
            // sensors exist so that the list is ready when it is opened.
            if (d_ptr->options.simulateSensors)
                d_ptr->sensorsLabBackend =
                    new SimulatedSensorLabBackend(this);
            else
                d_ptr->sensorsLabBackend =
                    new PowerdSensorLabBackend(
                        QDBusConnection::systemBus(), this);
            d_ptr->sensorsLab->setBackend(d_ptr->sensorsLabBackend);
            d_ptr->sensorsLab->ensureSensors();
            // The wellness check has its own streams, so that it and the
            // lab never stop each other's.
            if (d_ptr->options.simulateSensors) {
                d_ptr->wellnessBackend =
                    new SimulatedSensorLabBackend(this);
            } else {
                d_ptr->wellnessBackend = new PowerdSensorLabBackend(
                    QDBusConnection::systemBus(), this,
                    QStringLiteral("wellness-check"));
                auto *screen = new ScreenHold(
                    QDBusConnection::systemBus(),
                    QStringLiteral("wellness-check"), 130000, this);
                connect(d_ptr->wellnessCheck,
                        &WellnessCheck::holdsScreenChanged, screen,
                        [this, screen]() {
                    screen->setHeld(d_ptr->wellnessCheck->holdsScreen());
                });
            }
            d_ptr->wellnessCheck->setBackend(d_ptr->wellnessBackend);
            d_ptr->mlRegistry->registerPlugin(
                new ActivityRecognitionModel());
            d_ptr->mlRegistry->registerPlugin(
                new SleepStagingModel());
            d_ptr->mlRegistry->discoverModels(
                d_ptr->options.modelDirectory);
        }
    });
    d->deferredTasks.append({
        QStringLiteral("system_services"),
        [initializeWorkoutBackend, this]() {
            initializeWorkoutBackend();
            d_ptr->metricsBroadcaster->setBodyMetrics(
                d_ptr->bodyMetrics);
            d_ptr->metricsBroadcaster->setSleepTracker(
                d_ptr->sleepTracker);
            d_ptr->metricsBroadcaster->setReadinessScore(
                d_ptr->readinessScore);
            d_ptr->metricsBroadcaster->setTrendsManager(
                d_ptr->trendsManager);
            d_ptr->metricsBroadcaster->setHealthRecordManager(
                d_ptr->healthRecords);
            d_ptr->metricsBroadcaster->setDatabase(
                d_ptr->database);
            d_ptr->metricsBroadcaster->registerService();

            d_ptr->companionService->setDatabase(
                d_ptr->database);
            d_ptr->companionService->setExportManager(
                d_ptr->exportManager);
            d_ptr->companionService->setHealthRecordManager(
                d_ptr->healthRecords);
            d_ptr->companionService->setTrendsManager(
                d_ptr->trendsManager);
            d_ptr->companionService->setMetricsBroadcaster(
                d_ptr->metricsBroadcaster);
            d_ptr->companionService->setWorkoutImportManager(
                d_ptr->workoutImports);
            d_ptr->companionService->setWorkoutBackend(
                d_ptr->workoutBackend);
            d_ptr->companionService->setLegacyMigrationManager(
                d_ptr->legacyMigration);
            d_ptr->companionService->registerService();
            connect(
                d_ptr->workoutManager,
                &WorkoutManager::
                    authoritativeWorkoutCompleted,
                d_ptr->companionService,
                &CompanionService::
                    notifyAuthoritativeWorkoutCompleted,
                Qt::UniqueConnection);
            if (!d_ptr->options.simulateSensors) {
                connect(
                    d_ptr->sleepTracker,
                    &SleepTracker::morningAnalysisComplete,
                    d_ptr->companionService,
                    [this]() {
                        d_ptr->companionService
                            ->SleepAnalysisComplete(
                                d_ptr->sleepTracker
                                    ->lastNight());
                    },
                    Qt::UniqueConnection);
            }
        }
    });
    if (d->options.serialStartup) {
        d->deferredTasks.append({
            QStringLiteral("legacy_audit"),
            [this]() {
                d_ptr->legacyMigration->auditSource();
            }
        });
    }

    if (d->options.serialStartup) {
        for (const FitnessRuntimePrivate::DeferredTask &task :
             d->deferredTasks) {
            task.run();
            d->trace.mark(task.name);
        }
    }

    if (!registerQmlTypes())
        return false;
    d->trace.mark(QStringLiteral("qml_types_registered"));

    connect(
        d->deferredTimer, &QTimer::timeout,
        this, &FitnessRuntime::runDeferredTask);
    d->initialized = true;
    QTimer::singleShot(
        1000, this,
        [initializeHealthData]() {
            initializeHealthData();
        });
    emit initialized();
    return true;
}

void FitnessRuntime::shutdown()
{
    Q_D(FitnessRuntime);
    if (d->shuttingDown)
        return;
    d->shuttingDown = true;
    d->deferredTimer->stop();
    if (d->translatorInstalled) {
        if (QCoreApplication *application =
                QCoreApplication::instance()) {
            application->removeTranslator(d->translator);
        }
        d->translatorInstalled = false;
    }
    setDisplayVisible(false);
    d->sleepTracker->stopTracking();
    d->bodyMetrics->stopMonitoring();
    d->wellnessCheck->setBackend(nullptr);
    d->sensorsLab->closeSensor();
    d->sensorsLab->setBackend(nullptr);
    if (d->sensorsLabBackend)
        d->sensorsLabBackend->stopAll();
    d->sleepTracker->setSensorService(nullptr);
    d->bodyMetrics->setSensorService(nullptr);
    d->healthRecords->setWorkoutBackend(nullptr);
    d->workoutImports->setWorkoutBackend(nullptr);
    d->workoutManager->setWorkoutBackend(nullptr);
    d->workoutBackend = nullptr;
    if (fitnessRuntimeInstance == this) {
        fitnessRuntimeInstance = nullptr;
        fitnessRuntimePrivate = nullptr;
    }
}

bool FitnessRuntime::isInitialized() const
{
    Q_D(const FitnessRuntime);
    return d->initialized;
}

bool FitnessRuntime::isFirstFramePresented() const
{
    Q_D(const FitnessRuntime);
    return d->firstFrameSeen;
}

bool FitnessRuntime::loadTranslations()
{
    Q_D(FitnessRuntime);
    if (d->translatorInstalled)
        return true;

    bool loaded = d->translator->load(
        QLocale(),
        QStringLiteral("bolide-fitness"),
        QStringLiteral("."),
        d->options.translationDirectory,
        QStringLiteral(".qm"));
    if (!loaded) {
        loaded = d->translator->load(
            QStringLiteral("bolide-fitness.en_GB.qm"),
            d->options.translationDirectory);
    }
    if (!loaded) {
        qWarning().noquote()
            << "bolide-fitness: translation catalog unavailable in"
            << d->options.translationDirectory;
        return false;
    }

    QCoreApplication *application =
        QCoreApplication::instance();
    if (!application
            || !application->installTranslator(
                d->translator)) {
        qWarning(
            "bolide-fitness: failed to install translation "
            "catalog");
        return false;
    }

    d->translatorInstalled = true;
    return true;
}

void FitnessRuntime::initializeGlanceModels()
{
    Q_D(FitnessRuntime);
    if (d->glanceModelsInitialized)
        return;
    d->glanceModelsInitialized = true;

    connect(
        d->workoutManager,
        &WorkoutManager::activeChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->workoutManager,
        &WorkoutManager::pausedChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->workoutManager,
        &WorkoutManager::workoutTypeChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    // These change every second or two during a workout, and a publish
    // rebuilds every glance.
    d->liveGlanceTimer->setSingleShot(true);
    d->liveGlanceTimer->setInterval(5000);
    connect(
        d->liveGlanceTimer, &QTimer::timeout,
        this, &FitnessRuntime::publishGlanceModels);
    const auto publishSoon = [d]() {
        if (!d->liveGlanceTimer->isActive())
            d->liveGlanceTimer->start();
    };
    connect(
        d->workoutManager,
        &WorkoutManager::elapsedSecondsChanged,
        this, publishSoon);
    connect(
        d->workoutManager,
        &WorkoutManager::heartRateChanged,
        this, publishSoon);
    connect(
        d->workoutManager,
        &WorkoutManager::recentWorkoutsChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->sleepTracker,
        &SleepTracker::trackingChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    // Must stay ahead of the publish connection below: it marks the cached
    // nights stale so the same signal's publish re-reads them.
    connect(
        d->sleepTracker,
        &SleepTracker::lastNightChanged,
        this,
        [this]() { d_ptr->glanceNightsDirty = true; });
    connect(
        d->sleepTracker,
        &SleepTracker::lastNightChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->readinessScore,
        &ReadinessScore::scoreChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->bodyMetrics,
        &BodyMetrics::metricsChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->trendsManager,
        &TrendsManager::baselinesChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->wellnessCheck,
        &WellnessCheck::resultChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->sensorsLab,
        &SensorsLabManager::sensorsChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->sensorsLab,
        &SensorsLabManager::recordingChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->sensorsLab,
        &SensorsLabManager::sampleCountChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->screenRegistry,
        &ScreenRegistry::foldersChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    // A fresh health summary means the glances are demanded: refresh the
    // step / heart-rate aggregates behind the day-to-day details too.
    connect(
        d->healthSummary,
        &HealthSummaryManager::summaryChanged,
        this,
        [this]() { requestGlanceAggregates(d_ptr, false); });
    connect(
        d->healthSummary,
        &HealthSummaryManager::summaryChanged,
        this,
        &FitnessRuntime::publishGlanceModels);
    connect(
        d->healthSummary,
        &HealthSummaryManager::statusChanged,
        this,
        &FitnessRuntime::publishGlanceModels);

    d->glanceProvider->registerService();
    publishGlanceModels();
}

void FitnessRuntime::publishGlanceModels()
{
    Q_D(FitnessRuntime);
    if (!d->initialized
            && !d->glanceModelsInitialized)
        return;

    const auto route = [](
        const QString &folderId,
        const QString &screenId) {
        QVariantMap result;
        result[QStringLiteral("folderId")] = folderId;
        result[QStringLiteral("screenId")] = screenId;
        return result;
    };
    const auto scale = [](double marker, const QStringList &colors) {
        QVariantMap value;
        value[QStringLiteral("min")] = 0.0;
        value[QStringLiteral("max")] = 100.0;
        value[QStringLiteral("marker")] =
            qBound(0.0, marker, 100.0);
        value[QStringLiteral("colors")] = colors;
        return value;
    };
    // Additive per-glance fields the shell layouts read (goal, metric,
    // score, items...). Filled just before the glance's update() call.
    QHash<QString, QVariantMap> extras;
    const auto update = [this, scale, &extras](
        const QString &glanceId,
        const QString &title,
        const QString &value,
        const QString &unit,
        const QString &label,
        const QString &icon,
        const QString &color,
        double progress,
        const QString &visualization,
        const QVariantMap &routeData) {
        QVariantMap data;
        data[QStringLiteral("title")] = title;
        data[QStringLiteral("value")] = value;
        data[QStringLiteral("unit")] = unit;
        data[QStringLiteral("label")] = label;
        data[QStringLiteral("icon")] = icon;
        data[QStringLiteral("color")] = color;
        data[QStringLiteral("progress")] =
            progress < 0.0
                ? -1.0
                : qBound(0.0, progress, 1.0);
        data[QStringLiteral("visualization")] =
            visualization;
        data[QStringLiteral("pinnable")] = true;
        data[QStringLiteral("provider")] =
            QStringLiteral("org.bolide.fitness");
        const QStringList order = {
            QStringLiteral("recent-activity"),
            QStringLiteral("training-readiness"),
            QStringLiteral("training-status"),
            QStringLiteral("training-effect"),
            QStringLiteral("vo2max"),
            QStringLiteral("sleep"),
            QStringLiteral("activity"),
            QStringLiteral("heart-rate"),
            QStringLiteral("steps"),
            QStringLiteral("calories"),
            QStringLiteral("distance"),
            QStringLiteral("hrv-status"),
            QStringLiteral("stress"),
            QStringLiteral("respiration"),
            QStringLiteral("recovery-time"),
            QStringLiteral("endurance"),
            QStringLiteral("wellness"),
            QStringLiteral("sensors-lab")
        };
        data[QStringLiteral("sortOrder")] =
            order.indexOf(glanceId);
        data[QStringLiteral("available")] =
            value != QStringLiteral("--");
        data[QStringLiteral("route")] = routeData;
        data[QStringLiteral("pageId")] =
            routeData.value(
                QStringLiteral("screenId"))
                .toString().isEmpty()
                ? routeData.value(
                    QStringLiteral("folderId"))
                : routeData.value(
                    QStringLiteral("screenId"));
        data[QStringLiteral("detailUrl")] =
            QStringLiteral("qrc:/qml/FitnessView.qml");
        data[QStringLiteral("cardUrl")] =
            QStringLiteral(
                "qrc:/qml/components/FitnessGlanceCard.qml");
        if (visualization
                == QStringLiteral("scale")) {
            QStringList scaleColors =
                QStringList()
                    << QStringLiteral("#FF5252")
                    << QStringLiteral("#FF9800")
                    << QStringLiteral("#FFC107")
                    << QStringLiteral("#4CAF50")
                    << QStringLiteral("#8E8CFF");
            if (glanceId == QStringLiteral(
                    "training-status")) {
                scaleColors =
                    QStringList()
                        << QStringLiteral("#2196F3")
                        << QStringLiteral("#8BC34A")
                        << QStringLiteral("#4CAF50")
                        << QStringLiteral("#FF9800")
                        << QStringLiteral("#F44336");
            } else if (glanceId
                    == QStringLiteral("stress")) {
                scaleColors =
                    QStringList()
                        << QStringLiteral("#4CAF50")
                        << QStringLiteral("#8BC34A")
                        << QStringLiteral("#FFC107")
                        << QStringLiteral("#FF9800")
                        << QStringLiteral("#F44336");
            }
            const QVariantMap colors = scale(
                qBound(
                    0.0, progress * 100.0,
                    100.0),
                scaleColors);
            data[QStringLiteral("scale")] = colors;
        }
        if (glanceId == QStringLiteral("sleep")) {
            const QVariantList segments =
                GlanceModel::sleepSegments(
                    d_ptr->healthSummary->sleep());
            if (!segments.isEmpty()) {
                data[QStringLiteral("barSegments")] =
                    segments;
            }
        }
        const QVariantMap extra = extras.value(glanceId);
        for (auto it = extra.constBegin();
             it != extra.constEnd(); ++it)
            data[it.key()] = it.value();
        d_ptr->glanceProvider->updateGlance(
            glanceId, data);
    };

    const QVariantList recent =
        d->workoutManager->recentWorkouts();

    // Workout-derived glances: recomputed only when their inputs change.
    if (d->glanceProfileDirty) {
        d->glanceProfileStored = d->workoutManager->userProfile();
        d->glanceProfileDirty = false;
        d->glanceDetailKey.clear();
    }
    {
        const QDateTime clock = QDateTime::currentDateTime();
        const qint64 nowMs = clock.toMSecsSinceEpoch();
        const int utcOffsetSec = clock.offsetFromUtc();
        const QVector<GlanceInsights::WorkoutRec> workouts =
            GlanceInsights::workoutsFromVariants(recent);
        const GlanceInsights::Profile profile =
            GlanceRecords::profileFromVariants(
                d->glanceProfileStored);
        const QString key = GlanceRecords::fingerprint(
            workouts, profile, nowMs, utcOffsetSec,
            d->pushedWorkoutSuggestion);
        if (key != d->glanceDetailKey) {
            d->glanceDetail = GlanceRecords::compute(
                workouts, profile, nowMs, utcOffsetSec,
                d->pushedWorkoutSuggestion);
            d->glanceDetailKey = key;
        }

        // Steps / heart rate / sleep / calories / last activity. The raw
        // profile keeps unknown fields at 0 so GlanceDaily applies its own
        // defaults and reports `assumedProfile` itself.
        if (d->glanceNightsDirty && d->authorityClientsInitialized)
            reloadGlanceNights(d);
        const GlanceInsights::Profile rawProfile =
            GlanceRecords::rawProfileFromVariants(
                d->glanceProfileStored);
        const QString dailyKey = QStringLiteral("%1|%2|%3|%4|%5,%6,%7,%8")
            .arg(key)
            .arg(nowMs / 60000)
            .arg(d->glanceAggregateGeneration)
            .arg(d->glanceNightsGeneration)
            .arg(rawProfile.ageYears)
            .arg(rawProfile.weightKg)
            .arg(rawProfile.heightCm)
            .arg(rawProfile.male ? 1 : 0);
        if (dailyKey != d->glanceDailyKey) {
            // Step goal automatic, body fat unknown: Fitness stores
            // neither (see GLANCE_DETAILS.md).
            const GlanceDaily::Settings settings;
            d->glanceStepsDetail = GlanceDaily::stepsDetail(
                d->glanceStepBuckets, workouts, rawProfile, settings,
                nowMs, utcOffsetSec);
            d->glanceHeartRateDetail = GlanceDaily::heartRateDetail(
                d->glanceHrBuckets, rawProfile, nowMs, utcOffsetSec);
            d->glanceSleepDetail = GlanceDaily::sleepDetail(
                d->glanceNights, rawProfile, nowMs, utcOffsetSec);
            // "Bolide Readiness v1" is assembled from the training, sleep
            // and heart-rate details above; its value is only as fresh as
            // this rebuild (no timer; GLANCE_DETAILS.md).
            d->glanceReadinessDetail = GlanceDaily::readinessDetail(
                d->glanceDetail.trainingStatus.extras
                    .value(QStringLiteral("detail")).toMap(),
                d->glanceSleepDetail, d->glanceHeartRateDetail, nowMs);
            d->glanceCaloriesDetail = GlanceDaily::caloriesDetail(
                d->glanceStepBuckets, workouts, rawProfile, settings,
                nowMs, utcOffsetSec);
            d->glanceLastActivityDetail = GlanceDaily::lastActivityDetail(
                workouts, rawProfile, nowMs, utcOffsetSec);
            d->wellnessCheck->setContext(wellnessContext(
                d->glanceSleepDetail, d->glanceReadinessDetail,
                d->glanceHeartRateDetail));
            d->glanceDailyKey = dailyKey;
        }
    }
    const auto detailAvailable = [](const QVariantMap &detail) {
        return detail.value(QStringLiteral("available")).toBool();
    };
    const auto detailGlance = [](const QVariantMap &detail) {
        return detail.value(QStringLiteral("glance")).toMap();
    };
    const auto publishRecord = [&extras, &update](
        const QString &glanceId,
        const QString &title,
        const GlanceRecords::Record &record,
        const QString &icon,
        const QString &color,
        const QString &visualization,
        const QVariantMap &routeData) {
        extras[glanceId] = record.extras;
        update(
            glanceId, title, record.value, record.unit,
            record.label, icon, color, record.progress,
            visualization, routeData);
    };
    QString activityValue =
        QStringLiteral("Ready");
    QString activityLabel =
        QStringLiteral("Tap to start");
    if (d->workoutManager->active()) {
        activityValue = elapsedGlanceValue(
            d->workoutManager->elapsedSeconds());
        activityLabel =
            d->workoutManager->paused()
                ? QStringLiteral("Paused")
                : (d->workoutManager->heartRate() > 0
                    ? QString::number(
                        d->workoutManager->heartRate())
                        + QStringLiteral(" bpm")
                    : d->workoutManager->workoutName());
    } else if (!recent.isEmpty()) {
        const QVariantMap workout =
            recent.first().toMap();
        activityValue =
            workout.value(
                QStringLiteral("name"),
                workout.value(
                    QStringLiteral("type"))).toString();
        activityLabel =
            workout.value(
                QStringLiteral("duration")).toString();
    }
    {
        QVariantMap extra;
        const QVariantMap lastGlance =
            detailGlance(d->glanceLastActivityDetail);
        if (d->workoutManager->active()) {
            extra[QStringLiteral("valueLeft")] =
                GlanceModel::distanceText(
                    d->workoutManager->distance());
            extra[QStringLiteral("valueRight")] =
                activityValue;
        } else if (detailAvailable(d->glanceLastActivityDetail)) {
            extra[QStringLiteral("valueLeft")] =
                lastGlance.value(QStringLiteral("valueLeft"));
            extra[QStringLiteral("valueRight")] =
                lastGlance.value(QStringLiteral("valueRight"));
        } else if (!recent.isEmpty()) {
            const QVariantMap workout =
                recent.first().toMap();
            extra[QStringLiteral("valueLeft")] =
                GlanceModel::distanceText(
                    workout.value(
                        QStringLiteral("distance_m"),
                        workout.value(
                            QStringLiteral("distance"), -1.0))
                        .toDouble());
            extra[QStringLiteral("valueRight")] =
                activityLabel;
        }
        extra[QStringLiteral("detail")] = d->glanceLastActivityDetail;
        extras[QStringLiteral("recent-activity")] = extra;
    }
    update(
        QStringLiteral("recent-activity"),
        QStringLiteral("Last Activity"),
        activityValue,
        QString(),
        activityLabel,
        QStringLiteral("ios-run"),
        QStringLiteral("#4CAF50"),
        0.0,
        QStringLiteral("activity"),
        route(
            QStringLiteral("workouts"),
            QString()));

    // The glance's own "Bolide Readiness v1" (GlanceMetrics::readiness(),
    // no HRV: this hardware has none). The Fitness readiness page keeps
    // its separate HRV-based ReadinessScore; see READINESS_RESEARCH.md.
    publishRecord(
        QStringLiteral("training-readiness"),
        QStringLiteral("Readiness"),
        GlanceRecords::readiness(d->glanceReadinessDetail),
        QStringLiteral("ios-pulse-outline"),
        QStringLiteral("#4CAF50"),
        QStringLiteral("scale"),
        route(
            QStringLiteral("health"),
            QStringLiteral("readiness")));

    const QVariantMap baselines =
        d->trendsManager->baselines();
    const auto trendsRoute = route(
        QStringLiteral("health"),
        QStringLiteral("trends"));
    publishRecord(
        QStringLiteral("training-status"),
        QStringLiteral("Training Status"),
        d->glanceDetail.trainingStatus,
        QStringLiteral("ios-trending-up"),
        QStringLiteral("#00BCD4"),
        QStringLiteral("status"),
        trendsRoute);
    publishRecord(
        QStringLiteral("training-effect"),
        QStringLiteral("Training Effect"),
        d->glanceDetail.trainingEffect,
        QStringLiteral("ios-flame-outline"),
        QStringLiteral("#FF9800"),
        QStringLiteral("scale"),
        trendsRoute);
    publishRecord(
        QStringLiteral("vo2max"),
        QStringLiteral("VO2 Max"),
        d->glanceDetail.vo2max,
        QStringLiteral("ios-pulse-outline"),
        QStringLiteral("#8E8CFF"),
        QStringLiteral("scale"),
        trendsRoute);

    const QVariantMap sleepSummary =
        d->healthSummary->sleep();
    const bool sleepAvailable =
        sleepSummary.value(
            QStringLiteral("available")).toBool();
    const int sleepMinutes =
        sleepSummary.value(
            QStringLiteral("duration_minutes")).toInt();
    const double sleepScore =
        sleepSummary.value(
            QStringLiteral("quality_score")).toDouble();
    // The sleep detail's score (Bolide Sleep Score v1) and duration lead
    // when it exists, so the glance and its detail agree; the stored
    // summary stays the fallback.
    const bool sleepDetailReady =
        detailAvailable(d->glanceSleepDetail);
    const QVariantMap sleepGlance =
        detailGlance(d->glanceSleepDetail);
    const int glanceSleepMinutes = sleepDetailReady
        ? sleepGlance.value(
              QStringLiteral("durationMinutes")).toInt()
        : (sleepAvailable ? sleepMinutes : -1);
    const int glanceSleepScore = sleepDetailReady
        ? sleepGlance.value(QStringLiteral("score")).toInt()
        : (sleepAvailable ? qRound(sleepScore) : -1);
    const int remMinutes =
        sleepSummary.value(QStringLiteral("rem_minutes")).toInt();
    const QString sleepLabel = sleepAvailable
        ? QStringLiteral("Score %1 | Deep %2m | %3Awake %4m")
              .arg(glanceSleepScore)
              .arg(sleepSummary.value(
                  QStringLiteral("deep_minutes")).toInt())
              .arg(remMinutes > 0
                       ? QStringLiteral("REM %1m | ").arg(remMinutes)
                       : QString())
              .arg(sleepSummary.value(
                  QStringLiteral("awake_minutes")).toInt())
        : (d->healthSummary->loading()
               ? QStringLiteral("Reading...")
               : QStringLiteral("No saved sleep data"));
    if (d->sleepTracker)
        d->sleepTracker->setNightScore(
            sleepDetailReady ? glanceSleepScore : -1);
    {
        QVariantMap extra;
        extra[QStringLiteral("score")] = glanceSleepScore;
        extra[QStringLiteral("durationMinutes")] = glanceSleepMinutes;
        extra[QStringLiteral("detail")] = d->glanceSleepDetail;
        // No stored summary but nights from the history: draw the newest
        // night's bar from it.
        if (!sleepAvailable && !d->glanceNights.isEmpty()) {
            const GlanceDaily::SleepNight &night =
                d->glanceNights.first();
            QVariantMap synthetic;
            synthetic[QStringLiteral("available")] = true;
            synthetic[QStringLiteral("deep_minutes")] = night.deepMin;
            synthetic[QStringLiteral("light_minutes")] = night.lightMin;
            synthetic[QStringLiteral("rem_minutes")] = night.remMin;
            synthetic[QStringLiteral("awake_minutes")] = night.awakeMin;
            const QVariantList bar =
                GlanceModel::sleepSegments(synthetic);
            if (!bar.isEmpty())
                extra[QStringLiteral("barSegments")] = bar;
        }
        extras[QStringLiteral("sleep")] = extra;
    }
    update(
        QStringLiteral("sleep"),
        QStringLiteral("Sleep"),
        glanceSleepMinutes > 0
            ? QString::asprintf(
                "%dh %dm",
                glanceSleepMinutes / 60,
                glanceSleepMinutes % 60)
            : QStringLiteral("--"),
        QString(),
        sleepLabel,
        QStringLiteral("ios-moon-outline"),
        QStringLiteral("#9C27B0"),
        -1.0,
        QStringLiteral("sleep-phases"),
        route(
            QStringLiteral("sleep"),
            QStringLiteral("sleep-overview")));

    const auto bodyRoute =
        route(
            QStringLiteral("health"),
            QStringLiteral("body-metrics"));
    const auto heartRateHistoryRoute = [route]() {
        QVariantMap value = route(
            QStringLiteral("health"),
            QStringLiteral("heart-rate-history"));
        value[QStringLiteral("metric")] =
            QStringLiteral("hr");
        return value;
    }();
    const auto stepHistoryRoute = [route]() {
        QVariantMap value = route(
            QStringLiteral("health"),
            QStringLiteral("steps-history"));
        value[QStringLiteral("metric")] =
            QStringLiteral("steps");
        return value;
    }();
    const int recentActivitySteps =
        d->healthSummary->recentSteps();
    const int dailyActivitySteps =
        d->healthSummary->dailySteps();
    const QString activityState =
        d->healthSummary->activityState();
    update(
        QStringLiteral("activity"),
        QStringLiteral("Daily Activity"),
        dailyActivitySteps > 0
            ? QString::number(dailyActivitySteps)
            : recentActivitySteps > 0
                ? QString::number(recentActivitySteps)
            : QStringLiteral("--"),
        QStringLiteral("steps"),
        recentActivitySteps > 0
            ? (activityState
                       == QStringLiteral("active")
                   ? QString::number(recentActivitySteps)
                       + QStringLiteral(
                           " steps / 10 min | active")
                   : QString::number(recentActivitySteps)
                       + QStringLiteral(
                           " steps / 10 min"))
            : (d->healthSummary->loading()
                   ? QStringLiteral("Reading...")
                   : (dailyActivitySteps > 0
                       ? QStringLiteral(
                           "Steps today · no recent window")
                       : QStringLiteral(
                           "No step activity today"))),
        QStringLiteral("ios-pulse"),
        QStringLiteral("#00BCD4"),
        dailyActivitySteps / GlanceModel::kStepsGoal,
        QStringLiteral("activity"),
        stepHistoryRoute);
    const int heartRate =
        d->healthSummary->heartRate();
    const bool hrDetailReady =
        detailAvailable(d->glanceHeartRateDetail);
    const QVariantMap hrGlance =
        detailGlance(d->glanceHeartRateDetail);
    {
        QVariantMap extra;
        extra[QStringLiteral("metric")] =
            GlanceModel::heartRatePercentOfMax(heartRate);
        extra[QStringLiteral("maxHeartRate")] =
            GlanceModel::kDefaultMaxHeartRate;
        extra[QStringLiteral("detail")] = d->glanceHeartRateDetail;
        if (hrDetailReady) {
            // The last 12 hours as the glance's small graph.
            for (const char *key :
                 {"sparkline", "sparkMin", "sparkMax"}) {
                const QString name = QLatin1String(key);
                if (hrGlance.contains(name))
                    extra[name] = hrGlance.value(name);
            }
        }
        extras[QStringLiteral("heart-rate")] = extra;
    }
    update(
        QStringLiteral("heart-rate"),
        QStringLiteral("Heart Rate"),
        heartRate > 0
            ? QString::number(heartRate)
            : (hrDetailReady
                   ? hrGlance.value(
                         QStringLiteral("value")).toString()
                   : QStringLiteral("--")),
        QStringLiteral("bpm"),
        heartRate > 0 || hrDetailReady
            ? QStringLiteral(
                "Latest persisted reading")
            : (d->healthSummary->loading()
                   ? QStringLiteral("Reading...")
                   : QStringLiteral("No persisted reading")),
        QStringLiteral("ios-heart-outline"),
        QStringLiteral("#F44336"),
        heartRate > 0
            ? (heartRate - 40.0) / 160.0
            : 0.0,
        QStringLiteral("gauge"),
        heartRateHistoryRoute);
    const bool stepsDetailReady =
        detailAvailable(d->glanceStepsDetail);
    const QVariantMap stepsGlance =
        detailGlance(d->glanceStepsDetail);
    {
        QVariantMap extra;
        extra[QStringLiteral("goal")] = stepsDetailReady
            ? stepsGlance.value(QStringLiteral("goal"))
            : QVariant(GlanceModel::kStepsGoal);
        extra[QStringLiteral("detail")] = d->glanceStepsDetail;
        extras[QStringLiteral("steps")] = extra;
    }
    update(
        QStringLiteral("steps"),
        QStringLiteral("Steps"),
        stepsDetailReady
            ? stepsGlance.value(QStringLiteral("value")).toString()
            : (d->healthSummary->dailySteps() > 0
                   ? QString::number(
                       d->healthSummary->dailySteps())
                   : QStringLiteral("--")),
        QStringLiteral("steps"),
        d->healthSummary->dailySteps() > 0 || stepsDetailReady
            ? QStringLiteral("Today")
            : (d->healthSummary->loading()
                   ? QStringLiteral("Reading...")
                   : QStringLiteral(
                       "No steps today")),
        QStringLiteral("ios-walk"),
        QStringLiteral("#8BC34A"),
        stepsDetailReady
            ? stepsGlance.value(QStringLiteral("progress")).toDouble()
            : d->healthSummary->dailySteps() / GlanceModel::kStepsGoal,
        QStringLiteral("gauge"),
        stepHistoryRoute);
    // Estimated calories burnt today (rest + active) and the day's
    // projected total as the goal; the stored daily figure is the
    // fallback until the estimate exists.
    const bool caloriesDetailReady =
        detailAvailable(d->glanceCaloriesDetail);
    const QVariantMap caloriesGlance =
        detailGlance(d->glanceCaloriesDetail);
    {
        QVariantMap extra;
        extra[QStringLiteral("goal")] = caloriesDetailReady
            ? caloriesGlance.value(QStringLiteral("projected"))
            : QVariant(GlanceModel::kCaloriesGoal);
        extra[QStringLiteral("detail")] = d->glanceCaloriesDetail;
        extras[QStringLiteral("calories")] = extra;
    }
    update(
        QStringLiteral("calories"),
        QStringLiteral("Calories"),
        caloriesDetailReady
            ? caloriesGlance.value(QStringLiteral("value")).toString()
            : (d->bodyMetrics->dailyCalories() > 0
                   ? QString::number(
                       d->bodyMetrics->dailyCalories())
                   : QStringLiteral("--")),
        QStringLiteral("kcal"),
        caloriesDetailReady || d->bodyMetrics->dailyCalories() > 0
            ? QStringLiteral("Today")
            : QStringLiteral("No data"),
        QStringLiteral("ios-flame-outline"),
        QStringLiteral("#FF9800"),
        caloriesDetailReady
            ? caloriesGlance.value(QStringLiteral("progress")).toDouble()
            : d->bodyMetrics->dailyCalories() / GlanceModel::kCaloriesGoal,
        QStringLiteral("gauge"),
        bodyRoute);

    double activityDistanceM = 0.0;
    const QString today =
        QDateTime::currentDateTime()
            .date().toString(Qt::ISODate);
    for (const QVariant &entry : recent) {
        const QVariantMap workout =
            entry.toMap();
        const qint64 startTime =
            workout.value(
                QStringLiteral("start_time")).toLongLong();
        const bool sameDay =
            startTime > 0
            && QDateTime::fromSecsSinceEpoch(
                startTime).date().toString(
                    Qt::ISODate)
                == today;
        if (sameDay)
            activityDistanceM += workout.value(
                QStringLiteral("distance_m"),
                workout.value(
                    QStringLiteral("distance")))
                    .toDouble();
    }
    if (d->workoutManager->active())
        activityDistanceM =
            d->workoutManager->distance();
    update(
        QStringLiteral("distance"),
        QStringLiteral("Distance"),
        activityDistanceM > 0.0
            ? QString::number(
                activityDistanceM / 1000.0,
                'f', 1)
            : QStringLiteral("--"),
        QStringLiteral("km"),
        activityDistanceM > 0.0
            ? QStringLiteral("Today")
            : QStringLiteral("No data"),
        QStringLiteral("ios-navigate-outline"),
        QStringLiteral("#00BCD4"),
        activityDistanceM / 100000.0,
        QStringLiteral("gauge"),
        route(
            QStringLiteral("workouts"),
            QString()));
    extras[QStringLiteral("hrv-status")] = {
        {QStringLiteral("metric"),
         GlanceModel::hrvRatio(
             d->bodyMetrics->hrvRmssd(),
             baselines.value(QStringLiteral("hrv_30d"), 0.0)
                 .toDouble())},
        {QStringLiteral("hasBaseline"),
         baselines.value(QStringLiteral("hrv_30d"), 0.0)
                 .toDouble() > 0.0}};
    update(
        QStringLiteral("hrv-status"),
        QStringLiteral("HRV Status"),
        d->bodyMetrics->hrvRmssd() > 0.0
            ? QString::number(
                qRound(
                    d->bodyMetrics
                        ->hrvRmssd()))
            : QStringLiteral("--"),
        QStringLiteral("ms"),
        d->bodyMetrics->hrvRmssd() > 0.0
            ? QStringLiteral("RMSSD")
            : QStringLiteral("No data"),
        QStringLiteral("ios-pulse-outline"),
        QStringLiteral("#9C27B0"),
        0.0,
        QStringLiteral("gauge"),
        bodyRoute);
    extras[QStringLiteral("stress")] = {
        {QStringLiteral("metric"),
         d->bodyMetrics->stressIndex() > 0
             ? d->bodyMetrics->stressIndex()
             : -1},
        {QStringLiteral("hasBaseline"),
         d->bodyMetrics->stressIndex() > 0}};
    update(
        QStringLiteral("stress"),
        QStringLiteral("Stress"),
        d->bodyMetrics->stressIndex() > 0
            ? QString::number(
                d->bodyMetrics->stressIndex())
            : QStringLiteral("--"),
        QStringLiteral("/ 100"),
        d->bodyMetrics->stressIndex() > 0
            ? QStringLiteral("Current stress")
            : QStringLiteral("No data"),
        QStringLiteral("ios-thermometer-outline"),
        QStringLiteral("#E91E63"),
        d->bodyMetrics->stressIndex() / 100.0,
        QStringLiteral("scale"),
        bodyRoute);
    update(
        QStringLiteral("respiration"),
        QStringLiteral("Respiration"),
        d->bodyMetrics->breathingRate() > 0
            ? QString::number(
                d->bodyMetrics->breathingRate())
            : QStringLiteral("--"),
        QStringLiteral("br/min"),
        d->bodyMetrics->breathingRate() > 0
            ? QStringLiteral("Estimated")
            : QStringLiteral("No data"),
        QStringLiteral("ios-pulse-outline"),
        QStringLiteral("#00BCD4"),
        0.0,
        QStringLiteral("gauge"),
        bodyRoute);
    publishRecord(
        QStringLiteral("recovery-time"),
        QStringLiteral("Recovery Time"),
        d->glanceDetail.recoveryTime,
        QStringLiteral("ios-timer"),
        QStringLiteral("#FF9800"),
        QStringLiteral("status"),
        trendsRoute);
    publishRecord(
        QStringLiteral("endurance"),
        QStringLiteral("Endurance"),
        d->glanceDetail.endurance,
        QStringLiteral("ios-speedometer-outline"),
        QStringLiteral("#9C27B0"),
        QStringLiteral("status"),
        trendsRoute);
    const QVariantMap wellness = d->wellnessCheck->result();
    const bool checkedToday = QDateTime::fromMSecsSinceEpoch(
        wellness.value(QStringLiteral("atMs")).toLongLong()).date()
            == QDate::currentDate();
    update(
        QStringLiteral("wellness"),
        QStringLiteral("Wellness"),
        checkedToday
            ? wellness.value(QStringLiteral("pulse")).toString()
            : QStringLiteral("--"),
        QStringLiteral("bpm"),
        checkedToday
            ? QStringLiteral("%1 bpm").arg(
                wellness.value(QStringLiteral("pulse")).toInt())
            : QStringLiteral("Check now"),
        QStringLiteral("ios-heart-outline"),
        QStringLiteral("#26C6DA"),
        0.0,
        QStringLiteral("status"),
        route(
            QStringLiteral("wellness"),
            QStringLiteral("wellness-check")));
    const int sensorCount = d->sensorsLab->sensors().size();
    update(
        QStringLiteral("sensors-lab"),
        QStringLiteral("Sensors Lab"),
        d->sensorsLab->isRecording()
            ? QString::number(
                d->sensorsLab->sampleCount())
            : (sensorCount > 0
                ? QString::number(sensorCount)
                : QStringLiteral("--")),
        d->sensorsLab->isRecording()
            ? QStringLiteral("samples")
            : QStringLiteral("sensors"),
        d->sensorsLab->isRecording()
            ? QStringLiteral("Recording")
            : (sensorCount > 0
                ? QStringLiteral("%1 sensors").arg(sensorCount)
                : QStringLiteral("Tap to open")),
        QStringLiteral("ios-flask-outline"),
        QStringLiteral("#FF9800"),
        0.0,
        QStringLiteral("status"),
        route(
            QStringLiteral("sensors-lab"),
            QStringLiteral("sensors-lab-detail")));
}

QUrl FitnessRuntime::qmlEntryUrl()
{
    return QUrl(QStringLiteral(
        "qrc:/qml/FitnessView.qml"));
}

QUrl FitnessRuntime::standaloneQmlEntryUrl()
{
    return QUrl(QStringLiteral(
        "qrc:/qml/main.qml"));
}

QUrl FitnessRuntime::glanceCardQmlEntryUrl()
{
    return QUrl(QStringLiteral(
        "qrc:/qml/components/FitnessGlanceCard.qml"));
}

bool FitnessRuntime::registerQmlTypes()
{
    if (fitnessQmlRegistered)
        return true;
    if (!fitnessRuntimePrivate)
        return false;

    qmlRegisterSingletonType<FitnessRuntime>(
        "org.bolide.fitness", 1, 0, "FitnessRuntime",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimeInstance);
        });
    qmlRegisterSingletonType<WorkoutManager>(
        "org.bolide.fitness", 1, 0, "WorkoutManager",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->workoutManager
                    : nullptr);
        });
    qmlRegisterSingletonType<SleepTracker>(
        "org.bolide.fitness", 1, 0, "SleepTracker",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->sleepTracker
                    : nullptr);
        });
    qmlRegisterSingletonType<ReadinessScore>(
        "org.bolide.fitness", 1, 0, "ReadinessScore",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->readinessScore
                    : nullptr);
        });
    qmlRegisterSingletonType<BodyMetrics>(
        "org.bolide.fitness", 1, 0, "BodyMetrics",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->bodyMetrics
                    : nullptr);
        });
    qmlRegisterSingletonType<HealthHistoryManager>(
        "org.bolide.fitness", 1, 0, "HealthHistory",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->healthHistory
                    : nullptr);
        });
    qmlRegisterSingletonType<TrendsManager>(
        "org.bolide.fitness", 1, 0, "TrendsManager",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->trendsManager
                    : nullptr);
        });
    qmlRegisterSingletonType<ExportManager>(
        "org.bolide.fitness", 1, 0, "ExportManager",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->exportManager
                    : nullptr);
        });
    qmlRegisterSingletonType<SensorsLabManager>(
        "org.bolide.fitness", 1, 0, "SensorsLab",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->sensorsLab
                    : nullptr);
        });
    qmlRegisterSingletonType<WellnessCheck>(
        "org.bolide.fitness", 1, 0, "WellnessCheck",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->wellnessCheck
                    : nullptr);
        });
    qmlRegisterSingletonType<MLRegistry>(
        "org.bolide.fitness", 1, 0, "MLRegistry",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->mlRegistry
                    : nullptr);
        });
    qmlRegisterSingletonType<GadgetbridgeSync>(
        "org.bolide.fitness", 1, 0, "GadgetbridgeSync",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->gadgetbridgeSync
                    : nullptr);
        });
    qmlRegisterSingletonType<LegacyMigrationManager>(
        "org.bolide.fitness", 1, 0, "LegacyMigration",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->legacyMigration
                    : nullptr);
        });
    qmlRegisterSingletonType<ScreenRegistry>(
        "org.bolide.fitness", 1, 0, "ScreenRegistry",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->screenRegistry
                    : nullptr);
        });
    qmlRegisterSingletonType<GlanceProvider>(
        "org.bolide.fitness", 1, 0, "GlanceProvider",
        [](QQmlEngine *, QJSEngine *) -> QObject * {
            return qmlSingletonObject(
                fitnessRuntimePrivate
                    ? fitnessRuntimePrivate->glanceProvider
                    : nullptr);
        });
    qmlRegisterSingletonType(
        QUrl(QStringLiteral(
            "qrc:/qml/FitnessUiScale.qml")),
        "org.bolide.fitnessui", 1, 0, "UiScale");
    fitnessQmlRegistered = true;
    return true;
}

void FitnessRuntime::attachWindow(QQuickWindow *window)
{
    Q_D(FitnessRuntime);
    if (!d->initialized || !window)
        return;
    if (d->window) {
        disconnect(
            d->window, nullptr, this, nullptr);
    }
    d->window = window;
    connect(
        window, &QQuickWindow::frameSwapped,
        this, &FitnessRuntime::firstFramePresented);
    connect(
        window, &QQuickWindow::visibilityChanged,
        this, &FitnessRuntime::updateDisplayVisibility);
    if (QGuiApplication *application =
            qobject_cast<QGuiApplication*>(
                QCoreApplication::instance())) {
        connect(
            application,
            &QGuiApplication::applicationStateChanged,
            this,
            &FitnessRuntime::updateDisplayVisibility);
    }
    updateDisplayVisibility();
}

void FitnessRuntime::setDisplayVisible(bool visible)
{
    Q_D(FitnessRuntime);
    if (!d->initialized)
        return;
    d->displayRequested = visible;
    updateDisplayVisibility();
}

void FitnessRuntime::requestGlance(
    const QString &pageId)
{
    Q_D(FitnessRuntime);
    if (pageId == QStringLiteral("workouts")
            || !d->screenRegistry->screen(pageId)
                .isEmpty()) {
        emit glanceRequested(pageId);
        return;
    }
    qWarning().noquote()
        << "FitnessRuntime: unknown glance pageId"
        << pageId;
}

void FitnessRuntime::refreshGlances()
{
    Q_D(FitnessRuntime);
    if (!d->initialized)
        return;
    d->glanceRefreshRequested = true;
    d->glanceProfileDirty = true;
    d->glanceNightsDirty = true;
    d->healthSummary->refresh();
    requestGlanceAggregates(d, false);
    publishGlanceModels();
}

void FitnessRuntime::firstFramePresented()
{
    Q_D(FitnessRuntime);
    if (!d->initialized
            || !d->effectiveDisplayVisible
            || d->firstFrameSeen)
        return;
    d->firstFrameSeen = true;
    d->trace.mark(QStringLiteral("first_frame"));
    emit firstFrameShown();
    if (environmentFlag(
            "BOLIDE_FITNESS_STARTUP_EXIT_AFTER_FIRST_FRAME")) {
        QTimer::singleShot(
            0, QCoreApplication::instance(),
            &QCoreApplication::quit);
        return;
    }
    if (!d->options.serialStartup) {
        d->deferredTimer->start();
        QTimer::singleShot(
            15000, this,
            [this]() {
                initializeDeferredAudit();
            });
    }
}

bool FitnessRuntime::workoutActive() const
{
    Q_D(const FitnessRuntime);
    return d->workoutManager->active();
}

WorkoutManager *FitnessRuntime::workoutManager() const
{
    Q_D(const FitnessRuntime);
    return d->workoutManager;
}

void FitnessRuntime::runDeferredTask()
{
    Q_D(FitnessRuntime);
    if (d->deferredTaskIndex >= d->deferredTasks.size()) {
        d->deferredTimer->stop();
        d->trace.mark(
            QStringLiteral("deferred_complete"));
        emit deferredInitializationComplete();
        if (environmentFlag(
                "BOLIDE_FITNESS_STARTUP_EXIT_AFTER_DEFERRED")) {
            QTimer::singleShot(
                0, QCoreApplication::instance(),
                &QCoreApplication::quit);
        }
        return;
    }
    const FitnessRuntimePrivate::DeferredTask &task =
        d->deferredTasks.at(d->deferredTaskIndex++);
    task.run();
    d->trace.mark(
        QStringLiteral("deferred_") + task.name);
}

void FitnessRuntime::initializeDeferredAudit()
{
    Q_D(FitnessRuntime);
    if (!d->initialized
            || d->options.serialStartup)
        return;
    if (!d->gadgetbridgeInitializationAttempted) {
        d->gadgetbridgeInitializationAttempted = true;
        if (d->idleGadgetbridgeInitialization) {
            d->idleGadgetbridgeInitialization();
            d->idleGadgetbridgeInitialization = nullptr;
            d->trace.mark(
                QStringLiteral("idle_gadgetbridge"));
        }
    }
    d->legacyMigration->auditSource();
    d->trace.mark(
        QStringLiteral("idle_legacy_audit"));
}

void FitnessRuntime::updateDisplayVisibility()
{
    Q_D(FitnessRuntime);
    bool visible = d->displayRequested && d->window;
    if (d->window)
        visible = visible
            && d->window->isVisible()
            && d->window->visibility() != QWindow::Hidden;
    if (QGuiApplication *application =
            qobject_cast<QGuiApplication*>(
                QCoreApplication::instance()))
        visible = visible
            && application->applicationState()
                == Qt::ApplicationActive;
    if (visible == d->effectiveDisplayVisible)
        return;
    d->effectiveDisplayVisible = visible;
    d->workoutManager->setDisplayVisible(visible);
    d->sensorsLab->setDisplayVisible(visible);
    d->wellnessCheck->setDisplayVisible(visible);
    d->trendsManager->setDisplayVisible(visible);
    emit displayVisibleChanged(visible);
}

} // namespace BolideFitness
