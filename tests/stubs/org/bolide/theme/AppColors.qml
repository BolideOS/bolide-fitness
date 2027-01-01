pragma Singleton

import QtQuick 2.12

// The colours of bolide-ui's org.bolide.theme that the pages under test use.
QtObject {
    readonly property color text: "#FFFFFF"
    readonly property color textSoft: "#C8C8C8"
    readonly property color accent: "#90CAF9"
    readonly property color line: "#3A3A3A"
    readonly property color rowFill: "#1E1E1E"
    readonly property color rowFillActive: "#0D47A1"
    readonly property color trackFill: "#4A4A4A"
    readonly property color buttonFill: "#2E2E2E"
    readonly property color buttonFillPressed: "#4A4A4A"
    readonly property color primaryFill: "#1565C0"
    readonly property color primaryFillPressed: "#0D47A1"
    readonly property color primaryText: "#FFFFFF"
    readonly property color danger: "#EF5350"
    readonly property color dangerFill: "#B71C1C"
    readonly property color dangerFillPressed: "#7F0000"
    readonly property color dangerText: "#FFFFFF"
}
