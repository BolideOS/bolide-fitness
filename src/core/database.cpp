/*
 * Copyright (C) 2026 BolideOS Contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 */

#include "database.h"
#include <QDebug>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <sqlite3.h>

// ─── SQL Schema ─────────────────────────────────────────────────────────────

static const char *SCHEMA_SQL = R"SQL(
CREATE TABLE IF NOT EXISTS workouts (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    type TEXT NOT NULL,
    start_time INTEGER NOT NULL,
    end_time INTEGER,
    duration_seconds INTEGER,
    distance_m REAL DEFAULT 0,
    elevation_gain_m REAL DEFAULT 0,
    calories INTEGER DEFAULT 0,
    avg_hr INTEGER DEFAULT 0,
    max_hr INTEGER DEFAULT 0,
    avg_pace REAL DEFAULT 0,
    profile_id TEXT,
    metadata TEXT
);

CREATE TABLE IF NOT EXISTS workout_samples (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    workout_id INTEGER NOT NULL,
    sensor TEXT NOT NULL,
    timestamp INTEGER NOT NULL,
    value REAL,
    FOREIGN KEY (workout_id) REFERENCES workouts(id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS workout_metrics (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    workout_id INTEGER NOT NULL,
    metric_id TEXT NOT NULL,
    value REAL,
    metadata TEXT,
    FOREIGN KEY (workout_id) REFERENCES workouts(id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS daily_metrics (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    date TEXT NOT NULL,
    metric_id TEXT NOT NULL,
    value REAL,
    metadata TEXT,
    UNIQUE(date, metric_id)
);

CREATE TABLE IF NOT EXISTS gps_tracks (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    workout_id INTEGER NOT NULL,
    timestamp INTEGER NOT NULL,
    latitude REAL NOT NULL,
    longitude REAL NOT NULL,
    altitude REAL,
    speed REAL,
    bearing REAL,
    accuracy REAL,
    FOREIGN KEY (workout_id) REFERENCES workouts(id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS sleep_sessions (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    start_time INTEGER NOT NULL,
    end_time INTEGER NOT NULL,
    duration_minutes INTEGER,
    quality_score REAL,
    deep_minutes INTEGER,
    light_minutes INTEGER,
    rem_minutes INTEGER,
    awake_minutes INTEGER,
    metadata TEXT
);

CREATE TABLE IF NOT EXISTS user_profile (
    key TEXT PRIMARY KEY,
    value TEXT
);

CREATE INDEX IF NOT EXISTS idx_workout_samples_workout
    ON workout_samples(workout_id, sensor);
CREATE INDEX IF NOT EXISTS idx_workout_samples_time
    ON workout_samples(timestamp);
CREATE INDEX IF NOT EXISTS idx_workout_metrics_workout
    ON workout_metrics(workout_id, metric_id);
CREATE INDEX IF NOT EXISTS idx_daily_metrics_date
    ON daily_metrics(date, metric_id);
CREATE INDEX IF NOT EXISTS idx_gps_tracks_workout
    ON gps_tracks(workout_id);
CREATE INDEX IF NOT EXISTS idx_sleep_sessions_time
    ON sleep_sessions(start_time);
)SQL";

// ─── Helper macros ──────────────────────────────────────────────────────────

#define CHECK_DB if (!m_db) { emit databaseError("Database not open"); return false; }
#define CHECK_DB_VAL(val) if (!m_db) { emit databaseError("Database not open"); return val; }

namespace {

bool tableExists(sqlite3 *database, const QString &table)
{
    sqlite3_stmt *stmt = nullptr;
    if (sqlite3_prepare_v2(
            database,
            "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?",
            -1, &stmt, nullptr) != SQLITE_OK)
        return false;
    const QByteArray name = table.toUtf8();
    sqlite3_bind_text(stmt, 1, name.constData(), -1, SQLITE_TRANSIENT);
    const bool exists = sqlite3_step(stmt) == SQLITE_ROW;
    sqlite3_finalize(stmt);
    return exists;
}

QString canonicalHash(const QVariantMap &payload)
{
    const QByteArray json = QJsonDocument(
        QJsonObject::fromVariantMap(payload))
            .toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(
        json, QCryptographicHash::Sha256).toHex());
}

QVariantMap migrationRow(const QString &kind,
                         const QString &sourceId,
                         const QVariantMap &payload)
{
    QVariantMap row;
    row[QStringLiteral("kind")] = kind;
    row[QStringLiteral("source_id")] = sourceId;
    row[QStringLiteral("source_hash")] = canonicalHash(payload);
    row[QStringLiteral("payload")] = payload;
    return row;
}

} // namespace

// ─── Database implementation ────────────────────────────────────────────────

Database::Database(QObject *parent)
    : QObject(parent)
    , m_db(nullptr)
{
}

Database::~Database()
{
    close();
}

bool Database::openLegacySource(const QString &dataDirectory)
{
    const QDir root(dataDirectory);
    const QString canonical = root.filePath(QStringLiteral("fitness.db"));
    const QFileInfo canonicalInfo(canonical);
    if (canonicalInfo.exists() || canonicalInfo.isSymLink())
        return open(canonical);

    // Older launchers appended the app name to an app-specific data path.
    const QString nested = root.filePath(QStringLiteral("bolide-fitness/fitness.db"));
    return open(QFileInfo(nested).isFile() ? nested : canonical);
}

bool Database::open(const QString &path)
{
    if (m_db) close();

    QFileInfo fi(path);
    if (!fi.isFile()) {
        emit databaseError(
            QStringLiteral("Legacy fitness database is missing: ")
            + path);
        return false;
    }

    m_path = path;
    const QByteArray uri =
        QByteArray("file:") + path.toUtf8()
        + QByteArray("?mode=ro");
    int rc = sqlite3_open_v2(
        uri.constData(), &m_db,
        SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, nullptr);
    if (rc != SQLITE_OK) {
        emit databaseError(QString::fromUtf8(sqlite3_errmsg(m_db)));
        sqlite3_close(m_db);
        m_db = nullptr;
        return false;
    }

    sqlite3_busy_timeout(m_db, 1000);
    execSQL("PRAGMA query_only=ON");
    qDebug() << "Legacy database opened read-only:" << path;
    return true;
}

void Database::close()
{
    if (m_db) {
        sqlite3_close(m_db);
        m_db = nullptr;
    }
}

bool Database::isOpen() const
{
    return m_db != nullptr;
}

bool Database::rejectWrite(const QString &operation)
{
    emit databaseError(
        operation
        + QStringLiteral(
            " refused: fitness.db is a read-only legacy migration source"));
    return false;
}

QString Database::legacySourceSha256() const
{
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return QString();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    while (!file.atEnd())
        hash.addData(file.read(1024 * 1024));
    return QString::fromLatin1(hash.result().toHex());
}

int Database::legacyMigrationRowCount(const QString &kind)
{
    CHECK_DB_VAL(0);
    QString table;
    if (kind == QLatin1String("workout"))
        table = QStringLiteral("workouts");
    else if (kind == QLatin1String("sleep_session"))
        table = QStringLiteral("sleep_sessions");
    else if (kind == QLatin1String("daily_metric"))
        table = QStringLiteral("daily_metrics");
    else if (kind == QLatin1String("user_profile"))
        table = QStringLiteral("user_profile");
    else if (kind == QLatin1String("sync_import"))
        table = QStringLiteral("workout_import_queue");
    else
        return 0;
    if (!tableExists(m_db, table))
        return 0;

    sqlite3_stmt *stmt = nullptr;
    const QByteArray sql =
        QByteArray("SELECT COUNT(*) FROM ")
        + table.toUtf8();
    if (sqlite3_prepare_v2(
            m_db, sql.constData(), -1, &stmt, nullptr) != SQLITE_OK)
        return 0;
    const int count = sqlite3_step(stmt) == SQLITE_ROW
        ? sqlite3_column_int(stmt, 0)
        : 0;
    sqlite3_finalize(stmt);
    return count;
}

QVariantList Database::legacyMigrationRows(
    const QString &kind, int offset, int limit)
{
    QVariantList rows;
    CHECK_DB_VAL(rows);
    limit = qBound(1, limit, 500);
    offset = qMax(0, offset);

    if (kind == QLatin1String("workout")
            && tableExists(m_db, QStringLiteral("workouts"))) {
        sqlite3_stmt *stmt = prepare(
            "SELECT id,type,start_time,end_time,duration_seconds,distance_m,"
            "elevation_gain_m,calories,avg_hr,max_hr,avg_pace,profile_id,"
            "metadata FROM workouts ORDER BY id LIMIT ? OFFSET ?");
        if (!stmt)
            return rows;
        sqlite3_bind_int(stmt, 1, limit);
        sqlite3_bind_int(stmt, 2, offset);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const qint64 workoutId = sqlite3_column_int64(stmt, 0);
            QVariantMap payload;
            payload[QStringLiteral("id")] = workoutId;
            payload[QStringLiteral("type")] = QString::fromUtf8(
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
            payload[QStringLiteral("start_time")] =
                static_cast<qint64>(sqlite3_column_int64(stmt, 2));
            payload[QStringLiteral("end_time")] =
                static_cast<qint64>(sqlite3_column_int64(stmt, 3));
            payload[QStringLiteral("duration_seconds")] =
                sqlite3_column_int(stmt, 4);
            payload[QStringLiteral("distance_m")] =
                sqlite3_column_double(stmt, 5);
            payload[QStringLiteral("elevation_gain_m")] =
                sqlite3_column_double(stmt, 6);
            payload[QStringLiteral("calories")] =
                sqlite3_column_int(stmt, 7);
            payload[QStringLiteral("avg_hr")] =
                sqlite3_column_int(stmt, 8);
            payload[QStringLiteral("max_hr")] =
                sqlite3_column_int(stmt, 9);
            payload[QStringLiteral("avg_pace")] =
                sqlite3_column_double(stmt, 10);
            payload[QStringLiteral("profile_id")] = QString::fromUtf8(
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 11)));
            if (sqlite3_column_type(stmt, 12) != SQLITE_NULL) {
                const QJsonDocument metadata = QJsonDocument::fromJson(
                    QByteArray(reinterpret_cast<const char*>(
                        sqlite3_column_text(stmt, 12))));
                if (metadata.isObject())
                    payload[QStringLiteral("metadata")] =
                        metadata.object().toVariantMap();
            }

            QVariantList samples;
            if (tableExists(m_db, QStringLiteral("workout_samples"))) {
                sqlite3_stmt *sampleStmt = prepare(
                    "SELECT sensor,timestamp,value FROM workout_samples "
                    "WHERE workout_id=? ORDER BY timestamp,id");
                if (sampleStmt) {
                    sqlite3_bind_int64(sampleStmt, 1, workoutId);
                    while (sqlite3_step(sampleStmt) == SQLITE_ROW) {
                        QVariantMap sample;
                        sample[QStringLiteral("sensor")] = QString::fromUtf8(
                            reinterpret_cast<const char*>(
                                sqlite3_column_text(sampleStmt, 0)));
                        sample[QStringLiteral("timestamp")] =
                            static_cast<qint64>(
                                sqlite3_column_int64(sampleStmt, 1));
                        sample[QStringLiteral("value")] =
                            sqlite3_column_double(sampleStmt, 2);
                        samples.append(sample);
                    }
                    finalize(sampleStmt);
                }
            }
            payload[QStringLiteral("samples")] = samples;

            QVariantList gps;
            if (tableExists(m_db, QStringLiteral("gps_tracks"))) {
                sqlite3_stmt *gpsStmt = prepare(
                    "SELECT timestamp,latitude,longitude,altitude,speed,"
                    "bearing,accuracy FROM gps_tracks WHERE workout_id=? "
                    "ORDER BY timestamp,id");
                if (gpsStmt) {
                    sqlite3_bind_int64(gpsStmt, 1, workoutId);
                    while (sqlite3_step(gpsStmt) == SQLITE_ROW) {
                        QVariantMap point;
                        point[QStringLiteral("timestamp")] =
                            static_cast<qint64>(
                                sqlite3_column_int64(gpsStmt, 0));
                        point[QStringLiteral("latitude")] =
                            sqlite3_column_double(gpsStmt, 1);
                        point[QStringLiteral("longitude")] =
                            sqlite3_column_double(gpsStmt, 2);
                        point[QStringLiteral("altitude")] =
                            sqlite3_column_double(gpsStmt, 3);
                        point[QStringLiteral("speed")] =
                            sqlite3_column_double(gpsStmt, 4);
                        point[QStringLiteral("bearing")] =
                            sqlite3_column_double(gpsStmt, 5);
                        point[QStringLiteral("accuracy")] =
                            sqlite3_column_double(gpsStmt, 6);
                        gps.append(point);
                    }
                    finalize(gpsStmt);
                }
            }
            payload[QStringLiteral("gps")] = gps;

            QVariantList metrics;
            if (tableExists(m_db, QStringLiteral("workout_metrics"))) {
                sqlite3_stmt *metricStmt = prepare(
                    "SELECT metric_id,value,metadata FROM workout_metrics "
                    "WHERE workout_id=? ORDER BY metric_id");
                if (metricStmt) {
                    sqlite3_bind_int64(metricStmt, 1, workoutId);
                    while (sqlite3_step(metricStmt) == SQLITE_ROW) {
                        QVariantMap metric;
                        metric[QStringLiteral("metric_id")] =
                            QString::fromUtf8(reinterpret_cast<const char*>(
                                sqlite3_column_text(metricStmt, 0)));
                        metric[QStringLiteral("value")] =
                            sqlite3_column_double(metricStmt, 1);
                        if (sqlite3_column_type(metricStmt, 2)
                                != SQLITE_NULL) {
                            const QJsonDocument metadata =
                                QJsonDocument::fromJson(
                                    QByteArray(
                                        reinterpret_cast<const char*>(
                                            sqlite3_column_text(
                                                metricStmt, 2))));
                            if (metadata.isObject())
                                metric[QStringLiteral("metadata")] =
                                    metadata.object().toVariantMap();
                        }
                        metrics.append(metric);
                    }
                    finalize(metricStmt);
                }
            }
            payload[QStringLiteral("metrics")] = metrics;
            rows.append(migrationRow(
                QStringLiteral("workout"),
                QStringLiteral("fitness-db:workout:%1").arg(workoutId),
                payload));
        }
        finalize(stmt);
        return rows;
    }

    if (kind == QLatin1String("sleep_session")
            && tableExists(m_db, QStringLiteral("sleep_sessions"))) {
        sqlite3_stmt *stmt = prepare(
            "SELECT id,start_time,end_time,duration_minutes,quality_score,"
            "deep_minutes,light_minutes,rem_minutes,awake_minutes,metadata "
            "FROM sleep_sessions ORDER BY id LIMIT ? OFFSET ?");
        if (!stmt)
            return rows;
        sqlite3_bind_int(stmt, 1, limit);
        sqlite3_bind_int(stmt, 2, offset);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            QVariantMap payload;
            const qint64 id = sqlite3_column_int64(stmt, 0);
            payload[QStringLiteral("id")] = id;
            payload[QStringLiteral("start_time")] =
                static_cast<qint64>(sqlite3_column_int64(stmt, 1));
            payload[QStringLiteral("end_time")] =
                static_cast<qint64>(sqlite3_column_int64(stmt, 2));
            payload[QStringLiteral("duration_minutes")] =
                sqlite3_column_int(stmt, 3);
            payload[QStringLiteral("quality_score")] =
                sqlite3_column_double(stmt, 4);
            payload[QStringLiteral("deep_minutes")] =
                sqlite3_column_int(stmt, 5);
            payload[QStringLiteral("light_minutes")] =
                sqlite3_column_int(stmt, 6);
            payload[QStringLiteral("rem_minutes")] =
                sqlite3_column_int(stmt, 7);
            payload[QStringLiteral("awake_minutes")] =
                sqlite3_column_int(stmt, 8);
            if (sqlite3_column_type(stmt, 9) != SQLITE_NULL) {
                const QJsonDocument metadata =
                    QJsonDocument::fromJson(
                        QByteArray(reinterpret_cast<const char*>(
                            sqlite3_column_text(stmt, 9))));
                if (metadata.isObject())
                    payload[QStringLiteral("metadata")] =
                        metadata.object().toVariantMap();
            }
            rows.append(migrationRow(
                QStringLiteral("sleep_session"),
                QStringLiteral("fitness-db:sleep:%1").arg(id),
                payload));
        }
        finalize(stmt);
        return rows;
    }

    if (kind == QLatin1String("daily_metric")
            && tableExists(m_db, QStringLiteral("daily_metrics"))) {
        sqlite3_stmt *stmt = prepare(
            "SELECT id,date,metric_id,value,metadata FROM daily_metrics "
            "ORDER BY date,metric_id LIMIT ? OFFSET ?");
        if (!stmt)
            return rows;
        sqlite3_bind_int(stmt, 1, limit);
        sqlite3_bind_int(stmt, 2, offset);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            QVariantMap payload;
            payload[QStringLiteral("id")] =
                static_cast<qint64>(sqlite3_column_int64(stmt, 0));
            payload[QStringLiteral("date")] = QString::fromUtf8(
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
            payload[QStringLiteral("metric_id")] = QString::fromUtf8(
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2)));
            payload[QStringLiteral("value")] =
                sqlite3_column_double(stmt, 3);
            if (sqlite3_column_type(stmt, 4) != SQLITE_NULL) {
                const QJsonDocument metadata =
                    QJsonDocument::fromJson(
                        QByteArray(reinterpret_cast<const char*>(
                            sqlite3_column_text(stmt, 4))));
                if (metadata.isObject())
                    payload[QStringLiteral("metadata")] =
                        metadata.object().toVariantMap();
            }
            rows.append(migrationRow(
                QStringLiteral("daily_metric"),
                QStringLiteral("fitness-db:daily:%1:%2")
                    .arg(payload.value(QStringLiteral("date")).toString(),
                         payload.value(QStringLiteral("metric_id")).toString()),
                payload));
        }
        finalize(stmt);
        return rows;
    }

    if (kind == QLatin1String("user_profile")
            && tableExists(m_db, QStringLiteral("user_profile"))) {
        sqlite3_stmt *stmt = prepare(
            "SELECT key,value FROM user_profile "
            "ORDER BY key LIMIT ? OFFSET ?");
        if (!stmt)
            return rows;
        sqlite3_bind_int(stmt, 1, limit);
        sqlite3_bind_int(stmt, 2, offset);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            QVariantMap payload;
            const QString key = QString::fromUtf8(
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
            payload[QStringLiteral("key")] = key;
            payload[QStringLiteral("value")] = QString::fromUtf8(
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
            rows.append(migrationRow(
                QStringLiteral("user_profile"),
                QStringLiteral("fitness-db:profile:") + key,
                payload));
        }
        finalize(stmt);
        return rows;
    }

    if (kind == QLatin1String("sync_import")
            && tableExists(m_db,
                           QStringLiteral("workout_import_queue"))) {
        sqlite3_stmt *stmt = prepare(
            "SELECT id,idempotency_key,payload_json,status,created_at,"
            "attempts,last_attempt_at,last_error FROM workout_import_queue "
            "ORDER BY id LIMIT ? OFFSET ?");
        if (!stmt)
            return rows;
        sqlite3_bind_int(stmt, 1, limit);
        sqlite3_bind_int(stmt, 2, offset);
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            QVariantMap payload;
            const qint64 id = sqlite3_column_int64(stmt, 0);
            payload[QStringLiteral("id")] = id;
            payload[QStringLiteral("idempotency_key")] = QString::fromUtf8(
                reinterpret_cast<const char*>(
                    sqlite3_column_text(stmt, 1)));
            payload[QStringLiteral("payload_json")] = QString::fromUtf8(
                reinterpret_cast<const char*>(
                    sqlite3_column_text(stmt, 2)));
            payload[QStringLiteral("status")] = QString::fromUtf8(
                reinterpret_cast<const char*>(
                    sqlite3_column_text(stmt, 3)));
            payload[QStringLiteral("created_at")] =
                static_cast<qint64>(sqlite3_column_int64(stmt, 4));
            payload[QStringLiteral("attempts")] =
                sqlite3_column_int(stmt, 5);
            if (sqlite3_column_type(stmt, 6) != SQLITE_NULL)
                payload[QStringLiteral("last_attempt_at")] =
                    static_cast<qint64>(sqlite3_column_int64(stmt, 6));
            if (sqlite3_column_type(stmt, 7) != SQLITE_NULL)
                payload[QStringLiteral("last_error")] = QString::fromUtf8(
                    reinterpret_cast<const char*>(
                        sqlite3_column_text(stmt, 7)));
            rows.append(migrationRow(
                QStringLiteral("sync_import"),
                QStringLiteral("fitness-db:sync-import:%1").arg(id),
                payload));
        }
        finalize(stmt);
    }
    return rows;
}

