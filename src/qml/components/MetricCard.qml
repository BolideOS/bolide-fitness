import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitnessui 1.0

/*
 * MetricCard – reusable rounded card that displays a single metric value
 * with optional icon, label, unit, and accent colour.
 *
 * Properties:
 *   metricValue : string   – the value to display large & bold
 *   metricLabel : string   – small caption below the value
 *   metricUnit  : string   – unit suffix (e.g. "bpm", "km")
 *   iconName    : string   – asteroid icon name (empty → no icon)
 *   accentColor : color    – tint for the value & icon
 *   compact     : bool     – when true, use a tighter layout
 */
Item {
    id: card

    property string metricValue: "--"
    property string metricLabel: ""
    property string metricUnit:  ""
    property string iconName:    ""
    property color  accentColor: "#2196F3"
    property bool   compact:     false

    implicitWidth:  Dims.w(42)
    implicitHeight:
        Math.max(
            compact
                ? UiScale.controlPx(56)
                : UiScale.controlPx(72),
            cardValue.implicitHeight
                + cardLabel.implicitHeight
                + Dims.h(3))

    Rectangle {
        anchors.fill: parent
        radius: Dims.l(2)
        color: Qt.rgba(1, 1, 1, 0.06)
        border.width: 0.5
        border.color: Qt.rgba(1, 1, 1, 0.08)
    }

    Column {
        anchors.centerIn: parent
        width: parent.width - Dims.w(4)
        spacing: compact ? 0 : Dims.h(0.5)

        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: Dims.w(1)

            Icon {
                visible: iconName.length > 0
                width: compact ? Dims.l(3) : Dims.l(4)
                height: width
                name: iconName
                color: accentColor
                anchors.verticalCenter: parent.verticalCenter
            }

            AdaptiveLabel {
                id: cardValue
                text: metricValue
                basePixelSize: compact ? 28 : 36
                font.bold: true
                color: accentColor
                anchors.verticalCenter: parent.verticalCenter
                wrapMode: Text.Wrap
            }

            AdaptiveLabel {
                visible: metricUnit.length > 0
                text: metricUnit
                basePixelSize: 14
                color: Qt.lighter(accentColor, 1.4)
                anchors.baseline: parent.children[1].baseline
            }
        }

        AdaptiveLabel {
            id: cardLabel
            visible: metricLabel.length > 0
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width
            text: metricLabel
            basePixelSize: 14
            color: "#80FFFFFF"
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
        }
    }
}
