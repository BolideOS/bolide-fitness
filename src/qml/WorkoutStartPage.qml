/*
 * WorkoutStartPage.qml – Pre-workout screen for a specific workout type.
 *
 * Layout:
 *   - Workout name + icon (center)
 *   - Start button (top-right corner)
 *   - Sensor status icons (active sensors for this workout)
 *   - GPS readiness indicator (for GPS workouts)
 *   - Power profile badge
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

            Item {
                width: parent.width
                height:
                    UiScale.controlPx(52)

                Rectangle {
                    id: startButton
                    objectName:
                        "workoutStartButton"
                    anchors {
                        right: parent.right
                        rightMargin: Dims.w(4)
                        verticalCenter:
                            parent.verticalCenter
                    }
                    width:
                        Math.max(
                            UiScale.controlPx(80),
                            startLabel.implicitWidth
                                + Dims.w(8))
                    height:
                        UiScale.controlPx(48)
                    radius: height / 2
                    color:
                        startMouse.enabled
                            ? (startMouse.pressed
                               ? "#2E7D32"
                               : "#4CAF50")
                            : "#555555"

                    Behavior on color {
                        ColorAnimation {
                            duration: 100
                        }
                    }

                    AdaptiveLabel {
                        id: startLabel
                        anchors.centerIn: parent
                        width:
                            parent.width - Dims.w(6)
                        //% "Start"
                        text: qsTrId("id-start")
                        basePixelSize: 14
                        font.bold: true
                        color: "white"
                        horizontalAlignment:
                            Text.AlignHCenter
                        wrapMode: Text.Wrap
                    }

                    MouseArea {
                        id: startMouse
                        anchors.fill: parent
                        enabled:
                            WorkoutManager.canMutate
                        onClicked:
                            WorkoutManager.startWorkout(
                                workoutTypeId)
                    }
                }
            }

            Column {
                width: parent.width * 0.86
                anchors.horizontalCenter:
                    parent.horizontalCenter
                spacing: Dims.h(2)

                Icon {
                    anchors.horizontalCenter:
                        parent.horizontalCenter
                    width: Dims.l(14)
                    height: width
                    name:
                        workoutData.icon
                        || "ios-fitness-outline"
                    color: "#4CAF50"
                }

                AdaptiveLabel {
                    width: parent.width
                    text: workoutData.name || ""
                    basePixelSize: 20
                    font.bold: true
                    color: "white"
                    horizontalAlignment:
                        Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                Flow {
                    width: parent.width
                    anchors.horizontalCenter:
                        parent.horizontalCenter
                    spacing: Dims.w(3)
                    flow: Flow.LeftToRight

                    property var sensors:
                        workoutData.sensors || []

                    Repeater {
                        model: parent.sensors

                        Icon {
                            width: Dims.l(5)
                            height: width
                            name: {
                                switch (modelData) {
                                case "heart_rate":
                                    return "ios-heart-outline"
                                case "gps":
                                    return "ios-navigate-outline"
                                case "barometer":
                                    return "ios-speedometer-outline"
                                case "accelerometer":
                                    return "ios-move"
                                case "step_count":
                                    return "ios-walk"
                                default:
                                    return "ios-radio-button-on"
                                }
                            }
                            color:
                                modelData === "gps"
                                    ? "#FFC107"
                                    : "#80FFFFFF"
                        }
                    }
                }

                Rectangle {
                    anchors.horizontalCenter:
                        parent.horizontalCenter
                    width:
                        Math.min(
                            parent.width,
                            profileLabel.implicitWidth
                                + Dims.w(8))
                    height:
                        Math.max(
                            profileLabel.implicitHeight
                                + Dims.h(3),
                            Dims.h(5))
                    radius: height / 2
                    color: "#20FFFFFF"

                    AdaptiveLabel {
                        id: profileLabel
                        width:
                            parent.width - Dims.w(6)
                        anchors.centerIn: parent
                        text: {
                            if (!WorkoutManager.profileDataReady)
                                return qsTr("Loading...")
                            var pid =
                                WorkoutManager.profileForWorkout(
                                    workoutTypeId)
                            switch (pid) {
                            case "low_power":
                                return qsTrId("id-low-power")
                            case "balanced":
                                return qsTrId("id-balanced")
                            case "high_perf":
                                return qsTrId("id-high-perf")
                            case "ultra":
                                return qsTrId("id-ultra")
                            default:
                                var options =
                                    WorkoutManager.profileOptions
                                for (var i = 0;
                                     i < options.length; ++i) {
                                    if (options[i].id === pid
                                            && options[i].name)
                                        return options[i].name
                                }
                                return pid
                                    || qsTrId("id-balanced")
                            }
                        }
                        basePixelSize: 14
                        color: "#B0FFFFFF"
                        wrapMode: Text.Wrap
                        horizontalAlignment:
                            Text.AlignHCenter
                    }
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
                            color: "#80FFFFFF"
                        }

                        AdaptiveLabel {
                            width: parent.width
                            text: qsTrId("id-settings")
                            basePixelSize: 14
                            color: "#80FFFFFF"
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
                                    : "#80FFFFFF"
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
                                    : "#80FFFFFF"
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
