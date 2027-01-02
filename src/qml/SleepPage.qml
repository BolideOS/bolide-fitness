import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0
import "components"

Item {
    id: sleepPage
    objectName: "sleepPage"

    property string today: new Date().toDateString()
    readonly property int nightMinutes: Math.max(1,
        SleepTracker.deepMinutes + SleepTracker.lightMinutes
            + SleepTracker.remMinutes + SleepTracker.awakeMinutes)

    function resetView() {
        sleepFlickable.contentY = 0
        today = new Date().toDateString()
    }

    // The newest night on record need not be the last one.
    function nightTitle(endTime) {
        var end = new Date(Number(endTime || 0) * 1000)
        return !endTime || end.toDateString() === today
            //% "Last Night"
            ? qsTrId("id-last-night")
            : Qt.formatDate(end, "ddd d MMM")
    }

    Rectangle { anchors.fill: parent; color: "#000000" }

    Flickable {
        id: sleepFlickable
        anchors.fill: parent
        contentHeight: content.height + Dims.h(14)
        flickableDirection: Flickable.VerticalFlick
        clip: true

        Column {
            id: content
            width: parent.width
            topPadding: Dims.h(12)
            bottomPadding: Dims.h(10)
            spacing: Dims.h(2)

            // ── Header ──────────────────────────────────────────────────
            Icon {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Dims.l(8)
                height: width
                name: "ios-moon"
                color: AppColors.accent
            }

            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                //% "Sleep"
                text: qsTrId("id-sleep")
                basePixelSize: 20
                font.bold: true
                color: AppColors.text
            }

            // ── Start/Stop button ───────────────────────────────────────
            Rectangle {
                objectName: "sleepTrackingButton"
                visible: SleepTracker.trackingAvailable || SleepTracker.tracking
                anchors.horizontalCenter: parent.horizontalCenter
                width:
                    Math.min(
                        parent.width * 0.84,
                        Math.max(
                            UiScale.controlPx(160),
                            trackingAction.implicitWidth
                                + Dims.w(10)))
                height:
                    Math.max(
                        UiScale.controlPx(48),
                        trackingAction.implicitHeight
                            + Dims.h(3))
                radius: height / 2
                color: SleepTracker.tracking ? AppColors.dangerFill : AppColors.primaryFill

                AdaptiveLabel {
                    id: trackingAction
                    width: parent.width - Dims.w(8)
                    anchors.centerIn: parent
                    text: SleepTracker.tracking
                        ? qsTrId("id-stop-sleep")
                        : qsTrId("id-start-sleep")
                    basePixelSize: 14
                    font.bold: true
                    color: SleepTracker.tracking ? AppColors.dangerText : AppColors.primaryText
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }

                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        if (SleepTracker.tracking)
                            SleepTracker.stopTracking()
                        else
                            SleepTracker.startTracking()
                    }
                }
            }

            AdaptiveLabel {
                objectName: "sleepRecordingUnavailable"
                visible: !SleepTracker.trackingAvailable && !SleepTracker.tracking
                         && SleepTracker.totalMinutes <= 0
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width * 0.82
                text: qsTr("Wear the watch at night. If it can record sleep, the night is here in the morning.")
                basePixelSize: 16
                color: AppColors.textSoft
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }

            // ── Tracking indicator ──────────────────────────────────────
            AdaptiveLabel {
                visible: SleepTracker.tracking
                anchors.horizontalCenter: parent.horizontalCenter
                text: "● " + qsTrId("id-tracking-sleep")
                basePixelSize: 14
                color: AppColors.accent
            }

            // ── Last night summary ──────────────────────────────────────
            Item { width: 1; height: Dims.h(2) }

            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                objectName: "sleepNightTitle"
                text: sleepPage.nightTitle(SleepTracker.lastNight.end_time)
                basePixelSize: 14
                font.bold: true
                color: AppColors.accent
                visible: SleepTracker.totalMinutes > 0
            }

            // Quality score arc
            Item {
                visible: SleepTracker.totalMinutes > 0
                width: parent.width
                height:
                    Math.max(
                        Dims.h(20),
                        UiScale.textPx(56)
                            + sleepQualityCaption.implicitHeight
                            + Dims.h(2))

                Column {
                    anchors.centerIn: parent
                    spacing: Dims.h(0.5)

                    AdaptiveLabel {
                        id: sleepQualityCaption
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: Math.round(SleepTracker.qualityScore).toString()
                        basePixelSize: 56
                        font.bold: true
                        color: {
                            var q = SleepTracker.qualityScore
                            if (q >= 80) return "#4CAF50"
                            if (q >= 60) return "#FFC107"
                            if (q >= 40) return "#FF9800"
                            return "#F44336"
                        }
                    }

                    AdaptiveLabel {
                        anchors.horizontalCenter: parent.horizontalCenter
                        //% "quality"
                        text: qsTrId("id-quality")
                        basePixelSize: 14
                        color: AppColors.textSoft
                    }
                }
            }

            // ── Stage breakdown ─────────────────────────────────────────
            Row {
                visible: SleepTracker.totalMinutes > 0
                width: parent.width - Dims.w(8)
                anchors.horizontalCenter: parent.horizontalCenter
                height: Dims.h(8)
                spacing: 0

                // Stacked bar showing sleep stages proportionally
                Rectangle {
                    height: parent.height
                    width: parent.width *
                        SleepTracker.deepMinutes / sleepPage.nightMinutes
                    color: "#3F51B5"
                    radius: 2
                }
                Rectangle {
                    height: parent.height
                    width: parent.width *
                        SleepTracker.lightMinutes / sleepPage.nightMinutes
                    color: "#7986CB"
                }
                Rectangle {
                    height: parent.height
                    width: parent.width *
                        SleepTracker.remMinutes / sleepPage.nightMinutes
                    color: "#9C27B0"
                }
                Rectangle {
                    height: parent.height
                    width: parent.width *
                        SleepTracker.awakeMinutes / sleepPage.nightMinutes
                    color: "#F44336"
                }
            }

            // Stage labels
            Grid {
                id: stageGrid
                objectName: "sleepStageGrid"
                property real cellWidth: 0
                visible: SleepTracker.totalMinutes > 0
                anchors.horizontalCenter: parent.horizontalCenter
                columns:
                    2 * cellWidth + columnSpacing
                        <= content.width - Dims.w(8) ? 2 : 1
                rowSpacing: Dims.h(1)
                columnSpacing: Dims.w(6)

                Repeater {
                    model: [
                        { label: qsTrId("id-deep"),    min: SleepTracker.deepMinutes,  color: "#3F51B5" },
                        { label: qsTrId("id-light"),   min: SleepTracker.lightMinutes, color: "#7986CB" },
                        { label: qsTrId("id-rem"),     min: SleepTracker.remMinutes,   color: "#9C27B0" },
                        { label: qsTrId("id-awake"),   min: SleepTracker.awakeMinutes, color: "#F44336" }
                    ].filter(function (stage) {
                        // Not every sensor tells REM from light sleep.
                        return stage.min > 0
                            || stage.label !== qsTrId("id-rem")
                    })

                    delegate: Row {
                        spacing: Dims.w(1.5)
                        onImplicitWidthChanged:
                            stageGrid.cellWidth = Math.max(
                                stageGrid.cellWidth, implicitWidth)

                        Rectangle {
                            width: Dims.l(2)
                            height: Dims.l(2)
                            radius: width / 2
                            color: modelData.color
                            anchors.verticalCenter: parent.verticalCenter
                        }

                        AdaptiveLabel {
                            text: modelData.label + ": "
                            basePixelSize: 14
                            color: AppColors.textSoft
                            anchors.verticalCenter: parent.verticalCenter
                        }

                        AdaptiveLabel {
                            text: {
                                var m = modelData.min
                                var h = Math.floor(m / 60)
                                var mm = m % 60
                                return h > 0 ? h + "h " + mm + "m" : mm + "m"
                            }
                            basePixelSize: 14
                            font.bold: true
                            color: AppColors.text
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                }
            }

            // ── Duration & HRV ──────────────────────────────────────────
            Row {
                visible: SleepTracker.totalMinutes > 0
                width: parent.width - Dims.w(8)
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Dims.w(4)

                Column {
                    width: (parent.width - parent.spacing) / 2
                    spacing: Dims.h(0.5)

                    AdaptiveLabel {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: {
                            var t = SleepTracker.totalMinutes
                            return Math.floor(t / 60) + "h " + (t % 60) + "m"
                        }
                        basePixelSize: 24
                        font.bold: true
                        color: "#CE93D8"
                    }

                    AdaptiveLabel {
                        anchors.horizontalCenter: parent.horizontalCenter
                        //% "total sleep"
                        text: qsTrId("id-total-sleep")
                        basePixelSize: 14
                        color: AppColors.textSoft
                    }
                }

                Column {
                    width: (parent.width - parent.spacing) / 2
                    spacing: Dims.h(0.5)

                    AdaptiveLabel {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: SleepTracker.overnightRestingHr > 0
                            ? SleepTracker.overnightRestingHr.toString()
                            : "--"
                        basePixelSize: 24
                        font.bold: true
                        color: "#F44336"
                    }

                    AdaptiveLabel {
                        anchors.horizontalCenter: parent.horizontalCenter
                        //% "resting HR"
                        text: qsTrId("id-resting-hr")
                        basePixelSize: 14
                        color: AppColors.textSoft
                    }
                }
            }

            // ── Sleep debt ──────────────────────────────────────────────
            Column {
                visible: SleepTracker.sleepDebtMinutes > 0
                width: parent.width
                spacing: Dims.h(0.5)

                AdaptiveLabel {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: {
                        var d = SleepTracker.sleepDebtMinutes
                        return Math.floor(d / 60) + "h " + (d % 60) + "m"
                    }
                    basePixelSize: 20
                    font.bold: true
                    color: "#FF9800"
                }

                AdaptiveLabel {
                    anchors.horizontalCenter: parent.horizontalCenter
                    //% "sleep debt (7 days)"
                    text: qsTrId("id-sleep-debt")
                    basePixelSize: 14
                    color: AppColors.textSoft
                }
            }

            // ── No data message ─────────────────────────────────────────
            AdaptiveLabel {
                visible: SleepTracker.totalMinutes <= 0 && !SleepTracker.tracking
                         && SleepTracker.trackingAvailable
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width * 0.82
                //% "No sleep data yet. Start tracking before bed."
                text: qsTrId("id-no-sleep-data")
                basePixelSize: 14
                color: AppColors.textSoft
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignHCenter
            }

            Item { width: 1; height: Dims.h(8) }
        }
    }
}
