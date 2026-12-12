/*
 * FitnessUiScale.qml — readable-size scaling for the Fitness pages and glance
 * cards, matching the shell's Settings and Glances.
 *
 * Registered as `UiScale` in the `org.bolide.fitnessui` module so Fitness
 * files only change their import line. It wraps the shared org.bolide.ui
 * UiScale: the user's text/control size tiers and font family still apply,
 * on top of a fixed base multiplier for the small screen.
 */

pragma Singleton

import QtQuick 2.9
import org.bolide.ui 1.0 as Base

QtObject {
    id: root

    // Same total multipliers as the shell, so every surface looks uniform.
    readonly property real textScale: {
        var tier = Base.UiScale.textSize
        return tier === "extra-large" ? 2.5 : (tier === "large" ? 2.25 : 2.0)
    }
    readonly property real controlScale: 1.5

    readonly property string textSize: Base.UiScale.textSize
    readonly property string controlSize: Base.UiScale.controlSize
    readonly property string fontFamily: Base.UiScale.fontFamily

    // Body text gets the full multiplier. Large figures (workout and score
    // numbers) already fill their slots, so from 20 px to 48 px the extra
    // growth tapers to a quarter, which keeps them on screen.
    function textPx(basePx) {
        var base = Number(basePx)
        if (!isFinite(base) || base <= 0)
            return 0
        var taper = Math.max(0, Math.min(1, (base - 20) / 28))
        return base * (textScale - taper * 0.75 * (textScale - 1))
    }

    function controlPx(basePx) {
        return Base.UiScale.controlPx(Number(basePx) * controlScale)
    }

    function setTextSize(value) {
        Base.UiScale.textSize = value
    }

    function setControlSize(value) {
        Base.UiScale.controlSize = value
    }

    function setFontFamily(value) {
        Base.UiScale.fontFamily = value
    }
}
