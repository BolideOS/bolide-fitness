import QtQuick 2.9
import org.asteroid.controls 1.0
import org.bolide.ui 1.0

Label {
    property real basePixelSize: 14

    font.pixelSize:
        UiScale.textPx(basePixelSize)
    font.family: UiScale.fontFamily
}
