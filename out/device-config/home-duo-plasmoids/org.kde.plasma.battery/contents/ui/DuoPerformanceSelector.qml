/*
    SPDX-FileCopyrightText: 2026 DuoLinux Contributors

    SPDX-License-Identifier: LGPL-2.0-or-later
*/

import QtQuick
import QtQuick.Layouts

import org.kde.plasma.components as PlasmaComponents3
import org.kde.kirigami as Kirigami

Item {
    id: root

    property string activeProfile: "balanced"
    property string effectiveProfile: "balanced"
    property bool gamemodeActive: false
    property int gpuMaxMhz: 950
    property bool usbPlugged: false
    property real usbLimitW: 0.0
    property string usbSupplyLabel: ""
    property string telemetrySummary: ""
    property bool busy: false
    property string errorText: ""

    signal profileSelected(string profile)

    implicitHeight: contentCol.implicitHeight + 16

    readonly property int displayGpuMaxMhz: root.gpuMaxMhz > 0 ? root.gpuMaxMhz : 950
    readonly property bool isLimitedSupply: root.usbPlugged && root.usbLimitW > 0.0 && root.usbLimitW < 10.0
    readonly property bool isFastSupply: root.usbPlugged && root.usbLimitW >= 14.0
    readonly property bool showSupplyBadge: isLimitedSupply || isFastSupply
    readonly property string formattedSupplyBase: {
        if (root.usbSupplyLabel !== "") {
            return root.usbSupplyLabel;
        }
        const roundedTenths = Math.round(root.usbLimitW * 10) / 10;
        const wStr = (Math.abs(roundedTenths - Math.round(roundedTenths)) < 0.05)
            ? String(Math.round(roundedTenths))
            : roundedTenths.toFixed(1);
        return root.usbLimitW >= 14.0 ? (wStr + "W USB-C") : (wStr + "W USB");
    }
    readonly property string supplyBadgeText: root.isLimitedSupply
        ? (root.formattedSupplyBase + " · Limited")
        : root.formattedSupplyBase

    readonly property var profileOptions: [
        {
            key: "quiet",
            title: "Quiet",
            subtitle: "1401/600 · Silent",
            badge: "Silent",
            accent: "#2DD4BF",
            fill: Qt.rgba(0.08, 0.58, 0.54, 0.34),
            badgeFill: Qt.rgba(0.08, 0.58, 0.54, 0.28),
            titleColor: "#CCFBF1",
            subColor: "#99F6E4"
        },
        {
            key: "balanced",
            title: "Balanced",
            subtitle: "1804/" + root.displayGpuMaxMhz + " · Quiet+",
            badge: "Quiet+",
            accent: "#38BDF8",
            fill: Qt.rgba(0.08, 0.48, 0.78, 0.36),
            badgeFill: Qt.rgba(0.08, 0.48, 0.78, 0.28),
            titleColor: "#E0F2FE",
            subColor: "#BAE6FD"
        },
        {
            key: "performance",
            title: "Max Override",
            subtitle: "2016/" + root.displayGpuMaxMhz + " · Max",
            badge: "Max",
            accent: "#FB923C",
            fill: Qt.rgba(0.85, 0.34, 0.08, 0.36),
            badgeFill: Qt.rgba(0.85, 0.34, 0.08, 0.28),
            titleColor: "#FFEDD5",
            subColor: "#FED7AA"
        }
    ]

    readonly property var activeOption: {
        for (let i = 0; i < profileOptions.length; ++i) {
            if (profileOptions[i].key === root.activeProfile) {
                return profileOptions[i];
            }
        }
        return profileOptions[1];
    }

    ColumnLayout {
        id: contentCol
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.leftMargin: 10
        anchors.rightMargin: 10
        anchors.topMargin: 8
        spacing: 7

        // Header row: icon + title + active mode pill
        RowLayout {
            Layout.fillWidth: true
            spacing: 6

            Kirigami.Icon {
                source: "speedometer"
                Layout.preferredWidth: 18
                Layout.preferredHeight: 18
                Layout.alignment: Qt.AlignVCenter
            }

            PlasmaComponents3.Label {
                Layout.fillWidth: true
                text: "Performance & Power"
                textFormat: Text.PlainText
                font.pixelSize: 13
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }

            Rectangle {
                visible: root.gamemodeActive
                implicitHeight: 20
                implicitWidth: gmLbl.implicitWidth + 12
                radius: 10
                color: Qt.rgba(0.13, 0.77, 0.37, 0.24)
                border.width: 1
                border.color: "#4ADE80"

                Text {
                    id: gmLbl
                    anchors.centerIn: parent
                    text: "Game Boost"
                    color: "#BBF7D0"
                    font.pixelSize: 10
                    font.weight: Font.Bold
                    renderType: Text.NativeRendering
                }
            }

            Rectangle {
                implicitHeight: 20
                implicitWidth: modePillLbl.implicitWidth + 12
                radius: 10
                color: root.activeOption.badgeFill
                border.width: 1
                border.color: root.activeOption.accent

                Text {
                    id: modePillLbl
                    anchors.centerIn: parent
                    text: root.activeOption.badge
                    color: root.activeOption.titleColor
                    font.pixelSize: 10
                    font.weight: Font.Bold
                    renderType: Text.NativeRendering
                }
            }
        }

        // 3-Button Touch-Friendly Segmented Selector (>= 48px height)
        Rectangle {
            id: segmentedTray
            Layout.fillWidth: true
            implicitHeight: 56
            radius: 10
            color: Qt.rgba(0, 0, 0, 0.24)
            border.width: 1
            border.color: Qt.rgba(1, 1, 1, 0.09)

            RowLayout {
                anchors.fill: parent
                anchors.margins: 4
                spacing: 4

                Repeater {
                    model: root.profileOptions

                    Rectangle {
                        id: segBtn
                        required property var modelData
                        readonly property bool isActive: root.activeProfile === modelData.key

                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        Layout.fillHeight: true
                        implicitHeight: 48
                        radius: 7

                        color: isActive
                            ? modelData.fill
                            : (btnMouse.pressed ? Qt.rgba(1, 1, 1, 0.12)
                               : (btnMouse.containsMouse ? Qt.rgba(1, 1, 1, 0.07) : "transparent"))
                        border.width: isActive ? 2 : (btnMouse.containsMouse ? 1 : 0)
                        border.color: isActive ? modelData.accent : Qt.rgba(1, 1, 1, 0.16)

                        Behavior on color {
                            ColorAnimation { duration: 130 }
                        }

                        Accessible.role: Accessible.RadioButton
                        Accessible.name: modelData.title + " (" + modelData.subtitle + ")"
                        Accessible.checked: isActive

                        ColumnLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 4
                            anchors.rightMargin: 4
                            anchors.topMargin: 4
                            anchors.bottomMargin: 4
                            spacing: 1

                            Text {
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignHCenter
                                horizontalAlignment: Text.AlignHCenter
                                text: modelData.title
                                textFormat: Text.PlainText
                                color: segBtn.isActive ? modelData.titleColor : Kirigami.Theme.textColor
                                opacity: segBtn.isActive ? 1.0 : 0.88
                                font.pixelSize: 12
                                font.weight: segBtn.isActive ? Font.Bold : Font.DemiBold
                                elide: Text.ElideRight
                                renderType: Text.NativeRendering
                            }

                            Text {
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignHCenter
                                horizontalAlignment: Text.AlignHCenter
                                text: modelData.subtitle
                                textFormat: Text.PlainText
                                color: segBtn.isActive ? modelData.subColor : Kirigami.Theme.textColor
                                opacity: segBtn.isActive ? 0.95 : 0.56
                                font.pixelSize: 10
                                font.weight: Font.Medium
                                elide: Text.ElideRight
                                renderType: Text.NativeRendering
                            }
                        }

                        MouseArea {
                            id: btnMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: root.profileSelected(segBtn.modelData.key)
                        }
                    }
                }
            }
        }

        // Crisp 1-line live PMI632 power + thermal + fan readout
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 26
            radius: 6
            color: Qt.rgba(0, 0, 0, 0.20)
            border.width: 1
            border.color: Qt.rgba(1, 1, 1, 0.07)

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 9
                anchors.rightMargin: 9
                spacing: 6

                Rectangle {
                    width: 6
                    height: 6
                    radius: 3
                    Layout.alignment: Qt.AlignVCenter
                    color: root.gamemodeActive ? "#4ADE80" : root.activeOption.accent
                }

                Text {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    text: root.telemetrySummary !== ""
                        ? root.telemetrySummary
                        : "Reading power & thermal sensors…"
                    textFormat: Text.PlainText
                    color: Kirigami.Theme.textColor
                    opacity: 0.88
                    font.pixelSize: 11
                    font.weight: Font.Medium
                    elide: Text.ElideRight
                    renderType: Text.NativeRendering
                }

                Rectangle {
                    visible: root.showSupplyBadge
                    Layout.alignment: Qt.AlignVCenter
                    Layout.maximumWidth: 140
                    implicitHeight: 18
                    implicitWidth: Math.min(supplyBadgeLbl.implicitWidth + 10, 140)
                    radius: 9
                    color: root.isLimitedSupply
                        ? Qt.rgba(0.96, 0.62, 0.04, 0.22)
                        : Qt.rgba(0.08, 0.72, 0.65, 0.22)
                    border.width: 1
                    border.color: root.isLimitedSupply ? "#FBBF24" : "#2DD4BF"

                    Text {
                        id: supplyBadgeLbl
                        anchors.centerIn: parent
                        width: Math.min(implicitWidth, parent.width - 8)
                        text: root.supplyBadgeText
                        textFormat: Text.PlainText
                        color: root.isLimitedSupply ? "#FDE68A" : "#99F6E4"
                        font.pixelSize: 10
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                        horizontalAlignment: Text.AlignHCenter
                        renderType: Text.NativeRendering
                    }
                }
            }
        }

        PlasmaComponents3.Label {
            visible: root.errorText !== ""
            Layout.fillWidth: true
            text: root.errorText
            textFormat: Text.PlainText
            color: Kirigami.Theme.negativeTextColor
            font.pixelSize: 11
            wrapMode: Text.WordWrap
        }
    }
}
