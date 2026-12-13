pragma Singleton
import QtQuick 2.9

QtObject {
    property bool active: false
    property bool simulated: false
    property bool powerdAvailable: true
    property bool reconciling: false
    property bool displayVisible: true
    property string lastError: ""
}
