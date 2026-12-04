/*
    SPDX-FileCopyrightText: 2011 Sebastian Kügler <sebas@kde.org>
    SPDX-FileCopyrightText: 2011 Viranch Mehta <viranch.mehta@gmail.com>
    SPDX-FileCopyrightText: 2013-2015 Kai Uwe Broulik <kde@privat.broulik.de>
    SPDX-FileCopyrightText: 2021-2022 ivan tkachenko <me@ratijas.tk>
    SPDX-FileCopyrightText: 2023 Natalie Clarius <natalie.clarius@kde.org>

    SPDX-License-Identifier: LGPL-2.0-or-later
*/

import QtQuick
import QtQuick.Layouts

import org.kde.coreaddons as KCoreAddons
import org.kde.kcmutils as KCMUtils
import org.kde.config as KConfig
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.plasmoid
import org.kde.kirigami as Kirigami
import org.kde.kitemmodels as KItemModels
import org.kde.plasma.plasma5support as Plasma5Support

import org.kde.plasma.private.batterymonitor
import org.kde.plasma.private.battery

PlasmoidItem {
    id: batterymonitor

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

    function normalizeDuoProfile(raw) {
        const k = (raw || "").trim().toLowerCase();
        if (k === "quiet") {
            return "quiet";
        }
        if (k === "performance" || k === "max") {
            return "performance";
        }
        return "balanced";
    }

    function duoProfileDisplayLabel(key) {
        const gpuMax = batterymonitor.duoGpuMaxMhz > 0 ? batterymonitor.duoGpuMaxMhz : 950;
        if (key === "quiet") {
            return "Quiet (1401/600 MHz · Silent)";
        }
        if (key === "performance") {
            return "Max Override (2016/" + gpuMax + " MHz · Max)";
        }
        return "Balanced (1804/" + gpuMax + " MHz · Quiet+)";
    }

    function parseDuoStatus(stdoutText) {
        const trimmed = (stdoutText || "").trim();
        if (trimmed === "") {
            return false;
        }
        try {
            const obj = JSON.parse(trimmed);
            if (obj && typeof obj === "object") {
                if (typeof obj.profile === "string") {
                    batterymonitor.duoProfile = normalizeDuoProfile(obj.profile);
                }
                if (typeof obj.effective_profile === "string") {
                    batterymonitor.duoEffectiveProfile = normalizeDuoProfile(obj.effective_profile);
                } else {
                    batterymonitor.duoEffectiveProfile = batterymonitor.duoProfile;
                }
                batterymonitor.duoGamemode = !!obj.gamemode;
                if (typeof obj.gpu_max_mhz === "number" && obj.gpu_max_mhz > 0) {
                    batterymonitor.duoGpuMaxMhz = Math.round(obj.gpu_max_mhz);
                }
                batterymonitor.duoUsbPlugged = !!obj.usb_plugged;
                if (typeof obj.usb_limit_w === "number" && isFinite(obj.usb_limit_w) && obj.usb_limit_w >= 0) {
                    batterymonitor.duoUsbLimitW = obj.usb_limit_w;
                } else {
                    batterymonitor.duoUsbLimitW = 0.0;
                }
                if (typeof obj.usb_supply === "string") {
                    batterymonitor.duoUsbSupply = obj.usb_supply.trim();
                } else {
                    batterymonitor.duoUsbSupply = "";
                }
                if (typeof obj.summary === "string") {
                    batterymonitor.duoTelemetrySummary = obj.summary;
                }
                batterymonitor.duoError = "";
                return true;
            }
        } catch (e) {
            // Keep previous valid telemetry if a partial read occurs
        }
        return false;
    }

    function refreshDuoStatus() {
        if (batterymonitor.duoBusy) {
            return;
        }
        const cmd = "/usr/local/bin/duo-power-profile status";
        if (duoProfileExec.connectedSources.indexOf(cmd) === -1) {
            duoProfileExec.connectSource(cmd);
        }
    }

    function setDuoProfile(profile) {
        const norm = normalizeDuoProfile(profile);
        batterymonitor.duoProfile = norm;
        batterymonitor.duoError = "";
        batterymonitor.duoBusy = true;

        // Disconnect any in-flight status poll before applying a new profile
        const statusCmd = "/usr/local/bin/duo-power-profile status";
        if (duoProfileExec.connectedSources.indexOf(statusCmd) !== -1) {
            duoProfileExec.disconnectSource(statusCmd);
        }

        const setCmd = "/usr/local/bin/duo-power-profile set " + norm;
        if (duoProfileExec.connectedSources.indexOf(setCmd) !== -1) {
            duoProfileExec.disconnectSource(setCmd);
        }
        duoProfileExec.connectSource(setCmd);
    }

    Plasma5Support.DataSource {
        id: duoProfileExec
        engine: "executable"
        connectedSources: []
        onNewData: (sourceName, data) => {
            const exitCode = data["exit code"];
            const stdoutText = data["stdout"] || "";
            const stderrText = (data["stderr"] || "").trim();
            const isSetCmd = sourceName.indexOf("/usr/local/bin/duo-power-profile set ") === 0;

            duoProfileExec.disconnectSource(sourceName);

            if (isSetCmd) {
                batterymonitor.duoBusy = false;
                if (exitCode === 0) {
                    batterymonitor.parseDuoStatus(stdoutText);
                } else {
                    batterymonitor.duoError = stderrText !== ""
                        ? stderrText
                        : "Failed to switch performance profile";
                    batterymonitor.refreshDuoStatus();
                }
            } else if (exitCode === 0) {
                batterymonitor.parseDuoStatus(stdoutText);
            }
        }
    }

    // Zero idle CPU overhead: poll live telemetry ONLY while the battery popup is expanded
    Timer {
        id: duoTelemetryTimer
        interval: 2000
        repeat: true
        running: batterymonitor.expanded
        onTriggered: batterymonitor.refreshDuoStatus()
    }

    onExpandedChanged: {
        if (batterymonitor.expanded) {
            batterymonitor.refreshDuoStatus();
        }
    }

    PowerProfilesControl {
        id: powerProfilesControl

        readonly property bool isInBalancedProfile: activeProfile === "balanced"
        readonly property bool isInPerformanceProfile: activeProfile === "performance"
        readonly property bool isInPowersaveProfile: activeProfile === "power-saver"
        readonly property bool isHeldOnPowerProfile: profileHolds.length > 0
        readonly property string defaultPowerProfile: configuredProfile ? configuredProfile : "balanced"
        readonly property bool isInDefaultPowerProfile: !activeProfile || activeProfile === defaultPowerProfile
    }

    BatteryControlModel {
        id: batteryControl

        readonly property int remainingTime: smoothedRemainingMsec
        readonly property bool isSomehowFullyCharged: pluggedIn && state === BatteryControlModel.FullyCharged
    }

    InhibitionControl {
        id: inhibitionControl
    }

    readonly property bool kcmAuthorized: KConfig.KAuthorized.authorizeControlModule("powerdevilprofilesconfig")
    readonly property bool kcmEnergyInformationAuthorized: KConfig.KAuthorized.authorizeControlModule("kcm_energyinfo")

    readonly property bool inPanel: [
        PlasmaCore.Types.TopEdge,
        PlasmaCore.Types.RightEdge,
        PlasmaCore.Types.BottomEdge,
        PlasmaCore.Types.LeftEdge,
    ].includes(Plasmoid.location)

    function symbolicizeIconName(iconName: string): string {
        const symbolicSuffix = "-symbolic";
        if (iconName.endsWith(symbolicSuffix)) {
            return iconName;
        }

        return iconName + symbolicSuffix;
    }

    signal inhibitionChangeRequested(bool inhibit)

    onInhibitionChangeRequested: inhibit => {
        inhibitionControl.isSilent = expanded; // show OSD only when the plasmoid isn't expanded since the changing switch is feedback enough

        if (inhibit) {
            const reason = i18n("The battery applet has enabled suppressing sleep and screen locking");
            inhibitionControl.inhibit(reason)
        } else {
            inhibitionControl.uninhibit()
        }
    }

    signal activateProfileRequested(string profile)

    onActivateProfileRequested: profile => {
        powerProfilesControl.isSilent = expanded;

        if (profile === powerProfilesControl.activeProfile) {
            return;
        }
        powerProfilesControl.setProfile(profile);
    }

    switchWidth: Kirigami.Units.gridUnit * 10
    switchHeight: Kirigami.Units.gridUnit * 10

    Plasmoid.title: batteryControl.hasBatteries ? i18n("Power and Battery") : i18n("Power Management")

    LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
    LayoutMirroring.childrenInherit: true

    Plasmoid.status: {
        if (inhibitionControl.isManuallyInhibited || batterymonitor.duoProfile !== "balanced" || !powerProfilesControl.isInDefaultPowerProfile) {
            return PlasmaCore.Types.ActiveStatus;
        }

        if (batteryControl.hasCumulative && (batteryControl.state === BatteryControlModel.Discharging || batteryControl.state === BatteryControlModel.Charging)) {
            return PlasmaCore.Types.ActiveStatus;
        }

        return PlasmaCore.Types.PassiveStatus;
    }

    toolTipMainText: {
        if (batteryControl.hasInternalBatteries && !batteryControl.hasCumulative) {
            return i18n("Battery is not present in the bay");
        }

        if (!batteryControl.hasInternalBatteries) {
            return Plasmoid.title
        } else if (batteryControl.isSomehowFullyCharged) {
            return i18n("Fully Charged");
        }

        const percent = batteryControl.percent;
        if (batteryControl.pluggedIn) {
            const state = batteryControl.state;
            if (state === BatteryControlModel.NoCharge) {
                return i18n("Battery at %1%, not Charging", percent);
            } else if (state === BatteryControlModel.Discharging) {
                return i18n("Battery at %1%, plugged in but still discharging", percent);
            } else if (state === BatteryControlModel.Charging) {
                return i18n("Battery at %1%, Charging", percent);
            }
        }
        return i18n("Battery at %1%", percent);
    }

    toolTipSubText: {
        const parts = [];

        // Add special text for the "plugged in but still discharging" case
        if (batteryControl.pluggedIn && batteryControl.state === BatteryControlModel.Discharging) {
            parts.push(i18n("The power supply is not powerful enough to charge the battery"));
        }

        if (!batteryControl.hasBatteries) {
            parts.push(i18n("No Batteries Available"));
        } else if (batteryControl.hasInternalBatteries) {
            if (batteryControl.remainingTime > 0) {
                const remainingTimeString = KCoreAddons.Format.formatDuration(batteryControl.remainingTime, KCoreAddons.FormatTypes.HideSeconds);
                if (batteryControl.state === BatteryControlModel.FullyCharged) {
                    // Don't add anything
                } else if (batteryControl.pluggedIn && batteryControl.state === BatteryControlModel.Charging) {
                    parts.push(i18nc("time until fully charged - HH:MM", "%1 until fully charged", remainingTimeString));
                } else {
                    parts.push(i18nc("remaining time left of battery usage - HH:MM", "%1 remaining", remainingTimeString));
                }
            } else if (batteryControl.state === BatteryControlModel.NoCharge && !batteryControl.isSomehowFullyCharged) {
                parts.push(i18n("Not charging"));
            } // otherwise, don't add anything
        }

        if (inhibitionControl.isManuallyInhibited) {
            parts.push(i18n("Automatic sleep and screen locking are disabled; middle-click to re-enable"));
        } else {
            parts.push(i18n("Middle-click to disable automatic sleep and screen locking"));
        }

        parts.push("Performance Profile: " + batterymonitor.duoProfileDisplayLabel(batterymonitor.duoProfile));
        if (batterymonitor.duoTelemetrySummary !== "") {
            parts.push(batterymonitor.duoTelemetrySummary);
        }

        return parts.join("\n");
    }

    Plasmoid.icon: {
        let iconName;
        if (batteryControl.hasBatteries) {
            iconName = "battery-full";
        } else {
            iconName = "speedometer";
        }

        if (inPanel) {
            return symbolicizeIconName(iconName);
        }

        return iconName;
    }

    compactRepresentation: CompactRepresentation {
        batteryPercent: batteryControl.percent
        batteryPluggedIn: batteryControl.pluggedIn
        hasBatteries: batteryControl.hasBatteries
        hasInternalBatteries: batteryControl.hasInternalBatteries
        hasCumulative: batteryControl.hasCumulative

        isSomehowFullyCharged: batteryControl.isSomehowFullyCharged
        isDischarging: !batteryControl.pluggedIn

        isManuallyInhibited: inhibitionControl.isManuallyInhibited
        isInDefaultPowerProfile: batterymonitor.duoProfile === "balanced"
        isInPowersaveProfile: batterymonitor.duoProfile === "quiet"
        isInBalancedProfile: batterymonitor.duoProfile === "balanced"
        isInPerformanceProfile: batterymonitor.duoProfile === "performance"
        duoProfile: batterymonitor.duoProfile
        duoGamemode: batterymonitor.duoGamemode

        model: batteryControl

        acceptedButtons: Qt.LeftButton | Qt.MiddleButton
        property bool wasExpanded: false
        onPressed: wasExpanded = batterymonitor.expanded
        onClicked: mouse => {
            if (mouse.button === Qt.MiddleButton) {
                batterymonitor.inhibitionChangeRequested(!inhibitionControl.isManuallyInhibited);
            } else {
                batterymonitor.expanded = !wasExpanded;
            }
        }

        onWheel: wheel => {
            const ordered = ["quiet", "balanced", "performance"];
            const delta = (wheel.inverted ? -1 : 1) * (wheel.angleDelta.y ? wheel.angleDelta.y : -wheel.angleDelta.x);
            const steps = Math.round(delta / 120);
            if (steps === 0) {
                return;
            }
            const curIdx = Math.max(0, ordered.indexOf(batterymonitor.duoProfile));
            const nextIdx = Math.max(0, Math.min(ordered.length - 1, curIdx + steps));
            if (nextIdx !== curIdx) {
                batterymonitor.setDuoProfile(ordered[nextIdx]);
            }
        }
    }

    fullRepresentation: PopupDialog {
        id: dialogItem

        readonly property var pmControl: inhibitionControl

        Layout.minimumWidth: Math.max(Kirigami.Units.gridUnit * 20, 380)
        Layout.maximumWidth: Kirigami.Units.gridUnit * 80
        Layout.preferredWidth: Math.max(Kirigami.Units.gridUnit * 21, 392)

        Layout.minimumHeight: Math.max(Kirigami.Units.gridUnit * 19, Math.min(implicitHeight, Kirigami.Units.gridUnit * 28))
        Layout.maximumHeight: Kirigami.Units.gridUnit * 40
        Layout.preferredHeight: Math.max(Kirigami.Units.gridUnit * 19, implicitHeight)

        model: batteryControl

        isManuallyInhibited: inhibitionControl.isManuallyInhibited
        isManuallyInhibitedError: inhibitionControl.isManuallyInhibitedError
        pluggedIn: batteryControl.pluggedIn
        chargeStopThreshold: batteryControl.chargeStopThreshold
        remainingTime: batteryControl.remainingTime
        activeProfile: powerProfilesControl.activeProfile
        activeProfileError: powerProfilesControl.profileError
        inhibitions: inhibitionControl.inhibitions
        blockedInhibitions: inhibitionControl.blockedInhibitions
        inhibitsLidAction: inhibitionControl.isLidPresent && !inhibitionControl.triggersLidAction
        profilesInstalled: powerProfilesControl.isPowerProfileDaemonInstalled
        profiles: powerProfilesControl.profiles
        inhibitionReason: powerProfilesControl.inhibitionReason
        degradationReason: powerProfilesControl.degradationReason
        profileHolds: powerProfilesControl.profileHolds
        isTlpInstalled: powerProfilesControl.isTlpInstalled

        duoProfile: batterymonitor.duoProfile
        duoEffectiveProfile: batterymonitor.duoEffectiveProfile
        duoGamemode: batterymonitor.duoGamemode
        duoGpuMaxMhz: batterymonitor.duoGpuMaxMhz
        duoUsbPlugged: batterymonitor.duoUsbPlugged
        duoUsbLimitW: batterymonitor.duoUsbLimitW
        duoUsbSupply: batterymonitor.duoUsbSupply
        duoTelemetrySummary: batterymonitor.duoTelemetrySummary
        duoBusy: batterymonitor.duoBusy
        duoError: batterymonitor.duoError

        onDuoProfileSelected: profile => {
            batterymonitor.setDuoProfile(profile);
        }

        onActivateProfileRequested: profile => {
            batterymonitor.activateProfileRequested(profile);
        }

        onInhibitionChangeRequested: inhibit => {
            batterymonitor.inhibitionChangeRequested(inhibit);
        }
    }

    Plasmoid.contextualActions: [
        PlasmaCore.Action {
            text: i18n("&Show Energy Information…")
            icon.name: "documentinfo"
            visible: batterymonitor.kcmEnergyInformationAuthorized
            onTriggered: checked => KCMUtils.KCMLauncher.openInfoCenter("kcm_energyinfo")
        },
        PlasmaCore.Action {
            text: i18n("Show Battery Percentage on Panel")
            icon.name: "format-number-percent"
            visible: batteryControl.hasBatteries
            checkable: true
            checked: Plasmoid.configuration.showPercentage
            onTriggered: checked => {
                Plasmoid.configuration.showPercentage = checked;
            }
        }
    ]

    PlasmaCore.Action {
        id: configureAction
        text: i18n("&Configure Power Management…")
        icon.name: "configure"
        shortcut: "alt+d, s"
        onTriggered: checked => {
            KCMUtils.KCMLauncher.openSystemSettings("kcm_powerdevilprofilesconfig");
        }
    }

    Component.onCompleted: {
        Plasmoid.setInternalAction("configure", configureAction);
        refreshDuoStatus();
    }
}
