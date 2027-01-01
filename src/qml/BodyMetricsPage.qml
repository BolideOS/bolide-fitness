import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0
import "components"

Item {
    id: bodyPage
    objectName: "bodyMetricsPage"

    function resetView() {
        bodyFlickable.contentY = 0
    }

    function metricValue(key) {
        switch (key) {
        case "spo2":
            return BodyMetrics.spo2 > 0
                ? BodyMetrics.spo2 + "%"
                : "--"
        case "stress":
            return BodyMetrics.stressIndex > 0
                ? BodyMetrics.stressIndex.toString()
                : "--"
        case "hrv":
            return BodyMetrics.hrvRmssd > 0
                ? Math.round(BodyMetrics.hrvRmssd).toString()
                : "--"
        case "temperature":
            return BodyMetrics.temperature > 0
                ? BodyMetrics.temperature.toFixed(1) + "°"
                : "--"
        case "breathing":
            return BodyMetrics.breathingRate > 0
                ? BodyMetrics.breathingRate.toString()
                : "--"
        case "steps":
            return BodyMetrics.dailySteps > 0
                ? (BodyMetrics.dailySteps / 1000)
                    .toFixed(1) + "k"
                : "--"
        }
        return "--"
    }

    function metricLabel(key) {
        switch (key) {
        case "spo2":
            return qsTrId("id-spo2")
        case "stress":
            return qsTrId("id-stress")
        case "hrv":
            return qsTrId("id-hrv-ms")
        case "temperature":
            return qsTrId("id-temp")
        case "breathing":
            return qsTrId("id-breathing")
        case "steps":
            return qsTrId("id-steps")
        }
        return ""
    }

    function metricColor(key) {
        if (key === "spo2") {
            var spo2 = BodyMetrics.spo2
            if (spo2 >= 95)
                return "#4CAF50"
            if (spo2 >= 90)
                return "#FFC107"
            return "#F44336"
        }
        if (key === "stress") {
            var stress = BodyMetrics.stressIndex
            if (stress <= 25)
                return "#4CAF50"
            if (stress <= 50)
                return "#FFC107"
            if (stress <= 75)
                return "#FF9800"
            return "#F44336"
        }
        if (key === "hrv")
            return "#9C27B0"
        if (key === "temperature")
            return "#FF9800"
        if (key === "breathing")
            return "#00BCD4"
        return "#8BC34A"
    }

    Rectangle { anchors.fill: parent; color: "#000000" }

    Flickable {
        id: bodyFlickable
        anchors.fill: parent
        contentHeight: content.height + Dims.h(14)
        flickableDirection: Flickable.VerticalFlick
        clip: true

        Column {
            id: content
            width: parent.width
            topPadding: Dims.h(12)
            bottomPadding: Dims.h(10)
            spacing: Dims.h(2)

            // ── Header ──────────────────────────────────────────────────
            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                //% "Body Metrics"
                text: qsTrId("id-body-metrics")
                basePixelSize: 18
                font.bold: true
                color: AppColors.accent
            }

            // ── Monitoring toggle ───────────────────────────────────────
            Rectangle {
                objectName: "bodyMetricsMonitoringButton"
                anchors.horizontalCenter: parent.horizontalCenter
                width:
                    Math.min(
                        parent.width * 0.84,
                        Math.max(
                            UiScale.controlPx(160),
                            monitoringLabel.implicitWidth
                                + Dims.w(10)))
                height:
                    Math.max(
                        UiScale.controlPx(48),
                        monitoringLabel.implicitHeight
                            + Dims.h(3))
                radius: height / 2
                color: BodyMetrics.monitoring ? AppColors.dangerFill : AppColors.primaryFill

                AdaptiveLabel {
                    id: monitoringLabel
                    width: parent.width - Dims.w(8)
                    anchors.centerIn: parent
                    text: BodyMetrics.monitoring
                        ? qsTrId("id-stop-monitoring")
                        : qsTrId("id-start-monitoring")
                    basePixelSize: 14
                    font.bold: true
                    color: BodyMetrics.monitoring ? AppColors.dangerText : AppColors.primaryText
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }

                MouseArea {
                    anchors.fill: parent
                    onClicked: {
                        if (BodyMetrics.monitoring)
                            BodyMetrics.stopMonitoring()
                        else
                            BodyMetrics.startMonitoring()
                    }
                }
            }

            // ── Heart Rate ──────────────────────────────────────────────
            Item {
                width: parent.width
                height:
                    Math.max(
                        Dims.h(16),
                        UiScale.textPx(44)
                            + currentHrLabel.implicitHeight
                            + Dims.h(3))

                Row {
                    anchors.centerIn: parent
                    spacing: Dims.w(3)

                    Icon {
                        width: Dims.l(5)
                        height: width
                        name: "ios-heart"
                        color: "#F44336"
                        anchors.verticalCenter: parent.verticalCenter
                    }

                    Column {
                        anchors.verticalCenter: parent.verticalCenter

                        AdaptiveLabel {
                            text: BodyMetrics.heartRate > 0
                                ? BodyMetrics.heartRate.toString()
                                : "--"
                            basePixelSize: 44
                            font.bold: true
                            color: "#F44336"
                        }
                        AdaptiveLabel {
                            id: currentHrLabel
                            //% "bpm"
                            text: qsTrId("id-bpm")
                            basePixelSize: 14
                            color: AppColors.textSoft
                        }
                    }

                    Column {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: BodyMetrics.restingHr > 0

                        AdaptiveLabel {
                            text: BodyMetrics.restingHr.toString()
                            basePixelSize: 24
                            font.bold: true
                            color: "#EF9A9A"
                        }
                        AdaptiveLabel {
                            //% "resting"
                            text: qsTrId("id-resting")
                            basePixelSize: 14
                            color: AppColors.textSoft
                        }
                    }
                }
            }

            // ── Metric grid ─────────────────────────────────────────────
            Flow {
                id: metricCards
                width: parent.width * 0.86
                anchors.horizontalCenter:
                    parent.horizontalCenter
                spacing: Dims.w(3)

                property bool stacked:
                    UiScale.textSize !== "standard"
                    || UiScale.controlSize
                        !== "standard"

                Repeater {
                    model: [
                        "spo2",
                        "stress",
                        "hrv",
                        "temperature",
                        "breathing",
                        "steps"
                    ]

                    Rectangle {
                        id: metricCard
                        objectName:
                            "bodyMetric-" + modelData
                        width:
                            metricCards.stacked
                                ? metricCards.width
                                : (metricCards.width
                                   - metricCards.spacing)
                                    / 2
                        height:
                            Math.max(
                                UiScale.controlPx(76),
                                metricValueText.implicitHeight
                                    + metricLabelText.implicitHeight
                                    + Dims.h(4))
                        radius: Dims.l(2)
                        color:
                            Qt.rgba(
                                1, 1, 1, 0.06)

                        Column {
                            anchors {
                                fill: parent
                                margins: Dims.w(2)
                            }
                            spacing: Dims.h(0.5)

                            AdaptiveLabel {
                                id: metricValueText
                                width: parent.width
                                horizontalAlignment:
                                    Text.AlignHCenter
                                text:
                                    bodyPage.metricValue(
                                        modelData)
                                basePixelSize: 32
                                font.bold: true
                                color:
                                    bodyPage.metricColor(
                                        modelData)
                                wrapMode: Text.Wrap
                            }

                            AdaptiveLabel {
                                id: metricLabelText
                                width: parent.width
                                horizontalAlignment:
                                    Text.AlignHCenter
                                text:
                                    bodyPage.metricLabel(
                                        modelData)
                                basePixelSize: 14
                                color: AppColors.textSoft
                                wrapMode: Text.Wrap
                            }
                        }

                        MouseArea {
                            anchors.fill: parent
                            enabled:
                                modelData === "spo2"
                                || modelData === "hrv"
                            visible: enabled
                            onClicked: {
                                if (modelData === "spo2")
                                    BodyMetrics.spotCheckSpO2()
                                else
                                    BodyMetrics.spotCheckHRV()
                            }
                        }

                        Rectangle {
                            visible:
                                modelData === "spo2"
                                && BodyMetrics.spo2Measuring
                            anchors {
                                top: parent.top
                                right: parent.right
                                margins: Dims.w(2)
                            }
                            width: Dims.l(2)
                            height: width
                            radius: width / 2
                            color: "#F44336"

                            SequentialAnimation
                                on opacity {
                                running:
                                    BodyMetrics.spo2Measuring
                                    && WorkoutManager.displayVisible
                                loops: Animation.Infinite
                                NumberAnimation {
                                    to: 0.3
                                    duration: 500
                                }
                                NumberAnimation {
                                    to: 1.0
                                    duration: 500
                                }
                            }
                        }
                    }
                }
            }

            // ── Tap hints ───────────────────────────────────────────────
            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                //% "Tap SpO₂ or HRV to measure"
                text: qsTrId("id-tap-to-measure")
                basePixelSize: 14
                color: AppColors.textSoft
                width: parent.width * 0.82
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
            }

            Item { width: 1; height: Dims.h(8) }
        }
    }
}
