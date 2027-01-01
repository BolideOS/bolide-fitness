pragma Singleton
import QtQuick 2.9

QtObject {
    property bool active: false
    property bool simulated: false
    property bool powerdAvailable: true
    property bool reconciling: false
    property bool displayVisible: true
    property string lastError: ""
    readonly property var recentWorkouts: [{ name: "Run", duration: "0:25" }]
    readonly property var workoutTypes: [
        { id: "run", name: "Run" }, { id: "ride", name: "Ride" },
        { id: "hike", name: "Hike" }, { id: "yoga", name: "Yoga" }
    ]
}
