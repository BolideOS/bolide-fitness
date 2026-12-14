/*
 * Copyright (C) 2026 BolideOS Contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Sensors Lab manager: the QML-facing model of the sensor list and of one
 * open sensor page.
 *
 * The page contract is plain data. Everything a sensor page shows is the
 * JSON-compatible `snapshot` map (see docs/SENSORS_LAB.md), so a different
 * front end, a test, or a later MicroCore sync can consume it without QML.
 *
 * Battery rules:
 *  - nothing is started by the list page;
 *  - a sensor streams only while its detail page is open AND the page is
 *    visible AND the display is on;
 *  - leaving the page or turning the display off stops the stream, ends a
 *    recording and cancels a calibration. There are no timers while idle.
 */

#ifndef SENSORSLABMANAGER_H
#define SENSORSLABMANAGER_H

#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include "sensors/sensorlabbackend.h"
#include "sensors/sensorlabmodel.h"

class SensorsLabManager : public QObject
{
    Q_OBJECT

    // Sensors present on this watch, in list order: {id, title, summary}.
    Q_PROPERTY(QVariantList sensors READ sensors NOTIFY sensorsChanged)
    // False until the platform has answered which sensors exist.
    Q_PROPERTY(bool ready READ isReady NOTIFY sensorsChanged)
    // Non-empty when the sensor service itself is unreachable.
    Q_PROPERTY(QString offlineReason READ offlineReason NOTIFY sensorsChanged)

    Q_PROPERTY(QString currentSensor READ currentSensor
               NOTIFY currentSensorChanged)
    // Everything the open sensor page shows. Empty when no page is open.
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY snapshotChanged)
    Q_PROPERTY(bool pageVisible READ pageVisible WRITE setPageVisible
               NOTIFY pageVisibleChanged)
    // True while a sensor stream is wanted (open + visible + display on).
    Q_PROPERTY(bool streaming READ isStreaming NOTIFY streamingChanged)

    Q_PROPERTY(bool recording READ isRecording NOTIFY recordingChanged)
    Q_PROPERTY(int sampleCount READ sampleCount NOTIFY sampleCountChanged)
    Q_PROPERTY(double recordingDuration READ recordingDuration
               NOTIFY durationChanged)
    Q_PROPERTY(QString lastExportPath READ lastExportPath
               NOTIFY lastExportPathChanged)

public:
    explicit SensorsLabManager(QObject *parent = nullptr);
    ~SensorsLabManager() override;

    // The backend is owned by the caller. nullptr detaches (shutdown).
    void setBackend(SensorLabBackend *backend);
    SensorLabBackend *backend() const { return m_backend; }
    void setDisplayVisible(bool visible);
    // Delay between opening a page and starting its stream, so the first
    // frame is painted first. Tests set 0.
    void setStartDelayMs(int ms) { m_startDelayMs = ms; }

    QVariantList sensors() const { return m_sensorRows; }
    bool isReady() const;
    QString offlineReason() const;
    QString currentSensor() const { return m_current; }
    QVariantMap snapshot() const { return m_snapshot; }
    bool pageVisible() const { return m_pageVisible; }
    void setPageVisible(bool visible);
    bool isStreaming() const { return m_streamWanted; }
    bool isRecording() const { return m_recording; }
    int sampleCount() const { return m_recSamples.size(); }
    double recordingDuration() const;
    QString lastExportPath() const { return m_lastExportPath; }

    // ── List page ───────────────────────────────────────────────────────
    // Asks the platform which sensors exist, unless that is already known.
    Q_INVOKABLE void ensureSensors();
    // Asks again (the Retry action).
    Q_INVOKABLE void refreshSensors();

    // ── Detail page ─────────────────────────────────────────────────────
    Q_INVOKABLE bool openSensor(const QString &id);
    Q_INVOKABLE void closeSensor();
    // Runs one of the actions listed in snapshot.actions.
    Q_INVOKABLE bool perform(const QString &actionId);
    Q_INVOKABLE void startCalibration();
    Q_INVOKABLE void cancelCalibration();
    Q_INVOKABLE void adjustSeaLevel(double deltaHPa);
    Q_INVOKABLE void resetSeaLevel();
    Q_INVOKABLE void setSeaLevelFromAltitude(double meters);
    double seaLevelHPa() const { return m_seaLevel; }

    // ── Recording (small secondary debug feature) ───────────────────────
    // Records the open sensor. It ends when the stream stops.
    Q_INVOKABLE bool startRecording();
    Q_INVOKABLE void stopRecording();
    // Writes the last recording as CSV. Returns the path, "" on failure.
    Q_INVOKABLE QString exportCSV(const QString &filePath = QString());

    // ── Data contract ───────────────────────────────────────────────────
    Q_INVOKABLE QString catalogJson() const;
    Q_INVOKABLE QString snapshotJson() const;
    QVariantMap buildSnapshot() const;

signals:
    void sensorsChanged();
    void currentSensorChanged();
    void snapshotChanged();
    void pageVisibleChanged();
    void streamingChanged();
    void recordingChanged();
    void sampleCountChanged();
    void durationChanged();
    void lastExportPathChanged();

private slots:
    void onPresenceChanged();
    void onReading(const QString &id, qint64 tsMs,
                   const QVector<double> &channels);
    void onStreamState(const QString &id, int state, const QString &text);

private:
    struct RecSample {
        qint64 tsMs;
        QVector<double> channels;
    };

    void rebuildSensorRows();
    void resetSensorState();
    void updateStreaming();
    void startStreamNow(const QString &id, quint64 generation);
    void stopStream();
    void publish();
    QString stateName(QString *text) const;
    QString channelText(const QString &id, int index, double value) const;
    void finishRecording();

    QPointer<SensorLabBackend> m_backend;
    QVariantList m_sensorRows;
    QString m_current;
    QVariantMap m_snapshot;
    bool m_pageVisible = false;
    bool m_displayVisible = true;
    bool m_streamWanted = false;
    QString m_startedId;  // the sensor the backend was asked to start
    quint64 m_streamGeneration = 0;
    int m_startDelayMs = 60;

    // State of the open sensor.
    int m_streamState = SensorLabBackend::Stopped;
    QString m_streamText;
    QVector<double> m_values;
    qint64 m_lastTs = 0;
    qint64 m_lastPublishTs = 0;
    double m_peakG = 0.0;
    double m_peakRate = 0.0;
    double m_stepsFirst = -1.0;
    qint64 m_hrLastValidTs = 0;
    SensorLab::StepCadence m_cadence;
    SensorLab::CompassCalibration m_calibration;
    double m_seaLevel = SensorLab::kStandardSeaLevelHPa;

    // Recording.
    bool m_recording = false;
    QString m_recId;
    QVector<RecSample> m_recSamples;
    qint64 m_recLastSignalTs = 0;
    QString m_lastExportPath;
};

#endif // SENSORSLABMANAGER_H