QVariantMap Database::legacyMigrationAudit()
{
    QVariantMap audit;
    audit[QStringLiteral("reader_version")] = 1;
    audit[QStringLiteral("source_path")] = m_path;
    audit[QStringLiteral("read_only")] = true;
    const QString hashBefore = legacySourceSha256();
    audit[QStringLiteral("source_sha256_before")] = hashBefore;
    auto sourceFiles = [this]() {
        QVariantMap files;
        QCryptographicHash aggregate(QCryptographicHash::Sha256);
        const QStringList suffixes = {
            QString(),
            QStringLiteral("-wal"),
            QStringLiteral("-journal"),
            QStringLiteral("-shm")
        };
        for (const QString &suffix : suffixes) {
            QFile file(m_path + suffix);
            if (!file.exists() || !file.open(QIODevice::ReadOnly))
                continue;
            QCryptographicHash fileHash(QCryptographicHash::Sha256);
            while (!file.atEnd()) {
                const QByteArray chunk = file.read(1024 * 1024);
                fileHash.addData(chunk);
                aggregate.addData(chunk);
            }
            QVariantMap metadata;
            metadata[QStringLiteral("sha256")] =
                QString::fromLatin1(fileHash.result().toHex());
            metadata[QStringLiteral("size")] = QFileInfo(file).size();
            files[suffix.isEmpty()
                ? QStringLiteral("database")
                : suffix.mid(1)] = metadata;
        }
        QVariantMap result;
        result[QStringLiteral("files")] = files;
        result[QStringLiteral("aggregate_sha256")] =
            QString::fromLatin1(aggregate.result().toHex());
        return result;
    };
    audit[QStringLiteral("source_files_before")] = sourceFiles();

    QCryptographicHash schemaHash(QCryptographicHash::Sha256);
    QVariantList schemaObjects;
    CHECK_DB_VAL(audit);
    sqlite3_stmt *stmt = prepare(
        "SELECT type,name,sql FROM sqlite_master "
        "WHERE sql IS NOT NULL ORDER BY type,name");
    if (stmt) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            QVariantMap object;
            object[QStringLiteral("type")] = QString::fromUtf8(
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
            object[QStringLiteral("name")] = QString::fromUtf8(
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
            object[QStringLiteral("sql")] = QString::fromUtf8(
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2)));
            const QByteArray encoded =
                QJsonDocument(QJsonObject::fromVariantMap(object))
                    .toJson(QJsonDocument::Compact);
            schemaHash.addData(encoded);
            schemaHash.addData("\n", 1);
            schemaObjects.append(object);
        }
        finalize(stmt);
    }
    audit[QStringLiteral("schema_sha256")] =
        QString::fromLatin1(schemaHash.result().toHex());
    audit[QStringLiteral("expected_schema_sha256")] =
        QString::fromLatin1(QCryptographicHash::hash(
            QByteArray(SCHEMA_SQL), QCryptographicHash::Sha256).toHex());

    sqlite3_stmt *versionStmt = prepare("PRAGMA user_version");
    if (versionStmt) {
        audit[QStringLiteral("database_user_version")] =
            sqlite3_step(versionStmt) == SQLITE_ROW
                ? sqlite3_column_int(versionStmt, 0)
                : 0;
        finalize(versionStmt);
    }

    const QStringList kinds = {
        QStringLiteral("workout"),
        QStringLiteral("sleep_session"),
        QStringLiteral("daily_metric"),
        QStringLiteral("user_profile"),
        QStringLiteral("sync_import")
    };
    QVariantMap counts;
    QVariantMap checksums;
    qint64 totalRows = 0;
    bool rowsComplete = true;
    for (const QString &kind : kinds) {
        const int count = legacyMigrationRowCount(kind);
        counts[kind] = count;
        totalRows += count;
        QCryptographicHash kindHash(QCryptographicHash::Sha256);
        int offset = 0;
        while (offset < count) {
            const QVariantList batch =
                legacyMigrationRows(kind, offset, 200);
            if (batch.isEmpty()) {
                rowsComplete = false;
                break;
            }
            for (const QVariant &value : batch) {
                const QVariantMap row = value.toMap();
                kindHash.addData(
                    row.value(QStringLiteral("source_id"))
                        .toString().toUtf8());
                kindHash.addData("\0", 1);
                kindHash.addData(
                    row.value(QStringLiteral("source_hash"))
                        .toString().toUtf8());
                kindHash.addData("\n", 1);
            }
            offset += batch.size();
        }
        checksums[kind] =
            QString::fromLatin1(kindHash.result().toHex());
    }
    audit[QStringLiteral("row_counts")] = counts;
    audit[QStringLiteral("row_checksums")] = checksums;
    audit[QStringLiteral("total_rows")] = totalRows;
    audit[QStringLiteral("rows_complete")] = rowsComplete;

    QVariantList missing;
    const QStringList expectedTables = {
        QStringLiteral("workouts"),
        QStringLiteral("workout_samples"),
        QStringLiteral("workout_metrics"),
        QStringLiteral("daily_metrics"),
        QStringLiteral("gps_tracks"),
        QStringLiteral("sleep_sessions"),
        QStringLiteral("user_profile")
    };
    for (const QString &table : expectedTables) {
        if (!tableExists(m_db, table))
            missing.append(table);
    }
    audit[QStringLiteral("missing_expected_tables")] = missing;
    const QString hashAfter = legacySourceSha256();
    audit[QStringLiteral("source_sha256_after")] = hashAfter;
    audit[QStringLiteral("source_files_after")] = sourceFiles();
    audit[QStringLiteral("source_stable")] =
        !hashBefore.isEmpty() && hashBefore == hashAfter
        && audit.value(QStringLiteral("source_files_before"))
            == audit.value(QStringLiteral("source_files_after"));
    audit[QStringLiteral("schema_objects")] = schemaObjects;
    return audit;
}

