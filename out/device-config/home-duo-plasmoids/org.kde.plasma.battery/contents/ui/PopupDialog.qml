/*
    SPDX-FileCopyrightText: 2011 Viranch Mehta <viranch.mehta@gmail.com>
    SPDX-FileCopyrightText: 2013-2016 Kai Uwe Broulik <kde@privat.broulik.de>

    SPDX-License-Identifier: LGPL-2.0-or-later
*/

import QtQuick
import QtQuick.Layouts

import org.kde.plasma.components as PlasmaComponents3
import org.kde.plasma.extras as PlasmaExtras
import org.kde.kirigami as Kirigami
import org.kde.plasma.plasma5support as Plasma5Support

PlasmaExtras.Representation {
    id: dialog

    property alias model: batteryRepeater.model
    property bool pluggedIn
    property int chargeStopThreshold
    property bool isManuallyInhibited
    property bool isManuallyInhibitedError

    property int remainingTime

    property bool profilesInstalled
    property string activeProfile
    property string activeProfileError
    property var profiles

    property bool isTlpInstalled

    property string duoProfile: "balanced"
    property string duoEffectiveProfile: "balanced"
    property bool duoGamemode: false
    property int duoGpuMaxMhz: 950
    property bool duoUsbPlugged: false
    property real duoUsbLimitW: 0.0
    property string duoUsbSupply: ""
    property string duoTelemetrySummary: ""
    property bool duoBusy: false
    property string duoError: ""

    // List of active power management inhibitions (applications that are
    // blocking sleep and screen locking).
    //
    // type: [{
    //  Icon: string,
    //  Name: string,
    //  Reason: string,
    // }]
    property var inhibitions: []
    property var blockedInhibitions: []
    property bool inhibitsLidAction

    property string inhibitionReason
    property string degradationReason
    // type: [{ Name: string, Icon: string, Profile: string, Reason: string }]
    required property var profileHolds

    signal inhibitionChangeRequested(bool inhibit)
    signal activateProfileRequested(string profile)
    signal duoProfileSelected(string profile)

    collapseMarginsHint: true

    KeyNavigation.down: batteryRepeater.headerItem

    contentItem: PlasmaComponents3.ScrollView {
        id: scrollView

        focus: false
        implicitHeight: Math.min(batteryRepeater.contentHeight, Kirigami.Units.gridUnit * 28)
        PlasmaComponents3.ScrollBar.vertical.policy: batteryRepeater.contentHeight > scrollView.availableHeight + 2
            ? PlasmaComponents3.ScrollBar.AsNeeded
            : PlasmaComponents3.ScrollBar.AlwaysOff

        function positionViewAtItem(item: Item): void {
            if (!PlasmaComponents3.ScrollBar.vertical.visible) {
                return;
            }
            const rect = batteryRepeater.contentItem.mapFromItem(item, 0, 0, item.width, item.height);
            if (rect.y < scrollView.contentItem.contentY) {
                scrollView.contentItem.contentY = rect.y;
            } else if (rect.y + rect.height > scrollView.contentItem.contentY + scrollView.height) {
                scrollView.contentItem.contentY = rect.y + rect.height - scrollView.height;
            }
        }

        ListView {
            id: batteryRepeater

            boundsBehavior: Flickable.StopAtBounds
            spacing: Kirigami.Units.smallSpacing * 2

            // Note: this Column prevents ListView from throwing a cryptic warning and breaking CI:
            // > QQmlComponent: Cannot create new component instance before completing the previous
            // However, it also the source of a bug that the view is slightly scrollable for no reason.
            header: Column {
                width: scrollView.availableWidth

                DuoPerformanceSelector {
                    id: duoPerfSelector
                    anchors.left: parent.left
                    anchors.right: parent.right

                    activeProfile: dialog.duoProfile
                    effectiveProfile: dialog.duoEffectiveProfile
                    gamemodeActive: dialog.duoGamemode
                    gpuMaxMhz: dialog.duoGpuMaxMhz
                    usbPlugged: dialog.duoUsbPlugged
                    usbLimitW: dialog.duoUsbLimitW
                    usbSupplyLabel: dialog.duoUsbSupply
                    telemetrySummary: dialog.duoTelemetrySummary
                    busy: dialog.duoBusy
                    errorText: dialog.duoError

                    onProfileSelected: profile => {
                        dialog.duoProfileSelected(profile);
                    }
                }

                Kirigami.Separator {
                    width: parent.width
                }

                ColumnLayout {
                    id: chargeLimitSection
                    width: parent.width
                    spacing: Kirigami.Units.smallSpacing

                    property int chargeLimit: 100
                    property int pendingLimit: -1

                    function refreshLimit() {
                        if (!chargeLimitApplyTimer.running && chargeLimitExecSource.connectedSources.length === 0) {
                            chargeLimitExecSource.connectSource("cat /sys/class/power_supply/battery/charge_control_end_threshold")
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: Kirigami.Units.smallSpacing * 2
                        Layout.rightMargin: Kirigami.Units.smallSpacing * 2
                        Layout.topMargin: Kirigami.Units.smallSpacing

                        PlasmaComponents3.Label {
                            Layout.fillWidth: true
                            text: i18n("Charge Limit")
                            textFormat: Text.PlainText
                        }

                        PlasmaComponents3.Label {
                            text: i18nc("Battery charge limit percentage", "%1%", Math.round(chargeLimitSlider.value))
                            textFormat: Text.PlainText
                            opacity: 0.75
                        }
                    }

                    PlasmaComponents3.Slider {
                        id: chargeLimitSlider
                        Layout.fillWidth: true
                        Layout.leftMargin: Kirigami.Units.smallSpacing * 2
                        Layout.rightMargin: Kirigami.Units.smallSpacing * 2
                        Layout.bottomMargin: Kirigami.Units.smallSpacing
                        from: 70
                        to: 100
                        stepSize: 1
                        value: chargeLimitSection.chargeLimit

                        onMoved: {
                            const val = Math.round(value)
                            chargeLimitSection.chargeLimit = val
                            chargeLimitSection.pendingLimit = val
                            chargeLimitApplyTimer.restart()
                        }
                    }

                    Timer {
                        id: chargeLimitApplyTimer
                        interval: 150
                        repeat: false
                        onTriggered: {
                            if (chargeLimitSection.pendingLimit >= 70 && chargeLimitSection.pendingLimit <= 100) {
                                const endPct = chargeLimitSection.pendingLimit
                                const startPct = Math.max(50, endPct - 5)
                                const cmd = "sudo -n /usr/local/bin/duo-sys-set charge-limit " + startPct + " " + endPct
                                chargeLimitExecSource.connectSource(cmd)
                            }
                        }
                    }

                    Plasma5Support.DataSource {
                        id: chargeLimitExecSource
                        engine: "executable"
                        connectedSources: []
                        onNewData: (sourceName, data) => {
                            if (sourceName.indexOf("cat /sys/class/power_supply/battery/charge_control_end_threshold") === 0) {
                                const parsed = parseInt((data["stdout"] || "").trim(), 10)
                                if (!isNaN(parsed) && parsed >= 70 && parsed <= 100) {
                                    chargeLimitSection.chargeLimit = parsed
                                }
                            }
                            chargeLimitExecSource.disconnectSource(sourceName)
                        }
                    }

                    Component.onCompleted: refreshLimit()
                    onVisibleChanged: if (visible) refreshLimit()
                }
            }

            delegate: BatteryItem {
                width: scrollView.availableWidth

                batteryPercent: Percent
                batteryCapacity: Capacity
                batteryEnergy: Energy
                batteryPluggedIn: PluggedIn
                batteryIsPowerSupply: IsPowerSupply
                batteryChargeState: ChargeState
                batteryPrettyName: PrettyName
                batteryType: Type
                remainingTime: dialog.remainingTime

                KeyNavigation.up: index === 0 ? null : batteryRepeater.itemAtIndex(index - 1)
                KeyNavigation.down: index + 1 < batteryRepeater.count ? batteryRepeater.itemAtIndex(index + 1) : batteryRepeater.footerItem

                pluggedIn: dialog.pluggedIn
                chargeStopThreshold: dialog.chargeStopThreshold

                KeyNavigation.backtab: KeyNavigation.up
                KeyNavigation.tab: KeyNavigation.down

                Keys.onTabPressed: event => {
                    if (index === batteryRepeater.count - 1) {
                        // Workaround to leave applet's focus on desktop
                        nextItemInFocusChain(false).forceActiveFocus(Qt.TabFocusReason);
                    } else {
                        event.accepted = false;
                    }
                }

                onActiveFocusChanged: if (activeFocus) scrollView.positionViewAtItem(this)
            }

            footer: InhibitionItem {
                readonly property var inhibitionControl: dialog.inhibitionControl

                width: scrollView.availableWidth

                KeyNavigation.up: batteryRepeater.itemAtIndex(batteryRepeater.count - 1)
                KeyNavigation.down: null
                KeyNavigation.backtab:KeyNavigation.up

                inhibitions: dialog.inhibitions
                blockedInhibitions: dialog.blockedInhibitions
                isManuallyInhibited: dialog.isManuallyInhibited
                isManuallyInhibitedError: dialog.isManuallyInhibitedError
                inhibitsLidAction: dialog.inhibitsLidAction
                pluggedIn: dialog.pluggedIn

                onInhibitionChangeRequested: inhibit => {
                    batterymonitor.inhibitionChangeRequested(inhibit);
                }

                onActiveFocusChanged: if (activeFocus) scrollView.positionViewAtItem(this)
            }
        }
    }
}
