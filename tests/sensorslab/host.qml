import QtQuick 2.9
import org.bolide.fitnessui 1.0

// Hosts the page the way DetailView does: inside a Loader that carries
// routeActive.
Item {
    width: 320
    height: 360
    property alias loader: pageLoader
    property alias routeActive: pageLoader.routeActive

    Loader {
        id: pageLoader
        anchors.fill: parent
        property bool routeActive: false
        asynchronous: false
    }

    function open(url) { pageLoader.source = url }
    function unload() { pageLoader.source = "" }
    function setTextSize(value) { UiScale.setTextSize(value) }
}
