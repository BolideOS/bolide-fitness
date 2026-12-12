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
            topMargin: Dims.h(3)
            bottomMargin: Dims.h(25)
        }

        Column {
            id: timerContent
            anchors {
                fill: parent
                topMargin: Dims.h(1)
            }
            spacing: Dims.h(1.5)

            Row {
                width: parent.width
                spacing: Dims.w(2)
                height:
                    Math.max(
                        Dims.l(8),
                        timerWorkoutName.implicitHeight,
                        activeProfileLabel.implicitHeight)

                Icon {
                    width: Dims.l(8)
                    height: width
                    name: WorkoutManager.workoutIcon
                    color: "#4CAF50"
                    anchors.verticalCenter:
                        parent.verticalCenter
                }

                AdaptiveLabel {
                    id: timerWorkoutName
                    width:
                        parent.width
                            - Dims.l(8)
                            - activeProfileLabel.width
                            - parent.spacing * 2
                    text: WorkoutManager.workoutName
                    basePixelSize: 14
                    color: "#4CAF50"
                    wrapMode: Text.Wrap
                    anchors.verticalCenter:
                        parent.verticalCenter
                }

                AdaptiveLabel {
                    id: activeProfileLabel
                    width:
                        Math.min(
                            Dims.w(32),
                            implicitWidth)
                    text: WorkoutManager.activeProfileId
                    basePixelSize: 14
                    color: "#70FFFFFF"
                    horizontalAlignment: Text.AlignRight
                    wrapMode: Text.Wrap
                    anchors.verticalCenter:
                        parent.verticalCenter
                }
            }

            Column {
                width: parent.width
                spacing: Dims.h(0.3)

                AdaptiveLabel {
                    anchors.horizontalCenter:
                        parent.horizontalCenter
                    text:
                        formatTime(
                            WorkoutManager.elapsedSeconds)
                    basePixelSize: 52
                    font.bold: true
                    color: "white"
                }

                AdaptiveLabel {
                    anchors.horizontalCenter:
                        parent.horizontalCenter
                    //% "Elapsed Time"
                    text: qsTrId("id-elapsed-time")
                    basePixelSize: 14
                    color: "#80FFFFFF"
                    wrapMode: Text.Wrap
                    horizontalAlignment:
                        Text.AlignHCenter
                }
            }

            Row {
                width: parent.width
                height:
                    Math.max(
                        timerDistanceValue.implicitHeight
                            + timerDistanceLabel.implicitHeight,
                        timerCaloriesValue.implicitHeight
                            + timerCaloriesLabel.implicitHeight,
                        timerStepsValue.implicitHeight
                            + timerStepsLabel.implicitHeight)
                spacing: Dims.w(2)

                Column {
                    width:
                        (parent.width
                         - parent.spacing * 2) / 3
                    spacing: Dims.h(0.3)

                    AdaptiveLabel {
                        id: timerDistanceValue
                        width: parent.width
                        text:
                            (WorkoutManager.distance
                             / 1000).toFixed(2)
                        basePixelSize: 24
                        font.bold: true
                        color: "#2196F3"
                        horizontalAlignment:
                            Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }

                    AdaptiveLabel {
                        id: timerDistanceLabel
                        width: parent.width
                        //% "km"
                        text: qsTrId("id-distance-km")
                        basePixelSize: 14
                        color: "#80FFFFFF"
                        horizontalAlignment:
                            Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }
                }

                Column {
                    width:
                        (parent.width
                         - parent.spacing * 2) / 3
                    spacing: Dims.h(0.3)

                    AdaptiveLabel {
                        id: timerCaloriesValue
                        width: parent.width
                        text:
                            WorkoutManager.calories.toString()
                        basePixelSize: 24
                        font.bold: true
                        color: "#FF9800"
                        horizontalAlignment:
                            Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }

                    AdaptiveLabel {
                        id: timerCaloriesLabel
                        width: parent.width
                        //% "cal"
                        text: qsTrId("id-calories")
                        basePixelSize: 14
                        color: "#80FFFFFF"
                        horizontalAlignment:
                            Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }
                }

                Column {
                    width:
                        (parent.width
                         - parent.spacing * 2) / 3
                    spacing: Dims.h(0.3)

                    AdaptiveLabel {
                        id: timerStepsValue
                        width: parent.width
                        text:
                            WorkoutManager.steps.toString()
                        basePixelSize: 24
                        font.bold: true
                        color: "#9C27B0"
                        horizontalAlignment:
                            Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }

                    AdaptiveLabel {
                        id: timerStepsLabel
                        width: parent.width
                        //% "Steps"
                        text: qsTrId("id-steps")
                        basePixelSize: 14
                        color: "#80FFFFFF"
                        horizontalAlignment:
                            Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }
                }
            }

            Column {
                width: parent.width
                spacing: Dims.h(0.3)

                AdaptiveLabel {
                    anchors.horizontalCenter:
                        parent.horizontalCenter
                    text: {
                        var pace =
                            WorkoutManager.currentPace
                        if (pace > 0 && pace < 3600) {
                            var paceMin =
                                Math.floor(pace / 60)
                            var paceSec =
                                Math.floor(pace % 60)
                            return paceMin + ":"
                                + (paceSec < 10 ? "0" : "")
                                + paceSec
                        }
                        return "--:--"
                    }
                    basePixelSize: 22
                    font.bold: true
                    color: "#00BCD4"
                }

                AdaptiveLabel {
                    anchors.horizontalCenter:
                        parent.horizontalCenter
                    //% "min/km"
                    text: qsTrId("id-pace")
                    basePixelSize: 14
                    color: "#80FFFFFF"
                }
            }
        }

    }
}
