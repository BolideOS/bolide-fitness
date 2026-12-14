import QtQuick 2.9

// Small caption above a group of Sensors Lab rows.
AdaptiveLabel {
    width: parent ? parent.width : 0
    basePixelSize: 11
    font.bold: true
    color: "#90CAF9"
    elide: Text.ElideRight
    maximumLineCount: 1
}