// ─── Workout CRUD ───────────────────────────────────────────────────────────

qint64 Database::createWorkout(const QString &type, qint64 startTimeEpoch,
                                const QString &profileId)
{
    Q_UNUSED(type);
    Q_UNUSED(startTimeEpoch);
    Q_UNUSED(profileId);
    rejectWrite(QStringLiteral("createWorkout"));
    return -1;
}

bool Database::finishWorkout(qint64 workoutId, qint64 endTimeEpoch,
                              int durationSeconds, double distanceM,
                              double elevationGainM, int calories,
                              int avgHR, int maxHR, double avgPace)
{
    Q_UNUSED(workoutId);
    Q_UNUSED(endTimeEpoch);
    Q_UNUSED(durationSeconds);
    Q_UNUSED(distanceM);
    Q_UNUSED(elevationGainM);
    Q_UNUSED(calories);
    Q_UNUSED(avgHR);
    Q_UNUSED(maxHR);
    Q_UNUSED(avgPace);
    return rejectWrite(QStringLiteral("finishWorkout"));
}

QVariantMap Database::getWorkout(qint64 workoutId)
{
    CHECK_DB_VAL(QVariantMap());
    sqlite3_stmt *stmt = prepare(
        "SELECT id, type, start_time, end_time, duration_seconds, distance_m, "
        "elevation_gain_m, calories, avg_hr, max_hr, avg_pace, profile_id, metadata "
        "FROM workouts WHERE id=?");
    if (!stmt) return QVariantMap();

    sqlite3_bind_int64(stmt, 1, workoutId);

    QVariantMap result;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        result[QStringLiteral("id")] = static_cast<qint64>(sqlite3_column_int64(stmt, 0));
        result[QStringLiteral("legacy_source_id")] =
            QStringLiteral("fitness-db:workout:%1")
                .arg(result.value(QStringLiteral("id")).toLongLong());
        result[QStringLiteral("type")] = QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
        result[QStringLiteral("start_time")] = static_cast<qint64>(sqlite3_column_int64(stmt, 2));
        result[QStringLiteral("end_time")] = static_cast<qint64>(sqlite3_column_int64(stmt, 3));
        result[QStringLiteral("duration_seconds")] = sqlite3_column_int(stmt, 4);
        result[QStringLiteral("distance_m")] = sqlite3_column_double(stmt, 5);
        result[QStringLiteral("elevation_gain_m")] = sqlite3_column_double(stmt, 6);
        result[QStringLiteral("calories")] = sqlite3_column_int(stmt, 7);
        result[QStringLiteral("avg_hr")] = sqlite3_column_int(stmt, 8);
        result[QStringLiteral("max_hr")] = sqlite3_column_int(stmt, 9);
        result[QStringLiteral("avg_pace")] = sqlite3_column_double(stmt, 10);
        result[QStringLiteral("profile_id")] = QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 11)));
        if (sqlite3_column_type(stmt, 12) != SQLITE_NULL) {
            const QJsonDocument metadata = QJsonDocument::fromJson(
                QByteArray(reinterpret_cast<const char*>(
                    sqlite3_column_text(stmt, 12))));
            if (metadata.isObject())
                result[QStringLiteral("metadata")] =
                    metadata.object().toVariantMap();
        }
        result[QStringLiteral("source")] =
            QStringLiteral("fitness_legacy_cache");
        result[QStringLiteral("authoritative")] = false;
        result[QStringLiteral("startTime")] =
            result.value(QStringLiteral("start_time"));
        result[QStringLiteral("endTime")] =
            result.value(QStringLiteral("end_time"));
        result[QStringLiteral("duration")] =
            result.value(QStringLiteral("duration_seconds"));
        result[QStringLiteral("distance")] =
            result.value(QStringLiteral("distance_m"));
        result[QStringLiteral("elevationGain")] =
            result.value(QStringLiteral("elevation_gain_m"));
        result[QStringLiteral("avgHR")] =
            result.value(QStringLiteral("avg_hr"));
        result[QStringLiteral("maxHR")] =
            result.value(QStringLiteral("max_hr"));
        result[QStringLiteral("avgPace")] =
            result.value(QStringLiteral("avg_pace"));
    }
    finalize(stmt);
    return result;
}

