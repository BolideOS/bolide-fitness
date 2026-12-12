import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import "components"

Item {
    id: gpsScreen
    objectName: "dataScreenGps"

    Rectangle { anchors.fill: parent; color: "#000000" }

    Column {
        anchors {
            fill: parent
            leftMargin: Dims.w(4)
            rightMargin: Dims.w(4)
            topMargin: Dims.h(2)
            bottomMargin: Dims.h(25)
        }
        spacing: Dims.h(1.5)

        // ── Header ──────────────────────────────────────────────────────
        AdaptiveLabel {
            anchors.horizontalCenter: parent.horizontalCenter
            //% "GPS"
            text: qsTrId("id-gps-screen")
            basePixelSize: 16
            color: "#2196F3"
            font.bold: true
        }

        Row {
            width: parent.width
            height:
                Math.max(
                    gpsSpeedValue.implicitHeight
                        + gpsSpeedLabel.implicitHeight,
                    gpsDistanceValue.implicitHeight
                        + gpsDistanceLabel.implicitHeight,
                    gpsElevationValue.implicitHeight
                        + gpsElevationLabel.implicitHeight)
            spacing: Dims.w(1)

            Column {
                width: parent.width * 0.4
                spacing: Dims.h(0.3)
                AdaptiveLabel {
                    id: gpsSpeedValue
                    width: parent.width
                    text: (WorkoutManager.currentSpeed * 3.6).toFixed(1)
                    basePixelSize: 48
                    font.bold: true
                    color: "white"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                AdaptiveLabel {
                    id: gpsSpeedLabel
                    width: parent.width
                    //% "km/h"
                    text: qsTrId("id-speed-kmh")
                    basePixelSize: 14
                    color: "#80FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }

            Column {
                width:
                    (parent.width
                     - parent.width * 0.4
                     - parent.spacing * 2) / 2
                spacing: Dims.h(0.3)

                AdaptiveLabel {
                    id: gpsDistanceValue
                    width: parent.width
                    text: (WorkoutManager.distance / 1000).toFixed(2)
                    basePixelSize: 28
                    font.bold: true
                    color: "#2196F3"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                AdaptiveLabel {
                    id: gpsDistanceLabel
                    width: parent.width
                    //% "km"
                    text: qsTrId("id-distance-km")
                    basePixelSize: 14
                    color: "#80FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }

            Column {
                width:
                    (parent.width
                     - parent.width * 0.4
                     - parent.spacing * 2) / 2
                spacing: Dims.h(0.3)

                AdaptiveLabel {
                    id: gpsElevationValue
                    width: parent.width
                    text: Math.round(WorkoutManager.elevationGain).toString()
                    basePixelSize: 28
                    font.bold: true
                    color: "#4CAF50"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                AdaptiveLabel {
                    id: gpsElevationLabel
                    width: parent.width
                    //% "m ↑"
                    text: qsTrId("id-elevation-gain")
                    basePixelSize: 14
                    color: "#80FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }
        }

        // ── Coordinates ─────────────────────────────────────────────────
        Column {
            width: parent.width
            spacing: Dims.h(0.5)

            AdaptiveLabel {
                width: parent.width
                text: WorkoutManager.latitude.toFixed(6) + "°, " + WorkoutManager.longitude.toFixed(6) + "°"
                basePixelSize: 14
                color: "#60FFFFFF"
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }

            AdaptiveLabel {
                width: parent.width
                text: "Alt: " + Math.round(WorkoutManager.currentAltitude) + " m"
                basePixelSize: 14
                color: "#60FFFFFF"
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }
        }

        // ── Pace ────────────────────────────────────────────────────────
        Row {
            width: parent.width
            height:
                Math.max(
                    gpsPaceValue.implicitHeight
                        + gpsPaceLabel.implicitHeight,
                    gpsHrValue.implicitHeight
                        + gpsHrLabel.implicitHeight)
            spacing: Dims.w(4)

            Column {
                width: (parent.width - parent.spacing) / 2
                spacing: Dims.h(0.5)

                AdaptiveLabel {
                    id: gpsPaceValue
                    width: parent.width
                    text: {
                        var p = WorkoutManager.currentPace
                        if (p > 0 && p < 3600) {
                            var m = Math.floor(p / 60)
                            var s = Math.floor(p % 60)
                            return m + ":" + (s < 10 ? "0" : "") + s
                        }
                        return "--:--"
                    }
                    basePixelSize: 24
                    font.bold: true
                    color: "#00BCD4"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                AdaptiveLabel {
                    id: gpsPaceLabel
                    width: parent.width
                    //% "min/km"
                    text: qsTrId("id-pace")
                    basePixelSize: 14
                    color: "#80FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }

            Column {
                width: (parent.width - parent.spacing) / 2
                spacing: Dims.h(0.5)

                AdaptiveLabel {
                    id: gpsHrValue
                    width: parent.width
                    text: WorkoutManager.heartRate > 0 ? WorkoutManager.heartRate.toString() : "--"
                    basePixelSize: 24
                    font.bold: true
                    color: "#F44336"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                AdaptiveLabel {
                    id: gpsHrLabel
                    width: parent.width
                    //% "bpm"
                    text: qsTrId("id-bpm")
                    basePixelSize: 14
                    color: "#80FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }
        }
    }
}
