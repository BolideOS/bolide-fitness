import QtQuick 2.9
import org.asteroid.controls 1.0
import org.bolide.fitnessui 1.0
import "."

Item {
    id: chart
    objectName: "healthHistoryChart"

    property var samples: []
    property var events: []
    property var gaps: []
    property string metric: "hr"
    property real expectedIntervalMs: 0

    readonly property real topInset:
        Math.max(Dims.h(2), Math.ceil(axisFontMetrics.height / 2) + 1)
    readonly property real rightInset: Dims.w(3)
    readonly property real bottomInset:
        Math.max(
            UiScale.textPx(36),
            Dims.h(9))
    readonly property real leftInset:
        Math.min(
            width * 0.36,
            Math.max(
                UiScale.textPx(54),
                axisFontMetrics.advanceWidth(
                    chart.metric === "steps"
                        ? "999"
                        : "200")))
    readonly property real plotWidth:
        Math.max(1, width - leftInset - rightInset)
    readonly property real plotHeight:
        Math.max(
            1,
            height - topInset - bottomInset)
    readonly property bool geometryValid:
        plotWidth > width * 0.45
        && plotHeight > UiScale.textPx(56)
        && leftInset + plotWidth + rightInset
            <= width + 0.5
        && topInset + plotHeight + bottomInset
            <= height + 0.5

    FontMetrics {
        id: axisFontMetrics
        font.pixelSize: UiScale.textPx(14)
        font.family: UiScale.fontFamily
    }

    implicitHeight:
        Math.max(
            Dims.h(32),
            UiScale.textPx(190))

    Rectangle {
        anchors.fill: parent
        radius: Dims.l(2)
        color: "#121212"
    }

    Canvas {
        id: canvas
        objectName: "healthHistoryCanvas"
        anchors.fill: parent

        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()

        function timeLabel(timestamp)
        {
            if (!timestamp)
                return "--:--"
            var value = new Date(timestamp)
            var hours = value.getHours()
            var minutes = value.getMinutes()
            return (hours < 10 ? "0" : "")
                + hours
                + ":"
                + (minutes < 10 ? "0" : "")
                + minutes
        }

        function finiteValues()
        {
            var result = []
            for (var i = 0;
                 i < chart.samples.length;
                 ++i) {
                var value =
                    Number(
                        chart.samples[i].value)
                if (isFinite(value))
                    result.push(value)
            }
            return result
        }

        function timestampRange()
        {
            var values = chart.samples.slice()
            for (var e = 0;
                 e < chart.events.length; ++e)
                values.push(chart.events[e])
            if (values.length === 0)
                return {
                    first: 0,
                    last: 1
                }
            var first =
                Number(values[0].ts) || 0
            var last = first
            for (var i = 1;
                 i < values.length; ++i) {
                var timestamp =
                    Number(values[i].ts) || 0
                first = Math.min(
                    first, timestamp)
                last = Math.max(
                    last, timestamp)
            }
            if (last <= first)
                last = first + 1
            return {
                first: first,
                last: last
            }
        }

        function drawText(
            context, text, x, y,
            align, baseline)
        {
            context.textAlign = align
            context.textBaseline = baseline
            context.fillText(
                text, x, y)
        }

        onPaint: {
            var context =
                canvas.getContext("2d")
            context.clearRect(
                0, 0, canvas.width,
                canvas.height)
            var values = finiteValues()
            var range = timestampRange()
            var plotLeft = chart.leftInset
            var plotRight =
                chart.width - chart.rightInset
            var plotTop = chart.topInset
            var plotBottom =
                chart.height - chart.bottomInset
            var plotWidth =
                plotRight - plotLeft
            var plotHeight =
                plotBottom - plotTop
            var steps = chart.metric === "steps"
            var span = range.last - range.first
            var slotWidth = plotWidth / Math.max(2, chart.samples.length * 1.8)
            var cadenceWidth = chart.expectedIntervalMs > 0
                ? 0.8 * plotWidth * chart.expectedIntervalMs / span
                : slotWidth
            var barWidth = Math.max(1, Math.min(Dims.w(5), slotWidth, cadenceWidth))
            var edgePadding = Math.min(plotWidth / 2, Math.max(5, steps ? barWidth / 2 : 0))
            var toX = function(timestamp) {
                return plotLeft + edgePadding
                    + (Number(timestamp) - range.first) / span
                        * (plotWidth - 2 * edgePadding)
            }

            var minimum = 0
            var maximum = 1
            if (values.length > 0) {
                minimum = values[0]
                maximum = values[0]
                for (var i = 1;
                     i < values.length; ++i) {
                    minimum = Math.min(
                        minimum, values[i])
                    maximum = Math.max(
                        maximum, values[i])
                }
                if (chart.metric === "hr") {
                    var padding =
                        Math.max(
                            5,
                            (maximum - minimum)
                                * 0.2)
                    minimum =
                        Math.max(
                            0, minimum - padding)
                    maximum += padding
                } else {
                    minimum = 0
                    maximum =
                        Math.max(
                            1, maximum * 1.15)
                }
                if (maximum <= minimum)
                    maximum = minimum + 1
            }

            context.lineWidth = 1
            context.strokeStyle =
                "#2A2A2A"
            context.fillStyle =
                "#90FFFFFF"
            context.font =
                UiScale.textPx(14) + "px "
                + (UiScale.fontFamily
                   ? "\""
                     + UiScale.fontFamily
                     + "\""
                   : "sans-serif")

            for (var grid = 0;
                 grid <= 2; ++grid) {
                var fraction = grid / 2
                var y =
                    plotTop
                    + plotHeight * fraction
                context.beginPath()
                context.moveTo(
                    plotLeft, y)
                context.lineTo(
                    plotRight, y)
                context.stroke()
                var axisValue =
                    maximum
                    - (maximum - minimum)
                        * fraction
                drawText(
                    context,
                    chart.metric === "hr"
                        ? Math.round(
                            axisValue)
                            .toString()
                        : Math.round(
                            axisValue)
                            .toString(),
                    plotLeft - Dims.w(2),
                    y,
                    "right",
                    "middle")
            }

            context.save()
            context.beginPath()
            context.rect(plotLeft, plotTop, plotWidth, plotHeight)
            context.clip()

            for (var gapIndex = 0;
                 gapIndex
                     < chart.gaps.length;
                 ++gapIndex) {
                var gap =
                    chart.gaps[gapIndex]
                var gapX = toX(gap.from_ts)
                var gapWidth = Math.max(1, toX(gap.to_ts) - gapX)
                context.fillStyle =
                    "#18F44336"
                context.fillRect(
                    gapX, plotTop,
                    gapWidth, plotHeight)
            }

            var toY = function(value) {
                return plotBottom
                    - ((Number(value)
                        - minimum)
                       / (maximum - minimum))
                        * plotHeight
            }

            if (steps) {
                context.fillStyle =
                    "#8BC34A"
                for (var stepIndex = 0;
                     stepIndex
                         < chart.samples.length;
                     ++stepIndex) {
                    var step =
                        chart.samples[
                            stepIndex]
                    var stepX =
                        toX(step.ts)
                    var stepY =
                        toY(step.value)
                    context.fillRect(
                        stepX - barWidth / 2,
                        stepY,
                        barWidth,
                        Math.max(
                            1,
                            plotBottom - stepY))
                }
            } else if (
                chart.samples.length > 0) {
                context.strokeStyle =
                    "#FF5252"
                context.lineWidth = 2.5
                context.lineJoin = "round"
                context.beginPath()
                var previousTs = 0
                var penDown = false
                for (var readingIndex = 0;
                     readingIndex
                         < chart.samples.length;
                     ++readingIndex) {
                    var reading =
                        chart.samples[
                            readingIndex]
                    var readingTs =
                        Number(reading.ts)
                    var gap =
                        previousTs > 0
                        && readingTs
                            - previousTs
                            > Math.max(
                                chart.expectedIntervalMs
                                    * 3,
                                3 * 60 * 1000)
                    var readingX =
                        toX(readingTs)
                    var readingY =
                        toY(reading.value)
                    if (!penDown || gap) {
                        context.moveTo(
                            readingX,
                            readingY)
                        penDown = true
                    } else {
                        context.lineTo(
                            readingX,
                            readingY)
                    }
                    previousTs =
                        readingTs
                }
                context.stroke()

                context.fillStyle =
                    "#FF8A80"
                for (var pointIndex = 0;
                     pointIndex
                         < chart.samples.length;
                     ++pointIndex) {
                    var point =
                        chart.samples[
                            pointIndex]
                    context.beginPath()
                    context.arc(
                        toX(point.ts),
                        toY(point.value),
                        2.5,
                        0,
                        Math.PI * 2)
                    context.fill()
                }
            }

            for (var eventIndex = 0;
                 eventIndex
                     < chart.events.length;
                 ++eventIndex) {
                var event =
                    chart.events[eventIndex]
                var eventX = toX(event.ts)
                var reset =
                    event.event_type
                        === "reset"
                context.strokeStyle =
                    reset
                        ? "#FFC107"
                        : "#FF7043"
                context.fillStyle =
                    context.strokeStyle
                context.lineWidth = 2
                context.beginPath()
                context.moveTo(
                    eventX, plotTop)
                context.lineTo(
                    eventX, plotBottom)
                context.stroke()
                context.beginPath()
                context.arc(
                    eventX,
                    plotTop
                        + Dims.h(2),
                    reset ? 4 : 3,
                    0,
                    Math.PI * 2)
                context.fill()
            }

            context.restore()
            context.fillStyle =
                "#80FFFFFF"
            context.textAlign = "left"
            context.textBaseline =
                "bottom"
            drawText(
                context,
                timeLabel(
                    range.first),
                plotLeft,
                canvas.height
                    - Dims.h(1),
                "left",
                "bottom")
            drawText(
                context,
                timeLabel(
                    range.last),
                plotRight,
                canvas.height
                    - Dims.h(1),
                "right",
                "bottom")
        }

        Connections {
            target: UiScale
            function onTextSizeChanged() {
                canvas.requestPaint()
            }
            function onFontFamilyChanged() {
                canvas.requestPaint()
            }
        }
    }

    onSamplesChanged:
        canvas.requestPaint()
    onEventsChanged:
        canvas.requestPaint()
    onGapsChanged:
        canvas.requestPaint()
    onMetricChanged:
        canvas.requestPaint()
    onExpectedIntervalMsChanged:
        canvas.requestPaint()

    AdaptiveLabel {
        anchors.centerIn: parent
        visible:
            chart.samples.length === 0
        text:
            chart.metric === "steps"
                ? qsTr(
                    "No step readings")
                : qsTr(
                    "No heart-rate readings")
        basePixelSize: 14
        color: "#70FFFFFF"
        wrapMode: Text.Wrap
        width: parent.width * 0.72
        horizontalAlignment:
            Text.AlignHCenter
    }
}
