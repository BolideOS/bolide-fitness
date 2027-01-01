import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0

// Compass calibration guidance: a figure 8, one segment per 45 degree
// heading sector the watch has been turned through, and the sensor's own
// accuracy level. The Calibrate button itself is a page action.
Rectangle {
    id: panel
    objectName: "sensorsLabCalibrationPanel"

    property var cal: ({})
    readonly property string calState: cal.state || "idle"
    readonly property var sectors: cal.sectors || []

    width: parent ? parent.width : 0
    height: content.implicitHeight + Dims.h(4)
    radius: Dims.w(3)
    color: AppColors.rowFill
    border.width: 2
    border.color: calState === "done"
        ? "#66BB6A"
        : (calState === "collecting" ? AppColors.accent : AppColors.line)

    Column {
        id: content
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            margins: Dims.w(3)
        }
        spacing: Dims.h(1.5)

        Item {
            width: parent.width
            height: Dims.h(16)

            Rectangle {
                width: parent.height
                height: width
                radius: width / 2
                x: parent.width / 2 - width * 0.94
                color: "transparent"
                border.width: 4
                border.color: panel.calState === "done" ? "#66BB6A" : AppColors.text
            }
            Rectangle {
                width: parent.height
                height: width
                radius: width / 2
                x: parent.width / 2 - width * 0.06
                color: "transparent"
                border.width: 4
                border.color: panel.calState === "done" ? "#66BB6A" : AppColors.text
            }
        }

        Row {
            id: segments
            objectName: "sensorsLabCalibrationSegments"
            width: parent.width
            spacing: Dims.w(1)

            Repeater {
                model: 8
                Rectangle {
                    width: (segments.width - 7 * segments.spacing) / 8
                    height: Dims.h(3)
                    radius: Dims.w(0.8)
                    color: panel.sectors[index] ? "#66BB6A" : AppColors.trackFill
                }
            }
        }

        AdaptiveLabel {
            objectName: "sensorsLabCalibrationGuidance"
            width: parent.width
            text: panel.cal.guidance || ""
            basePixelSize: 14
            color: AppColors.text
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }

        AdaptiveLabel {
            width: parent.width
            text: qsTr("Accuracy: %1").arg(panel.cal.levelText || "")
            basePixelSize: 14
            font.bold: true
            color: AppColors.text
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            maximumLineCount: 1
        }
    }
}
