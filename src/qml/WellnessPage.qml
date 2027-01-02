/*
 * WellnessPage.qml - one minute wellness check.
 *
 * Shows the newest result, or how to take one. Sensors run only during a
 * check; leaving the page cancels it. The folder title is drawn by
 * DetailView, so this page has none.
 */
import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0
import "components"

Item {
    id: root
    objectName: "wellnessPage"

    readonly property bool routeActive:
        parent && parent.routeActive ? true : false
    readonly property bool running: WellnessCheck.running
    readonly property bool failed: WellnessCheck.state === "failed"
    readonly property var result: WellnessCheck.result
    readonly property var context: WellnessCheck.context
    readonly property bool hasResult: result.pulse > 0

    function resetView()
    {
        flick.contentY = 0
    }

    function whenText(ms)
    {
        var at = new Date(ms)
        var time = Qt.formatTime(at, Qt.DefaultLocaleShortDate)
        return at.toDateString() === new Date().toDateString()
            ? time : Qt.formatDate(at, "d MMM") + ", " + time
    }

    function verdictText(verdict)
    {
        if (verdict === "usual")
            return qsTrId("id-wellness-usual")
        if (verdict === "higher")
            return qsTrId("id-wellness-higher")
        if (verdict === "lower")
            return qsTrId("id-wellness-lower")
        return qsTrId("id-wellness-learning").arg(result.daysLeft)
    }

    function failureText(failure)
    {
        if (failure === "pulse")
            return qsTrId("id-wellness-no-pulse")
        if (failure === "signal")
            return qsTrId("id-wellness-weak-signal")
        return qsTrId("id-wellness-no-sensor")
    }

    onRouteActiveChanged: {
        if (routeActive)
            WellnessCheck.load()
        else
            WellnessCheck.cancel()
    }
    onRunningChanged: resetView()
    onFailedChanged: resetView()
    Component.onCompleted: if (routeActive) WellnessCheck.load()
    Component.onDestruction: WellnessCheck.cancel()

    Rectangle {
        anchors.fill: parent
        color: "#000000"
    }

    // ── During a check ──────────────────────────────────────────────────
    Item {
        objectName: "wellnessRunning"
        anchors.fill: parent
        visible: root.running

        Canvas {
            id: ring
            readonly property real progress: WellnessCheck.progress
            readonly property color trackColor: AppColors.trackFill
            readonly property color fillColor: AppColors.accent

            anchors {
                horizontalCenter: parent.horizontalCenter
                top: parent.top
                topMargin: Dims.h(13)
            }
            // Large text takes the room from the ring.
            width: Math.min(Dims.l(52), stopButton.y - y
                                        - hint.implicitHeight - Dims.h(2))
            height: width
            onProgressChanged: if (visible) requestPaint()
            onVisibleChanged: if (visible) requestPaint()
            onPaint: {
                var ctx = getContext("2d")
                var line = width * 0.07
                var r = (width - line) / 2
                ctx.reset()
                ctx.lineWidth = line
                ctx.strokeStyle = trackColor
                ctx.beginPath()
                ctx.arc(width / 2, width / 2, r, 0, 2 * Math.PI)
                ctx.stroke()
                if (progress <= 0)
                    return
                ctx.lineCap = "round"
                ctx.strokeStyle = fillColor
                ctx.beginPath()
                ctx.arc(width / 2, width / 2, r, -Math.PI / 2,
                        -Math.PI / 2 + 2 * Math.PI * progress)
                ctx.stroke()
            }

            Column {
                anchors.centerIn: parent
                width: parent.width * 0.74

                AdaptiveLabel {
                    objectName: "wellnessLivePulse"
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: WellnessCheck.livePulse > 0
                        ? WellnessCheck.livePulse : "--"
                    basePixelSize: 46
                    font.bold: true
                    color: AppColors.text
                }
                AdaptiveLabel {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    text: WellnessCheck.state === "measuring"
                        ? qsTrId("id-wellness-seconds-left")
                            .arg(WellnessCheck.secondsLeft)
                        : qsTrId("id-bpm")
                    basePixelSize: 15
                    color: AppColors.textSoft
                }
            }
        }

        AdaptiveLabel {
            id: hint
            anchors {
                top: ring.bottom
                bottom: stopButton.top
                left: parent.left
                right: parent.right
                leftMargin: Dims.w(8)
                rightMargin: Dims.w(8)
            }
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            text: WellnessCheck.state === "measuring"
                ? qsTrId("id-wellness-keep-still")
                : qsTrId("id-wellness-settling")
            basePixelSize: 16
            color: AppColors.text
        }

        SensorsLabButton {
            id: stopButton
            objectName: "wellnessStop"
            anchors {
                horizontalCenter: parent.horizontalCenter
                bottom: parent.bottom
                bottomMargin: Dims.h(5)
            }
            width: Dims.w(56)
            text: qsTrId("id-stop")
            onClicked: WellnessCheck.cancel()
        }
    }

    // ── Result, or how to take a check ──────────────────────────────────
    Flickable {
        id: flick
        objectName: "wellnessFlickable"
        anchors.fill: parent
        visible: !root.running
        contentHeight: content.height
        flickableDirection: Flickable.VerticalFlick
        clip: true

        Column {
            id: content
            x: Dims.w(7)
            width: parent.width - 2 * x
            topPadding: Dims.h(13)
            bottomPadding: Dims.h(16)
            spacing: Dims.h(2)

            Icon {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: !root.hasResult || root.failed
                width: Dims.l(13)
                height: width
                name: "ios-heart-outline"
                color: AppColors.accent
            }

            AdaptiveLabel {
                objectName: "wellnessMessage"
                width: parent.width
                visible: !root.hasResult || root.failed
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: root.failed
                    ? root.failureText(WellnessCheck.failure)
                    : qsTrId("id-wellness-intro")
                basePixelSize: 18
                color: AppColors.text
            }

            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                visible: root.hasResult && !root.failed
                spacing: Dims.w(2)

                AdaptiveLabel {
                    id: pulseLabel
                    objectName: "wellnessPulse"
                    text: root.hasResult ? root.result.pulse : ""
                    basePixelSize: 56
                    font.bold: true
                    color: AppColors.text
                }
                AdaptiveLabel {
                    anchors.baseline: pulseLabel.baseline
                    text: qsTrId("id-bpm")
                    basePixelSize: 18
                    color: AppColors.textSoft
                }
            }

            AdaptiveLabel {
                objectName: "wellnessVerdict"
                width: parent.width
                visible: root.hasResult && !root.failed
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: root.hasResult
                    ? root.verdictText(root.result.verdict) : ""
                basePixelSize:
                    root.result.verdict === "learning" ? 15 : 18
                font.bold: root.result.verdict !== "learning"
                color: root.result.verdict === "learning"
                    ? AppColors.textSoft : AppColors.accent
            }

            SensorsLabButton {
                objectName: "wellnessStart"
                primary: true
                text: root.hasResult || root.failed
                    ? qsTrId("id-wellness-again")
                    : qsTrId("id-start")
                onClicked: WellnessCheck.start()
            }

            Column {
                objectName: "wellnessRows"
                width: parent.width
                visible: root.hasResult && !root.failed

                SensorsLabValueRow {
                    label: qsTrId("id-wellness-when")
                    value: root.hasResult
                        ? root.whenText(root.result.atMs) : ""
                }
                SensorsLabValueRow {
                    visible: root.hasResult
                        && root.result.verdict !== "learning"
                    label: qsTrId("id-wellness-usual-pulse")
                    value: root.hasResult
                        ? root.result.usualLow + "–" + root.result.usualHigh
                        : ""
                }
                SensorsLabValueRow {
                    label: qsTrId("id-wellness-range")
                    value: root.hasResult
                        ? root.result.low + "–" + root.result.high : ""
                }
                SensorsLabValueRow {
                    objectName: "wellnessBreathing"
                    label: qsTrId("id-wellness-breathing")
                    value: root.result.breathing > 0
                        ? root.result.breathing
                        : qsTrId("id-wellness-not-clear")
                    unit: root.result.breathing > 0
                        ? qsTrId("id-wellness-per-minute") : ""
                }
                SensorsLabValueRow {
                    label: qsTrId("id-wellness-still")
                    value: root.hasResult ? root.result.still + "%" : ""
                }
                SensorsLabValueRow {
                    visible: !!root.context.restingPulse
                    label: qsTrId("id-wellness-resting")
                    value: root.context.restingPulse || ""
                    unit: qsTrId("id-bpm")
                }
                SensorsLabValueRow {
                    visible: !!root.context.sleepScore
                    label: qsTrId("id-wellness-sleep")
                    value: root.context.sleepScore
                        ? root.context.sleepScore + " "
                            + root.context.sleepLabel : ""
                }
                SensorsLabValueRow {
                    visible: !!root.context.readiness
                    label: qsTrId("id-readiness")
                    value: root.context.readiness
                        ? root.context.readiness + " "
                            + root.context.readinessLabel : ""
                }
            }

            AdaptiveLabel {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTrId("id-wellness-how")
                basePixelSize: 15
                color: AppColors.textSoft
            }

            AdaptiveLabel {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: qsTrId("id-wellness-not-medical")
                basePixelSize: 14
                color: AppColors.textSoft
            }
        }
    }
}
