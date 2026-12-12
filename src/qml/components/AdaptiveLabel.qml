import QtQuick 2.9
import org.asteroid.controls 1.0
import org.bolide.fitnessui 1.0

Label {
    id: root

    property real basePixelSize: 14

    // Only a single word wider than the label shrinks the text. Qt's
    // HorizontalFit also stops wrapping, so it stays off otherwise.
    readonly property string longestWord: {
        var words = String(root.text).split(/\s+/)
        var best = ""
        for (var i = 0; i < words.length; ++i) {
            if (words[i].length > best.length)
                best = words[i]
        }
        return best
    }

    font.pixelSize:
        UiScale.textPx(basePixelSize)
    font.family: UiScale.fontFamily
    fontSizeMode: root.width > 0 && wordMetrics.advanceWidth > root.width
        ? Text.HorizontalFit : Text.FixedSize
    minimumPixelSize: {
        var word = wordMetrics.advanceWidth
        if (word <= 0 || root.width <= 0 || word <= root.width)
            return font.pixelSize
        return Math.min(font.pixelSize, Math.max(12, Math.floor(
            font.pixelSize * Math.max(0.4, root.width / word))))
    }

    TextMetrics {
        id: wordMetrics
        font: root.font
        text: root.longestWord
    }
}
