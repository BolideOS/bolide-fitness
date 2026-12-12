/*
 * WorkoutFolderPage.qml – Level 1 glance for the Workout folder.
 *
 * Fenix 8 style layout:
 *   - Row of 3-5 pinned workout icons (favorites)
 *   - Divider line
 *   - "All Workouts" button
 *
 * Tapping a pinned workout → WorkoutStartPage
 * Tapping "All Workouts"  → AllWorkoutsPage
 */
import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import "components"

Item {
    id: root
    objectName: "workoutFolderPage"

    property var folderData: parent ? parent.folderData : ({})
    property var pinnedIds: ScreenRegistry.pinnedWorkouts
    property var allTypes: WorkoutManager.workoutTypes

    // Resolve pinned ids to workout type objects
    property var pinnedTypes: {
        var result = []
        for (var i = 0; i < pinnedIds.length; i++) {
            for (var j = 0; j < allTypes.length; j++) {
                if (allTypes[j].id === pinnedIds[i]) {
                    result.push(allTypes[j])
                    break
                }
            }
        }
        return result
    }

    Rectangle { anchors.fill: parent; color: "transparent" }

    Flickable {
        id: workoutFolderFlickable
        anchors.fill: parent
        contentWidth: width
        contentHeight:
            Math.max(
                height,
                folderColumn.implicitHeight
                    + folderColumn.topPadding
                    + folderColumn.bottomPadding)
        clip: true
        flickableDirection: Flickable.VerticalFlick

        Column {
            id: folderColumn
            width: parent.width
            topPadding: Dims.h(5)
            bottomPadding: Dims.h(5)
            spacing: Dims.h(2.5)

            AdaptiveLabel {
                objectName: "workoutFolderTitle"
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width * 0.82
                //% "Workouts"
                text: qsTrId("id-workouts")
                basePixelSize: 20
                font.bold: true
                color: "white"
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
            }

            Flow {
                id: pinnedWorkoutFlow
                objectName: "pinnedWorkoutRow"
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width * 0.94
                spacing: Dims.w(2.5)

                Repeater {
                    objectName: "pinnedWorkoutRepeater"
                    model: pinnedTypes

                    Item {
                        objectName:
                            "pinnedWorkout-"
                            + modelData.id
                        width: UiScale.controlPx(88)
                        height:
                            UiScale.controlPx(96)

                        Rectangle {
                            anchors.fill: parent
                            radius: Dims.w(2)
                            color:
                                pinMouse.pressed
                                    ? "#2E7D32"
                                    : "#1B5E20"
                            border.width: Dims.w(0.5)
                            border.color: "#4CAF50"

                            Behavior on color {
                                ColorAnimation {
                                    duration: 100
                                }
                            }
                        }

                        Column {
                            anchors {
                                fill: parent
                                margins: Dims.w(1)
                            }
                            spacing: Dims.h(0.5)

                            Icon {
                                anchors.horizontalCenter:
                                    parent.horizontalCenter
                                width:
                                    Math.min(
                                        Dims.l(8),
                                        parent.width
                                            * 0.48)
                                height: width
                                name:
                                    modelData.icon
                                    || "ios-fitness-outline"
                                color: "white"
                            }

                            AdaptiveLabel {
                                width: parent.width
                                text:
                                    modelData.id
                                        === "outdoor_run"
                                        ? "Run"
                                        : modelData.name
                                          || ""
                                horizontalAlignment:
                                    Text.AlignHCenter
                                basePixelSize: 14
                                wrapMode: Text.Wrap
                                maximumLineCount: 2
                                color: "white"
                            }
                        }

                        MouseArea {
                            id: pinMouse
                            anchors.fill: parent
                            onClicked:
                                app.enterWorkoutStart(
                                    modelData.id)
                        }
                    }
                }
            }

            Rectangle {
                anchors.horizontalCenter:
                    parent.horizontalCenter
                width: parent.width * 0.7
                height: 1
                color: "#40FFFFFF"
            }

            Item {
                id: allWorkoutsTarget
                objectName: "allWorkoutsButton"
                anchors.horizontalCenter:
                    parent.horizontalCenter
                width: parent.width * 0.76
                height:
                    Math.max(
                        UiScale.controlPx(48),
                        allWorkoutsText.implicitHeight
                            + Dims.h(5))

                Rectangle {
                    anchors.fill: parent
                    radius: height / 2
                    color:
                        allMouse.pressed
                            ? "#1B5E20"
                            : "transparent"
                    border.width: 1
                    border.color: "#40FFFFFF"

                    Behavior on color {
                        ColorAnimation {
                            duration: 100
                        }
                    }
                }

                Row {
                    anchors {
                        centerIn: parent
                    }
                    width:
                        parent.width - Dims.w(8)
                    spacing: Dims.w(2.5)

                    Icon {
                        width: Dims.l(5)
                        height: width
                        name: "ios-list"
                        color: "#80FFFFFF"
                        anchors.verticalCenter:
                            parent.verticalCenter
                    }

                    AdaptiveLabel {
                        id: allWorkoutsText
                        width:
                            parent.width
                                - parent.spacing
                                - Dims.l(5)
                        //% "All Workouts"
                        text: qsTrId(
                            "id-all-workouts")
                        basePixelSize: 14
                        color: "#C0FFFFFF"
                        wrapMode: Text.Wrap
                        horizontalAlignment:
                            Text.AlignHCenter
                        anchors.verticalCenter:
                            parent.verticalCenter
                    }
                }

                MouseArea {
                    id: allMouse
                    anchors.fill: parent
                    onClicked:
                        app.enterAllWorkouts()
                }
            }

            Column {
                width: parent.width * 0.82
                anchors.horizontalCenter:
                    parent.horizontalCenter
                spacing: Dims.h(0.5)
                visible:
                    WorkoutManager.recentWorkouts.length
                        > 0

                AdaptiveLabel {
                    width: parent.width
                    //% "Last workout"
                    text: qsTrId("id-last-workout")
                    basePixelSize: 14
                    color: "#60FFFFFF"
                    wrapMode: Text.Wrap
                    horizontalAlignment:
                        Text.AlignHCenter
                }

                AdaptiveLabel {
                    width: parent.width
                    text: {
                        var recent =
                            WorkoutManager.recentWorkouts
                        if (recent.length > 0) {
                            var w = recent[0]
                            return (w.name || "")
                                + " · "
                                + (w.duration || "")
                        }
                        return ""
                    }
                    basePixelSize: 14
                    color: "#4CAF50"
                    wrapMode: Text.Wrap
                    horizontalAlignment:
                        Text.AlignHCenter
                }
            }
        }
    }
}
