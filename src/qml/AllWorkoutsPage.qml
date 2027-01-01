/*
 * AllWorkoutsPage.qml – Full list of all workout types.
 *
 * Scrollable grid of all workout types as round icon buttons. Tap to go to
 * WorkoutStartPage for that type. Used as the L2 content for the
 * Workout folder. A star marks the ones pinned to the first page.
 *
 * Swipe right to go back to L1.
 */
import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0
import "components"

Item {
    id: root
    objectName: "allWorkoutsPage"

    function resetView() {
        allWorkoutsFlickable.contentY = 0
    }

    property var workoutTypes: WorkoutManager.workoutTypes

    Rectangle { anchors.fill: parent; color: "#000000" }

    // ── Header ──────────────────────────────────────────────────────────
    AdaptiveLabel {
        id: header
        objectName: "allWorkoutsTitle"
        anchors {
            horizontalCenter: parent.horizontalCenter
            top: parent.top
            topMargin: Dims.h(4)
        }
        width: parent.width * 0.82
        //% "All Workouts"
        text: qsTrId("id-all-workouts")
        basePixelSize: 18
        font.bold: true
        color: AppColors.text
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        z: 2
    }

    // ── Workout types ─────────────────────────────────────────
    Flickable {
        id: allWorkoutsFlickable
        anchors {
            top: header.bottom
            topMargin: Dims.h(2)
            left: parent.left
            right: parent.right
            bottom: parent.bottom
            bottomMargin: Dims.h(2)
        }
        contentHeight: typeGrid.height + Dims.h(6)
        clip: true

        Grid {
            id: typeGrid
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width * 0.96
            columns: 3
            rowSpacing: Dims.h(2)

            Repeater {
                objectName: "workoutTypeRepeater"
                model: workoutTypes

                WorkoutTile {
                    objectName: "workoutType-" + modelData.id
                    width: typeGrid.width / 3
                    height: implicitHeight
                    workout: modelData
                    pinned: ScreenRegistry.pinnedWorkouts.indexOf(modelData.id) >= 0
                    onClicked: app.enterWorkoutStart(modelData.id)
                }
            }
        }
    }
}