QVariantList Database::recentWorkouts(int limit)
{
    CHECK_DB_VAL(QVariantList());

    sqlite3_stmt *stmt = prepare(
        "SELECT id, type, start_time, end_time, duration_seconds, distance_m, "
        "elevation_gain_m, calories, avg_hr, max_hr, avg_pace, profile_id, metadata "
        "FROM workouts ORDER BY start_time DESC LIMIT ?");
    if (!stmt) return QVariantList();

    sqlite3_bind_int(stmt, 1, limit);

    QVariantList result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        QVariantMap row;
        row[QStringLiteral("id")] = static_cast<qint64>(sqlite3_column_int64(stmt, 0));
        row[QStringLiteral("legacy_source_id")] =
            QStringLiteral("fitness-db:workout:%1")
                .arg(row.value(QStringLiteral("id")).toLongLong());
        row[QStringLiteral("type")] = QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
        row[QStringLiteral("start_time")] = static_cast<qint64>(sqlite3_column_int64(stmt, 2));
        row[QStringLiteral("end_time")] = static_cast<qint64>(sqlite3_column_int64(stmt, 3));
        row[QStringLiteral("duration_seconds")] = sqlite3_column_int(stmt, 4);
        row[QStringLiteral("distance_m")] = sqlite3_column_double(stmt, 5);
        row[QStringLiteral("elevation_gain_m")] = sqlite3_column_double(stmt, 6);
        row[QStringLiteral("calories")] = sqlite3_column_int(stmt, 7);
        row[QStringLiteral("avg_hr")] = sqlite3_column_int(stmt, 8);
        row[QStringLiteral("max_hr")] = sqlite3_column_int(stmt, 9);
        row[QStringLiteral("avg_pace")] = sqlite3_column_double(stmt, 10);
        row[QStringLiteral("profile_id")] = QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 11)));
        if (sqlite3_column_type(stmt, 12) != SQLITE_NULL) {
            const QJsonDocument metadata = QJsonDocument::fromJson(
                QByteArray(reinterpret_cast<const char*>(
                    sqlite3_column_text(stmt, 12))));
            if (metadata.isObject())
                row[QStringLiteral("metadata")] =
                    metadata.object().toVariantMap();
        }
        row[QStringLiteral("source")] =
            QStringLiteral("fitness_legacy_cache");
        row[QStringLiteral("authoritative")] = false;
        row[QStringLiteral("startTime")] =
            row.value(QStringLiteral("start_time"));
        row[QStringLiteral("endTime")] =
            row.value(QStringLiteral("end_time"));
        row[QStringLiteral("duration")] =
            row.value(QStringLiteral("duration_seconds"));
        row[QStringLiteral("distance")] =
            row.value(QStringLiteral("distance_m"));
        row[QStringLiteral("elevationGain")] =
            row.value(QStringLiteral("elevation_gain_m"));
        row[QStringLiteral("avgHR")] =
            row.value(QStringLiteral("avg_hr"));
        row[QStringLiteral("maxHR")] =
            row.value(QStringLiteral("max_hr"));
        row[QStringLiteral("avgPace")] =
            row.value(QStringLiteral("avg_pace"));
        result.append(row);
    }
    finalize(stmt);

    std::sort(result.begin(), result.end(),
              [](const QVariant &leftValue, const QVariant &rightValue) {
        const QVariantMap left = leftValue.toMap();
        const QVariantMap right = rightValue.toMap();
        qint64 leftTime = left.value(QStringLiteral("start_time")).toLongLong();
        if (leftTime <= 0)
            leftTime = left.value(QStringLiteral("startTime")).toLongLong();
        qint64 rightTime =
            right.value(QStringLiteral("start_time")).toLongLong();
        if (rightTime <= 0)
            rightTime = right.value(QStringLiteral("startTime")).toLongLong();
        return leftTime > rightTime;
    });
    while (limit >= 0 && result.size() > limit)
        result.removeLast();
    return result;
}

