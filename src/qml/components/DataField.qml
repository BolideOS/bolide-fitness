import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitnessui 1.0

/*
 * DataField – compact value + label pair used inside data screens.
 *
 * Properties:
 *   fieldValue  : string  – main text (large, bold)
 *   fieldLabel  : string  – small descriptor
 *   fieldUnit   : string  – optional unit suffix
 *   accentColor : color
 *   fontSize    : real    – base Dims.l factor for value
 */
Item {
    id: dataField

    property string fieldValue:  "--"
    property string fieldLabel:  ""
    property string fieldUnit:   ""
    property color  accentColor: "white"
    property real   fontSize:    28

    implicitWidth:  col.implicitWidth
    implicitHeight: col.implicitHeight

    Column {
        id: col
        anchors.centerIn: parent
        width:
            Math.max(
                valueRow.implicitWidth,
                fieldCaption.implicitWidth)
        spacing: Dims.h(0.3)

        Row {
            id: valueRow
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: Dims.w(0.5)

            AdaptiveLabel {
                text: fieldValue
                basePixelSize: fontSize
                font.bold: true
                color: accentColor
                wrapMode: Text.Wrap
            }

            AdaptiveLabel {
                visible: fieldUnit.length > 0
                text: fieldUnit
                basePixelSize: Math.max(14, fontSize * 0.4)
                color: Qt.lighter(accentColor, 1.4)
                anchors.baseline: parent.children[0].baseline
                wrapMode: Text.Wrap
            }
        }

        AdaptiveLabel {
            id: fieldCaption
            visible: fieldLabel.length > 0
            anchors.horizontalCenter: parent.horizontalCenter
            text: fieldLabel
            basePixelSize: 14
            color: "#80FFFFFF"
            wrapMode: Text.Wrap
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
        }
    }
}
