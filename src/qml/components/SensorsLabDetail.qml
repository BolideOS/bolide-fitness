import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0

// One sensor's page. Everything shown comes from SensorsLab.snapshot, the
// plain data contract, so this file holds layout only. Values update only
// while the manager streams, which is while this page is visible.
Item {
    id: detail
    objectName: "sensorsLabDetail"

    property string sensorId: ""
    signal backRequested()

    readonly property var snap: SensorsLab.snapshot
    readonly property var hero: snap.hero || ({ "text": "--", "unit": "", "caption": "" })
    // Symbols that read as part of the number ("123°", "46%").
    readonly property bool heroUnitGlued:
        hero.unit === "\u00B0" || hero.unit === "%"
    readonly property var values: snap.values || []
    readonly property var extras: snap.extras || []
    readonly property var actions: snap.actions || []
    readonly property var notes: snap.notes || []
    readonly property var calibration: snap.calibration || null
    readonly property var recording: snap.recording || ({ "active": false, "samples": 0, "duration": 0 })
    readonly property string sensorState: snap.state || "idle"
    readonly property real sideMargin: Dims.w(6)
    readonly property color stateColor: {
        switch (sensorState) {
        case "live": return "#66BB6A"
        case "waiting": return "#FFCA28"
        case "idle": return AppColors.textSoft
        default: return "#FFB74D"
        }
    }

    property string recordHint: ""
    property string exportMessage: ""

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

            // Back to the list. The sensor name is this page's only title.
            Rectangle {
                objectName: "sensorsLabBack"
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * detail.sideMargin
                height: Math.max(
                    UiScale.controlPx(32),
                    backTitle.implicitHeight + Dims.h(3))
                radius: Dims.w(3)
                color: backArea.pressed ? AppColors.buttonFillPressed : AppColors.buttonFill
                border.width: 2
                border.color: AppColors.textSoft

                Icon {
                    id: backIcon
                    anchors {
                        left: parent.left
                        leftMargin: Dims.w(2)
                        verticalCenter: parent.verticalCenter
                    }
                    width: Dims.l(6)
                    height: width
                    name: "ios-arrow-back"
                    color: AppColors.text
                }

                AdaptiveLabel {
                    id: backTitle
                    objectName: "sensorsLabTitle"
                    anchors {
                        left: backIcon.right
                        leftMargin: Dims.w(1)
                        right: parent.right
                        rightMargin: Dims.w(3)
                        verticalCenter: parent.verticalCenter
                    }
                    text: detail.snap.title || ""
                    basePixelSize: 15
                    font.bold: true
                    color: AppColors.text
                    elide: Text.ElideRight
                    maximumLineCount: 1
                }

                MouseArea {
                    id: backArea
                    anchors.fill: parent
                    onClicked: detail.backRequested()
                }
            }

            // Current value.
            AdaptiveLabel {
                objectName: "sensorsLabHero"
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * detail.sideMargin
                text: (detail.hero.text || "--")
                    + (detail.heroUnitGlued && detail.hero.text
                       ? detail.hero.unit : "")
                basePixelSize: 34
                font.bold: true
                color: AppColors.text
                horizontalAlignment: Text.AlignHCenter
                maximumLineCount: 1
            }

            AdaptiveLabel {
                objectName: "sensorsLabHeroCaption"
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * detail.sideMargin
                visible: text.length > 0
                text: {
                    var parts = []
                    if (detail.hero.unit && !detail.heroUnitGlued)
                        parts.push(detail.hero.unit)
                    if (detail.hero.caption)
                        parts.push(detail.hero.caption)
                    return parts.join("  ")
                }
                basePixelSize: 14
                color: AppColors.text
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }

            AdaptiveLabel {
                objectName: "sensorsLabState"
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * detail.sideMargin
                text: detail.snap.stateText || ""
                visible: text.length > 0
                basePixelSize: 14
                font.bold: true
                color: detail.stateColor
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
            }

            SensorsLabCalibration {
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * detail.sideMargin
                visible: detail.calibration !== null
                cal: detail.calibration || ({})
            }

            // Actions the sensor offers (Calibrate, sea level, Retry...).
            Flow {
                id: actionFlow
                objectName: "sensorsLabActions"
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * detail.sideMargin
                spacing: Dims.w(2)
                visible: detail.actions.length > 0

                Repeater {
                    model: detail.actions.length

                    SensorsLabButton {
                        readonly property var entry: detail.actions[index] || ({})
                        objectName: "sensorsLabAction-" + (entry.id || "")
                        width: detail.actions.length === 2
                            || (detail.actions.length === 3 && index < 2)
                            ? (actionFlow.width - actionFlow.spacing) / 2
                            : actionFlow.width
                        primary: index === 0
                        text: entry.label || ""
                        onClicked: SensorsLab.perform(entry.id)
                    }
                }
            }

            Column {
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * detail.sideMargin
                visible: detail.values.length > 0

                SensorsLabSection { text: qsTr("Values") }

                Repeater {
                    model: detail.values.length

                    SensorsLabValueRow {
                        readonly property var entry: detail.values[index] || ({})
                        objectName: "sensorsLabValue-" + (entry.key || "")
                        label: entry.label || ""
                        value: entry.text || "--"
                        unit: entry.unit || ""
                    }
                }
            }

            Column {
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * detail.sideMargin
                visible: detail.extras.length > 0

                SensorsLabSection { text: qsTr("Details") }

                Repeater {
                    model: detail.extras.length

                    SensorsLabValueRow {
                        readonly property var entry: detail.extras[index] || ({})
                        objectName: "sensorsLabExtra-" + (entry.key || "")
                        label: entry.label || ""
                        value: entry.text || "--"
                        unit: entry.unit || ""
                    }
                }
            }

            Column {
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * detail.sideMargin
                spacing: Dims.h(1)
                visible: detail.notes.length > 0

                Repeater {
                    model: detail.notes.length

                    AdaptiveLabel {
                        width: parent.width
                        text: detail.notes[index] || ""
                        basePixelSize: 14
                        color: AppColors.textSoft
                        wrapMode: Text.Wrap
                    }
                }
            }

            // Debug recording: a small secondary action.
            Column {
                id: debugColumn
                objectName: "sensorsLabDebug"
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 2 * detail.sideMargin
                spacing: Dims.h(1)

                SensorsLabSection { text: qsTr("Debug") }

                AdaptiveLabel {
                    width: parent.width
                    visible: detail.recording.active
                        || detail.recording.samples > 0
                    text: (detail.recording.active
                           ? qsTr("Recording: %1 samples")
                           : qsTr("%1 samples recorded"))
                        .arg(detail.recording.samples)
                    basePixelSize: 14
                    color: detail.recording.active ? "#EF5350" : AppColors.text
                    wrapMode: Text.Wrap
                }

                SensorsLabButton {
                    objectName: "sensorsLabRecord"
                    compact: true
                    text: detail.recording.active
                        ? qsTr("Stop recording")
                        : qsTr("Record CSV")
                    danger: detail.recording.active
                    onClicked: {
                        detail.exportMessage = ""
                        if (detail.recording.active) {
                            SensorsLab.stopRecording()
                        } else if (SensorsLab.startRecording()) {
                            detail.recordHint = ""
                        } else {
                            detail.recordHint = qsTr(
                                "Recording works while the sensor is streaming.")
                        }
                    }
                }

                SensorsLabButton {
                    objectName: "sensorsLabSave"
                    compact: true
                    visible: !detail.recording.active
                        && detail.recording.samples > 0
                    text: qsTr("Save CSV")
                    onClicked: {
                        var path = SensorsLab.exportCSV()
                        detail.exportMessage = path.length > 0
                            ? qsTr("Saved to %1").arg(path)
                            : qsTr("Could not save the file.")
                    }
                }

                AdaptiveLabel {
                    objectName: "sensorsLabDebugMessage"
                    width: parent.width
                    visible: text.length > 0
                    text: detail.exportMessage.length > 0
                        ? detail.exportMessage : detail.recordHint
                    basePixelSize: 14
                    color: AppColors.text
                    wrapMode: Text.WrapAnywhere
                    maximumLineCount: 4
                    elide: Text.ElideRight
                }
            }
        }
    }
}
