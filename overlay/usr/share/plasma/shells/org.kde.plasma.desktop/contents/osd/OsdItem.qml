/*
    SPDX-FileCopyrightText: 2014 Martin Klapetek <mklapetek@kde.org>
    SPDX-FileCopyrightText: 2019 Kai Uwe Broulik <kde@broulik.de>
    DuoLinux unified 0-100% blue + 100-125% orange manual boost OSD bar.

    SPDX-License-Identifier: GPL-2.0-or-later
*/

import QtQuick
import QtQuick.Layouts

import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.extras as PlasmaExtras
import org.kde.kirigami as Kirigami

RowLayout {
    id: root

    // OSD Timeout in msecs - how long it will stay on the screen
    property int timeout: 1800
    // This is either a text or a number, if showingProgress is set to true,
    // the number will be used as a value for the progress bar
    property var osdValue
    // Maximum percent value
    property int osdMaxValue: 100
    // Additional text if showingProgress is set to true
    property string osdAdditionalText: ""
    // Icon name to display
    property string icon
    // Set to true if the value is meant for progress bar,
    // false for displaying the value as normal text
    property bool showingProgress: false

    readonly property real numericValue: Math.max(0, Number(root.osdValue) || 0)
    readonly property bool isBoostScale: root.osdMaxValue > 100

    function formatPercent(number) {
        return i18ndc("plasma_shell_org.kde.plasma.desktop", "Percentage value", "%1%", number);
    }

    spacing: Kirigami.Units.largeSpacing

    Layout.preferredWidth: Math.max(Math.min(Screen.desktopAvailableWidth / 2, implicitWidth), Kirigami.Units.gridUnit * 16)
    Layout.preferredHeight: Math.max(iconItem.Layout.preferredHeight, implicitHeight)
    Layout.minimumWidth: Layout.preferredWidth
    Layout.minimumHeight: Layout.preferredHeight
    Layout.maximumWidth: Layout.preferredWidth
    Layout.maximumHeight: Layout.preferredHeight
    width: Layout.preferredWidth
    height: Layout.preferredHeight

    Kirigami.Icon {
        id: iconItem
        Layout.leftMargin: Kirigami.Units.smallSpacing // Left end spacing
        Layout.preferredWidth: Kirigami.Units.iconSizes.medium
        Layout.preferredHeight: Kirigami.Units.iconSizes.medium
        Layout.alignment: Qt.AlignVCenter
        source: root.icon
        visible: valid
    }

    ColumnLayout {
        spacing: Kirigami.Units.smallSpacing

        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.topMargin: Kirigami.Units.smallSpacing
        Layout.bottomMargin: Kirigami.Units.smallSpacing
        Layout.alignment: Qt.AlignVCenter

        PlasmaExtras.Heading {
            id: label
            Layout.fillWidth: true
            Layout.leftMargin: iconItem.valid ? 0 : Kirigami.Units.smallSpacing
            Layout.rightMargin: Kirigami.Units.smallSpacing
            level: 3
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            textFormat: Text.PlainText
            wrapMode: Text.NoWrap
            elide: Text.ElideRight
            text: (root.showingProgress ? root.osdAdditionalText : root.osdValue) ?? ""
            visible: text != ""
        }

        RowLayout {
            visible: root.showingProgress
            spacing: Kirigami.Units.smallSpacing

            // Standard 0..100% progress bar for brightness and normal sliders
            PlasmaComponents3.ProgressBar {
                id: progressBar
                visible: !root.isBoostScale
                Layout.leftMargin: iconItem.valid ? 0 : Kirigami.Units.smallSpacing
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                Layout.minimumWidth: 0
                Layout.rightMargin: Kirigami.Units.smallSpacing
                from: 0
                to: Math.max(1, root.osdMaxValue)
                value: root.numericValue
            }

            // Unified 0..125% dual-color volume bar:
            //   0% -> 100%: Plasma highlight blue
            //   100% -> 125%: vibrant orange boost segment seamlessly extending past the 100% notch
            Item {
                id: boostBar
                visible: root.isBoostScale
                Layout.leftMargin: iconItem.valid ? 0 : Kirigami.Units.smallSpacing
                Layout.rightMargin: Kirigami.Units.smallSpacing
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.preferredHeight: 16
                Layout.alignment: Qt.AlignVCenter

                readonly property real maxVal: Math.max(101, root.osdMaxValue)
                readonly property real clampedVal: Math.min(maxVal, root.numericValue)
                readonly property real splitRatio: 100.0 / maxVal
                readonly property real blueRatio: Math.min(100.0, clampedVal) / maxVal
                readonly property real orangeRatio: Math.max(0.0, clampedVal - 100.0) / maxVal
                readonly property bool boosted: clampedVal > 100.0

                // Background pill track
                Rectangle {
                    id: track
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.left: parent.left
                    anchors.right: parent.right
                    height: 8
                    radius: 4
                    color: Qt.rgba(1, 1, 1, 0.16)
                    border.width: 1
                    border.color: Qt.rgba(1, 1, 1, 0.10)
                    clip: true

                    // Subtle warm tint on the 100%..125% boost track zone
                    Rectangle {
                        x: Math.round(track.width * boostBar.splitRatio)
                        y: 0
                        width: Math.max(0, track.width - x)
                        height: track.height
                        color: Qt.rgba(0.96, 0.62, 0.04, 0.16)
                    }

                    // Blue fill: 0% -> min(value, 100%)
                    Rectangle {
                        id: blueFill
                        x: 0
                        y: 0
                        height: track.height
                        width: Math.round(track.width * boostBar.blueRatio)
                        radius: boostBar.boosted ? 0 : 4
                        color: Kirigami.Theme.highlightColor

                        Behavior on width {
                            NumberAnimation { duration: 75; easing.type: Easing.OutCubic }
                        }

                        // Keep left edge rounded even when boosted
                        Rectangle {
                            visible: boostBar.boosted && parent.width >= 4
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            width: 8
                            radius: 4
                            color: parent.color
                        }
                    }

                    // Orange boost fill: seamlessly extends from 100% -> 125%
                    Rectangle {
                        id: orangeFill
                        visible: boostBar.orangeRatio > 0.001
                        x: Math.round(track.width * boostBar.splitRatio)
                        y: 0
                        height: track.height
                        width: Math.round(track.width * boostBar.orangeRatio)
                        color: "#F59E0B"

                        Behavior on width {
                            NumberAnimation { duration: 75; easing.type: Easing.OutCubic }
                        }

                        // Rounded right cap on the orange boost tip
                        Rectangle {
                            visible: parent.width >= 4
                            anchors.right: parent.right
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            width: Math.min(8, parent.width)
                            radius: 4
                            color: parent.color
                        }
                    }
                }

                // Crisp 100% threshold notch marker across the track
                Rectangle {
                    x: Math.round(track.width * boostBar.splitRatio) - 1
                    anchors.verticalCenter: track.verticalCenter
                    width: 2
                    height: 12
                    radius: 1
                    color: boostBar.boosted ? "#FFF7ED" : Qt.rgba(1, 1, 1, 0.55)
                }
            }

            // Get the width of a three-digit number so we can size the label
            // to the maximum width to avoid the progress bar resizing itself
            TextMetrics {
                id: widestLabelSize
                text: formatPercent(Math.max(100, root.osdMaxValue))
                font: percentageLabel.font
            }

            // Numerical display of progress bar value
            PlasmaExtras.Heading {
                id: percentageLabel
                Layout.rightMargin: Kirigami.Units.smallSpacing // Right end spacing
                Layout.fillHeight: true
                Layout.preferredWidth: Math.ceil(widestLabelSize.advanceWidth)
                Layout.alignment: Qt.AlignVCenter
                level: 3
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                text: formatPercent(Math.round(root.numericValue))
                textFormat: Text.PlainText
                wrapMode: Text.NoWrap
                visible: root.showingProgress
                color: {
                    if (root.numericValue <= 100) {
                        return Kirigami.Theme.textColor
                    } else if (root.numericValue <= 125) {
                        return "#F59E0B"
                    } else {
                        return Kirigami.Theme.negativeTextColor
                    }
                }
            }
        }
    }
}
