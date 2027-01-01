import QtQuick 2.9
import org.asteroid.controls 1.0
import org.asteroid.utils 1.0
import org.bolide.fitness 1.0
import org.bolide.fitnessui 1.0
import org.bolide.theme 1.0
import "components"

Item {
    id: settingsPage
    objectName: "fitnessSettingsPage"

    function resetView() {
        settingsFlickable.contentY = 0
    }

    property var profileData: ({})

    Component.onCompleted: refreshProfile()

    function refreshProfile() {
        profileData = WorkoutManager.userProfile()
    }

    function value(key, fallback) {
        var profile = profileData || {}
        return profile[key] === undefined
               ? fallback
               : profile[key]
    }

    function updateProfile(key, newValue) {
        var updated = {}
        var profile = profileData || {}
        for (var existing in profile)
            updated[existing] = profile[existing]
        updated[key] = newValue
        if (WorkoutManager.setUserProfile(updated))
            profileData = updated
    }

    Flickable {
        id: settingsFlickable
        anchors.fill: parent
        contentHeight: col.height + Dims.h(12)
        flickableDirection: Flickable.VerticalFlick
        clip: true

        Column {
            id: col
            width: parent.width
            topPadding: Dims.h(14)
            bottomPadding: Dims.h(10)
            spacing: Dims.h(3)

            // ── Title ───────────────────────────────────────────────────
            AdaptiveLabel {
                objectName: "fitnessSettingsTitle"
                anchors.horizontalCenter: parent.horizontalCenter
                //% "Settings"
                text: qsTrId("id-settings")
                basePixelSize: 20
                font.bold: true
                color: AppColors.text
            }

            // ── User Profile ────────────────────────────────────────────
            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                //% "User Profile"
                text: qsTrId("id-user-profile")
                basePixelSize: 14
                font.bold: true
                color: AppColors.accent
            }

            Column {
                width: parent.width - Dims.w(8)
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Dims.h(2)

                /* Age */
                Row {
                    width: parent.width
                    height:
                        Math.max(
                            UiScale.controlPx(44),
                            ageValue.implicitHeight
                                + Dims.h(2))
                    AdaptiveLabel {
                        width: parent.width * 0.48
                        text: qsTrId("id-age")
                        basePixelSize: 14
                        color: AppColors.text
                        wrapMode: Text.Wrap
                        anchors.verticalCenter:
                            parent.verticalCenter
                    }
                    AdaptiveLabel {
                        id: ageValue
                        width: parent.width * 0.52
                        text: value("age", 30).toString()
                        basePixelSize: 14
                        font.bold: true
                        color: AppColors.textSoft
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignRight
                        anchors.verticalCenter:
                            parent.verticalCenter
                    }
                }

                /* Weight */
                Row {
                    width: parent.width
                    height:
                        Math.max(
                            UiScale.controlPx(44),
                            weightValue.implicitHeight
                                + Dims.h(2))
                    AdaptiveLabel {
                        width: parent.width * 0.48
                        text: qsTrId("id-weight")
                        basePixelSize: 14
                        color: AppColors.text
                        wrapMode: Text.Wrap
                        anchors.verticalCenter:
                            parent.verticalCenter
                    }
                    AdaptiveLabel {
                        id: weightValue
                        width: parent.width * 0.52
                        text: value("weight_kg", 70) + " kg"
                        basePixelSize: 14
                        font.bold: true
                        color: AppColors.textSoft
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignRight
                        anchors.verticalCenter:
                            parent.verticalCenter
                    }
                }

                /* Height */
                Row {
                    width: parent.width
                    height:
                        Math.max(
                            UiScale.controlPx(44),
                            heightValue.implicitHeight
                                + Dims.h(2))
                    AdaptiveLabel {
                        width: parent.width * 0.48
                        text: qsTrId("id-height")
                        basePixelSize: 14
                        color: AppColors.text
                        wrapMode: Text.Wrap
                        anchors.verticalCenter:
                            parent.verticalCenter
                    }
                    AdaptiveLabel {
                        id: heightValue
                        width: parent.width * 0.52
                        text: value("height_cm", 175) + " cm"
                        basePixelSize: 14
                        font.bold: true
                        color: AppColors.textSoft
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignRight
                        anchors.verticalCenter:
                            parent.verticalCenter
                    }
                }

                /* Gender toggle */
                Item {
                    width: parent.width
                    height:
                        Math.max(
                            UiScale.controlPx(48),
                            genderValue.implicitHeight
                                + Dims.h(2))
                    Row {
                        anchors.fill: parent
                        AdaptiveLabel {
                            width: parent.width * 0.48
                            text: qsTrId("id-gender")
                            basePixelSize: 14
                            color: AppColors.text
                            wrapMode: Text.Wrap
                            anchors.verticalCenter:
                                parent.verticalCenter
                        }
                        AdaptiveLabel {
                            id: genderValue
                            width: parent.width * 0.52
                            text: value("gender", "male") === "male" ? qsTrId("id-male") : qsTrId("id-female")
                            basePixelSize: 14
                            font.bold: true
                            color: AppColors.textSoft
                            anchors.verticalCenter:
                                parent.verticalCenter
                            wrapMode: Text.Wrap
                            horizontalAlignment:
                                Text.AlignRight
                        }
                    }
                    MouseArea {
                        anchors.fill: parent
                        onClicked: updateProfile(
                            "gender",
                            value("gender", "male") === "male"
                                ? "female"
                                : "male")
                    }
                }

                /* Max HR */
                Row {
                    width: parent.width
                    height:
                        Math.max(
                            UiScale.controlPx(44),
                            maxHrValue.implicitHeight
                                + Dims.h(2))
                    AdaptiveLabel {
                        width: parent.width * 0.48
                        text: qsTrId("id-max-hr")
                        basePixelSize: 14
                        color: AppColors.text
                        wrapMode: Text.Wrap
                        anchors.verticalCenter:
                            parent.verticalCenter
                    }
                    AdaptiveLabel {
                        id: maxHrValue
                        width: parent.width * 0.52
                        text: value("max_hr", 190) + " bpm"
                        basePixelSize: 14
                        font.bold: true
                        color: "#F44336"
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignRight
                        anchors.verticalCenter:
                            parent.verticalCenter
                    }
                }
            }

            // ── Data ────────────────────────────────────────────────────
            Item { width: 1; height: Dims.h(2) }

            AdaptiveLabel {
                anchors.horizontalCenter: parent.horizontalCenter
                //% "Data"
                text: qsTrId("id-data")
                basePixelSize: 14
                font.bold: true
                color: AppColors.accent
            }

            Row {
                width: parent.width - Dims.w(8)
                anchors.horizontalCenter: parent.horizontalCenter
                height:
                    Math.max(
                        UiScale.controlPx(44),
                        autoExportLabel.implicitHeight
                            + Dims.h(2))

                AdaptiveLabel {
                    id: autoExportLabel
                    //% "Auto-export workouts"
                    text: qsTrId("id-auto-export")
                    basePixelSize: 14
                    color: AppColors.text
                    anchors.verticalCenter: parent.verticalCenter
                    width: parent.width - exportOwner.width
                    wrapMode: Text.Wrap
                }

                AdaptiveLabel {
                    id: exportOwner
                    text: "powerd"
                    width:
                        Math.max(
                            Dims.w(18),
                            implicitWidth)
                    horizontalAlignment: Text.AlignRight
                    basePixelSize: 14
                    color: AppColors.accent
                    anchors.verticalCenter:
                        parent.verticalCenter
                    wrapMode: Text.Wrap
                }
            }

            // ── About ───────────────────────────────────────────────────
            Item { width: 1; height: Dims.h(2) }

            Column {
                width: parent.width
                spacing: Dims.h(1)

                AdaptiveLabel {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: "Bolide Fitness"
                    basePixelSize: 14
                    color: AppColors.textSoft
                    width: parent.width * 0.82
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }

                AdaptiveLabel {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: "v1.0.0 • GPLv3"
                    basePixelSize: 14
                    color: AppColors.textSoft
                    width: parent.width * 0.82
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                }
            }

            Item { width: 1; height: Dims.h(10) }
        }
    }
}
