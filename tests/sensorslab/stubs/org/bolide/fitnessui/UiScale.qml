pragma Singleton
import QtQuick 2.9

// Same maths as the shipped FitnessUiScale.qml, with the text size tier
// settable so the test can run the three user tiers.
QtObject {
    property string textSize: "standard"
    readonly property string fontFamily: "sans-serif"
    readonly property real textScale: textSize === "extra-large"
        ? 2.5 : (textSize === "large" ? 2.25 : 2.0)
    readonly property real minControl: textSize === "extra-large"
        ? 60 : (textSize === "large" ? 52 : 44)

    function textPx(basePx) {
        var base = Number(basePx)
        if (!isFinite(base) || base <= 0)
            return 0
        var taper = Math.max(0, Math.min(1, (base - 20) / 28))
        return base * (textScale - taper * 0.75 * (textScale - 1))
    }

    function controlPx(basePx) {
        return Math.max(Number(basePx) * 1.5, minControl)
    }

    function setTextSize(value) { textSize = value }
}
