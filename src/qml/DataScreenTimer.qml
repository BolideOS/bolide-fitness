import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import "components"

Item {
    id: timerScreen
    objectName: "dataScreenTimer"

    function formatTime(seconds) {
        var h = Math.floor(seconds / 3600)
        var m = Math.floor((seconds % 3600) / 60)
        var s = seconds % 60
        function pad(n) { return n < 10 ? "0" + n : "" + n }
        return h > 0 ? pad(h) + ":" + pad(m) + ":" + pad(s) : pad(m) + ":" + pad(s)
    }

    Rectangle { anchors.fill: parent; color: "#000000" }

    Item {
        anchors {
            fill: parent
            leftMargin: Dims.w(4)
            rightMargin: Dims.w(4)
            topMargin: Dims.h(1)
            bottomMargin: Dims.h(1)
        }

        Column {
            id: timerContent
            anchors {
                fill: parent
                topMargin: Dims.h(1)
            }
            spacing: Dims.h(1.5)

            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                text: formatTime(WorkoutManager.elapsedSeconds)
                basePixelSize: 52
                font.bold: true
                color: "white"
            }

            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Dims.w(2)

                Icon {
                    width: Dims.l(8)
                    height: width
                    name: WorkoutManager.workoutIcon
                    color: "#4CAF50"
                    anchors.verticalCenter: parent.verticalCenter
                }

                AdaptiveLabel {
                    width: Math.min(implicitWidth,
                                    timerContent.width - Dims.l(8)
                                    - parent.spacing)
                    text: WorkoutManager.starting
                        ? qsTr("Starting…") : WorkoutManager.workoutName
                    basePixelSize: 16
                    color: "#4CAF50"
                    anchors.verticalCenter: parent.verticalCenter
                }
            }

            Row {
                id: liveNumbers
                // Distance comes from GPS.
                readonly property bool distanceShown:
                    WorkoutManager.gpsState !== "off"
                readonly property real columnWidth:
                    width / (distanceShown ? 3 : 2)
                width: parent.width

                LiveMetric {
                    objectName: "timerDistance"
                    visible: liveNumbers.distanceShown
                    width: liveNumbers.columnWidth
                    value: (WorkoutManager.distance / 1000).toFixed(2)
                    valueColor: "#2196F3"
                    //% "km"
                    label: qsTrId("id-distance-km")
                }

                LiveMetric {
                    width: liveNumbers.columnWidth
                    value: WorkoutManager.heartRate > 0
                        ? WorkoutManager.heartRate.toString() : "--"
                    valueColor: "#F44336"
                    //% "bpm"
                    label: qsTrId("id-bpm")
                }

                LiveMetric {
                    width: liveNumbers.columnWidth
                    value: WorkoutManager.steps.toString()
                    valueColor: "#CE93D8"
                    //% "Steps"
                    label: qsTrId("id-steps")
                }
            }

            // The unit sits beside the value: there is no room for a line below.
            Row {
                objectName: "timerPaceRow"
                anchors.horizontalCenter: parent.horizontalCenter
                visible: WorkoutManager.gpsState !== "off"
                spacing: Dims.w(2)

                AdaptiveLabel {
                    id: paceValue
                    text: {
                        var pace = WorkoutManager.currentPace
                        if (!(pace > 0 && pace < 3600))
                            return "--:--"
                        var seconds = Math.floor(pace % 60)
                        return Math.floor(pace / 60) + ":"
                            + (seconds < 10 ? "0" : "") + seconds
                    }
                    basePixelSize: 20
                    font.bold: true
                    color: "#00BCD4"
                }

                AdaptiveLabel {
                    //% "min/km"
                    text: qsTrId("id-pace")
                    basePixelSize: 14
                    color: "#99FFFFFF"
                    anchors.baseline: paceValue.baseline
                }
            }
        }
    }
}
