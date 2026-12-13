/*
 * DetailView.qml – Level 2 container for screens within a folder.
 *
 * Vertical PathView for the screens in the active folder.
 * Swipe right (horizontal flick) to go back to L1.
 *
 * For the workout folder, this loads WorkoutStartPage instead.
 */
import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import "components"

Item {
    id: root
    objectName: "detailView"

    property string folderId: ""
    property var screenList: folderId ? ScreenRegistry.screens(folderId) : []
    property string pendingScreenId: ""
    readonly property int currentScreenIndex:
        screenView.currentIndex
    property bool isWorkoutFolder: {
        var f = ScreenRegistry.folder(folderId)
        return f.type === "workout"
    }

    signal backRequested()

    function applyPendingScreen() {
        if (pendingScreenId)
            openScreen(pendingScreenId)
    }

    function openScreen(screenId) {
        pendingScreenId = screenId
        for (var i = 0; i < screenList.length; i++) {
            if (screenList[i].id === screenId) {
                // A PathView that is not populated yet (an asynchronously
                // incubated view) discards the index it is given when its
                // model arrives, and positionViewAtIndex() derives the index
                // from the delegates built so far, which is 0 while there are
                // none. Position first and force the index last, and keep the
                // request until the view reports it. screenView re-applies it
                // after the model reset.
                screenView.positionViewAtIndex(
                    i, PathView.Center)
                screenView.currentIndex = i
                pendingScreenId =
                    screenView.count > i
                        && screenView.currentIndex === i
                        ? "" : screenId
                Qt.callLater(function() {
                    if (screenView.currentItem
                            && typeof
                                screenView.currentItem
                                    .resetLoadedView
                                    === "function")
                        screenView.currentItem
                            .resetLoadedView()
                })
                return true
            }
        }
        return false
    }

    onScreenListChanged: {
        if (pendingScreenId)
            openScreen(pendingScreenId)
    }

    // ── Swipe-right gesture detection for back navigation ───────────────
    MouseArea {
        id: swipeBack
        objectName: "detailBackTarget"
        anchors {
            left: parent.left
            top: parent.top
            bottom: parent.bottom
        }
        width: UiScale.controlPx(52)
        z: 1

        property real startX: 0
        property bool tracking: false

        onPressed: {
            startX = mouse.x
            tracking =
                mouse.x < UiScale.controlPx(48)
            mouse.accepted = tracking
        }

        onPositionChanged: {
            if (tracking && (mouse.x - startX) > Dims.w(25)) {
                tracking = false
                root.requestBack()
            }
        }

        onReleased: tracking = false

        // Pass through to children when not swiping
        propagateComposedEvents: true
        onClicked: mouse.accepted = false
        onDoubleClicked: mouse.accepted = false
        onPressAndHold: mouse.accepted = false
    }

    // ── Back arrow indicator (left edge) ────────────────────────────────
    Item {
        id: backButton
        objectName: "detailBackButtonTarget"
        anchors {
            left: parent.left
            verticalCenter: parent.verticalCenter
        }
        width: UiScale.controlPx(48)
        height: UiScale.controlPx(48)
        z: 2

        Icon {
            anchors.centerIn: parent
            width: Dims.l(5)
            height: width
            name: "ios-arrow-back"
            color: "#40FFFFFF"

            SequentialAnimation on opacity {
                running: root.visible
                         && WorkoutManager.displayVisible
                loops: Animation.Infinite
                NumberAnimation {
                    from: 0.2
                    to: 0.5
                    duration: 1500
                }
                NumberAnimation {
                    from: 0.5
                    to: 0.2
                    duration: 1500
                }
            }
        }

        MouseArea {
            objectName: "detailBackButton"
            anchors.fill: parent
            onClicked: root.requestBack()
        }
    }

    // ── Workout folder: show AllWorkoutsPage or WorkoutStartPage ───────
    Loader {
        id: workoutLoader
        anchors.fill: parent
        active: isWorkoutFolder
        visible: isWorkoutFolder
        source: {
            if (!isWorkoutFolder) return ""
            if (app.activeWorkoutType)
                return "WorkoutStartPage.qml"
            return "AllWorkoutsPage.qml"
        }
        z: 0
    }

    // ── Screen list (vertical scroll) — for non-workout folders ─────────
    PathView {
        id: screenView
        objectName: "detailScreenPathView"
        anchors.fill: parent
        z: 0
        visible: !isWorkoutFolder

        model: screenList
        // The count changes in the middle of the model reset, which then
        // resets the index: apply the request after it has finished.
        onCountChanged: Qt.callLater(root.applyPendingScreen)
        Component.onCompleted: Qt.callLater(root.applyPendingScreen)
        // The dim/scale animation is for scrolling between screens. A freshly
        // built folder must show its current screen at full opacity at once
        // instead of fading it in from the dimmed neighbour look.
        property bool animateDelegates: false
        pathItemCount: 3
        flickDeceleration: 3000
        snapMode: PathView.SnapOneItem
        highlightRangeMode: PathView.StrictlyEnforceRange
        preferredHighlightBegin: 0.5
        preferredHighlightEnd: 0.5
        interactive: screenList.length > 1

        path: Path {
            startX: root.width / 2
            startY: -root.height * 0.5

            PathLine {
                x: root.width / 2
                y: root.height * 1.5
            }
        }

        delegate: Item {
            id: screenDelegate
            width: root.width
            height: root.height
            opacity: PathView.isCurrentItem ? 1.0 : 0.3
            scale: PathView.isCurrentItem ? 1.0 : 0.85
            readonly property bool currentScreen:
                PathView.isCurrentItem
            visible: currentScreen || screenView.moving
            z: currentScreen ? 1 : 0
            readonly property bool routeActive:
                currentScreen
                && root.visible
                && WorkoutManager.displayVisible

            function resetLoadedView() {
                if (detailScreenLoader.item
                        && typeof detailScreenLoader
                            .item.resetView
                            === "function")
                    detailScreenLoader.item
                        .resetView()
            }

            PathView.onIsCurrentItemChanged: {
                if (PathView.isCurrentItem)
                    resetLoadedView()
            }

            Behavior on opacity {
                enabled: screenView.animateDelegates
                NumberAnimation { duration: 200 }
            }
            Behavior on scale {
                enabled: screenView.animateDelegates
                NumberAnimation { duration: 200 }
            }

            Loader {
                id: detailScreenLoader
                objectName:
                    "detailScreenLoader-"
                    + (modelData.id || "")
                property string screenId:
                    modelData.id || ""
                property string screenMetric:
                    modelData.metric || ""
                property bool routeActive:
                    screenDelegate.routeActive
                anchors.fill: parent
                source: modelData.qmlSource || ""
                asynchronous:
                    !screenDelegate.currentScreen
                active: Math.abs(index - screenView.currentIndex) <= 1
                         || screenList.length <= 3
                onStatusChanged: {
                    if (status === Loader.Ready
                            && screenDelegate.currentScreen)
                        parent.resetLoadedView()
                }
            }

            AdaptiveLabel {
                anchors.centerIn: parent
                visible: PathView.isCurrentItem
                         && detailScreenLoader.status === Loader.Loading
                text: qsTr("Loading...")
                color: "#80FFFFFF"
                basePixelSize: 14
            }
        }
    }

    // ── Vertical scroll indicators (right side) ─────────────────────────
    Column {
        anchors {
            right: parent.right
            rightMargin: Dims.w(2)
            verticalCenter: parent.verticalCenter
        }
        spacing: Dims.h(1)
        visible: screenList.length > 1

        Repeater {
            model: screenList.length

            Rectangle {
                width: Dims.w(1.5)
                height: index === screenView.currentIndex ? Dims.h(4) : Dims.h(2)
                radius: width / 2
                color: index === screenView.currentIndex ? "white" : "#40FFFFFF"

                Behavior on height {
                    NumberAnimation { duration: 150; easing.type: Easing.OutQuad }
                }
            }
        }
    }

    // ── Folder name header (shows briefly on entry) ─────────────────────
    AdaptiveLabel {
        id: folderLabel
        anchors {
            horizontalCenter: parent.horizontalCenter
            top: parent.top
            topMargin: Dims.h(3)
        }
        text: {
            var f = ScreenRegistry.folder(folderId)
            return f.name ? qsTrId(f.name) : ""
        }
        basePixelSize: 14
        width: parent.width * 0.7
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        color: "white"
        opacity:
            !isWorkoutFolder
            && folderLabelTimer.running
                ? 0.8
                : 0.0
        z: 3

        Behavior on opacity { NumberAnimation { duration: 300 } }
    }

    Timer {
        id: folderLabelTimer
        interval: 2000
        running: root.visible && WorkoutManager.displayVisible
    }

    onFolderIdChanged: {
        if (folderId) {
            screenView.animateDelegates = false
            screenView.currentIndex = 0
            folderLabelTimer.restart()
            if (pendingScreenId)
                Qt.callLater(
                    function() {
                        openScreen(
                            pendingScreenId)
                    })
            Qt.callLater(
                function() {
                    screenView.animateDelegates = true
                })
        }
    }

    function requestBack() {
        if (isWorkoutFolder
                && workoutLoader.item
                && typeof workoutLoader.item.requestBack === "function"
                && workoutLoader.item.requestBack())
            return
        backRequested()
    }
}
