import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import "components"

Item {
    id: settingsPage
    objectName: "workoutSettingsPage"

    function resetView() {
        workoutSettingsFlickable.contentY = 0
    }

    property string selectedProfile: "balanced"

    Component.onCompleted: {
        applyMappedProfile()
    }

    Connections {
        target: WorkoutManager
        function onProfileDataChanged() {
            applyMappedProfile()
        }
    }

    function applyMappedProfile() {
        var mappedProfile =
            WorkoutManager.profileForWorkout(app.activeWorkoutType)
        if (mappedProfile)
            selectedProfile = mappedProfile
    }

    Flickable {
        id: workoutSettingsFlickable
        anchors.fill: parent
        contentHeight: settingsColumn.height + Dims.h(12)
        flickableDirection: Flickable.VerticalFlick
        clip: true

        Column {
            id: settingsColumn
            width: parent.width
            topPadding: Dims.h(12)
            bottomPadding: Dims.h(8)
            spacing: Dims.h(3)

            // ── Section: Power Profile ──────────────────────────────────
            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                //% "Power Profile"
                text: qsTrId("id-power-profile")
                basePixelSize: 16
                font.bold: true
                color: "#2196F3"
            }

            Repeater {
                model: WorkoutManager.profileOptions

                delegate: Rectangle {
                    objectName:
                        "workoutProfile-"
                        + (modelData.id || "")
                    width: parent.width - Dims.w(8)
                    anchors.horizontalCenter: parent.horizontalCenter
                    height:
                        Math.max(
                            UiScale.controlPx(64),
                            profileName.implicitHeight
                                + profileDescription.implicitHeight
                                + Dims.h(4))
                    radius: Dims.l(2)
                    color: selectedProfile === modelData.id ? Qt.rgba(1, 1, 1, 0.12) : "transparent"
                    border.width: selectedProfile === modelData.id ? 1 : 0
                    border.color: modelData.color || "#2196F3"

                    Row {
                        anchors.fill: parent
                        anchors.margins: Dims.w(3)
                        spacing: Dims.w(2)

                        Rectangle {
                            width: Dims.l(2)
                            height: Dims.l(2)
                            radius: width / 2
                            color: modelData.color || "#2196F3"
                            anchors.verticalCenter: parent.verticalCenter
                        }

                        Column {
                            width:
                                parent.width
                                    - Dims.w(8)
                                    - parent.spacing
                                    - Dims.l(2)
                            anchors.verticalCenter: parent.verticalCenter

                            AdaptiveLabel {
                                id: profileName
                                width: parent.width
                                text: modelData.name
                                basePixelSize: 14
                                font.bold: true
                                color: "white"
                                wrapMode: Text.Wrap
                            }

                            AdaptiveLabel {
                                id: profileDescription
                                width: parent.width
                                text: modelData.desc || modelData.id || ""
                                basePixelSize: 14
                                color: "#80FFFFFF"
                                wrapMode: Text.Wrap
                            }
                        }
                    }

                    AdaptiveLabel {
                        width: parent.width - Dims.w(8)
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: !WorkoutManager.profileDataReady
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        color: "#80FFFFFF"
                        basePixelSize: 14
                        text: qsTr("Loading...")
                    }

                    MouseArea {
                        anchors.fill: parent
                        enabled: WorkoutManager.canMutate
                        onClicked: {
                            if (WorkoutManager.setProfileForWorkout(
                                    app.activeWorkoutType, modelData.id))
                                selectedProfile = modelData.id
                        }
                    }
                }
            }

            // ── Section: HR Zones ───────────────────────────────────────
            Item { width: 1; height: Dims.h(4) } /* spacer */

            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                //% "Heart-Rate Zones"
                text: qsTrId("id-hr-zones")
                basePixelSize: 16
                font.bold: true
                color: "#F44336"
            }

            /* Zone threshold list */
            Repeater {
                model: 5

                delegate: Row {
                    width: parent.width - Dims.w(8)
                    anchors.horizontalCenter: parent.horizontalCenter
                    height:
                        Math.max(
                            UiScale.controlPx(52),
                            zoneName.implicitHeight
                                + Dims.h(2),
                            zoneValue.implicitHeight
                                + Dims.h(2))
                    spacing: Dims.w(2)

                    property var zoneColors: ["#4CAF50", "#8BC34A", "#FFC107", "#FF9800", "#F44336"]
                    property var zoneThresholds: [100, 120, 140, 160, 180]
                    property var zoneNames: [
                        qsTrId("id-zone-warmup"), qsTrId("id-zone-easy"),
                        qsTrId("id-zone-aerobic"), qsTrId("id-zone-threshold"),
                        qsTrId("id-zone-max")
                    ]

                    Rectangle {
                        width: Dims.l(1.5)
                        height: parent.height * 0.6
                        radius: width / 2
                        color: zoneColors[index] || "#888"
                        anchors.verticalCenter: parent.verticalCenter
                    }

                    AdaptiveLabel {
                        id: zoneName
                        width:
                            parent.width
                                - Dims.l(1.5)
                                - zoneValue.implicitWidth
                                - parent.spacing * 2
                        text: zoneNames[index] || ("Zone " + (index + 1))
                        basePixelSize: 14
                        color: "white"
                        anchors.verticalCenter: parent.verticalCenter
                        wrapMode: Text.Wrap
                    }

                    AdaptiveLabel {
                        id: zoneValue
                        text: (zoneThresholds[index] || "--") + " bpm"
                        basePixelSize: 14
                        color: "#80FFFFFF"
                        anchors.verticalCenter: parent.verticalCenter
                    }
                }
            }

            /* Bottom padding for round screens */
            Item { width: 1; height: Dims.h(8) }
        }
    }
}
