/*
 * ScreenGlance.qml – Generic glance content for L1 folder display.
 *
 * Dispatches to the appropriate glance visualization based on
 * the glanceProvider property set by the parent FolderGlance.
 *
 * Each provider type reads from the corresponding domain singleton
 * to show a compact summary: value + label + optional sparkline.
 *
 * This component is also used by the GlanceProvider C++ class
 * to compute data for the launcher D-Bus API.
 */
import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0

Item {
    id: root

    property string glanceProvider: parent ? parent.glanceProvider : ""
    property color  glanceColor: parent ? parent.glanceColor : AppColors.text

    width: parent ? parent.width : 0
    height: glanceColumn.height

    Column {
        id: glanceColumn
        width: parent.width
        spacing: Dims.h(1)

        // ── Sleep glance ────────────────────────────────────────────────
        Column {
            visible: glanceProvider === "sleep"
            width: parent.width
            spacing: Dims.h(0.5)

            AdaptiveLabel {
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                text: {
                    if (SleepTracker.tracking)
                        return "● " + qsTrId("id-tracking-sleep")
                    var total = SleepTracker.totalMinutes
                    if (total <= 0) return "—"
                    var h = Math.floor(total / 60)
                    var m = total % 60
                    return h + "h " + m + "m"
                }
                basePixelSize: 24
                font.bold: true
                horizontalAlignment: Text.AlignHCenter
                color: glanceColor
            }

            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                text: {
                    if (SleepTracker.tracking)
                        return ""
                    var q = SleepTracker.qualityScore
                    if (q > 0) return qsTrId("id-quality") + ": " + Math.round(q)
                    return ""
                }
                basePixelSize: 14
                color: AppColors.textSoft
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }

            // Mini stage bar
            Row {
                visible: SleepTracker.totalMinutes > 0 && !SleepTracker.tracking
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width * 0.6
                height: Dims.h(2)

                Rectangle {
                    height: parent.height
                    width: parent.width * (SleepTracker.deepMinutes / Math.max(1, SleepTracker.totalMinutes))
                    color: "#3F51B5"
                }
                Rectangle {
                    height: parent.height
                    width: parent.width * (SleepTracker.lightMinutes / Math.max(1, SleepTracker.totalMinutes))
                    color: "#7986CB"
                }
                Rectangle {
                    height: parent.height
                    width: parent.width * (SleepTracker.remMinutes / Math.max(1, SleepTracker.totalMinutes))
                    color: "#9C27B0"
                }
                Rectangle {
                    height: parent.height
                    width: parent.width * (SleepTracker.awakeMinutes / Math.max(1, SleepTracker.totalMinutes))
                    color: "#F44336"
                }
            }
        }

        // ── Body metrics glance ─────────────────────────────────────────
        Column {
            visible: glanceProvider === "body"
            width: parent.width
            spacing: Dims.h(0.5)

            AdaptiveLabel {
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                text: BodyMetrics.heartRate > 0 ? BodyMetrics.heartRate.toString() : "—"
                basePixelSize: 24
                font.bold: true
                horizontalAlignment: Text.AlignHCenter
                color: "#F44336"
            }

            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                text: BodyMetrics.heartRate > 0
                    ? qsTrId("id-bpm") + " · " + qsTrId("id-stress") + " " + BodyMetrics.stressIndex
                    : ""
                basePixelSize: 14
                color: AppColors.textSoft
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }

        // ── Readiness glance ────────────────────────────────────────────
        Column {
            visible: glanceProvider === "readiness"
            width: parent.width
            spacing: Dims.h(0.5)

            AdaptiveLabel {
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                text: ReadinessScore.score > 0 ? Math.round(ReadinessScore.score).toString() : "—"
                basePixelSize: 24
                font.bold: true
                horizontalAlignment: Text.AlignHCenter
                color: {
                    var s = ReadinessScore.score
                    if (s >= 85) return "#4CAF50"
                    if (s >= 70) return "#8BC34A"
                    if (s >= 50) return "#FF9800"
                    if (s >= 30) return "#FF5722"
                    return "#F44336"
                }
            }

            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                text: ReadinessScore.label || ""
                basePixelSize: 14
                color: AppColors.textSoft
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }

        // ── Trends glance ───────────────────────────────────────────────
        Column {
            visible: glanceProvider === "trends"
            width: parent.width
            spacing: Dims.h(0.5)

            Icon {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Dims.l(6)
                height: width
                name: "ios-trending-up"
                color: glanceColor
            }

            AdaptiveLabel {
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                //% "View trends"
                text: qsTrId("id-view-trends")
                basePixelSize: 14
                color: AppColors.textSoft
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }

        // ── Sensors Lab glance ──────────────────────────────────────────
        Column {
            visible: glanceProvider === "sensors"
            width: parent.width
            spacing: Dims.h(0.5)

            AdaptiveLabel {
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                text: {
                    if (SensorsLab.recording)
                        return "● " + qsTrId("id-recording")
                    return qsTrId("id-sensors")
                }
                basePixelSize: 16
                font.bold: true
                color: SensorsLab.recording ? "#F44336" : glanceColor
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }

            AdaptiveLabel {
                width: parent.width
                anchors.horizontalCenter: parent.horizontalCenter
                text: SensorsLab.recording
                    ? SensorsLab.sampleCount + " " + qsTrId("id-samples")
                    : ""
                basePixelSize: 14
                color: AppColors.textSoft
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }

        // ── Fallback (unknown provider) ─────────────────────────────────
        AdaptiveLabel {
            visible: glanceProvider !== "sleep" && glanceProvider !== "body"
                     && glanceProvider !== "readiness" && glanceProvider !== "trends"
                     && glanceProvider !== "sensors" && glanceProvider !== ""
            anchors.horizontalCenter: parent.horizontalCenter
            text: "—"
            basePixelSize: 20
            color: AppColors.textSoft
        }
    }

}
