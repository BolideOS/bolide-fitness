import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0
import "components"

Item {
    id: readinessPage
    objectName: "readinessPage"

    function resetView() {
        readinessFlickable.contentY = 0
    }

    Rectangle { anchors.fill: parent; color: "#000000" }

    Flickable {
        id: readinessFlickable
        anchors.fill: parent
        contentHeight: content.height + Dims.h(14)
        flickableDirection: Flickable.VerticalFlick
        clip: true

        Column {
            id: content
            width: parent.width
            topPadding: Dims.h(12)
            bottomPadding: Dims.h(10)
            spacing: Dims.h(3)

            // ── Header ──────────────────────────────────────────────────
            Icon {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Dims.l(8)
                height: width
                name: "ios-pulse"
                color: content.readinessColor
            }

            property color readinessColor: {
                var s = ReadinessScore.score
                if (s >= 85) return "#4CAF50"
                if (s >= 70) return "#8BC34A"
                if (s >= 50) return "#FFC107"
                if (s >= 30) return "#FF9800"
                return "#F44336"
            }

            // ── Score display ───────────────────────────────────────────
            Item {
                width: parent.width
                height:
                    Math.max(
                        Dims.h(25),
                        scoreContent.implicitHeight
                            + Dims.h(3))

                Column {
                    id: scoreContent
                    width: parent.width * 0.82
                    anchors.centerIn: parent
                    spacing: Dims.h(0.5)

                    AdaptiveLabel {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        text: ReadinessScore.score > 0
                            ? ReadinessScore.score.toString()
                            : "--"
                        basePixelSize: 72
                        font.bold: true
                        color: content.readinessColor
                    }

                    AdaptiveLabel {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        text: ReadinessScore.score > 0
                            ? ReadinessScore.label
                            : qsTrId("id-no-data")
                        basePixelSize: 18
                        font.bold: true
                        color: ReadinessScore.score > 0
                               ? content.readinessColor : AppColors.textSoft
                    }

                    AdaptiveLabel {
                        objectName: "readinessScoreValue"
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        wrapMode: Text.Wrap
                        //% "Readiness"
                        text: qsTrId("id-readiness")
                        basePixelSize: 18
                        color: AppColors.textSoft
                    }
                }
            }

            // ── Recompute button ────────────────────────────────────────
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width:
                    Math.min(
                        parent.width * 0.82,
                        Math.max(
                            UiScale.controlPx(144),
                            refreshLabel.implicitWidth
                                + Dims.w(10)))
                height:
                    Math.max(
                        UiScale.controlPx(48),
                        refreshLabel.implicitHeight
                            + Dims.h(3))
                radius: height / 2
                color: ReadinessScore.recomputeAllowed
                       ? AppColors.buttonFill
                       : AppColors.barFill
                border.width: 1
                border.color: AppColors.line

                AdaptiveLabel {
                    id: refreshLabel
                    width: parent.width - Dims.w(6)
                    anchors.centerIn: parent
                    //% "Refresh"
                    text: qsTrId("id-refresh")
                    basePixelSize: 18
                    color: ReadinessScore.recomputeAllowed ? AppColors.text : AppColors.textSoft
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                MouseArea {
                    anchors.fill: parent
                    enabled: ReadinessScore.recomputeAllowed
                    onClicked: ReadinessScore.recompute()
                }
            }

            // ── Component breakdown ─────────────────────────────────────
            AdaptiveLabel {
                width: parent.width * 0.82
                anchors.horizontalCenter: parent.horizontalCenter
                //% "Breakdown"
                text: qsTrId("id-breakdown")
                basePixelSize: 18
                font.bold: true
                color: AppColors.textSoft
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                visible: ReadinessScore.score > 0
            }

            Column {
                visible: ReadinessScore.score > 0
                width: parent.width - Dims.w(8)
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Dims.h(2)

                Repeater {
                    model: [
                        { key: "hrv",            label: qsTrId("id-hrv"),          icon: "ios-pulse",        weight: 30 },
                        { key: "resting_hr",     label: qsTrId("id-resting-hr"),   icon: "ios-heart",        weight: 20 },
                        { key: "sleep_quality",  label: qsTrId("id-sleep-qual"),   icon: "ios-moon",         weight: 25 },
                        { key: "sleep_duration", label: qsTrId("id-sleep-dur"),    icon: "ios-time",         weight: 10 },
                        { key: "training_load",  label: qsTrId("id-training"),     icon: "bolide-sport-strength",      weight: 15 }
                    ]

                    delegate: Column {
                        width: parent.width
                        spacing: Dims.h(0.5)

                        property var comp: ReadinessScore.breakdown[modelData.key] || {}
                        property int compScore: comp.score || 0

                        Row {
                            width: parent.width
                            spacing: Dims.w(2)
                            height:
                                Math.max(
                                    componentLabel.implicitHeight,
                                    componentScore.implicitHeight,
                                    Dims.l(3))

                            Icon {
                                width: Dims.l(3)
                                height: width
                                name: modelData.icon
                                color: {
                                    if (compScore >= 80) return "#4CAF50"
                                    if (compScore >= 60) return "#FFC107"
                                    if (compScore >= 40) return "#FF9800"
                                    return "#F44336"
                                }
                                anchors.verticalCenter: parent.verticalCenter
                            }

                            AdaptiveLabel {
                                id: componentLabel
                                text: modelData.label
                                basePixelSize: 18
                                color: AppColors.text
                                anchors.verticalCenter: parent.verticalCenter
                                width:
                                    parent.width
                                        - Dims.l(3)
                                        - componentScore.width
                                        - parent.spacing * 2
                                wrapMode: Text.Wrap
                            }

                            AdaptiveLabel {
                                id: componentScore
                                text: compScore + "/" + modelData.weight + "%"
                                basePixelSize: 18
                                font.bold: true
                                color: AppColors.textSoft
                                anchors.verticalCenter: parent.verticalCenter
                                horizontalAlignment: Text.AlignRight
                                width:
                                    Math.max(
                                        Dims.w(16),
                                        implicitWidth)
                            }
                        }

                        // Progress bar
                        Rectangle {
                            width: parent.width
                            height: Dims.h(1)
                            radius: height / 2
                            color: Qt.rgba(1, 1, 1, 0.08)

                            Rectangle {
                                width: parent.width * (compScore / 100)
                                height: parent.height
                                radius: parent.radius
                                color: {
                                    if (compScore >= 80) return "#4CAF50"
                                    if (compScore >= 60) return "#FFC107"
                                    if (compScore >= 40) return "#FF9800"
                                    return "#F44336"
                                }
                            }
                        }
                    }
                }
            }

            // ── Guide text ──────────────────────────────────────────────
            AdaptiveLabel {
                visible: ReadinessScore.score > 0
                width: parent.width * 0.82
                anchors.horizontalCenter: parent.horizontalCenter
                text: {
                    var s = ReadinessScore.score
                    if (s >= 85) return qsTrId("id-ready-excellent")
                    if (s >= 70) return qsTrId("id-ready-good")
                    if (s >= 50) return qsTrId("id-ready-moderate")
                    if (s >= 30) return qsTrId("id-ready-low")
                    return qsTrId("id-ready-verylow")
                }
                basePixelSize: 18
                color: AppColors.textSoft
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }

            // ── No data ─────────────────────────────────────────────────
            AdaptiveLabel {
                visible: ReadinessScore.score <= 0
                width: parent.width * 0.82
                anchors.horizontalCenter: parent.horizontalCenter
                //% "Track sleep to get your readiness score."
                text: qsTrId("id-readiness-no-data")
                basePixelSize: 18
                color: AppColors.textSoft
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }

            Item { width: 1; height: Dims.h(8) }
        }
    }
}