bool Database::deleteWorkout(qint64 workoutId)
{
    Q_UNUSED(workoutId);
    return rejectWrite(QStringLiteral("deleteWorkout"));
}

// ─── Sensor batch storage ───────────────────────────────────────────────────

bool Database::storeSensorBatch(qint64 workoutId, const QString &sensor,
                                 const QVector<QPair<qint64, float>> &samples)
{
    Q_UNUSED(workoutId);
    Q_UNUSED(sensor);
    Q_UNUSED(samples);
    return rejectWrite(QStringLiteral("storeSensorBatch"));
}

// ─── GPS track ──────────────────────────────────────────────────────────────

bool Database::storeGpsTrack(qint64 workoutId, const QVector<GpsPoint> &points)
{
    Q_UNUSED(workoutId);
    Q_UNUSED(points);
    return rejectWrite(QStringLiteral("storeGpsTrack"));
}

QVector<Database::GpsPoint> Database::getGpsTrack(qint64 workoutId)
{
    QVector<GpsPoint> result;
    CHECK_DB_VAL(result);
    sqlite3_stmt *stmt = prepare(
        "SELECT timestamp, latitude, longitude, altitude, speed, bearing, accuracy "
        "FROM gps_tracks WHERE workout_id=? ORDER BY timestamp");
    if (!stmt) return result;

    sqlite3_bind_int64(stmt, 1, workoutId);

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        GpsPoint p;
        p.timestamp = sqlite3_column_int64(stmt, 0);
        p.latitude  = sqlite3_column_double(stmt, 1);
        p.longitude = sqlite3_column_double(stmt, 2);
        p.altitude  = sqlite3_column_double(stmt, 3);
        p.speed     = static_cast<float>(sqlite3_column_double(stmt, 4));
        p.bearing   = static_cast<float>(sqlite3_column_double(stmt, 5));
        p.accuracy  = static_cast<float>(sqlite3_column_double(stmt, 6));
        result.append(p);
    }
    finalize(stmt);
    return result;
}

