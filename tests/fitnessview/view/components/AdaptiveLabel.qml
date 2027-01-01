import QtQuick 2.9

Text {
    property real basePixelSize: 14

    // Roughly the watch's text size, so the pages are as tall as they are there.
    font.pixelSize: basePixelSize * 1.5
}
