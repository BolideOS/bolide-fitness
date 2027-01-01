import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0

// The sensor list: one row per sensor this watch really has. It renders from
// static data and starts no sensor; a sensor streams only on its own page.
Item {
    id: list
    objectName: "sensorsLabList"

    signal openRequested(string sensorId)

    readonly property var sensors: SensorsLab.sensors
    readonly property bool ready: SensorsLab.ready
    readonly property string offline: SensorsLab.offlineReason
    readonly property real sideMargin: Dims.w(6)

    function resetView() {
        flick.contentY = 0
    }

    Flickable {
        id: flick
        anchors.fill: parent
        contentHeight: column.height
        flickableDirection: Flickable.VerticalFlick
        clip: true

        Column {
            id: column
            width: flick.width
            topPadding: Dims.h(13)
            bottomPadding: Dims.h(12)
            spacing: Dims.h(1.5)

            AdaptiveLabel {
                objectName: "sensorsLabStatus"
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * list.sideMargin
                text: list.offline.length > 0
                    ? list.offline
                    : (!list.ready
                        ? qsTr("Checking sensors...")
                        : (list.sensors.length === 0
                            ? qsTr("No sensors found on this watch")
                            : (list.sensors.length === 1
                                ? qsTr("1 sensor on this watch")
                                : qsTr("%1 sensors on this watch")
                                    .arg(list.sensors.length))))
                basePixelSize: 14
                color: list.offline.length > 0 ? "#FFB74D" : AppColors.textSoft
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
            }

            SensorsLabButton {
                objectName: "sensorsLabRetry"
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * list.sideMargin
                visible: list.offline.length > 0
                primary: true
                text: qsTr("Retry")
                onClicked: SensorsLab.refreshSensors()
            }

            Repeater {
                model: list.sensors

                Rectangle {
                    id: sensorRow
                    objectName: "sensorsLabRow-" + modelData.id
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: parent.width - 2 * list.sideMargin
                    height: Math.max(
                        UiScale.controlPx(36),
                        rowText.implicitHeight + Dims.h(3))
                    radius: Dims.w(3)
                    color: rowArea.pressed ? AppColors.rowFillActive : AppColors.rowFill
                    border.width: 1
                    border.color: AppColors.line

                    Column {
                        id: rowText
                        anchors {
                            left: parent.left
                            leftMargin: Dims.w(3)
                            right: chevron.left
                            rightMargin: Dims.w(1)
                            verticalCenter: parent.verticalCenter
                        }

                        AdaptiveLabel {
                            width: parent.width
                            text: modelData.title
                            basePixelSize: 14
                            font.bold: true
                            color: AppColors.text
                            elide: Text.ElideRight
                            maximumLineCount: 1
                        }

                        AdaptiveLabel {
                            width: parent.width
                            text: modelData.summary
                            basePixelSize: 14
                            color: AppColors.textSoft
                            elide: Text.ElideRight
                            maximumLineCount: 1
                        }
                    }

                    Icon {
                        id: chevron
                        anchors {
                            right: parent.right
                            rightMargin: Dims.w(2)
                            verticalCenter: parent.verticalCenter
                        }
                        width: Dims.l(6)
                        height: width
                        name: "ios-arrow-forward"
                        color: AppColors.text
                    }

                    MouseArea {
                        id: rowArea
                        anchors.fill: parent
                        onClicked: list.openRequested(modelData.id)
                    }
                }
            }
        }
    }
}
