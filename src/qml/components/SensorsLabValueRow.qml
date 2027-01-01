import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0

// One "label ........ value unit" line. The value is never cut. When the
// label and value do not fit side by side (large text sizes), the label takes
// its own line and the value sits right-aligned below it.
Item {
    id: row

    property string label: ""
    property string value: ""
    property string unit: ""
    readonly property real basePixelSize: 14
    readonly property real gap: Dims.w(3)
    readonly property string valueString:
        unit.length > 0 ? value + " " + unit : value
    readonly property bool stacked:
        labelMetrics.advanceWidth + valueMetrics.advanceWidth + gap > row.width
    readonly property real vPad: Dims.h(1.25)

    width: parent ? parent.width : 0
    height: (stacked
             ? labelText.height + valueText.height
             : Math.max(labelText.height, valueText.height))
        + 2 * vPad

    AdaptiveLabel {
        id: labelText
        x: 0
        y: row.stacked ? row.vPad : (row.height - height) / 2
        width: row.stacked
            ? row.width
            : Math.max(Dims.w(12),
                       row.width - valueMetrics.advanceWidth - row.gap)
        text: row.label
        basePixelSize: row.basePixelSize
        color: AppColors.textSoft
        wrapMode: Text.WordWrap
        maximumLineCount: 2
        elide: Text.ElideRight
    }

    Label {
        id: valueText
        width: row.stacked
            ? row.width
            : Math.ceil(valueMetrics.advanceWidth) + 1
        x: row.width - width
        y: row.stacked ? row.height - height - row.vPad : (row.height - height) / 2
        text: row.valueString
        font.pixelSize: UiScale.textPx(row.basePixelSize + 1)
        font.family: UiScale.fontFamily
        font.bold: true
        color: AppColors.text
        horizontalAlignment: Text.AlignRight
        wrapMode: Text.WrapAnywhere
        maximumLineCount: 2
        elide: Text.ElideLeft
    }

    TextMetrics {
        id: labelMetrics
        font: labelText.font
        text: row.label
    }

    TextMetrics {
        id: valueMetrics
        font: valueText.font
        text: row.valueString
    }
}
