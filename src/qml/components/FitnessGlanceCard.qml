import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0

Item {
    id: root
    objectName: "fitnessGlanceCard"

    property var glanceData: ({})
    signal activated(string glanceId)

    property var scaleData: glanceData.scale || ({})
    property var scaleColors: scaleData.colors || []
    property real scaleMarker:
        Math.max(
            0,
            Math.min(
                1,
                Number(scaleData.marker === undefined
                       ? glanceData.progress
                       : scaleData.marker) / 100.0))

    Rectangle {
        anchors.fill: parent
        color: "#050505"
    }

    Column {
        id: content
        clip: true
        anchors {
            fill: parent
            leftMargin: Dims.w(4)
            rightMargin: Dims.w(4)
            topMargin: Dims.h(5)
            bottomMargin: Dims.h(5)
        }
        spacing: Dims.h(1.5)

        Row {
            width: parent.width
            spacing: Dims.w(2)

            Icon {
                visible: name.length > 0
                width: Dims.l(4)
                height: width
                name: glanceData.icon || ""
                color: glanceData.color || "#FFFFFF"
                anchors.verticalCenter: parent.verticalCenter
            }

            AdaptiveLabel {
                text: glanceData.title || ""
                basePixelSize: 14
                font.bold: true
                color: "white"
                anchors.verticalCenter: parent.verticalCenter
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
                width: parent.width
                       - parent.spacing
                       - Dims.l(4)
            }
        }

        Item {
            width: parent.width
            height:
                Math.max(
                    Dims.h(15),
                    valueFlow.implicitHeight
                        + Dims.h(2))

            Flow {
                id: valueFlow
                anchors.centerIn: parent
                width: parent.width
                spacing: Dims.w(2)

                AdaptiveLabel {
                    id: valueLabel
                    text: glanceData.value || "--"
                    basePixelSize:
                        String(
                            glanceData.value
                            || "").length > 8
                            ? 32
                            : 40
                    font.bold: true
                    color: glanceData.available === false
                           ? "#70FFFFFF"
                           : "white"
                    width: Math.min(implicitWidth, valueFlow.width)
                }

                AdaptiveLabel {
                    visible:
                        String(
                            glanceData.unit
                            || "").length > 0
                    text: glanceData.unit || ""
                    basePixelSize: 14
                    color: "#90FFFFFF"
                    width: Math.min(implicitWidth, valueFlow.width)
                }
            }
        }

        Item {
            id: scale
            width: parent.width
            height: Dims.h(7)
            visible:
                glanceData.visualization === "scale"
                && glanceData.available !== false
                && scaleColors.length > 0

            Row {
                id: scaleSegments
                anchors {
                    left: parent.left
                    right: parent.right
                    verticalCenter: parent.verticalCenter
                }
                spacing: Dims.w(1)

                Repeater {
                    model: scaleColors

                    Rectangle {
                        width:
                            (scaleSegments.width
                             - scaleSegments.spacing
                               * Math.max(
                                   0,
                                   scaleColors.length - 1))
                            / Math.max(
                                1, scaleColors.length)
                        height: Dims.h(2.4)
                        radius: height / 2
                        color: modelData
                    }
                }
            }

            Row {
                id: phaseSegments
                width: parent.width
                height: Dims.h(2.4)
                spacing: Dims.w(0.5)
                visible:
                    glanceData.barSegments
                    && glanceData.barSegments.length > 0
                    && glanceData.available !== false

                Repeater {
                    model: glanceData.barSegments || []
                    Rectangle {
                        height: parent.height
                        width:
                            Math.max(
                                Dims.w(0.5),
                                phaseSegments.width
                                    * Math.max(
                                        0,
                                        Number(
                                            modelData.width || 0)))
                        radius: height / 2
                        color: modelData.color || "#666666"
                    }
                }
            }

            Rectangle {
                width: Dims.w(0.8)
                height: Dims.h(5)
                radius: width / 2
                color: "white"
                x: Math.max(
                    0,
                    Math.min(
                        scale.width - width,
                        scaleMarker * scale.width))
                anchors.verticalCenter:
                    parent.verticalCenter
            }
        }

        Rectangle {
            width: parent.width * 0.82
            height: Dims.h(0.4)
            radius: height / 2
            color:
                glanceData.color || "#FFFFFF"
            opacity: 0.55
            visible:
                glanceData.visualization !== "scale"
                && !phaseSegments.visible
        }

        AdaptiveLabel {
            id: glanceLabel
            text: glanceData.label || ""
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            // Never let wrapped text run past the card's bottom edge.
            maximumLineCount:
                Math.max(
                    1,
                    Math.min(
                        2,
                        Math.floor(
                            (content.height - y)
                            / Math.max(1, labelMetrics.height))))
            elide: Text.ElideRight
            basePixelSize: 14
            color:
                glanceData.available === false
                    ? "#70FFFFFF"
                    : (glanceData.color || "#FFFFFF")

            FontMetrics {
                id: labelMetrics
                font: glanceLabel.font
            }
        }

        // The hint is the first thing dropped when large text leaves no room.
        AdaptiveLabel {
            id: hintLabel
            width: parent.width
            visible:
                glanceLabel.y + glanceLabel.height
                + content.spacing + implicitHeight
                <= content.height
            text: glanceData.available === false
                  ? qsTrId("id-no-data")
                  : qsTr("Tap for details")
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            basePixelSize: 14
            color: "#55FFFFFF"
        }
    }

    MouseArea {
        anchors.fill: parent
        onClicked: {
            var pageId =
                glanceData.pageId
                || glanceData.id
                || ""
            root.activated(pageId)
            if (pageId)
                FitnessRuntime.requestGlance(pageId)
        }
    }
}
