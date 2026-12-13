import QtQuick 2.9

// Mirrors how the shell's WorkoutsPage creates the Fitness view: through
// Loader.setSource with initial properties.
Item {
    width: 320
    height: 360
    property alias loader: viewLoader

    Loader {
        id: viewLoader
        anchors.fill: parent
        asynchronous: false
    }

    function open(url, props) {
        viewLoader.setSource(url, props)
    }
}
