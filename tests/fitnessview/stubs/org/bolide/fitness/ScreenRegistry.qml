pragma Singleton
import QtQuick 2.9

QtObject {
    readonly property var folders: [
        { id: "workouts", type: "workout", name: "Workouts" },
        { id: "health", type: "glance", name: "Health" },
        { id: "sleep", type: "glance", name: "Sleep" }
    ]
    readonly property int folderCount: folders.length
    readonly property var pinnedWorkouts: ["run", "ride", "hike", "yoga"]

    readonly property var healthScreens: [
        { id: "body-metrics", qmlSource: "Screen.qml" },
        { id: "readiness", qmlSource: "Screen.qml" },
        { id: "trends", qmlSource: "Screen.qml" },
        { id: "heart-rate-history", qmlSource: "Screen.qml" },
        { id: "steps-history", qmlSource: "Screen.qml" }
    ]
    readonly property var sleepScreens: [
        { id: "sleep-overview", qmlSource: "Screen.qml" }
    ]

    function folder(folderId) {
        for (var i = 0; i < folders.length; i++) {
            if (folders[i].id === folderId)
                return folders[i]
        }
        return ({})
    }

    function screens(folderId) {
        if (folderId === "health")
            return healthScreens.slice()
        if (folderId === "sleep")
            return sleepScreens
        return []
    }

    function folderForScreen(screenId) {
        var ids = ["health", "sleep"]
        for (var f = 0; f < ids.length; f++) {
            var list = screens(ids[f])
            for (var i = 0; i < list.length; i++) {
                if (list[i].id === screenId)
                    return ids[f]
            }
        }
        return ""
    }
}
