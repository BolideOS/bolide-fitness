/*
 * WorkoutStartPage.qml – Pre-workout screen for a specific workout type.
 *
 * Layout:
 *   - Workout icon + name
 *   - Start button (full width)
 *   - Power profile and the sensors it uses → WorkoutSettingsPage
 *   - Settings gear icon → WorkoutSettingsPage
 *   - Pin/unpin toggle
 *
 * Swipe right to go back.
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
    objectName: "workoutStartPage"

    function resetView() {
        startFlickable.contentY = 0
    }

    property string workoutTypeId: app.activeWorkoutType || ""
    property var workoutData: {
        var types = WorkoutManager.workoutTypes
        for (var i = 0; i < types.length; i++) {
            if (types[i].id === workoutTypeId)
                return types[i]
        }
        return {}
    }
    property bool isPinned: ScreenRegistry.isWorkoutPinned(workoutTypeId)
    property bool showSettings: false
    readonly property var profile: {
        var id = WorkoutManager.profileDataReady
            ? WorkoutManager.profileForWorkout(workoutTypeId) : ""
        var options = WorkoutManager.profileOptions
        for (var i = 0; i < options.length; ++i) {
            if (options[i].id === id)
                return options[i]
        }
        return null
    }

    // The choice can also be made in Settings, so read it again once the page
    // is on screen.
    Timer {
        interval: 200
        running: true
        onTriggered: WorkoutManager.refreshProfileData()
    }

    function requestBack() {
        if (!showSettings)
            return false
        showSettings = false
        return true
    }

    Rectangle { anchors.fill: parent; color: "#000000" }

    // ── Settings page (overlay) ─────────────────────────────────────────
    Loader {
        id: settingsLoader
        anchors.fill: parent
        active: showSettings
        asynchronous: false
        source: "WorkoutSettingsPage.qml"
        z: 10

        Connections {
            target: settingsLoader.item
            ignoreUnknownSignals: true
            function onBackRequested() {
                showSettings = false
            }
        }
    }

    // ── Main content (visible when settings not shown) ──────────────────
    Flickable {
        id: startFlickable
        anchors.fill: parent
        visible: !showSettings
        clip: true
        contentWidth: width
        contentHeight:
            Math.max(
                height,
                startColumn.implicitHeight
                    + startColumn.topPadding
                    + startColumn.bottomPadding)
        flickableDirection: Flickable.VerticalFlick

        Column {
            id: startColumn
            width: parent.width
            topPadding: Dims.h(4)
            bottomPadding: Dims.h(5)
            spacing: Dims.h(2.5)

            Row {
                width: parent.width * 0.9
                anchors.horizontalCenter:
                    parent.horizontalCenter
                spacing: Dims.w(3)

                Icon {
                    id: workoutTypeIcon
                    anchors.verticalCenter:
                        parent.verticalCenter
                    width: Dims.l(12)
                    height: width
                    name:
                        workoutData.icon
                        || "ios-run"
                    color: AppColors.accent
                }

                AdaptiveLabel {
                    anchors.verticalCenter:
                        parent.verticalCenter
                    width:
                        parent.width
                            - workoutTypeIcon.width
                            - parent.spacing
                    text: workoutData.name || ""
                    basePixelSize: 20
                    font.bold: true
                    color: AppColors.text
                    wrapMode: Text.Wrap
                }
            }

            Rectangle {
                id: startButton
                objectName: "workoutStartButton"
                anchors.horizontalCenter:
                    parent.horizontalCenter
                width: parent.width * 0.9
                height:
                    Math.max(
                        UiScale.controlPx(84),
                        Dims.h(27))
                radius: Dims.l(6)
                color:
                    startMouse.enabled
                        ? (startMouse.pressed
                           ? AppColors.primaryFillPressed
                           : AppColors.primaryFill)
                        : AppColors.buttonFill

                AdaptiveLabel {
                    anchors.centerIn: parent
                    width: parent.width - Dims.w(6)
                    //% "Start"
                    text: qsTrId("id-start")
                    basePixelSize: 28
                    font.bold: true
                    color: startMouse.enabled ? AppColors.primaryText : AppColors.textSoft
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                MouseArea {
                    id: startMouse
                    anchors.fill: parent
                    enabled: WorkoutManager.canMutate
                    onClicked:
                        WorkoutManager.startWorkout(
                            workoutTypeId)
                }
            }

            // Power profile: what this workout measures. Tap to change it.
            Rectangle {
                objectName: "workoutProfileButton"
                anchors.horizontalCenter:
                    parent.horizontalCenter
                width: parent.width * 0.9
                height:
                    Math.max(
                        UiScale.controlPx(60),
                        profileColumn.implicitHeight
                            + Dims.h(3))
                radius: Dims.l(4)
                color:
                    profileMouse.pressed
                        ? AppColors.buttonFillPressed : AppColors.buttonFill

                Column {
                    id: profileColumn
                    anchors.centerIn: parent
                    width: parent.width - Dims.w(6)
                    spacing: Dims.h(1)

                    AdaptiveLabel {
                        width: parent.width
                        text:
                            root.profile
                                ? root.profile.name
                                : (WorkoutManager.profileDataReady
                                    ? qsTr("Choose a power profile")
                                    : qsTr("Loading…"))
                        basePixelSize: 16
                        color: AppColors.text
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                    }

                    Row {
                        objectName: "workoutSensorIcons"
                        anchors.horizontalCenter:
                            parent.horizontalCenter
                        spacing: Dims.w(4)
                        visible: !!root.profile

                        Repeater {
                            model: [
                                {
                                    icon: "ios-walk",
                                    used: true
                                },
                                {
                                    icon: "ios-heart-outline",
                                    used: !!root.profile
                                        && root.profile.heart_rate
                                },
                                {
                                    icon: "ios-navigate-outline",
                                    used: !!root.profile
                                        && root.profile.gps
                                }
                            ]

                            Icon {
                                width: Dims.l(7)
                                height: width
                                visible: modelData.used
                                name: modelData.icon
                                color: AppColors.accent
                            }
                        }
                    }
                }

                MouseArea {
                    id: profileMouse
                    anchors.fill: parent
                    onClicked: showSettings = true
                }
            }

            Row {
                anchors.horizontalCenter:
                    parent.horizontalCenter
                spacing: Dims.w(5)

                Item {
                    objectName:
                        "workoutSettingsButton"
                    width: UiScale.controlPx(64)
                    height:
                        UiScale.controlPx(76)
                    Column {
                        anchors.fill: parent
                        spacing: Dims.h(0.5)

                        Icon {
                            anchors.horizontalCenter:
                                parent.horizontalCenter
                            width: Dims.l(7)
                            height: width
                            name: "ios-settings-outline"
                            color: AppColors.textSoft
                        }

                        AdaptiveLabel {
                            width: parent.width
                            text: qsTrId("id-settings")
                            basePixelSize: 14
                            color: AppColors.textSoft
                            horizontalAlignment:
                                Text.AlignHCenter
                            wrapMode: Text.Wrap
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        onClicked: showSettings = true
                    }
                }

                Item {
                    objectName: "workoutPinButton"
                    width: UiScale.controlPx(64)
                    height:
                        UiScale.controlPx(76)
                    Column {
                        anchors.fill: parent
                        spacing: Dims.h(0.5)

                        Icon {
                            anchors.horizontalCenter:
                                parent.horizontalCenter
                            width: Dims.l(7)
                            height: width
                            name:
                                isPinned
                                    ? "ios-star"
                                    : "ios-star-outline"
                            color:
                                isPinned
                                    ? "#FFC107"
                                    : AppColors.textSoft
                        }

                        AdaptiveLabel {
                            width: parent.width
                            text:
                                isPinned
                                    ? qsTr("Unpin")
                                    : qsTr("Pin")
                            basePixelSize: 14
                            color:
                                isPinned
                                    ? "#FFC107"
                                    : AppColors.textSoft
                            horizontalAlignment:
                                Text.AlignHCenter
                            wrapMode: Text.Wrap
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        onClicked: {
                            if (isPinned)
                                ScreenRegistry.unpinWorkout(
                                    workoutTypeId)
                            else
                                ScreenRegistry.pinWorkout(
                                    workoutTypeId)
                            isPinned =
                                ScreenRegistry.isWorkoutPinned(
                                    workoutTypeId)
                        }
                    }
                }
            }
        }
    }
}