// ─── Metrics ────────────────────────────────────────────────────────────────

bool Database::storeWorkoutMetric(qint64 workoutId, const QString &metricId,
                                   double value, const QVariantMap &metadata)
{
    Q_UNUSED(workoutId);
    Q_UNUSED(metricId);
    Q_UNUSED(value);
    Q_UNUSED(metadata);
    return rejectWrite(QStringLiteral("storeWorkoutMetric"));
}

QVariantList Database::getWorkoutMetrics(qint64 workoutId)
{
    CHECK_DB_VAL(QVariantList());
    sqlite3_stmt *stmt = prepare(
        "SELECT metric_id, value, metadata FROM workout_metrics WHERE workout_id=?");
    if (!stmt) return QVariantList();

    sqlite3_bind_int64(stmt, 1, workoutId);

    QVariantList result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        QVariantMap row;
        row[QStringLiteral("metric_id")] = QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
        row[QStringLiteral("value")] = sqlite3_column_double(stmt, 1);
        const char *meta = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2));
        if (meta) {
            row[QStringLiteral("metadata")] = QJsonDocument::fromJson(
                QByteArray(meta)).object().toVariantMap();
        }
        result.append(row);
    }
    finalize(stmt);
    return result;
}

QVariant Database::getWorkoutMetric(qint64 workoutId, const QString &metricId)
{
    CHECK_DB_VAL(QVariant());

    sqlite3_stmt *stmt = prepare(
        "SELECT value FROM workout_metrics WHERE workout_id=? AND metric_id=?");
    if (!stmt) return QVariant();

    sqlite3_bind_int64(stmt, 1, workoutId);
    sqlite3_bind_text(stmt, 2, metricId.toUtf8().constData(), -1, SQLITE_TRANSIENT);

    QVariant result;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        result = sqlite3_column_double(stmt, 0);
    }
    finalize(stmt);
    return result;
}

