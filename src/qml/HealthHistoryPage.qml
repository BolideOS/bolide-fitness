import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0
import "components"

Item {
    id: historyPage
    objectName:
        "healthHistoryPage-"
        + screenMetric

    property string screenMetric:
        parent && parent.screenMetric
            ? parent.screenMetric
            : "hr"
    property bool routeActive:
        parent && parent.routeActive
            ? true
            : false
    property bool ownsDemand: false
    readonly property string demandToken:
        parent && parent.screenId
            ? parent.screenId
            : "health-history-view"

    function resetView()
    {
        historyFlickable.contentY = 0
    }

    function activateRoute()
    {
        if (routeActive) {
            HealthHistory.setMetric(
                screenMetric)
            if (!ownsDemand) {
                ownsDemand = true
                HealthHistory.setDemanded(
                    demandToken, true)
            }
        } else if (!routeActive
                && ownsDemand) {
            ownsDemand = false
            HealthHistory.setDemanded(
                demandToken, false)
        }
    }

    function formatTimestamp(timestamp)
    {
        if (!timestamp)
            return qsTr("--:--")
        var value = new Date(timestamp)
        var hours = value.getHours()
        var minutes = value.getMinutes()
        return (hours < 10 ? "0" : "")
            + hours
            + ":"
            + (minutes < 10 ? "0" : "")
            + minutes
    }

    function metricTitle()
    {
        return HealthHistory.metric === "hr"
            ? qsTr("Heart Rate History")
            : qsTr("Step History")
    }

    function statusText()
    {
        if (HealthHistory.status
                === "loading")
            return qsTr(
                "Reading persisted history...")
        if (HealthHistory.status
                === "empty")
            return HealthHistory.statusMessage
        if (HealthHistory.status
                === "unavailable")
            return HealthHistory.statusMessage
                || qsTr(
                    "History unavailable")
        if (HealthHistory.status
                === "invalid")
            return HealthHistory.statusMessage
                || qsTr(
                    "History data is invalid")
        if (HealthHistory.status
                === "partial")
            return HealthHistory.statusMessage
        return ""
    }

    onScreenMetricChanged: activateRoute()
    onRouteActiveChanged: activateRoute()
    Component.onCompleted: activateRoute()
    Component.onDestruction: {
        if (ownsDemand)
            HealthHistory.setDemanded(
                demandToken, false)
    }

    Rectangle {
        anchors.fill: parent
        color: "#000000"
    }

    Flickable {
        id: historyFlickable
        objectName: "healthHistoryFlickable"
        anchors.fill: parent
        contentHeight:
            historyContent.height
            + Dims.h(14)
        flickableDirection:
            Flickable.VerticalFlick
        clip: true

        Column {
            id: historyContent
            width: parent.width
            topPadding: Dims.h(12)
            bottomPadding: Dims.h(10)
            spacing: Dims.h(2)

            AdaptiveLabel {
                objectName:
                    "healthHistoryTitle"
                width: parent.width * 0.82
                anchors.horizontalCenter:
                    parent.horizontalCenter
                text: metricTitle()
                basePixelSize: 20
                font.bold: true
                color:
                    HealthHistory.metric
                            === "hr"
                        ? "#FF5252"
                        : "#8BC34A"
                wrapMode: Text.Wrap
                horizontalAlignment:
                    Text.AlignHCenter
            }

            Row {
                id: metricTabs
                width: parent.width * 0.86
                anchors.horizontalCenter:
                    parent.horizontalCenter
                spacing: Dims.w(3)

                Repeater {
                    model: [
                        {
                            id: "hr",
                            label: qsTr(
                                "Heart Rate")
                        },
                        {
                            id: "steps",
                            label: qsTr(
                                "Steps")
                        }
                    ]

                    Rectangle {
                        objectName:
                            "healthHistoryMetric-"
                            + modelData.id
                        width: (metricTabs.width - metricTabs.spacing) / 2
                        height:
                            Math.max(
                                UiScale.controlPx(48),
                                metricTabLabel.implicitHeight + Dims.h(3))
                        radius: height / 2
                        color:
                            HealthHistory.metric
                                    === modelData.id
                                ? (modelData.id
                                        === "hr"
                                   ? "#55FF5252"
                                   : "#558BC34A")
                                : AppColors.buttonFill
                        border.width:
                            HealthHistory.metric
                                === modelData.id
                                ? 1
                                : 0
                        border.color:
                            modelData.id
                                    === "hr"
                                ? "#FF5252"
                                : "#8BC34A"

                        AdaptiveLabel {
                            id: metricTabLabel
                            objectName: "healthHistoryMetricLabel-" + modelData.id
                            anchors.centerIn: parent
                            width:
                                parent.width
                                - Dims.w(5)
                            text: modelData.label
                            basePixelSize: 18
                            color: AppColors.text
                            wrapMode: Text.Wrap
                            horizontalAlignment:
                                Text.AlignHCenter
                        }

                        MouseArea {
                            anchors.fill: parent
                            onClicked:
                                HealthHistory.setMetric(
                                    modelData.id)
                        }
                    }
                }
            }

            Rectangle {
                width: parent.width * 0.86
                anchors.horizontalCenter:
                    parent.horizontalCenter
                height:
                    Math.max(
                        UiScale.controlPx(112),
                        summaryColumn.implicitHeight
                            + 2 * Dims.w(4))
                radius: Dims.l(2)
                color: AppColors.rowFill

                Column {
                    id: summaryColumn
                    anchors {
                        fill: parent
                        margins: Dims.w(4)
                    }
                    spacing: Dims.h(0.8)

                    AdaptiveLabel {
                        objectName: "healthHistorySummaryCaption"
                        width: parent.width
                        text:
                            HealthHistory.metric
                                    === "hr"
                                ? qsTr(
                                    "Latest genuine reading")
                                : qsTr(
                                    "Steps, last 24 hours")
                        basePixelSize: 18
                        color: AppColors.textSoft
                        wrapMode: Text.Wrap
                        horizontalAlignment:
                            Text.AlignHCenter
                    }

                    AdaptiveLabel {
                        objectName:
                            "healthHistoryPrimaryValue"
                        width: parent.width
                        text:
                            HealthHistory.readingCount
                                    > 0
                                ? (HealthHistory.metric
                                        === "hr"
                                   ? Math.round(
                                       HealthHistory.latestValue)
                                   : Math.round(
                                       HealthHistory.totalValue))
                                  + (HealthHistory.metric
                                        === "hr"
                                     ? " bpm"
                                     : " " + qsTr(
                                         "steps"))
                                : "--"
                        basePixelSize: 40
                        font.bold: true
                        color:
                            HealthHistory.metric
                                    === "hr"
                                ? "#FF5252"
                                : "#8BC34A"
                        wrapMode: Text.Wrap
                        horizontalAlignment:
                            Text.AlignHCenter
                    }

                    AdaptiveLabel {
                        width: parent.width
                        text:
                            HealthHistory.metric
                                    === "hr"
                                ? qsTr(
                                    "Average ")
                                    + (HealthHistory.readingCount
                                       > 0
                                       ? Math.round(
                                           HealthHistory.averageValue)
                                       : "--")
                                    + " bpm · "
                                    + HealthHistory.readingCount
                                    + " "
                                    + qsTr(
                                        "readings")
                                : qsTr(
                                    "Latest 10 min ")
                                    + (HealthHistory.readingCount
                                       > 0
                                       ? Math.round(
                                           HealthHistory.latestValue)
                                       : "--")
                                    + " · "
                                    + HealthHistory.readingCount
                                    + " "
                                    + qsTr(
                                        "active periods")
                        basePixelSize: 18
                        color: AppColors.textSoft
                        wrapMode: Text.Wrap
                        horizontalAlignment:
                            Text.AlignHCenter
                    }
                }
            }

            HealthHistoryChart {
                id: historyChart
                width: parent.width * 0.88
                anchors.horizontalCenter:
                    parent.horizontalCenter
                height:
                    Math.max(
                        Dims.h(42),
                        UiScale.textPx(190))
                samples:
                    HealthHistory.samples
                events:
                    HealthHistory.events
                gaps:
                    HealthHistory.gaps
                metric:
                    HealthHistory.metric
                expectedIntervalMs:
                    HealthHistory.expectedIntervalMs
            }

            Row {
                width: parent.width * 0.86
                anchors.horizontalCenter:
                    parent.horizontalCenter
                spacing: Dims.w(3)

                AdaptiveLabel {
                    width:
                        (parent.width
                         - Dims.w(3)) / 2
                    text:
                        qsTr("Misses: ")
                        + HealthHistory.missCount
                    basePixelSize: 18
                    color: "#FF7043"
                    wrapMode: Text.Wrap
                    horizontalAlignment:
                        Text.AlignHCenter
                }

                AdaptiveLabel {
                    width:
                        (parent.width
                         - Dims.w(3)) / 2
                    text:
                        HealthHistory.metric
                                === "steps"
                            ? qsTr(
                                "Counter resets: ")
                                + HealthHistory.resetCount
                            : qsTr(
                                "Data gaps: ")
                                + HealthHistory.gaps.length
                    basePixelSize: 18
                    color:
                        HealthHistory.metric
                                === "steps"
                            ? "#FFC107"
                            : "#FFB74D"
                    wrapMode: Text.Wrap
                    horizontalAlignment:
                        Text.AlignHCenter
                }
            }

            AdaptiveLabel {
                width: parent.width * 0.82
                anchors.horizontalCenter:
                    parent.horizontalCenter
                visible:
                    HealthHistory.readingCount
                        > 0
                text:
                    qsTr("From ")
                    + formatTimestamp(
                        HealthHistory.firstTimestampMs)
                    + qsTr(" to ")
                    + formatTimestamp(
                        HealthHistory.lastTimestampMs)
                basePixelSize: 18
                color: AppColors.textSoft
                wrapMode: Text.Wrap
                horizontalAlignment:
                    Text.AlignHCenter
            }

            AdaptiveLabel {
                objectName:
                    "healthHistoryStatus"
                width: parent.width * 0.84
                anchors.horizontalCenter:
                    parent.horizontalCenter
                visible:
                    statusText().length > 0
                text: statusText()
                basePixelSize: 18
                color:
                    HealthHistory.status
                            === "invalid"
                        || HealthHistory.status
                            === "unavailable"
                        ? "#FF8A65"
                        : AppColors.textSoft
                wrapMode: Text.Wrap
                horizontalAlignment:
                    Text.AlignHCenter
            }

            Rectangle {
                objectName:
                    "healthHistoryRefresh"
                width:
                    Math.min(
                        parent.width * 0.86,
                        Math.max(
                            UiScale.controlPx(144),
                            refreshLabel.implicitWidth + Dims.w(10)))
                height:
                    Math.max(
                        UiScale.controlPx(48),
                        refreshLabel.implicitHeight + Dims.h(3))
                anchors.horizontalCenter:
                    parent.horizontalCenter
                radius: height / 2
                color: AppColors.buttonFill

                AdaptiveLabel {
                    id: refreshLabel
                    anchors.centerIn: parent
                    width:
                        parent.width
                        - Dims.w(6)
                    text:
                        HealthHistory.loading
                            ? qsTr(
                                "Reading...")
                            : qsTr(
                                "Refresh")
                    basePixelSize: 18
                    color:
                        HealthHistory.loading
                            ? AppColors.textSoft
                            : AppColors.text
                    wrapMode: Text.Wrap
                    horizontalAlignment:
                        Text.AlignHCenter
                }

                MouseArea {
                    anchors.fill: parent
                    enabled:
                        !HealthHistory.loading
                    onClicked:
                        HealthHistory.refresh()
                }
            }

            AdaptiveLabel {
                width: parent.width * 0.84
                anchors.horizontalCenter:
                    parent.horizontalCenter
                text:
                    HealthHistory.metric
                            === "steps"
                        ? qsTr(
                            "Each bar is the steps "
                            + "persisted in a 10 minute "
                            + "period. "
                            + "Read-only persisted data; "
                            + "no sensor is started.")
                        : qsTr(
                            "Only persisted powerd "
                            + "readings are shown. Miss "
                            + "markers are not invented "
                            + "heart-rate values. "
                            + "Read-only; no sensor is "
                            + "started.")
                basePixelSize: 18
                color: AppColors.textSoft
                wrapMode: Text.Wrap
                horizontalAlignment:
                    Text.AlignHCenter
            }

            Item {
                width: 1
                height: Dims.h(8)
            }
        }
    }
}
