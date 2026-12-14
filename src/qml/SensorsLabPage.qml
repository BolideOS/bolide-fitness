/*
 * SensorsLabPage.qml - Sensors Lab entry page.
 *
 * A compact list of the sensors this watch has and, behind each row, a page
 * with its live values and extras. The Lab is a debugging tool, so it must
 * cost nothing while idle:
 *  - the list starts no sensor and renders from static data;
 *  - a sensor streams only while its page is open, the route is active and
 *    the display is on (SensorsLab gates this; pageVisible follows
 *    routeActive).
 *
 * The folder title is drawn by DetailView, so this page has none.
 */
import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import "components"

Item {
    id: root
    objectName: "sensorsLabPage"

    readonly property bool routeActive:
        parent && parent.routeActive ? true : false
    property string openId: ""

    function resetView()
    {
        closeSensor()
    }

    function openSensor(sensorId)
    {
        if (SensorsLab.openSensor(sensorId))
            openId = sensorId
    }

    function closeSensor()
    {
        SensorsLab.closeSensor()
        openId = ""
        listView.resetView()
    }

    function refreshList()
    {
        if (routeActive && openId === "")
            SensorsLab.ensureSensors()
    }

    Rectangle {
        anchors.fill: parent
        color: "#000000"
    }

    // Streaming is allowed only while this page is the active route.
    Binding {
        target: SensorsLab
        property: "pageVisible"
        value: root.routeActive
    }

    // Asking the platform which sensors exist waits for the first frame.
    onRouteActiveChanged: Qt.callLater(refreshList)
    Component.onCompleted: Qt.callLater(refreshList)
    Component.onDestruction: SensorsLab.closeSensor()

    SensorsLabList {
        id: listView
        anchors.fill: parent
        visible: root.openId === ""
        onOpenRequested: root.openSensor(sensorId)
    }

    Loader {
        id: detailLoader
        objectName: "sensorsLabDetailLoader"
        anchors.fill: parent
        active: root.openId !== ""
        sourceComponent: SensorsLabDetail {
            sensorId: root.openId
            onBackRequested: root.closeSensor()
        }
    }
}
