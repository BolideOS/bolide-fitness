import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import "components"

Item {
    id: app
    objectName: "fitnessView"

    property bool workoutActive: WorkoutManager.active

    // A host that already knows the target page passes it at creation time
    // (Loader.setSource initial properties) so the view starts on that page
    // instead of building the L1 folder page and navigating afterwards.
    property string initialPageId: ""
    property bool initialReturnToHost: false
    // "workout-start:<type>" opens that workout's start page.
    readonly property string workoutStartPrefix: "workout-start:"
    readonly property string initialWorkoutType: workoutTypeIn(initialPageId)
    readonly property string initialFolderId:
        initialPageId === "workouts" || initialWorkoutType
            ? "workouts"
            : (initialPageId
                ? ScreenRegistry.folderForScreen(initialPageId)
                : "")

    // ── Navigation state machine ────────────────────────────────────────
    // States: "l1" (folder browse), "l2" (detail screens), "workout" (active workout)
    property string navState: initialFolderId ? "l2" : "l1"
    property string activeFolderId: initialFolderId
    property string activeWorkoutType: initialWorkoutType
    property int selectedFolderIndex: 0
    property bool returnToHostOnBack:
        initialFolderId ? initialReturnToHost : false
    // The L1 folder page is built the first time L1 is actually shown.
    property bool folderBuilt: false

    signal glanceBackRequested()
    Connections {
        target: FitnessRuntime
        function onGlanceRequested(pageId) {
            app.openGlance(pageId)
        }
    }

    onNavStateChanged: {
        if (navState === "l1") {
            folderBuilt = true
            restoreFolderPosition()
        }
    }

    Component.onCompleted: {
        FitnessRuntime.setDisplayVisible(visible)
        restoreFolderPosition()
        if (WorkoutManager.active)
            navState = "workout"
        if (navState === "l1")
            folderBuilt = true
    }

    Component.onDestruction:
        FitnessRuntime.setDisplayVisible(false)

    onVisibleChanged:
        FitnessRuntime.setDisplayVisible(visible)

    onWorkoutActiveChanged: {
        if (workoutActive) {
            navState = "workout"
        } else if (navState === "workout") {
            backToL1()
        }
    }

    // ── L1: one demand-instantiated folder + vertical swipe navigation ──
    Item {
        id: folderView
        objectName: "fitnessFolderView"
        anchors {
            fill: parent
            topMargin:
                runtimeStatusBanner.visible
                    ? runtimeStatusBanner.height
                    : 0
        }
        visible: navState === "l1"
        readonly property int count:
            ScreenRegistry.folderCount
        property int currentIndex:
            app.selectedFolderIndex
        readonly property var currentFolder:
            count > 0
                ? ScreenRegistry.folders[
                    Math.max(
                        0,
                        Math.min(
                            currentIndex,
                            count - 1))]
                : ({})
        property real pressY: 0

        function positionViewAtIndex(index) {
            if (count <= 0)
                return
            currentIndex =
                Math.max(
                    0, Math.min(index, count - 1))
            app.selectedFolderIndex =
                currentIndex
        }

        function moveFolder(delta) {
            if (count <= 0)
                return
            positionViewAtIndex(
                (currentIndex + delta + count)
                % count)
        }

        MouseArea {
            anchors.fill: parent
            z: 0
            propagateComposedEvents: true
            onPressed:
                folderView.pressY = mouse.y
            onReleased: {
                var delta =
                    mouse.y - folderView.pressY
                if (Math.abs(delta) >= Dims.h(12)) {
                    folderView.moveFolder(
                        delta < 0 ? 1 : -1)
                } else if (
                    folderView.currentFolder.type
                        !== "workout") {
                    app.enterFolder(
                        folderView.currentFolder.id)
                }
            }
        }

        Loader {
            id: folderLoader
            objectName:
                "fitnessFolderLoader-"
                + (folderView.currentFolder.id
                   || "")
            anchors.fill: parent
            z: 1
            active: app.folderBuilt
            source:
                folderView.currentFolder.type
                    === "workout"
                    ? "WorkoutFolderPage.qml"
                    : "FolderGlance.qml"
            asynchronous: false
            property var folderData:
                folderView.currentFolder
        }
    }

    // ── L1 vertical scroll indicators ───────────────────────────────────
    Column {
        anchors {
            right: parent.right
            rightMargin: Dims.w(2)
            verticalCenter: parent.verticalCenter
        }
        spacing: Dims.h(1)
        visible: navState === "l1"

        Repeater {
            model: ScreenRegistry.folderCount

            Rectangle {
                width: Dims.w(1.5)
                height: index === folderView.currentIndex ? Dims.h(4) : Dims.h(2)
                radius: width / 2
                color: index === folderView.currentIndex ? "white" : "#40FFFFFF"

                Behavior on height {
                    NumberAnimation { duration: 150; easing.type: Easing.OutQuad }
                }
                Behavior on color {
                    ColorAnimation { duration: 150 }
                }
            }
        }
    }

    // ── L2: Detail view (screens within a folder) ───────────────────────
    DetailView {
        id: detailView
        anchors {
            fill: parent
            topMargin:
                runtimeStatusBanner.visible
                    ? runtimeStatusBanner.height
                    : 0
        }
        visible: navState === "l2"
        pendingScreenId:
            app.initialFolderId
                && app.initialPageId !== "workouts"
                && !app.initialWorkoutType
                ? app.initialPageId : ""
        folderId: activeFolderId

        onBackRequested: {
            if (app.returnToHostOnBack) {
                app.returnToHostOnBack = false
                app.glanceBackRequested()
            } else {
                app.backToL1()
            }
        }
    }

    // ── Active workout: full-screen data screens ────────────────────────
    Loader {
        id: workoutActiveLoader
        anchors {
            fill: parent
            topMargin:
                runtimeStatusBanner.visible
                    ? runtimeStatusBanner.height
                    : 0
        }
        active: navState === "workout"
        source: "WorkoutActivePage.qml"
    }

    Rectangle {
        id: runtimeStatusBanner
        anchors {
            top: parent.top
            left: parent.left
            right: parent.right
        }
        height:
            Math.max(
                UiScale.controlPx(44),
                statusMessage.implicitHeight
                    + Dims.h(3))
        color: WorkoutManager.simulated ? "#805D4037" : "#B0440000"
        visible: WorkoutManager.simulated
                 || !WorkoutManager.powerdAvailable
                 || WorkoutManager.lastError.length > 0
                 || LegacyMigration.status.state === "workout_ready_health_contract_missing"
                 || LegacyMigration.status.state === "partial_source"
                 || LegacyMigration.status.state === "source_unavailable"
        z: 100

        AdaptiveLabel {
            id: statusMessage
            objectName: "fitnessRuntimeStatusMessage"
            anchors {
                left: parent.left
                right: parent.right
                leftMargin: Dims.w(2)
                rightMargin: Dims.w(2)
                verticalCenter: parent.verticalCenter
            }
            height: implicitHeight
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.Wrap
            color: "white"
            basePixelSize: 14
            text: {
                if (WorkoutManager.simulated)
                    return "SIMULATED DATA"
                if (WorkoutManager.reconciling)
                    return "Reconciling workout state with bolide-powerd"
                if (!WorkoutManager.powerdAvailable)
                    return WorkoutManager.active
                        ? "bolide-powerd unavailable; workout values are last-known"
                        : "bolide-powerd unavailable"
                if (LegacyMigration.status.state === "workout_ready_health_contract_missing")
                    return "Legacy workouts ready; health migration pending"
                if (LegacyMigration.status.state === "partial_source"
                        || LegacyMigration.status.state === "source_unavailable")
                    return "Legacy fitness data verification incomplete"
                return WorkoutManager.lastError
            }
        }
    }

    // ── Transition animations ───────────────────────────────────────────
    states: [
        State {
            name: "l1"
            when: navState === "l1"
            PropertyChanges { target: folderView; opacity: 1.0; visible: true }
            PropertyChanges { target: detailView; opacity: 0.0 }
        },
        State {
            name: "l2"
            when: navState === "l2"
            PropertyChanges { target: folderView; opacity: 0.0 }
            PropertyChanges { target: detailView; opacity: 1.0; visible: true }
        },
        State {
            name: "workout"
            when: navState === "workout"
            PropertyChanges { target: folderView; opacity: 0.0 }
            PropertyChanges { target: detailView; opacity: 0.0 }
        }
    ]

    transitions: [
        Transition {
            from: "l1"; to: "l2"
            SequentialAnimation {
                NumberAnimation { target: folderView; property: "opacity"; duration: 200 }
                PropertyAction { target: folderView; property: "visible" }
                NumberAnimation { target: detailView; property: "opacity"; duration: 200 }
            }
        },
        Transition {
            from: "l2"; to: "l1"
            SequentialAnimation {
                NumberAnimation { target: detailView; property: "opacity"; duration: 200 }
                PropertyAction { target: detailView; property: "visible" }
                NumberAnimation { target: folderView; property: "opacity"; duration: 200 }
            }
        },
        Transition {
            from: "*"; to: "workout"
            NumberAnimation { properties: "opacity"; duration: 150 }
        },
        Transition {
            from: "workout"; to: "l1"
            SequentialAnimation {
                NumberAnimation { target: workoutActiveLoader; property: "opacity"; duration: 200 }
                NumberAnimation { target: folderView; property: "opacity"; duration: 200 }
            }
        }
    ]

    // ── Functions called by child components ─────────────────────────────
    function enterFolder(folderId) {
        returnToHostOnBack = false
        selectedFolderIndex = folderView.currentIndex
        activeFolderId = folderId
        navState = "l2"
    }

    function enterWorkoutStart(workoutTypeId) {
        returnToHostOnBack = false
        selectedFolderIndex = folderView.currentIndex
        activeWorkoutType = workoutTypeId
        activeFolderId = "workouts"
        navState = "l2"
    }

    function enterAllWorkouts() {
        returnToHostOnBack = false
        selectedFolderIndex = folderView.currentIndex
        activeWorkoutType = ""
        activeFolderId = "workouts"
        navState = "l2"
    }

    function workoutTypeIn(pageId) {
        return pageId.indexOf(workoutStartPrefix) === 0
            ? pageId.slice(workoutStartPrefix.length) : ""
    }

    function openGlance(pageId, returnToHost) {
        returnToHostOnBack = returnToHost === true
        var workoutType = workoutTypeIn(pageId)
        if (workoutType) {
            if (WorkoutManager.active) {
                navState = "workout"
                return true
            }
            enterWorkoutStart(workoutType)
            returnToHostOnBack = returnToHost === true
            return true
        }
        if (pageId === "workouts") {
            enterAllWorkouts()
            returnToHostOnBack = returnToHost === true
            return true
        }
        var folderId =
            ScreenRegistry.folderForScreen(pageId)
        if (!folderId)
            return false
        activeWorkoutType = ""
        // Hand the target to the detail view before it switches folder so the
        // folder opens directly on that screen instead of on screen 0.
        detailView.pendingScreenId = pageId
        activeFolderId = folderId
        navState = "l2"
        detailView.openScreen(pageId)
        Qt.callLater(function() {
            detailView.openScreen(pageId)
        })
        return true
    }

    function backToL1() {
        returnToHostOnBack = false
        activeWorkoutType = ""
        navState = "l1"
        restoreFolderPosition()
    }

    function restoreFolderPosition() {
        var count = ScreenRegistry.folderCount
        if (count <= 0)
            return
        selectedFolderIndex = Math.max(
            0, Math.min(selectedFolderIndex, count - 1))
        folderView.positionViewAtIndex(
            selectedFolderIndex)
    }
}
