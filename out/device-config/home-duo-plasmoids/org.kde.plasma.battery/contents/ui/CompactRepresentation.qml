/*
    SPDX-FileCopyrightText: 2011 Sebastian Kügler <sebas@kde.org>
    SPDX-FileCopyrightText: 2011 Viranch Mehta <viranch.mehta@gmail.com>
    SPDX-FileCopyrightText: 2013 Kai Uwe Broulik <kde@privat.broulik.de>
    SPDX-FileCopyrightText: 2023 Natalie Clarius <natalie.clarius@kde.org>
    SPDX-FileCopyrightText: 2026 DuoLinux Contributors

    SPDX-License-Identifier: LGPL-2.0-or-later
*/

import QtQuick
import QtQuick.Layouts

import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.workspace.components as WorkspaceComponents
import org.kde.kirigami as Kirigami

import org.kde.plasma.private.battery

MouseArea {
    id: root

    readonly property bool isHorizontalPanel: Plasmoid.formFactor === PlasmaCore.Types.Horizontal
    readonly property bool isConstrained: [PlasmaCore.Types.Vertical, PlasmaCore.Types.Horizontal].includes(Plasmoid.formFactor)
        || Plasmoid.containmentDisplayHints & PlasmaCore.Types.ContainmentForcesSquarePlasmoids
    readonly property bool showInlinePercentPill: isHorizontalPanel
        && Plasmoid.configuration.showPercentage
        && root.hasInternalBatteries
        && !(root.isManuallyInhibited && !root.isDischarging)

    property int batteryPercent: 0
    property bool batteryPluggedIn: false
    property bool hasBatteries: false
    property bool hasInternalBatteries: false
    property bool hasCumulative: false

    required property bool isSomehowFullyCharged
    required property bool isDischarging

    required property bool isManuallyInhibited
    required property bool isInDefaultPowerProfile
    required property bool isInPowersaveProfile
    required property bool isInBalancedProfile
    required property bool isInPerformanceProfile

    property string duoProfile: "balanced"
    property bool duoGamemode: false

    property alias model: view.model

    readonly property color fillAccentColor: {
        if (root.batteryPluggedIn) {
            return "#22C55E";
        }
        if (root.batteryPercent <= 15) {
            return "#EF4444";
        }
        if (root.batteryPercent <= 30) {
            return "#F59E0B";
        }
        return "#E2E8F0";
    }

    readonly property color textAccentColor: {
        if (root.batteryPluggedIn) {
            return "#4ADE80";
        }
        if (root.batteryPercent <= 15) {
            return "#F87171";
        }
        if (root.batteryPercent <= 30) {
            return "#FBBF24";
        }
        return Kirigami.Theme.textColor;
    }

    Layout.minimumWidth: showInlinePercentPill ? Math.ceil(inlinePillRow.implicitWidth + 12) : -1
    Layout.preferredWidth: showInlinePercentPill ? Math.ceil(inlinePillRow.implicitWidth + 12) : -1
    Layout.maximumWidth: showInlinePercentPill ? Math.ceil(inlinePillRow.implicitWidth + 16) : -1

    activeFocusOnTab: true
    hoverEnabled: true

    Accessible.name: Plasmoid.title
    Accessible.description: `${toolTipMainText}; ${toolTipSubText}`
    Accessible.role: Accessible.Button

    property string activeProfileIconSrc: isInPowersaveProfile   ? "battery-profile-powersave-symbolic"
                                        : isInBalancedProfile    ? "speedometer"
                                        : isInPerformanceProfile ? "battery-profile-performance-symbolic"
                                        : Plasmoid.icon

    readonly property string powerModeIconSrc: isManuallyInhibited
            ? "system-suspend-inhibited-symbolic"
            : !isInDefaultPowerProfile
            ? activeProfileIconSrc
            : Plasmoid.icon

    // Shown for no batteries or manual inhibition while not discharging
    Kirigami.Icon {
        id: powerModeIcon

        anchors.fill: parent

        visible: root.isConstrained && (!root.hasInternalBatteries || (root.isManuallyInhibited && !root.isDischarging))
        source: root.powerModeIconSrc
        active: root.containsMouse
    }

    // Crisp horizontal battery glyph + bold front-and-center percentage readout for bottom panel
    RowLayout {
        id: inlinePillRow

        anchors.centerIn: parent
        spacing: 7
        visible: root.showInlinePercentPill

        // Horizontal battery shell with live proportional fill + terminal nub
        Item {
            id: batteryGlyph
            Layout.alignment: Qt.AlignVCenter
            implicitWidth: 38
            implicitHeight: 22

            Rectangle {
                id: batteryBody
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: 34
                height: 20
                radius: 4.5
                color: "transparent"
                border.width: 2.0
                border.color: root.batteryPluggedIn
                    ? "#4ADE80"
                    : (root.batteryPercent <= 15 ? "#F87171" : Qt.rgba(0.92, 0.94, 0.98, 0.90))

                Rectangle {
                    id: batteryFill
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.margins: 3.5
                    width: Math.max(root.batteryPercent > 0 ? 3 : 0,
                                    Math.round((parent.width - 7) * Math.max(0, Math.min(100, root.batteryPercent)) / 100))
                    radius: 2.0
                    color: root.fillAccentColor

                    Behavior on width {
                        NumberAnimation { duration: 180; easing.type: Easing.OutCubic }
                    }
                }
            }

            // Positive terminal cap on right edge
            Rectangle {
                anchors.left: batteryBody.right
                anchors.leftMargin: 1.5
                anchors.verticalCenter: batteryBody.verticalCenter
                width: 3
                height: 8.5
                radius: 1.5
                color: batteryBody.border.color
            }
        }

        // Bold live percentage readout right next to the battery bar (always visible, including 100%)
        Text {
            id: percentLabel
            Layout.alignment: Qt.AlignVCenter
            text: (root.batteryPluggedIn ? "⚡" : "") + root.batteryPercent + "%"
            color: root.textAccentColor
            font.pixelSize: 18
            font.weight: Font.Bold
            renderType: Text.NativeRendering
        }

        // Subtle profile override badge ONLY when overridden away from default Balanced
        Rectangle {
            id: profileOverrideBadge
            visible: root.duoProfile === "quiet" || root.duoProfile === "performance"
            Layout.alignment: Qt.AlignVCenter
            implicitHeight: 18
            implicitWidth: root.duoProfile === "performance" ? 32 : 19
            radius: 5
            color: root.duoProfile === "performance"
                ? Qt.rgba(0.85, 0.34, 0.08, 0.45)
                : Qt.rgba(0.08, 0.58, 0.54, 0.42)
            border.width: 1
            border.color: root.duoProfile === "performance" ? "#FB923C" : "#2DD4BF"

            Text {
                anchors.centerIn: parent
                text: root.duoProfile === "performance" ? "MAX" : "Q"
                color: root.duoProfile === "performance" ? "#FFEDD5" : "#CCFBF1"
                font.pixelSize: root.duoProfile === "performance" ? 10 : 11
                font.weight: Font.Bold
                renderType: Text.NativeRendering
            }
        }
    }

    // Fallback classic icon view when showPercentage is toggled off or in a vertical/square panel
    Item {
        id: overallBatteryInfo

        anchors.fill: parent

        visible: root.isConstrained && !powerModeIcon.visible && root.hasInternalBatteries && !root.showInlinePercentPill

        WorkspaceComponents.BatteryIcon {
            id: overallBatteryIcon

            anchors.fill: parent

            active: root.containsMouse
            hasBattery: root.hasCumulative
            percent: root.batteryPercent
            pluggedIn: root.batteryPluggedIn
            powerProfileIconName: root.isInDefaultPowerProfile ? ""
                                : root.isInPowersaveProfile    ? "powersave"
                                : root.isInBalancedProfile     ? "balanced"
                                : root.isInPerformanceProfile  ? "performance"
                                : ""
        }

        WorkspaceComponents.BadgeOverlay {
            anchors.bottom: parent.bottom
            anchors.right: parent.right

            visible: Plasmoid.configuration.showPercentage

            text: i18nc("battery percentage below battery icon", "%1%", root.batteryPercent)
            icon: overallBatteryIcon
        }
    }

    // Show all batteries (desktop widget mode)
    GridView {
        id: view

        visible: !root.isConstrained

        anchors.fill: parent

        contentHeight: height
        contentWidth: width

        cellWidth: Math.min(height, width)
        cellHeight: cellWidth

        interactive: false
        clip: true

        delegate: Item {
            id: batteryContainer

            width: view.cellWidth
            height: view.cellHeight

            WorkspaceComponents.BatteryIcon {
                id: batteryIcon

                anchors.fill: parent

                active: root.containsMouse
                hasBattery: PluggedIn
                percent: Percent
                pluggedIn: ChargeState === BatteryControlModel.Charging
            }

            WorkspaceComponents.BadgeOverlay {
                anchors.bottom: parent.bottom
                anchors.right: parent.right

                visible: Plasmoid.configuration.showPercentage

                text: i18nc("battery percentage below battery icon", "%1%", Percent)
                icon: batteryIcon
            }
        }
    }
}
