import QtQuick 2.9

Item {
    property bool overridesSystemGestures: false

    function setOverridesSystemGestures(enable) {
        overridesSystemGestures = enable
    }
}
