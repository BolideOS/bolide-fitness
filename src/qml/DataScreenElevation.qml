import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import "components"

Item {
    id: elevScreen
    objectName: "dataScreenElevation"

    Rectangle { anchors.fill: parent; color: "#000000" }

    Column {
        anchors {
            fill: parent
            leftMargin: Dims.w(4)
            rightMargin: Dims.w(4)
            topMargin: Dims.h(2)
            bottomMargin: Dims.h(25)
        }
        spacing: Dims.h(1.5)

        // ── Header ──────────────────────────────────────────────────────
        AdaptiveLabel {
            anchors.horizontalCenter: parent.horizontalCenter
            //% "Elevation"
            text: qsTrId("id-elevation-screen")
            basePixelSize: 16
            color: "#4CAF50"
            font.bold: true
        }

        Row {
            width: parent.width
            height:
                Math.max(
                    altitudeValue.implicitHeight
                        + altitudeLabel.implicitHeight,
                    gainValue.implicitHeight
                        + gainLabel.implicitHeight,
                    gradeValue.implicitHeight
                        + gradeLabel.implicitHeight)
            spacing: Dims.w(1)

            Column {
                width: parent.width * 0.4
                spacing: Dims.h(0.3)

                AdaptiveLabel {
                    id: altitudeValue
                    width: parent.width
                    text: Math.round(WorkoutManager.currentAltitude).toString()
                    basePixelSize: 48
                    font.bold: true
                    color: "white"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                AdaptiveLabel {
                    id: altitudeLabel
                    width: parent.width
                    //% "m altitude"
                    text: qsTrId("id-altitude-m")
                    basePixelSize: 14
                    color: "#80FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }

            Column {
                width:
                    (parent.width
                     - parent.width * 0.4
                     - parent.spacing * 2) / 2
                spacing: Dims.h(0.3)

                AdaptiveLabel {
                    id: gainValue
                    width: parent.width
                    text: Math.round(WorkoutManager.elevationGain).toString()
                    basePixelSize: 28
                    font.bold: true
                    color: "#4CAF50"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                AdaptiveLabel {
                    id: gainLabel
                    width: parent.width
                    //% "m gained"
                    text: qsTrId("id-gain")
                    basePixelSize: 14
                    color: "#80FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }

            Column {
                width:
                    (parent.width
                     - parent.width * 0.4
                     - parent.spacing * 2) / 2
                spacing: Dims.h(0.3)

                AdaptiveLabel {
                    id: gradeValue
                    width: parent.width
                    text: {
                        /* Compute approximate grade from recent elevation change
                           and horizontal distance */
                        var d = WorkoutManager.distance
                        var g = WorkoutManager.elevationGain
                        if (d > 50) {
                            var grade = (g / d) * 100
                            return grade.toFixed(1) + "%"
                        }
                        return "--%"
                    }
                    basePixelSize: 28
                    font.bold: true
                    color: "#FFC107"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }

                AdaptiveLabel {
                    id: gradeLabel
                    width: parent.width
                    //% "avg grade"
                    text: qsTrId("id-avg-grade")
                    basePixelSize: 14
                    color: "#80FFFFFF"
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                }
            }
        }

        // ── Elevation profile sparkline ─────────────────────────────────
        Canvas {
            id: elevCanvas
            width: parent.width
            height: Dims.h(18)

            property var elevHistory: WorkoutManager.elevationHistory
            property real minElev: 0
            property real maxElev: 100
            property real range: 0

            onElevHistoryChanged: requestPaint()

            onPaint: {
                var ctx = getContext("2d")
                ctx.clearRect(0, 0, width, height)

                var data = elevHistory
                if (!data || data.length < 2) return

                /* compute bounds */
                var minV = data[0], maxV = data[0]
                for (var i = 1; i < data.length; i++) {
                    if (data[i] < minV) minV = data[i]
                    if (data[i] > maxV) maxV = data[i]
                }
                if (maxV - minV < 10) {
                    minV -= 5
                    maxV += 5
                }
                minElev = minV
                maxElev = maxV
                range = maxV - minV

                /* fill area under curve */
                var xStep = width / (data.length - 1)
                ctx.beginPath()
                ctx.moveTo(0, height)
                for (var j = 0; j < data.length; j++) {
                    var x = j * xStep
                    var y = height - ((data[j] - minV) / range) * height * 0.9
                    ctx.lineTo(x, y)
                }
                ctx.lineTo(width, height)
                ctx.closePath()

                var gradient = ctx.createLinearGradient(0, 0, 0, height)
                gradient.addColorStop(0, "#604CAF50")
                gradient.addColorStop(1, "#104CAF50")
                ctx.fillStyle = gradient
                ctx.fill()

                /* stroke outline */
                ctx.beginPath()
                for (var k = 0; k < data.length; k++) {
                    var px = k * xStep
                    var py = height - ((data[k] - minV) / range) * height * 0.9
                    if (k === 0) ctx.moveTo(px, py)
                    else ctx.lineTo(px, py)
                }
                ctx.lineWidth = 1.5
                ctx.strokeStyle = "#4CAF50"
                ctx.stroke()
            }
        }

        /* Min/max labels under graph */
        Row {
            width: parent.width

            AdaptiveLabel {
                width: parent.width / 2
                text: Math.round(elevCanvas.minElev) + " m"
                basePixelSize: 14
                color: "#60FFFFFF"
                horizontalAlignment: Text.AlignLeft
            }

            AdaptiveLabel {
                width: parent.width / 2
                text: Math.round(elevCanvas.maxElev) + " m"
                basePixelSize: 14
                color: "#60FFFFFF"
                horizontalAlignment: Text.AlignRight
            }
        }
    }
}
