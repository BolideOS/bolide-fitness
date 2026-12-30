import QtQuick 2.9
import org.asteroid.utils 1.0
import org.bolide.fitnessui 1.0

// One number of a running workout with its unit below. Takes the full height
// of its row, so the units of neighbours of different sizes line up.
Item {
    property alias value: valueLabel.text
    property alias label: unitLabel.text
    property alias valueColor: valueLabel.color
    property alias valueSize: valueLabel.basePixelSize

    implicitHeight: valueLabel.implicitHeight + unitLabel.implicitHeight

    AdaptiveLabel {
        id: valueLabel
        anchors.bottom: unitLabel.top
        width: parent.width
        basePixelSize: 24
        font.bold: true
        color: "white"
        horizontalAlignment: Text.AlignHCenter
    }

    AdaptiveLabel {
        id: unitLabel
        anchors.bottom: parent.bottom
        width: parent.width
        basePixelSize: 14
        color: "#99FFFFFF"
        horizontalAlignment: Text.AlignHCenter
        elide: Text.ElideRight
    }
}
