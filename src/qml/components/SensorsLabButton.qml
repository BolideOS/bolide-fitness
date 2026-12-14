import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitnessui 1.0

// A large, always-enabled touch target of the Sensors Lab. It never greys
// out: when an action cannot run, the page explains why after the tap.
Rectangle {
    id: button

    property string text: ""
    property bool primary: false
    property bool danger: false
    property bool compact: false
    readonly property real basePixelSize: compact ? 12 : 14
    signal clicked()

    width: parent ? parent.width : 0
    height: Math.max(
        UiScale.controlPx(compact ? 30 : 36),
        label.implicitHeight + Dims.h(3))
    radius: Dims.w(3)
    color: area.pressed
        ? (danger ? "#7F0000" : (primary ? "#0D47A1" : "#4A4A4A"))
        : (danger ? "#B71C1C" : (primary ? "#1565C0" : "#2E2E2E"))
    border.width: 2
    border.color: danger ? "#EF5350" : (primary ? "#64B5F6" : "#9E9E9E")

    AdaptiveLabel {
        id: label
        anchors {
            left: parent.left
            right: parent.right
            verticalCenter: parent.verticalCenter
            leftMargin: Dims.w(2)
            rightMargin: Dims.w(2)
        }
        text: button.text
        basePixelSize: button.basePixelSize
        font.bold: true
        color: "#FFFFFF"
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
        maximumLineCount: 1
    }

    MouseArea {
        id: area
        anchors.fill: parent
        onClicked: button.clicked()
    }
}