// ─── Daily metrics ──────────────────────────────────────────────────────────

bool Database::storeDailyMetric(const QDate &date, const QString &metricId,
                                 double value, const QVariantMap &metadata)
{
    Q_UNUSED(date);
    Q_UNUSED(metricId);
    Q_UNUSED(value);
    Q_UNUSED(metadata);
    return rejectWrite(QStringLiteral("storeDailyMetric"));
}

QVariantList Database::getDailyMetrics(const QString &metricId,
                                        const QDate &from, const QDate &to)
{
    CHECK_DB_VAL(QVariantList());

    sqlite3_stmt *stmt = prepare(
        "SELECT date, value, metadata FROM daily_metrics "
        "WHERE metric_id=? AND date>=? AND date<=? ORDER BY date");
    if (!stmt) return QVariantList();

    sqlite3_bind_text(stmt, 1, metricId.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    QByteArray fromStr = from.toString(Qt::ISODate).toUtf8();
    QByteArray toStr = to.toString(Qt::ISODate).toUtf8();
    sqlite3_bind_text(stmt, 2, fromStr.constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, toStr.constData(), -1, SQLITE_TRANSIENT);

    QVariantList result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        QVariantMap row;
        row[QStringLiteral("date")] = QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
        row[QStringLiteral("value")] = sqlite3_column_double(stmt, 1);
        result.append(row);
    }
    finalize(stmt);
    return result;
}

double Database::getDailyMetricValue(const QDate &date, const QString &metricId)
{
    CHECK_DB_VAL(0.0);

    sqlite3_stmt *stmt = prepare(
        "SELECT value FROM daily_metrics WHERE date=? AND metric_id=?");
    if (!stmt) return 0.0;

    QByteArray dateStr = date.toString(Qt::ISODate).toUtf8();
    sqlite3_bind_text(stmt, 1, dateStr.constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, metricId.toUtf8().constData(), -1, SQLITE_TRANSIENT);

    double result = 0.0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        result = sqlite3_column_double(stmt, 0);
    }
    finalize(stmt);
    return result;
}

// ─── Sleep (Phase 2 stubs) ──────────────────────────────────────────────────

qint64 Database::createSleepSession(qint64 startTime, qint64 endTime)
{
    Q_UNUSED(startTime);
    Q_UNUSED(endTime);
    rejectWrite(QStringLiteral("createSleepSession"));
    return -1;
}

