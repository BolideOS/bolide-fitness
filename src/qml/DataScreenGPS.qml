import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import "components"

Item {
    id: gpsScreen
    objectName: "dataScreenGps"

    readonly property bool hasFix: WorkoutManager.gpsState === "fix"

    function formatPace(pace) {
        if (!(pace > 0 && pace < 3600))
            return "--:--"
        var seconds = Math.floor(pace % 60)
        return Math.floor(pace / 60) + ":" + (seconds < 10 ? "0" : "") + seconds
    }

    Rectangle { anchors.fill: parent; color: "#000000" }

    Column {
        anchors {
            left: parent.left
            right: parent.right
            leftMargin: Dims.w(4)
            rightMargin: Dims.w(4)
            verticalCenter: parent.verticalCenter
        }
        spacing: Dims.h(2)

        AdaptiveLabel {
            objectName: "gpsStatusLabel"
            width: parent.width
            text: {
                switch (WorkoutManager.gpsState) {
                case "searching":
                    return qsTr("Looking for satellites. Needs open sky.")
                case "no_signal":
                    return qsTr("No GPS signal here. Still trying.")
                case "failed":
                    return qsTr("GPS isn't available. Steps and heart rate continue.")
                case "off":
                    return qsTr("GPS is off in this power profile.")
                default:
                    //% "GPS"
                    return qsTrId("id-gps-screen")
                }
            }
            basePixelSize: gpsScreen.hasFix ? 16 : 14
            font.bold: gpsScreen.hasFix
            color: gpsScreen.hasFix ? "#2196F3" : "#FFC107"
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }

        Row {
            width: parent.width

            LiveMetric {
                width: parent.width / 2
                value: (WorkoutManager.distance / 1000).toFixed(2)
                valueSize: 36
                valueColor: "#2196F3"
                //% "km"
                label: qsTrId("id-distance-km")
            }

            LiveMetric {
                width: parent.width / 2
                value: (WorkoutManager.currentSpeed * 3.6).toFixed(1)
                valueSize: 36
                //% "km/h"
                label: qsTrId("id-speed-kmh")
            }
        }

        Row {
            width: parent.width

            LiveMetric {
                width: parent.width / 2
                value: gpsScreen.formatPace(WorkoutManager.currentPace)
                valueColor: "#00BCD4"
                //% "min/km"
                label: qsTrId("id-pace")
            }

            LiveMetric {
                width: parent.width / 2
                value: WorkoutManager.heartRate > 0
                       ? WorkoutManager.heartRate.toString() : "--"
                valueColor: "#F44336"
                //% "bpm"
                label: qsTrId("id-bpm")
            }
        }

        AdaptiveLabel {
            width: parent.width
            visible: gpsScreen.hasFix
            text: WorkoutManager.latitude.toFixed(5) + "°, "
                  + WorkoutManager.longitude.toFixed(5) + "°"
            basePixelSize: 14
            color: "#99FFFFFF"
            horizontalAlignment: Text.AlignHCenter
        }
    }
}
