import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0
import "components"

Item {
    id: workoutActivePage
    objectName: "workoutActivePage"

    property bool isPaused: WorkoutManager.paused
    property var dataScreens: WorkoutManager.dataScreensForWorkout(WorkoutManager.workoutType)

    Rectangle {
        anchors.fill: parent
        color: "#000000"
    }

    // ── Data screens: one per page, swiped vertically ───────────────────
    ListView {
        id: dataScreensView
        objectName: "workoutDataScreensView"
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            bottom: controlBar.top
        }
        clip: true
        snapMode: ListView.SnapOneItem
        highlightRangeMode: ListView.StrictlyEnforceRange
        preferredHighlightBegin: 0
        preferredHighlightEnd: 0
        highlightMoveDuration: 200
        boundsBehavior: Flickable.StopAtBounds
        // Keep every screen built, so a swipe never waits for one.
        cacheBuffer: height * 4

        model: workoutActivePage.dataScreens

        delegate: Item {
            width: dataScreensView.width
            height: dataScreensView.height

            Loader {
                property var screenDefinition:
                    WorkoutManager.dataScreenDefinition(
                        modelData)
                anchors.fill: parent
                // Off-screen graphs do not repaint.
                visible: Math.abs(parent.y - dataScreensView.contentY)
                         < parent.height
                source:
                    screenDefinition.qml_source || ""
            }
        }
    }

    // ── Screen indicator dots (right side, vertical) ────────────────────
    Column {
        anchors {
            right: parent.right
            rightMargin: Dims.w(1)
            verticalCenter: dataScreensView.verticalCenter
        }
        spacing: Dims.h(1)
        visible: dataScreensView.count > 1

        Repeater {
            model: dataScreensView.count

            Rectangle {
                width: Dims.w(1.5)
                height: index === dataScreensView.currentIndex ? Dims.h(4) : Dims.h(2)
                radius: width / 2
                color: index === dataScreensView.currentIndex ? AppColors.accent : AppColors.line
                Behavior on height {
                    NumberAnimation { duration: 150; easing.type: Easing.OutQuad }
                }
            }
        }
    }

    // ── Pause and Stop ──────────────────────────────────────────────────
    Row {
        id: controlBar
        anchors {
            left: parent.left
            right: parent.right
            bottom: parent.bottom
            margins: Dims.w(2)
        }
        height: UiScale.controlPx(48)
        spacing: Dims.w(2)

        Repeater {
            model: ["pause", "stop"]

            Rectangle {
                id: controlButton
                readonly property bool stops: modelData === "stop"
                width: (controlBar.width - controlBar.spacing) / 2
                height: controlBar.height
                radius: height / 3
                color: stops ? AppColors.dangerFill : AppColors.buttonFill
                opacity: controlArea.enabled
                         ? (controlArea.pressed ? 0.6 : 1.0) : 0.4

                Row {
                    anchors.centerIn: parent
                    spacing: Dims.w(1.5)

                    Icon {
                        id: controlIcon
                        anchors.verticalCenter: parent.verticalCenter
                        width: UiScale.controlPx(16)
                        height: width
                        name: stops ? "ios-square"
                            : isPaused ? "ios-play" : "ios-pause"
                        color: stops ? AppColors.dangerText : AppColors.text
                    }

                    AdaptiveLabel {
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(implicitWidth,
                                        controlButton.width - controlIcon.width
                                        - parent.spacing - Dims.w(3))
                        //% "Stop"
                        text: stops ? qsTrId("id-stop")
                            : isPaused ? qsTrId("id-resume")
                                       : qsTrId("id-pause")
                        basePixelSize: 15
                        font.bold: true
                        color: stops ? AppColors.dangerText : AppColors.text
                    }
                }

                MouseArea {
                    id: controlArea
                    objectName: stops ? "workoutStopButton"
                                      : "workoutPauseButton"
                    anchors.fill: parent
                    enabled: WorkoutManager.canMutate
                             && (stops || !WorkoutManager.starting)
                    onClicked: {
                        if (stops)
                            stopRemorse.start()
                        else if (isPaused)
                            WorkoutManager.resumeWorkout()
                        else
                            WorkoutManager.pauseWorkout()
                    }
                }
            }
        }
    }

    RemorseTimer {
        id: stopRemorse
        //% "Stopping..."
        action: qsTrId("id-stopping")
        onTriggered: WorkoutManager.stopWorkout()
    }
}