bool Database::updateSleepSession(qint64 sessionId, const QVariantMap &data)
{
    Q_UNUSED(sessionId);
    Q_UNUSED(data);
    return rejectWrite(QStringLiteral("updateSleepSession"));
}

QVariantMap Database::getLatestSleep()
{
    CHECK_DB_VAL(QVariantMap());

    sqlite3_stmt *stmt = prepare(
        "SELECT id, start_time, end_time, duration_minutes, quality_score, "
        "deep_minutes, light_minutes, rem_minutes, awake_minutes "
        "FROM sleep_sessions ORDER BY start_time DESC LIMIT 1");
    if (!stmt) return QVariantMap();

    QVariantMap result;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        result[QStringLiteral("id")] = static_cast<qint64>(sqlite3_column_int64(stmt, 0));
        result[QStringLiteral("start_time")] = static_cast<qint64>(sqlite3_column_int64(stmt, 1));
        result[QStringLiteral("end_time")] = static_cast<qint64>(sqlite3_column_int64(stmt, 2));
        result[QStringLiteral("duration_minutes")] = sqlite3_column_int(stmt, 3);
        result[QStringLiteral("quality_score")] = sqlite3_column_double(stmt, 4);
        result[QStringLiteral("deep_minutes")] = sqlite3_column_int(stmt, 5);
        result[QStringLiteral("light_minutes")] = sqlite3_column_int(stmt, 6);
        result[QStringLiteral("rem_minutes")] = sqlite3_column_int(stmt, 7);
        result[QStringLiteral("awake_minutes")] = sqlite3_column_int(stmt, 8);
    }
    finalize(stmt);
    return result;
}

QVariantList Database::getSleepHistory(int days)
{
    CHECK_DB_VAL(QVariantList());

    qint64 cutoff = QDateTime::currentDateTime().addDays(-days).toSecsSinceEpoch();

    sqlite3_stmt *stmt = prepare(
        "SELECT id, start_time, end_time, duration_minutes, quality_score, "
        "deep_minutes, light_minutes, rem_minutes, awake_minutes, metadata "
        "FROM sleep_sessions WHERE start_time >= ? ORDER BY start_time DESC");
    if (!stmt) return QVariantList();

    sqlite3_bind_int64(stmt, 1, cutoff);

    QVariantList result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        QVariantMap row;
        row[QStringLiteral("id")] = static_cast<qint64>(sqlite3_column_int64(stmt, 0));
        row[QStringLiteral("start_time")] = static_cast<qint64>(sqlite3_column_int64(stmt, 1));
        row[QStringLiteral("end_time")] = static_cast<qint64>(sqlite3_column_int64(stmt, 2));
        row[QStringLiteral("duration_minutes")] = sqlite3_column_int(stmt, 3);
        row[QStringLiteral("quality_score")] = sqlite3_column_double(stmt, 4);
        row[QStringLiteral("deep_minutes")] = sqlite3_column_int(stmt, 5);
        row[QStringLiteral("light_minutes")] = sqlite3_column_int(stmt, 6);
        row[QStringLiteral("rem_minutes")] = sqlite3_column_int(stmt, 7);
        row[QStringLiteral("awake_minutes")] = sqlite3_column_int(stmt, 8);

        const char *meta = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 9));
        if (meta && meta[0]) {
            QJsonDocument doc = QJsonDocument::fromJson(QByteArray(meta));
            if (doc.isObject()) {
                QVariantMap metaMap = doc.object().toVariantMap();
                for (auto it = metaMap.constBegin(); it != metaMap.constEnd(); ++it)
                    row[it.key()] = it.value();
            }
        }

        result.append(row);
    }
    finalize(stmt);
    return result;
}

// ─── User profile ───────────────────────────────────────────────────────────

bool Database::setUserProfile(const QVariantMap &profile)
{
    Q_UNUSED(profile);
    return rejectWrite(QStringLiteral("setUserProfile"));
}

QVariantMap Database::getUserProfile()
{
    CHECK_DB_VAL(QVariantMap());

    sqlite3_stmt *stmt = prepare("SELECT key, value FROM user_profile");
    if (!stmt) return QVariantMap();

    QVariantMap result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        QString key = QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
        QString value = QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
        result[key] = value;
    }
    finalize(stmt);
    return result;
}

// ─── Maintenance ────────────────────────────────────────────────────────────

bool Database::pruneOldData(int keepDays)
{
    Q_UNUSED(keepDays);
    return rejectWrite(QStringLiteral("pruneOldData"));
}

qint64 Database::databaseSize() const
{
    if (m_path.isEmpty()) return 0;
    QFileInfo fi(m_path);
    return fi.size();
}

// ─── Private helpers ────────────────────────────────────────────────────────

bool Database::execSQL(const char *sql)
{
    char *errMsg = nullptr;
    int rc = sqlite3_exec(m_db, sql, nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        QString error = errMsg ? QString::fromUtf8(errMsg) : QStringLiteral("Unknown error");
        sqlite3_free(errMsg);
        emit databaseError(error);
        qWarning() << "SQL error:" << error;
        return false;
    }
    return true;
}

sqlite3_stmt *Database::prepare(const char *sql)
{
    sqlite3_stmt *stmt = nullptr;
    int rc = sqlite3_prepare_v2(m_db, sql, -1, &stmt, nullptr);
    if (rc != SQLITE_OK) {
        qWarning() << "SQL prepare error:" << sqlite3_errmsg(m_db);
        return nullptr;
    }
    return stmt;
}

void Database::finalize(sqlite3_stmt *stmt)
{
    if (stmt) sqlite3_finalize(stmt);
}

bool Database::beginTransaction()
{
    return execSQL("BEGIN TRANSACTION");
}

bool Database::commitTransaction()
{
    return execSQL("COMMIT");
}

bool Database::rollbackTransaction()
{
    return execSQL("ROLLBACK");
}
