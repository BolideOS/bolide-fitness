import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0

// A large, always-enabled touch target of the Sensors Lab. It never greys
// out: when an action cannot run, the page explains why after the tap.
Rectangle {
    id: button

    property string text: ""
    property bool primary: false
    property bool danger: false
    property bool compact: false
    readonly property real basePixelSize: 14
    signal clicked()

    width: parent ? parent.width : 0
    height: Math.max(
        UiScale.controlPx(compact ? 36 : 44),
        label.implicitHeight + Dims.h(3))
    radius: Dims.w(3)
    color: area.pressed
        ? (danger ? AppColors.dangerFillPressed : (primary ? AppColors.primaryFillPressed : AppColors.buttonFillPressed))
        : (danger ? AppColors.dangerFill : (primary ? AppColors.primaryFill : AppColors.buttonFill))
    border.width: 2
    border.color: danger ? AppColors.danger : (primary ? AppColors.accent : AppColors.textSoft)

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
        color: button.danger ? AppColors.dangerText
            : (button.primary ? AppColors.primaryText : AppColors.text)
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
