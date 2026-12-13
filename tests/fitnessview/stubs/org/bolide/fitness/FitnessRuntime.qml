pragma Singleton
import QtQuick 2.9

// Besides the production surface FitnessView uses, this records which pages
// were instantiated so tests can prove an intermediate page was never built.
QtObject {
    signal glanceRequested(string pageId)

    property int folderPagesBuilt: 0
    property var screensBuilt: []

    function setDisplayVisible(visible) {}

    function reset() {
        folderPagesBuilt = 0
        screensBuilt = []
    }

    function noteScreen(screenId) {
        var list = screensBuilt.slice()
        list.push(screenId)
        screensBuilt = list
    }
}
