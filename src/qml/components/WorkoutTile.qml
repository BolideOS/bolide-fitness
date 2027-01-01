import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0

// A sport as a round icon button with its name below. The whole tile takes
// the tap, not just the circle.
MouseArea {
    id: tile

    property var workout: ({})
    property string name: workout.name || ""
    property bool pinned: false

    implicitHeight: label.y + label.implicitHeight

    Rectangle {
        id: circle
        anchors.horizontalCenter: parent.horizontalCenter
        width: Dims.l(21)
        height: width
        radius: width / 2
        color: tile.pressed ? Qt.lighter(tile.workout.color || "#546E7A", 1.4)
                            : (tile.workout.color || "#546E7A")

        Icon {
            objectName: "workoutTileIcon"
            anchors.centerIn: parent
            width: Dims.l(16)
            height: width
            name: tile.workout.icon || "ios-stopwatch"
            color: "white"
        }

        Icon {
            anchors {
                right: parent.right
                top: parent.top
                rightMargin: -Dims.l(3)
                topMargin: -Dims.l(1)
            }
            width: Dims.l(6)
            height: width
            visible: tile.pinned
            name: "ios-star"
            color: "#FFC107"
        }
    }

    AdaptiveLabel {
        id: label
        anchors.top: circle.bottom
        width: parent.width
        text: tile.name
        basePixelSize: 14
        color: AppColors.text
        wrapMode: Text.Wrap
        maximumLineCount: 2
        horizontalAlignment: Text.AlignHCenter
    }
}
