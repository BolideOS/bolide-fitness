import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import "components"

Item {
    id: workoutActivePage
    objectName: "workoutActivePage"

    property bool isPaused: WorkoutManager.paused
    property var dataScreens: WorkoutManager.dataScreensForWorkout(WorkoutManager.workoutType)

    // ── Swipeable data screens (vertical scroll) ─────────────────────────
    PathView {
        id: dataScreensView
        objectName: "workoutDataScreensView"
        anchors.fill: parent
        snapMode: PathView.SnapOneItem
        highlightRangeMode: PathView.StrictlyEnforceRange
        preferredHighlightBegin: 0.5
        preferredHighlightEnd: 0.5
        flickDeceleration: 3000
        pathItemCount: 3
        interactive: true
        currentIndex: 0

        path: Path {
            startX: workoutActivePage.width / 2
            startY: -workoutActivePage.height * 0.5

            PathLine {
                x: workoutActivePage.width / 2
                y: workoutActivePage.height * 1.5
            }
        }

        model: dataScreens

        delegate: Item {
            width: dataScreensView.width
            height: dataScreensView.height
            opacity: PathView.isCurrentItem ? 1.0 : 0.3
            scale: PathView.isCurrentItem ? 1.0 : 0.85

            Behavior on opacity { NumberAnimation { duration: 200 } }
            Behavior on scale { NumberAnimation { duration: 200 } }

            Loader {
                property var screenDefinition:
                    WorkoutManager.dataScreenDefinition(
                        modelData)
                anchors.fill: parent
                source:
                    screenDefinition.qml_source || ""
            }
        }
    }

    // ── Screen indicator dots (right side, vertical) ────────────────────
    Column {
        anchors {
            right: parent.right
            rightMargin: Dims.w(2)
            verticalCenter: parent.verticalCenter
        }
        spacing: Dims.h(1)
        z: 10

        Repeater {
            model: dataScreensView.count

            Rectangle {
                width: Dims.w(1.5)
                height: index === dataScreensView.currentIndex ? Dims.h(4) : Dims.h(2)
                radius: width / 2
                color: index === dataScreensView.currentIndex ? "white" : "#40FFFFFF"
                Behavior on height {
                    NumberAnimation { duration: 150; easing.type: Easing.OutQuad }
                }
            }
        }
    }

    // ── Bottom controls overlay ─────────────────────────────────────────
    Item {
        id: controlsOverlay
        anchors {
            left: parent.left
            right: parent.right
            bottom: parent.bottom
        }
        height:
            Math.max(
                Dims.h(20),
                Math.max(
                    pauseControl.implicitHeight,
                    stopControl.implicitHeight)
                    + Dims.h(4))
        z: 10

        Rectangle {
            anchors.fill: parent
            color: "#000000"
            opacity: 0.6
        }

        Row {
            anchors.centerIn: parent
            spacing: Dims.w(8)

            // Pause / Resume
            Column {
                id: pauseControl
                width: UiScale.controlPx(72)
                spacing: Dims.h(1)

                IconButton {
                    objectName: "workoutPauseButton"
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: UiScale.controlPx(56)
                    height: UiScale.controlPx(56)
                    iconName: isPaused ? "ios-play-outline" : "ios-pause-outline"
                    iconColor: "white"
                    enabled: WorkoutManager.canMutate
                    onClicked: {
                        if (isPaused) WorkoutManager.resumeWorkout()
                        else WorkoutManager.pauseWorkout()
                    }
                }

                AdaptiveLabel {
                    width: parent.width
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: isPaused ? qsTrId("id-resume") : qsTrId("id-pause")
                    basePixelSize: 14
                    color: "white"
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }
            }

            // Stop
            Column {
                id: stopControl
                width: UiScale.controlPx(72)
                spacing: Dims.h(1)

                IconButton {
                    objectName: "workoutStopButton"
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: UiScale.controlPx(56)
                    height: UiScale.controlPx(56)
                    iconName: "ios-square-outline"
                    iconColor: "#FF5252"
                    enabled: WorkoutManager.canMutate
                    onClicked: stopRemorse.start()
                }

                AdaptiveLabel {
                    width: parent.width
                    anchors.horizontalCenter: parent.horizontalCenter
                    //% "Stop"
                    text: qsTrId("id-stop")
                    basePixelSize: 14
                    color: "#FF5252"
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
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
