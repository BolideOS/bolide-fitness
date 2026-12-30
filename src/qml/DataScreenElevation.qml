import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import "components"

Item {
    id: elevScreen
    objectName: "dataScreenElevation"

    readonly property var history: WorkoutManager.elevationHistory
    readonly property bool hasAltitude: WorkoutManager.currentAltitude !== 0

    Rectangle { anchors.fill: parent; color: "#000000" }

    Column {
        id: numbers
        anchors {
            left: parent.left
            right: parent.right
            top: parent.top
            leftMargin: Dims.w(4)
            rightMargin: Dims.w(4)
            topMargin: Dims.h(2)
        }
        spacing: Dims.h(1.5)

        LiveMetric {
            width: parent.width
            value: elevScreen.hasAltitude
                ? Math.round(WorkoutManager.currentAltitude).toString()
                : "--"
            valueSize: 36
            //% "m altitude"
            label: qsTrId("id-altitude-m")
        }

        Row {
            width: parent.width

            LiveMetric {
                width: parent.width / 2
                value: Math.round(WorkoutManager.elevationGain).toString()
                valueColor: "#4CAF50"
                //% "m gained"
                label: qsTrId("id-gain")
            }

            LiveMetric {
                width: parent.width / 2
                value: WorkoutManager.distance > 50
                    ? (WorkoutManager.elevationGain
                       / WorkoutManager.distance * 100).toFixed(1) + "%"
                    : "--"
                valueColor: "#FFC107"
                //% "avg grade"
                label: qsTrId("id-avg-grade")
            }
        }
    }

    // ── Elevation profile ───────────────────────────────────────────────
    Item {
        anchors {
            left: numbers.left
            right: numbers.right
            top: numbers.bottom
            topMargin: Dims.h(1.5)
            bottom: parent.bottom
            bottomMargin: Dims.h(1.5)
        }

        Rectangle {
            anchors.fill: parent
            color: "#1A1A1A"
            radius: Dims.w(2)
        }

        AdaptiveLabel {
            anchors.fill: parent
            anchors.margins: Dims.w(2)
            visible: elevScreen.history.length < 2
            text: qsTr("The climb appears here as you move.")
            basePixelSize: 14
            color: "#99FFFFFF"
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }

        Canvas {
            id: elevCanvas
            anchors.fill: parent
            anchors.margins: Dims.w(1)

            property var elevHistory: elevScreen.history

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
                var range = maxV - minV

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
    }
}
