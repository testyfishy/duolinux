#pragma once

#include "steam_feasibility.h"

#include <QByteArray>
#include <QJsonArray>
#include <QJsonObject>
#include <QMap>
#include <QPair>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

namespace duosteam {

enum class CpuBackend {
    Box64Tuned = 0,
    Box64Safe = 1,
    FexEmu = 2,
};

enum class GraphicsBackend {
    DxvkSarek = 0,
    DxvkMainline = 1,
    WineD3dGl = 2,
    Native = 3,
};

enum class ResolutionPreset {
    Res540p = 0, // 960x540
    Res576p = 1, // 1024x576
    Res675p = 2, // 1200x675 (DSI-1 native)
    Res720p = 3, // 1280x720
};

enum class FpsCap {
    Fps30 = 0,
    Fps40 = 1,
    Fps60 = 2,
    FpsOff = 3,
};

enum class SteamMode {
    LowRamShim = 0,
    RealSteam = 1,
    None = 2,
};

enum class WindowMode {
    BorderlessFullscreen = 0, // Default: borderless fullscreen on DSI-1 (1200x675)
    Windowed = 1,
};

enum class DrsMode {
    Off = 0,
    Auto = 1,
};

inline QString drsModeKey(DrsMode m) {
    switch (m) {
    case DrsMode::Auto: return QStringLiteral("auto");
    case DrsMode::Off: break;
    }
    return QStringLiteral("off");
}

inline QString drsModeLabel(DrsMode m) {
    switch (m) {
    case DrsMode::Auto: return QStringLiteral("Auto (Match FPS)");
    case DrsMode::Off: break;
    }
    return QStringLiteral("Off");
}

inline DrsMode parseDrsMode(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("auto") || low == QLatin1String("on") ||
        low == QLatin1String("1") || low == QLatin1String("true"))
        return DrsMode::Auto;
    return DrsMode::Off;
}

enum class GamepadFaceLayout {
    GlobalDefault = 0,
    MatchLabels = 1,    // Swaps A<->B & X<->Y to match Retroid Duo Lite printed labels
    XboxPositional = 2, // 1:1 Xbox 360 / PS thumb positions (South=A/×, East=B/○, West=X/□, North=Y/△)
    SwapABOnly = 3,     // Swaps South<->East (A<->B) only; keeps West & North positional
    Custom = 4,         // Per-button custom remap map active
};

inline QString gamepadFaceLayoutKey(GamepadFaceLayout l) {
    switch (l) {
    case GamepadFaceLayout::MatchLabels: return QStringLiteral("labels");
    case GamepadFaceLayout::XboxPositional: return QStringLiteral("xbox");
    case GamepadFaceLayout::SwapABOnly: return QStringLiteral("swap-ab");
    case GamepadFaceLayout::Custom: return QStringLiteral("custom");
    case GamepadFaceLayout::GlobalDefault: break;
    }
    return QStringLiteral("global");
}

inline QString gamepadFaceLayoutLabel(GamepadFaceLayout l) {
    switch (l) {
    case GamepadFaceLayout::MatchLabels: return QStringLiteral("Match Labels (Nintendo A/B/X/Y)");
    case GamepadFaceLayout::XboxPositional: return QStringLiteral("Positional / PS (× ○ □ △)");
    case GamepadFaceLayout::SwapABOnly: return QStringLiteral("Swap A↔B Only");
    case GamepadFaceLayout::Custom: return QStringLiteral("Custom Remap");
    case GamepadFaceLayout::GlobalDefault: break;
    }
    return QStringLiteral("Global Default");
}

inline GamepadFaceLayout parseGamepadFaceLayout(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("labels") || low == QLatin1String("nintendo") || low == QLatin1String("retroid"))
        return GamepadFaceLayout::MatchLabels;
    if (low == QLatin1String("xbox") || low == QLatin1String("positional") || low == QLatin1String("ps") ||
        low == QLatin1String("playstation"))
        return GamepadFaceLayout::XboxPositional;
    if (low == QLatin1String("swap-ab") || low == QLatin1String("swap_ab") || low == QLatin1String("swapab"))
        return GamepadFaceLayout::SwapABOnly;
    if (low == QLatin1String("custom"))
        return GamepadFaceLayout::Custom;
    return GamepadFaceLayout::GlobalDefault;
}

// ---------------------------------------------------------------------------
// Per-Game InputPlumber Button Remapping & Reusable Controller Profiles
// ---------------------------------------------------------------------------
struct RemappableButtonSpec {
    QString key;            // Canonical logical key (e.g. "South", "LeftTrigger", "LeftPaddle1")
    QString physicalSource; // InputPlumber source_event button/trigger name (e.g. "LeftTop" for L-Paddle)
    QString displayLabel;   // Touch UI label (e.g. "South (B / ×)")
    bool isTrigger = false; // True for analog triggers (trigger: { name: ... } in InputPlumber YAML)
    QString defaultTarget;  // Positional 1:1 target button/trigger name
};

struct InputPlumberTargetSpec {
    QString key;          // Standard InputPlumber target button/trigger name or "Disabled"
    QString displayLabel; // Friendly touch UI combo label
    bool isTrigger = false;
};

inline const QVector<RemappableButtonSpec> &remappableGamepadButtons() {
    static const QVector<RemappableButtonSpec> kSpecs = {
        {QStringLiteral("South"),        QStringLiteral("South"),        QStringLiteral("South (B / ×)"),      false, QStringLiteral("South")},
        {QStringLiteral("East"),         QStringLiteral("East"),         QStringLiteral("East (A / ○)"),       false, QStringLiteral("East")},
        {QStringLiteral("West"),         QStringLiteral("West"),         QStringLiteral("West (Y / □)"),       false, QStringLiteral("West")},
        {QStringLiteral("North"),        QStringLiteral("North"),        QStringLiteral("North (X / △)"),      false, QStringLiteral("North")},
        {QStringLiteral("LeftBumper"),   QStringLiteral("LeftBumper"),   QStringLiteral("L1 (LB)"),            false, QStringLiteral("LeftBumper")},
        {QStringLiteral("RightBumper"),  QStringLiteral("RightBumper"),  QStringLiteral("R1 (RB)"),            false, QStringLiteral("RightBumper")},
        {QStringLiteral("LeftTrigger"),  QStringLiteral("LeftTrigger"),  QStringLiteral("L2 (LT)"),            true,  QStringLiteral("LeftTrigger")},
        {QStringLiteral("RightTrigger"), QStringLiteral("RightTrigger"), QStringLiteral("R2 (RT)"),            true,  QStringLiteral("RightTrigger")},
        {QStringLiteral("LeftStick"),    QStringLiteral("LeftStick"),    QStringLiteral("L3 (Left Stick)"),    false, QStringLiteral("LeftStick")},
        {QStringLiteral("RightStick"),   QStringLiteral("RightStick"),   QStringLiteral("R3 (Right Stick)"),   false, QStringLiteral("RightStick")},
        {QStringLiteral("Select"),       QStringLiteral("Select"),       QStringLiteral("Select"),             false, QStringLiteral("Select")},
        {QStringLiteral("Start"),        QStringLiteral("Start"),        QStringLiteral("Start"),              false, QStringLiteral("Start")},
        {QStringLiteral("LeftPaddle1"),  QStringLiteral("LeftTop"),      QStringLiteral("L-Paddle"),           false, QStringLiteral("LeftPaddle1")},
        {QStringLiteral("RightPaddle1"), QStringLiteral("RightTop"),     QStringLiteral("R-Paddle"),           false, QStringLiteral("RightPaddle1")},
    };
    return kSpecs;
}

inline const QVector<InputPlumberTargetSpec> &inputPlumberTargetButtons() {
    static const QVector<InputPlumberTargetSpec> kTargets = {
        {QStringLiteral("South"),        QStringLiteral("South (A / ×)"),   false},
        {QStringLiteral("East"),         QStringLiteral("East (B / ○)"),    false},
        {QStringLiteral("West"),         QStringLiteral("West (X / □)"),    false},
        {QStringLiteral("North"),        QStringLiteral("North (Y / △)"),   false},
        {QStringLiteral("LeftBumper"),   QStringLiteral("L1 (LB)"),         false},
        {QStringLiteral("RightBumper"),  QStringLiteral("R1 (RB)"),         false},
        {QStringLiteral("LeftTrigger"),  QStringLiteral("L2 (LT)"),         true},
        {QStringLiteral("RightTrigger"), QStringLiteral("R2 (RT)"),         true},
        {QStringLiteral("LeftStick"),    QStringLiteral("L3 (L-Stick)"),    false},
        {QStringLiteral("RightStick"),   QStringLiteral("R3 (R-Stick)"),    false},
        {QStringLiteral("Select"),       QStringLiteral("Select"),          false},
        {QStringLiteral("Start"),        QStringLiteral("Start"),           false},
        {QStringLiteral("LeftPaddle1"),  QStringLiteral("L-Paddle"),        false},
        {QStringLiteral("RightPaddle1"), QStringLiteral("R-Paddle"),        false},
        {QStringLiteral("Guide"),        QStringLiteral("Guide"),           false},
        {QStringLiteral("DPadUp"),       QStringLiteral("D-Pad Up"),        false},
        {QStringLiteral("DPadDown"),     QStringLiteral("D-Pad Down"),      false},
        {QStringLiteral("DPadLeft"),     QStringLiteral("D-Pad Left"),      false},
        {QStringLiteral("DPadRight"),    QStringLiteral("D-Pad Right"),     false},
        {QStringLiteral("Disabled"),     QStringLiteral("Disabled"),        false},
    };
    return kTargets;
}

inline bool isValidInputPlumberTarget(const QString &name) {
    for (const auto &t : inputPlumberTargetButtons()) {
        if (t.key == name)
            return true;
    }
    return false;
}

inline bool isInputPlumberTriggerName(const QString &name) {
    return name == QLatin1String("LeftTrigger") || name == QLatin1String("RightTrigger");
}

inline QMap<QString, QString> effectiveGamepadButtonMap(GamepadFaceLayout layout,
                                                        const QMap<QString, QString> &customMap,
                                                        const QString &globalLayoutKey = QStringLiteral("labels")) {
    QMap<QString, QString> eff;
    for (const auto &sp : remappableGamepadButtons())
        eff.insert(sp.key, sp.defaultTarget);

    GamepadFaceLayout resolved = layout;
    if (resolved == GamepadFaceLayout::GlobalDefault) {
        const QString low = globalLayoutKey.trimmed().toLower();
        resolved = (low == QLatin1String("xbox") || low == QLatin1String("positional"))
                       ? GamepadFaceLayout::XboxPositional
                       : GamepadFaceLayout::MatchLabels;
    }

    if (resolved == GamepadFaceLayout::MatchLabels) {
        eff.insert(QStringLiteral("South"), QStringLiteral("East"));
        eff.insert(QStringLiteral("East"), QStringLiteral("South"));
        eff.insert(QStringLiteral("North"), QStringLiteral("West"));
        eff.insert(QStringLiteral("West"), QStringLiteral("North"));
    } else if (resolved == GamepadFaceLayout::SwapABOnly) {
        eff.insert(QStringLiteral("South"), QStringLiteral("East"));
        eff.insert(QStringLiteral("East"), QStringLiteral("South"));
    }

    for (auto it = customMap.cbegin(); it != customMap.cend(); ++it) {
        if (eff.contains(it.key()) && isValidInputPlumberTarget(it.value()))
            eff.insert(it.key(), it.value());
    }
    return eff;
}

inline QString sanitizeYamlScalar(const QString &raw) {
    QString out;
    out.reserve(raw.size());
    for (const QChar c : raw) {
        if (c.isLetterOrNumber() || c == QLatin1Char(' ') || c == QLatin1Char('-') ||
            c == QLatin1Char('_') || c == QLatin1Char('(') || c == QLatin1Char(')')) {
            out.append(c);
        }
    }
    out = out.trimmed();
    return out.isEmpty() ? QStringLiteral("DuoSteam Custom") : out.left(64);
}

inline QString generateInputPlumberProfileYaml(const QString &profileName,
                                               const QMap<QString, QString> &effectiveMap) {
    QString yaml;
    yaml.reserve(4096);
    yaml += QStringLiteral("# Auto-generated by DuoSteam On-The-Fly Per-Game Controls\n");
    yaml += QStringLiteral("version: 1\n");
    yaml += QStringLiteral("kind: DeviceProfile\n");
    yaml += QStringLiteral("name: %1\n").arg(sanitizeYamlScalar(profileName));
    yaml += QStringLiteral("mapping:\n");

    // Preserve system Guide, Screenshot, and hardware volume/brightness dials untouched
    yaml += QStringLiteral(
        "  - name: Keyboard\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        button: Keyboard\n"
        "    target_events:\n"
        "      - gamepad:\n"
        "          button: Guide\n"
        "  - name: QuickAccess2\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        button: QuickAccess2\n"
        "    target_events:\n"
        "      - gamepad:\n"
        "          button: Screenshot\n"
        "  - name: Left Dial Counter-clockwise\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        dial:\n"
        "          name: LeftStickDial\n"
        "          direction: counter-clockwise\n"
        "    target_events:\n"
        "      - keyboard: KeyVolumeDown\n"
        "  - name: Left Dial Clockwise\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        dial:\n"
        "          name: LeftStickDial\n"
        "          direction: clockwise\n"
        "    target_events:\n"
        "      - keyboard: KeyVolumeUp\n"
        "  - name: Right Dial Counter-clockwise\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        dial:\n"
        "          name: RightStickDial\n"
        "          direction: counter-clockwise\n"
        "    target_events:\n"
        "      - keyboard: KeyBrightnessDown\n"
        "  - name: Right Dial Clockwise\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        dial:\n"
        "          name: RightStickDial\n"
        "          direction: clockwise\n"
        "    target_events:\n"
        "      - keyboard: KeyBrightnessUp\n");

    // Emit all 14 remappable buttons & triggers (handles button<->trigger and Disabled cleanly!)
    for (const auto &sp : remappableGamepadButtons()) {
        const QString target = effectiveMap.value(sp.key, sp.defaultTarget);
        const QString safeTarget = isValidInputPlumberTarget(target) ? target : sp.defaultTarget;
        yaml += QStringLiteral("  - name: Remap %1\n").arg(sp.key);
        yaml += QStringLiteral("    source_event:\n      gamepad:\n");
        if (sp.isTrigger) {
            yaml += QStringLiteral("        trigger:\n          name: %1\n").arg(sp.physicalSource);
        } else {
            yaml += QStringLiteral("        button: %1\n").arg(sp.physicalSource);
        }
        if (safeTarget == QLatin1String("Disabled")) {
            yaml += QStringLiteral("    target_events: []\n");
        } else if (isInputPlumberTriggerName(safeTarget)) {
            yaml += QStringLiteral("    target_events:\n      - gamepad:\n          trigger:\n            name: %1\n")
                        .arg(safeTarget);
        } else {
            yaml += QStringLiteral("    target_events:\n      - gamepad:\n          button: %1\n")
                        .arg(safeTarget);
        }
    }

    // Preserve D-Pad and Analog Sticks 1:1
    yaml += QStringLiteral(
        "  - name: Pure DPad Up\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        button: DPadUp\n"
        "    target_events:\n"
        "      - gamepad:\n"
        "          button: DPadUp\n"
        "  - name: Pure DPad Down\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        button: DPadDown\n"
        "    target_events:\n"
        "      - gamepad:\n"
        "          button: DPadDown\n"
        "  - name: Pure DPad Left\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        button: DPadLeft\n"
        "    target_events:\n"
        "      - gamepad:\n"
        "          button: DPadLeft\n"
        "  - name: Pure DPad Right\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        button: DPadRight\n"
        "    target_events:\n"
        "      - gamepad:\n"
        "          button: DPadRight\n"
        "  - name: Pure Left Stick\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        axis:\n"
        "          name: LeftStick\n"
        "    target_events:\n"
        "      - gamepad:\n"
        "          axis:\n"
        "            name: LeftStick\n"
        "  - name: Pure Right Stick\n"
        "    source_event:\n"
        "      gamepad:\n"
        "        axis:\n"
        "          name: RightStick\n"
        "    target_events:\n"
        "      - gamepad:\n"
        "          axis:\n"
        "            name: RightStick\n");
    return yaml;
}

struct ControllerProfilePreset {
    QString name;
    GamepadFaceLayout faceButtonLayout = GamepadFaceLayout::XboxPositional;
    QMap<QString, QString> buttonMap;
    qint64 updatedEpochMs = 0;

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("name"), name);
        o.insert(QStringLiteral("faceButtonLayout"), gamepadFaceLayoutKey(faceButtonLayout));
        QJsonObject mapObj;
        for (auto it = buttonMap.cbegin(); it != buttonMap.cend(); ++it) {
            if (isValidInputPlumberTarget(it.value()))
                mapObj.insert(it.key(), it.value());
        }
        o.insert(QStringLiteral("buttonMap"), mapObj);
        o.insert(QStringLiteral("updatedEpochMs"), updatedEpochMs);
        return o;
    }

    static ControllerProfilePreset fromJson(const QJsonObject &o) {
        ControllerProfilePreset p;
        p.name = o.value(QStringLiteral("name")).toString().trimmed();
        p.faceButtonLayout = parseGamepadFaceLayout(o.value(QStringLiteral("faceButtonLayout")).toString(QStringLiteral("xbox")));
        const QJsonObject mapObj = o.value(QStringLiteral("buttonMap")).toObject();
        for (auto it = mapObj.constBegin(); it != mapObj.constEnd(); ++it) {
            const QString target = it.value().toString().trimmed();
            if (isValidInputPlumberTarget(target))
                p.buttonMap.insert(it.key(), target);
        }
        p.updatedEpochMs = o.value(QStringLiteral("updatedEpochMs")).toVariant().toLongLong();
        return p;
    }
};

enum class CompatTestStatus {
    Untested = 0,
    Verified = 1,
    Playable = 2,
    Issues = 3,
    Unsupported = 4,
    UnlikelyPlayable = 5,
};

enum class PeArch {
    Unknown = 0,
    X86 = 1,
    X64 = 2,
    ARM64 = 3,
    ARM64EC = 4,
    LinuxElfX64 = 5,
    LinuxElfArm64 = 6,
    LinuxElfX86 = 7,
};

enum GraphicsApiFlag : quint32 {
    GfxNone = 0u,
    GfxD3D8 = 1u << 0,
    GfxD3D9 = 1u << 1,
    GfxD3D10 = 1u << 2,
    GfxD3D11 = 1u << 3,
    GfxD3D12 = 1u << 4,
    GfxVulkan = 1u << 5,
    GfxOpenGL = 1u << 6,
    GfxDirectDraw = 1u << 7,
};

enum class GameEngineKind {
    Unknown = 0,
    Unity = 1,
    Unreal = 2,
    Godot = 3,
    RpgMaker = 4,
    DotNetXna = 5,
    Source = 6,
    JavaLibGdx = 7,
    Godot3Native = 8,
    NwjsNative = 9,
    Love2dNative = 10,
    Godot4Native = 11,
    FnaMonoNative = 12,
    RenPyNative = 13,
    ElectronNative = 14,
    HashLinkNative = 15,
    EasyRpgNative = 16,
    ScummVmNative = 17,
    AgsNative = 18,
    OpenMwNative = 19,
    DevilutionXNative = 20,
    GzDoomNative = 21,
};

inline QString peArchKey(PeArch a) {
    switch (a) {
    case PeArch::X86: return QStringLiteral("x86");
    case PeArch::X64: return QStringLiteral("x64");
    case PeArch::ARM64: return QStringLiteral("arm64");
    case PeArch::ARM64EC: return QStringLiteral("arm64ec");
    case PeArch::LinuxElfX64: return QStringLiteral("elf-x64");
    case PeArch::LinuxElfArm64: return QStringLiteral("elf-arm64");
    case PeArch::LinuxElfX86: return QStringLiteral("elf-x86");
    case PeArch::Unknown: break;
    }
    return QStringLiteral("unknown");
}

inline QString peArchLabel(PeArch a) {
    switch (a) {
    case PeArch::X86: return QStringLiteral("Win32");
    case PeArch::X64: return QStringLiteral("Win64");
    case PeArch::ARM64: return QStringLiteral("ARM64");
    case PeArch::ARM64EC: return QStringLiteral("Win64");
    case PeArch::LinuxElfX64: return QStringLiteral("Linux 64-bit");
    case PeArch::LinuxElfArm64: return QStringLiteral("Linux ARM64");
    case PeArch::LinuxElfX86: return QStringLiteral("Linux 32-bit");
    case PeArch::Unknown: break;
    }
    return QStringLiteral("Unknown");
}

inline PeArch parsePeArch(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("x86")) return PeArch::X86;
    if (low == QLatin1String("x64") || low == QLatin1String("x86_64")) return PeArch::X64;
    if (low == QLatin1String("arm64")) return PeArch::ARM64;
    if (low == QLatin1String("arm64ec")) return PeArch::ARM64EC;
    if (low == QLatin1String("elf-x64")) return PeArch::LinuxElfX64;
    if (low == QLatin1String("elf-arm64")) return PeArch::LinuxElfArm64;
    if (low == QLatin1String("elf-x86")) return PeArch::LinuxElfX86;
    return PeArch::Unknown;
}

inline bool isWin64Arch(PeArch a) {
    return a == PeArch::X64 || a == PeArch::ARM64EC || a == PeArch::ARM64;
}

inline QString gameEngineKey(GameEngineKind e) {
    switch (e) {
    case GameEngineKind::Unity: return QStringLiteral("unity");
    case GameEngineKind::Unreal: return QStringLiteral("unreal");
    case GameEngineKind::Godot: return QStringLiteral("godot");
    case GameEngineKind::RpgMaker: return QStringLiteral("rpgmaker");
    case GameEngineKind::DotNetXna: return QStringLiteral("dotnet");
    case GameEngineKind::Source: return QStringLiteral("source");
    case GameEngineKind::JavaLibGdx: return QStringLiteral("java-libgdx");
    case GameEngineKind::Godot3Native: return QStringLiteral("godot3-native");
    case GameEngineKind::NwjsNative: return QStringLiteral("nwjs-native");
    case GameEngineKind::Love2dNative: return QStringLiteral("love2d-native");
    case GameEngineKind::Godot4Native: return QStringLiteral("godot4-native");
    case GameEngineKind::FnaMonoNative: return QStringLiteral("fna-mono-native");
    case GameEngineKind::RenPyNative: return QStringLiteral("renpy-native");
    case GameEngineKind::ElectronNative: return QStringLiteral("electron-native");
    case GameEngineKind::HashLinkNative: return QStringLiteral("hashlink-native");
    case GameEngineKind::EasyRpgNative: return QStringLiteral("easyrpg-native");
    case GameEngineKind::ScummVmNative: return QStringLiteral("scummvm-native");
    case GameEngineKind::AgsNative: return QStringLiteral("ags-native");
    case GameEngineKind::OpenMwNative: return QStringLiteral("openmw-native");
    case GameEngineKind::DevilutionXNative: return QStringLiteral("devilutionx-native");
    case GameEngineKind::GzDoomNative: return QStringLiteral("gzdoom-native");
    case GameEngineKind::Unknown: break;
    }
    return QStringLiteral("unknown");
}

inline QString gameEngineLabel(GameEngineKind e) {
    switch (e) {
    case GameEngineKind::Unity: return QStringLiteral("Unity");
    case GameEngineKind::Unreal: return QStringLiteral("Unreal Engine");
    case GameEngineKind::Godot: return QStringLiteral("Godot");
    case GameEngineKind::RpgMaker: return QStringLiteral("RPG Maker");
    case GameEngineKind::DotNetXna: return QStringLiteral(".NET / XNA");
    case GameEngineKind::Source: return QStringLiteral("Source Engine");
    case GameEngineKind::JavaLibGdx: return QStringLiteral("Java / libGDX (Native ARM64)");
    case GameEngineKind::Godot3Native: return QStringLiteral("Godot 3 (Native ARM64)");
    case GameEngineKind::NwjsNative: return QStringLiteral("NW.js / HTML5 (Native ARM64)");
    case GameEngineKind::Love2dNative: return QStringLiteral("LÖVE 2D (Native ARM64)");
    case GameEngineKind::Godot4Native: return QStringLiteral("Godot 4 (Native ARM64)");
    case GameEngineKind::FnaMonoNative: return QStringLiteral("Mono / FNA (Native ARM64)");
    case GameEngineKind::RenPyNative: return QStringLiteral("Ren'Py 8 (Native ARM64)");
    case GameEngineKind::ElectronNative: return QStringLiteral("Electron (Native ARM64)");
    case GameEngineKind::HashLinkNative: return QStringLiteral("HashLink (Native ARM64)");
    case GameEngineKind::EasyRpgNative: return QStringLiteral("EasyRPG / RM2K (Native ARM64)");
    case GameEngineKind::ScummVmNative: return QStringLiteral("ScummVM (Native ARM64)");
    case GameEngineKind::AgsNative: return QStringLiteral("AGS (Native ARM64)");
    case GameEngineKind::OpenMwNative: return QStringLiteral("OpenMW (Native ARM64)");
    case GameEngineKind::DevilutionXNative: return QStringLiteral("DevilutionX (Native ARM64)");
    case GameEngineKind::GzDoomNative: return QStringLiteral("GZDoom (Native ARM64)");
    case GameEngineKind::Unknown: break;
    }
    return QStringLiteral("Custom");
}

inline GameEngineKind parseGameEngine(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("unity")) return GameEngineKind::Unity;
    if (low == QLatin1String("unreal")) return GameEngineKind::Unreal;
    if (low == QLatin1String("godot3-native") || low == QLatin1String("godot3"))
        return GameEngineKind::Godot3Native;
    if (low == QLatin1String("godot4-native") || low == QLatin1String("godot4"))
        return GameEngineKind::Godot4Native;
    if (low == QLatin1String("godot")) return GameEngineKind::Godot;
    if (low == QLatin1String("nwjs-native") || low == QLatin1String("nwjs") || low == QLatin1String("node-webkit"))
        return GameEngineKind::NwjsNative;
    if (low == QLatin1String("love2d-native") || low == QLatin1String("love2d") || low == QLatin1String("love"))
        return GameEngineKind::Love2dNative;
    if (low == QLatin1String("fna-mono-native") || low == QLatin1String("fna-mono") || low == QLatin1String("fna"))
        return GameEngineKind::FnaMonoNative;
    if (low == QLatin1String("renpy-native") || low == QLatin1String("renpy8") || low == QLatin1String("renpy"))
        return GameEngineKind::RenPyNative;
    if (low == QLatin1String("electron-native") || low == QLatin1String("electron"))
        return GameEngineKind::ElectronNative;
    if (low == QLatin1String("hashlink-native") || low == QLatin1String("hashlink") || low == QLatin1String("hl"))
        return GameEngineKind::HashLinkNative;
    if (low == QLatin1String("easyrpg-native") || low == QLatin1String("easyrpg") ||
        low == QLatin1String("rm2k") || low == QLatin1String("rm2k3"))
        return GameEngineKind::EasyRpgNative;
    if (low == QLatin1String("scummvm-native") || low == QLatin1String("scummvm"))
        return GameEngineKind::ScummVmNative;
    if (low == QLatin1String("ags-native") || low == QLatin1String("ags"))
        return GameEngineKind::AgsNative;
    if (low == QLatin1String("openmw-native") || low == QLatin1String("openmw") ||
        low == QLatin1String("morrowind"))
        return GameEngineKind::OpenMwNative;
    if (low == QLatin1String("devilutionx-native") || low == QLatin1String("devilutionx") ||
        low == QLatin1String("diablo"))
        return GameEngineKind::DevilutionXNative;
    if (low == QLatin1String("gzdoom-native") || low == QLatin1String("gzdoom") ||
        low == QLatin1String("idtech1"))
        return GameEngineKind::GzDoomNative;
    if (low == QLatin1String("rpgmaker")) return GameEngineKind::RpgMaker;
    if (low == QLatin1String("dotnet")) return GameEngineKind::DotNetXna;
    if (low == QLatin1String("source")) return GameEngineKind::Source;
    if (low == QLatin1String("java-libgdx") || low == QLatin1String("javalibgdx") || low == QLatin1String("libgdx"))
        return GameEngineKind::JavaLibGdx;
    return GameEngineKind::Unknown;
}

inline bool isNativeArm64Tier1Engine(GameEngineKind e) {
    return e == GameEngineKind::JavaLibGdx ||
           e == GameEngineKind::Godot3Native ||
           e == GameEngineKind::Godot4Native ||
           e == GameEngineKind::NwjsNative ||
           e == GameEngineKind::Love2dNative ||
           e == GameEngineKind::FnaMonoNative ||
           e == GameEngineKind::RenPyNative ||
           e == GameEngineKind::ElectronNative ||
           e == GameEngineKind::HashLinkNative ||
           e == GameEngineKind::EasyRpgNative ||
           e == GameEngineKind::ScummVmNative ||
           e == GameEngineKind::AgsNative ||
           e == GameEngineKind::OpenMwNative ||
           e == GameEngineKind::DevilutionXNative ||
           e == GameEngineKind::GzDoomNative;
}

inline QString cpuBackendKey(CpuBackend b) {
    switch (b) {
    case CpuBackend::Box64Tuned: return QStringLiteral("box64-tuned");
    case CpuBackend::Box64Safe: return QStringLiteral("box64-safe");
    case CpuBackend::FexEmu: return QStringLiteral("hangover-fex");
    }
    return QStringLiteral("box64-tuned");
}

inline QString cpuBackendLabel(CpuBackend b) {
    switch (b) {
    case CpuBackend::Box64Tuned: return QStringLiteral("Fast");
    case CpuBackend::Box64Safe: return QStringLiteral("Safe");
    case CpuBackend::FexEmu: return QStringLiteral("FEX");
    }
    return QStringLiteral("Fast");
}

// Empirically on Hangover 11.16, all 64-bit Windows PE binaries run via HODLL64=libarm64ecfex.dll
// (BOX64_* flags are ignored). Use this helper so Win64 titles show automatic 64-bit compatibility.
inline QString cpuBackendLabelForArch(CpuBackend b, PeArch arch) {
    if (arch == PeArch::X64 || arch == PeArch::ARM64EC)
        return QStringLiteral("Auto (64-bit)");
    if (arch == PeArch::ARM64 || arch == PeArch::LinuxElfArm64)
        return QStringLiteral("Direct");
    return cpuBackendLabel(b);
}

inline CpuBackend parseCpuBackend(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("box64-safe") || low == QLatin1String("safe"))
        return CpuBackend::Box64Safe;
    if (low == QLatin1String("fex") || low == QLatin1String("fex-emu") ||
        low == QLatin1String("hangover-fex") || low == QLatin1String("fex-arm64ec"))
        return CpuBackend::FexEmu;
    return CpuBackend::Box64Tuned;
}

inline QString graphicsBackendKey(GraphicsBackend g) {
    switch (g) {
    case GraphicsBackend::DxvkSarek: return QStringLiteral("dxvk-sarek");
    case GraphicsBackend::DxvkMainline: return QStringLiteral("dxvk");
    case GraphicsBackend::WineD3dGl: return QStringLiteral("wined3d-gl");
    case GraphicsBackend::Native: return QStringLiteral("native");
    }
    return QStringLiteral("dxvk");
}

inline QString graphicsBackendLabel(GraphicsBackend g) {
    switch (g) {
    case GraphicsBackend::DxvkSarek: return QStringLiteral("DXVK-Sarek (Legacy)");
    case GraphicsBackend::DxvkMainline: return QStringLiteral("DXVK 2.7.1 (Recommended)");
    case GraphicsBackend::WineD3dGl: return QStringLiteral("OpenGL");
    case GraphicsBackend::Native: return QStringLiteral("Vulkan / GL");
    }
    return QStringLiteral("DXVK 2.7.1 (Recommended)");
}

inline GraphicsBackend parseGraphicsBackend(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("dxvk-sarek"))
        return GraphicsBackend::DxvkSarek;
    if (low == QLatin1String("dxvk") || low == QLatin1String("dxvk-gpl"))
        return GraphicsBackend::DxvkMainline;
    if (low == QLatin1String("wined3d-gl") || low == QLatin1String("wined3d") || low == QLatin1String("gl"))
        return GraphicsBackend::WineD3dGl;
    if (low == QLatin1String("native"))
        return GraphicsBackend::Native;
    return GraphicsBackend::DxvkMainline;
}

inline QString resolutionKey(ResolutionPreset r) {
    switch (r) {
    case ResolutionPreset::Res540p: return QStringLiteral("540p");
    case ResolutionPreset::Res576p: return QStringLiteral("576p");
    case ResolutionPreset::Res675p: return QStringLiteral("675p");
    case ResolutionPreset::Res720p: return QStringLiteral("720p");
    }
    return QStringLiteral("540p");
}

inline QString resolutionLabel(ResolutionPreset r) {
    switch (r) {
    case ResolutionPreset::Res540p: return QStringLiteral("540p (960×540)");
    case ResolutionPreset::Res576p: return QStringLiteral("576p (1024×576)");
    case ResolutionPreset::Res675p: return QStringLiteral("675p (1200×675)");
    case ResolutionPreset::Res720p: return QStringLiteral("720p (1280×720)");
    }
    return QStringLiteral("540p (960×540)");
}

inline QSize resolutionSize(ResolutionPreset r) {
    switch (r) {
    case ResolutionPreset::Res540p: return QSize(960, 540);
    case ResolutionPreset::Res576p: return QSize(1024, 576);
    case ResolutionPreset::Res675p: return QSize(1200, 675);
    case ResolutionPreset::Res720p: return QSize(1280, 720);
    }
    return QSize(960, 540);
}

inline ResolutionPreset parseResolutionPreset(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low.contains(QLatin1String("576")))
        return ResolutionPreset::Res576p;
    if (low.contains(QLatin1String("675")))
        return ResolutionPreset::Res675p;
    if (low.contains(QLatin1String("720")))
        return ResolutionPreset::Res720p;
    return ResolutionPreset::Res540p;
}

inline int fpsCapValue(FpsCap cap) {
    switch (cap) {
    case FpsCap::Fps30: return 30;
    case FpsCap::Fps40: return 40;
    case FpsCap::Fps60: return 60;
    case FpsCap::FpsOff: return 0;
    }
    return 30;
}

inline QString fpsCapLabel(FpsCap cap) {
    switch (cap) {
    case FpsCap::Fps30: return QStringLiteral("30 FPS");
    case FpsCap::Fps40: return QStringLiteral("40 FPS (Tear-Free)");
    case FpsCap::Fps60: return QStringLiteral("60 FPS");
    case FpsCap::FpsOff: return QStringLiteral("Uncapped");
    }
    return QStringLiteral("30 FPS");
}

inline FpsCap parseFpsCap(int v) {
    if (v == 40) return FpsCap::Fps40;
    if (v == 60) return FpsCap::Fps60;
    if (v <= 0) return FpsCap::FpsOff;
    return FpsCap::Fps30;
}

inline QString steamModeKey(SteamMode m) {
    switch (m) {
    case SteamMode::RealSteam: return QStringLiteral("real");
    case SteamMode::None: return QStringLiteral("none");
    case SteamMode::LowRamShim: break;
    }
    return QStringLiteral("shim");
}

inline QString steamModeLabel(SteamMode m) {
    switch (m) {
    case SteamMode::RealSteam: return QStringLiteral("Steam Client");
    case SteamMode::None: return QStringLiteral("DRM-Free");
    case SteamMode::LowRamShim: break;
    }
    return QStringLiteral("Steam Shim");
}

inline SteamMode parseSteamMode(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low.contains(QLatin1String("real")))
        return SteamMode::RealSteam;
    if (low == QLatin1String("none") || low == QLatin1String("drm-free"))
        return SteamMode::None;
    return SteamMode::LowRamShim;
}

inline QString windowModeKey(WindowMode w) {
    switch (w) {
    case WindowMode::Windowed: return QStringLiteral("windowed");
    case WindowMode::BorderlessFullscreen: break;
    }
    return QStringLiteral("borderless");
}

inline QString windowModeLabel(WindowMode w) {
    switch (w) {
    case WindowMode::Windowed: return QStringLiteral("Windowed");
    case WindowMode::BorderlessFullscreen: break;
    }
    return QStringLiteral("Borderless Fullscreen");
}

inline WindowMode parseWindowMode(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("windowed") || low == QLatin1String("window"))
        return WindowMode::Windowed;
    return WindowMode::BorderlessFullscreen;
}

inline QString compatTestStatusKey(CompatTestStatus s) {
    switch (s) {
    case CompatTestStatus::Verified: return QStringLiteral("verified");
    case CompatTestStatus::Playable: return QStringLiteral("playable");
    case CompatTestStatus::Issues: return QStringLiteral("issues");
    case CompatTestStatus::Unsupported: return QStringLiteral("unsupported");
    case CompatTestStatus::UnlikelyPlayable: return QStringLiteral("unlikely");
    case CompatTestStatus::Untested: break;
    }
    return QStringLiteral("untested");
}

inline QString compatTestStatusLabel(CompatTestStatus s) {
    switch (s) {
    case CompatTestStatus::Verified: return QStringLiteral("Verified");
    case CompatTestStatus::Playable: return QStringLiteral("Playable");
    case CompatTestStatus::Issues: return QStringLiteral("Issues");
    case CompatTestStatus::Unsupported: return QStringLiteral("Unsupported");
    case CompatTestStatus::UnlikelyPlayable: return QStringLiteral("Unlikely Playable");
    case CompatTestStatus::Untested: break;
    }
    return QStringLiteral("Untested");
}

inline QString compatTestStatusShortLabel(CompatTestStatus s) {
    if (s == CompatTestStatus::UnlikelyPlayable)
        return QStringLiteral("Unlikely");
    return compatTestStatusLabel(s);
}

inline QString compatTestStatusColorHex(CompatTestStatus s) {
    switch (s) {
    case CompatTestStatus::Verified: return QStringLiteral("#22C55E");
    case CompatTestStatus::Playable: return QStringLiteral("#38BDF8");
    case CompatTestStatus::Issues: return QStringLiteral("#F59E0B");
    case CompatTestStatus::Unsupported: return QStringLiteral("#EF4444");
    case CompatTestStatus::UnlikelyPlayable: return QStringLiteral("#F4845F");
    case CompatTestStatus::Untested: break;
    }
    return QStringLiteral("#94A3B8");
}

inline CompatTestStatus parseCompatTestStatus(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("verified")) return CompatTestStatus::Verified;
    if (low == QLatin1String("playable")) return CompatTestStatus::Playable;
    if (low == QLatin1String("issues") || low == QLatin1String("experimental"))
        return CompatTestStatus::Issues;
    if (low == QLatin1String("unsupported") || low == QLatin1String("broken"))
        return CompatTestStatus::Unsupported;
    if (low == QLatin1String("unlikely") || low == QLatin1String("unlikely_playable"))
        return CompatTestStatus::UnlikelyPlayable;
    return CompatTestStatus::Untested;
}

// ---------------------------------------------------------------------------
// Honest Hardware-Tested Compatibility Record (Zero Guessed Badges!)
// ---------------------------------------------------------------------------
struct HardwareTestRecord {
    QString gameId;
    quint32 appId = 0;
    QString title;
    CompatTestStatus status = CompatTestStatus::Untested;
    double avgFps = 0.0;
    double avgFrameMs = 0.0;
    double p99FrameMs = 0.0;
    QString testedProfile;
    qint64 testedEpochMs = 0;
    QString notes;
    QString source = QStringLiteral("user"); // "bundled" | "user"
    // Optional bundled hardware_compat_ledger.json launch defaults (never overrides user-customized entries)
    QString ledgerBackend;
    QString ledgerRes;
    QString ledgerCpu;
    QString ledgerSteamMode;
    int ledgerFpsCap = -1;
    QString ledgerDrsMode;
    QString ledgerFaceButtonLayout;
    QString ledgerRenderScale;

    bool isTested() const {
        return status != CompatTestStatus::Untested &&
               status != CompatTestStatus::UnlikelyPlayable;
    }

    QString effectiveGameId() const {
        const QString g = gameId.trimmed();
        if (!g.isEmpty())
            return g;
        if (appId > 0)
            return QStringLiteral("steam_%1").arg(appId);
        return {};
    }

    QString compactMetricsSummary() const {
        QStringList parts;
        if (avgFps > 0.1)
            parts << QStringLiteral("%1 FPS").arg(avgFps, 0, 'f', 1);
        if (avgFrameMs > 0.1)
            parts << QStringLiteral("%1 ms avg").arg(avgFrameMs, 0, 'f', 1);
        if (p99FrameMs > 0.1)
            parts << QStringLiteral("%1 ms p99").arg(p99FrameMs, 0, 'f', 1);
        return parts.join(QStringLiteral(" · "));
    }

    QString metricsSummary() const {
        QStringList parts;
        if (avgFps > 0.1)
            parts << QStringLiteral("%1 FPS").arg(avgFps, 0, 'f', 1);
        if (avgFrameMs > 0.1)
            parts << QStringLiteral("%1 ms avg").arg(avgFrameMs, 0, 'f', 1);
        if (p99FrameMs > 0.1)
            parts << QStringLiteral("%1 ms p99").arg(p99FrameMs, 0, 'f', 1);
        if (!testedProfile.trimmed().isEmpty())
            parts << testedProfile.trimmed();
        return parts.join(QStringLiteral(" · "));
    }

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("gameId"), effectiveGameId());
        o.insert(QStringLiteral("appId"), static_cast<qint64>(appId));
        if (!title.isEmpty())
            o.insert(QStringLiteral("title"), title);
        o.insert(QStringLiteral("status"), compatTestStatusKey(status));
        o.insert(QStringLiteral("avgFps"), avgFps);
        o.insert(QStringLiteral("avgFrameMs"), avgFrameMs);
        o.insert(QStringLiteral("p99FrameMs"), p99FrameMs);
        o.insert(QStringLiteral("testedProfile"), testedProfile);
        o.insert(QStringLiteral("testedEpochMs"), testedEpochMs);
        o.insert(QStringLiteral("notes"), notes);
        o.insert(QStringLiteral("source"), source.isEmpty() ? QStringLiteral("user") : source);
        return o;
    }

    static HardwareTestRecord fromJson(const QJsonObject &o) {
        HardwareTestRecord r;
        r.gameId = o.value(QStringLiteral("gameId")).toString().trimmed();
        r.appId = static_cast<quint32>(o.value(QStringLiteral("appId")).toVariant().toULongLong());
        if (r.gameId.isEmpty() && r.appId > 0)
            r.gameId = QStringLiteral("steam_%1").arg(r.appId);
        r.title = o.value(QStringLiteral("title")).toString().trimmed();
        const QString statusStr = o.contains(QStringLiteral("status"))
                                      ? o.value(QStringLiteral("status")).toString()
                                      : o.value(QStringLiteral("tier")).toString();
        r.status = parseCompatTestStatus(statusStr);
        r.avgFps = o.value(QStringLiteral("avgFps")).toDouble(0.0);
        r.avgFrameMs = o.value(QStringLiteral("avgFrameMs")).toDouble(0.0);
        r.p99FrameMs = o.value(QStringLiteral("p99FrameMs")).toDouble(0.0);
        r.testedProfile = o.value(QStringLiteral("testedProfile")).toString().trimmed();
        if (r.testedProfile.isEmpty()) {
            const QString backend = o.value(QStringLiteral("testedBackend")).toString().trimmed();
            const QString res = o.value(QStringLiteral("testedRes")).toString().trimmed();
            if (!backend.isEmpty() && !res.isEmpty())
                r.testedProfile = backend + QStringLiteral(" · ") + res;
            else if (!backend.isEmpty())
                r.testedProfile = backend;
            else if (!res.isEmpty())
                r.testedProfile = res;
        }
        r.testedEpochMs = o.value(QStringLiteral("testedEpochMs")).toVariant().toLongLong();
        r.notes = o.value(QStringLiteral("notes")).toString().trimmed();
        r.source = o.value(QStringLiteral("source")).toString(QStringLiteral("user")).trimmed();
        if (r.source != QLatin1String("bundled"))
            r.source = QStringLiteral("user");
        r.ledgerBackend = o.value(QStringLiteral("testedBackend")).toString().trimmed();
        r.ledgerRes = o.value(QStringLiteral("res")).toString().trimmed();
        if (r.ledgerRes.isEmpty())
            r.ledgerRes = o.value(QStringLiteral("testedRes")).toString().trimmed();
        r.ledgerCpu = o.value(QStringLiteral("cpu")).toString().trimmed();
        r.ledgerSteamMode = o.value(QStringLiteral("steamMode")).toString().trimmed();
        if (o.contains(QStringLiteral("fpsCap")) && o.value(QStringLiteral("fpsCap")).isDouble())
            r.ledgerFpsCap = o.value(QStringLiteral("fpsCap")).toInt(-1);
        if (o.contains(QStringLiteral("drsMode"))) {
            const QJsonValue dm = o.value(QStringLiteral("drsMode"));
            if (dm.isString())
                r.ledgerDrsMode = dm.toString().trimmed();
            else if (dm.isBool())
                r.ledgerDrsMode = dm.toBool() ? QStringLiteral("auto") : QStringLiteral("off");
            else if (dm.isDouble())
                r.ledgerDrsMode = (dm.toInt(0) != 0) ? QStringLiteral("auto") : QStringLiteral("off");
        }
        r.ledgerFaceButtonLayout = o.value(QStringLiteral("faceButtonLayout")).toString().trimmed();
        if (o.contains(QStringLiteral("renderScale"))) {
            const QJsonValue rs = o.value(QStringLiteral("renderScale"));
            if (rs.isDouble()) {
                const double v = rs.toDouble(0.0);
                if (v > 0.1 && v <= 2.0)
                    r.ledgerRenderScale = QString::number(v, 'g', 4);
            } else if (rs.isString()) {
                r.ledgerRenderScale = rs.toString().trimmed();
            }
        }
        return r;
    }
};

// ---------------------------------------------------------------------------
// Native QR Auth Challenge (Steam IAuthenticationService + libqrencode matrix)
// ---------------------------------------------------------------------------
struct QrAuthChallenge {
    QString challengeUrl;
    int qrWidth = 0;
    QByteArray qrModules; // qrWidth * qrWidth bytes: 1 = dark module, 0 = light module
    quint64 clientId = 0;
    QByteArray requestId;
    double pollIntervalSec = 5.0;
    qint64 createdAtEpochMs = 0;
    qint64 expiresAtEpochMs = 0;

    bool hasMatrix() const {
        return qrWidth > 0 && qrModules.size() >= qrWidth * qrWidth;
    }

    bool isDarkModule(int x, int y) const {
        if (x < 0 || y < 0 || x >= qrWidth || y >= qrWidth)
            return false;
        const int idx = y * qrWidth + x;
        return idx < qrModules.size() && qrModules.at(idx) != 0;
    }
};

// ---------------------------------------------------------------------------
// Static PE32 / PE32+ / ELF Binary Inspection Profile (P7A / P7B)
// ---------------------------------------------------------------------------
struct PeBinaryProfile {
    QString filePath;
    bool valid = false;
    PeArch arch = PeArch::Unknown;
    quint32 graphicsApiMask = GfxNone;
    QStringList detectedGraphicsApis;
    QStringList importedDlls;
    bool isDotNet = false;
    bool hasSteamApi = false;
    bool hasSteamStubBind = false; // .bind PE section -> official Steam.exe runtime
    bool hasVmProtect = false;     // .dsstext / .vmp0..2 PE section -> official Steam.exe runtime
    bool hasDenuvo = false;        // .arch/.xcode/.ecode/.sdata + >100 MB PE -> official Steam.exe runtime
    bool isUnityMono = false;      // Unity Mono (without GameAssembly.dll) -> hangover-fex 0005..0008
    bool isConsole = false;        // Subsystem == CUI (3) vs GUI (2)
    GameEngineKind engine = GameEngineKind::Unknown;
    CpuBackend recommendedCpu = CpuBackend::Box64Tuned;
    GraphicsBackend recommendedGpu = GraphicsBackend::DxvkMainline;
    SteamMode recommendedSteamMode = SteamMode::LowRamShim;
    qint64 fileSizeBytes = 0;
    int candidateScore = 0;

    bool requiresRealSteam() const {
        return hasSteamStubBind || hasVmProtect || hasDenuvo;
    }

    QString summaryString() const {
        QStringList parts;
        parts << peArchLabel(arch);
        if (!detectedGraphicsApis.isEmpty())
            parts << detectedGraphicsApis.join(QLatin1Char('/'));
        if (engine != GameEngineKind::Unknown)
            parts << gameEngineLabel(engine);
        return parts.join(QStringLiteral(" · "));
    }

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("filePath"), filePath);
        o.insert(QStringLiteral("valid"), valid);
        o.insert(QStringLiteral("arch"), peArchKey(arch));
        o.insert(QStringLiteral("graphicsApiMask"), static_cast<qint64>(graphicsApiMask));
        o.insert(QStringLiteral("detectedGraphicsApis"), QJsonArray::fromStringList(detectedGraphicsApis));
        o.insert(QStringLiteral("importedDlls"), QJsonArray::fromStringList(importedDlls));
        o.insert(QStringLiteral("isDotNet"), isDotNet);
        o.insert(QStringLiteral("hasSteamApi"), hasSteamApi);
        o.insert(QStringLiteral("hasSteamStubBind"), hasSteamStubBind);
        o.insert(QStringLiteral("hasVmProtect"), hasVmProtect);
        o.insert(QStringLiteral("hasDenuvo"), hasDenuvo);
        o.insert(QStringLiteral("isUnityMono"), isUnityMono);
        o.insert(QStringLiteral("isConsole"), isConsole);
        o.insert(QStringLiteral("engine"), gameEngineKey(engine));
        o.insert(QStringLiteral("recommendedCpu"), cpuBackendKey(recommendedCpu));
        o.insert(QStringLiteral("recommendedGpu"), graphicsBackendKey(recommendedGpu));
        o.insert(QStringLiteral("recommendedSteamMode"), steamModeKey(recommendedSteamMode));
        o.insert(QStringLiteral("fileSizeBytes"), fileSizeBytes);
        o.insert(QStringLiteral("candidateScore"), candidateScore);
        return o;
    }

    static PeBinaryProfile fromJson(const QJsonObject &o) {
        PeBinaryProfile p;
        p.filePath = o.value(QStringLiteral("filePath")).toString();
        p.valid = o.value(QStringLiteral("valid")).toBool(false);
        p.arch = parsePeArch(o.value(QStringLiteral("arch")).toString());
        p.graphicsApiMask = static_cast<quint32>(o.value(QStringLiteral("graphicsApiMask")).toVariant().toULongLong());
        for (const QJsonValue &v : o.value(QStringLiteral("detectedGraphicsApis")).toArray())
            p.detectedGraphicsApis.append(v.toString());
        for (const QJsonValue &v : o.value(QStringLiteral("importedDlls")).toArray())
            p.importedDlls.append(v.toString());
        p.isDotNet = o.value(QStringLiteral("isDotNet")).toBool(false);
        p.hasSteamApi = o.value(QStringLiteral("hasSteamApi")).toBool(false);
        p.hasSteamStubBind = o.value(QStringLiteral("hasSteamStubBind")).toBool(false);
        p.hasVmProtect = o.value(QStringLiteral("hasVmProtect")).toBool(false);
        p.hasDenuvo = o.value(QStringLiteral("hasDenuvo")).toBool(false);
        p.isUnityMono = o.value(QStringLiteral("isUnityMono")).toBool(false);
        p.isConsole = o.value(QStringLiteral("isConsole")).toBool(false);
        p.engine = parseGameEngine(o.value(QStringLiteral("engine")).toString());
        p.recommendedCpu = parseCpuBackend(o.value(QStringLiteral("recommendedCpu")).toString());
        p.recommendedGpu = parseGraphicsBackend(o.value(QStringLiteral("recommendedGpu")).toString());
        p.recommendedSteamMode = parseSteamMode(o.value(QStringLiteral("recommendedSteamMode")).toString());
        p.fileSizeBytes = o.value(QStringLiteral("fileSizeBytes")).toVariant().toLongLong();
        p.candidateScore = o.value(QStringLiteral("candidateScore")).toInt(0);
        return p;
    }
};

// ---------------------------------------------------------------------------
// Content-Addressed Zstd Save Snapshot Metadata (P9B)
// ---------------------------------------------------------------------------
struct SaveSnapshotMeta {
    QString snapshotId;
    QString gameId;
    quint32 appId = 0;
    QString archivePath;
    qint64 createdEpochMs = 0;
    qint64 sizeBytes = 0;
    qint64 rawBytes = 0;
    QString sha256;
    QString reason; // "pre-launch", "post-exit", "manual"

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("snapshotId"), snapshotId);
        o.insert(QStringLiteral("gameId"), gameId);
        o.insert(QStringLiteral("appId"), static_cast<qint64>(appId));
        o.insert(QStringLiteral("archivePath"), archivePath);
        o.insert(QStringLiteral("createdEpochMs"), createdEpochMs);
        o.insert(QStringLiteral("sizeBytes"), sizeBytes);
        o.insert(QStringLiteral("rawBytes"), rawBytes);
        o.insert(QStringLiteral("sha256"), sha256);
        o.insert(QStringLiteral("reason"), reason);
        return o;
    }

    static SaveSnapshotMeta fromJson(const QJsonObject &o) {
        SaveSnapshotMeta m;
        m.snapshotId = o.value(QStringLiteral("snapshotId")).toString();
        m.gameId = o.value(QStringLiteral("gameId")).toString();
        m.appId = static_cast<quint32>(o.value(QStringLiteral("appId")).toVariant().toULongLong());
        m.archivePath = o.value(QStringLiteral("archivePath")).toString();
        m.createdEpochMs = o.value(QStringLiteral("createdEpochMs")).toVariant().toLongLong();
        m.sizeBytes = o.value(QStringLiteral("sizeBytes")).toVariant().toLongLong();
        m.rawBytes = o.value(QStringLiteral("rawBytes")).toVariant().toLongLong();
        m.sha256 = o.value(QStringLiteral("sha256")).toString();
        m.reason = o.value(QStringLiteral("reason")).toString();
        return m;
    }
};

struct GameLaunchConfig {
    CpuBackend cpuBackend = CpuBackend::Box64Tuned;
    GraphicsBackend graphicsBackend = GraphicsBackend::DxvkMainline;
    ResolutionPreset resolution = ResolutionPreset::Res675p;
    WindowMode windowMode = WindowMode::BorderlessFullscreen;
    FpsCap fpsCap = FpsCap::Fps60;
    DrsMode drsMode = DrsMode::Off;
    SteamMode steamMode = SteamMode::LowRamShim;
    GamepadFaceLayout faceButtonLayout = GamepadFaceLayout::GlobalDefault;
    QMap<QString, QString> customButtonMap;
    QString controllerProfileName;
    bool pinA73BigCores = true;
    bool shaderDynarecCache = true;
    bool mangohudEnabled = true;
    bool autoUnpackSteamless = true;
    QString tuDebugFlags = QStringLiteral("noconform");
    QString customLaunchArgs;
    QString customEnvVars;
    QString prefixDir;
    PeArch detectedArch = PeArch::Unknown;

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("cpuBackend"), cpuBackendKey(cpuBackend));
        o.insert(QStringLiteral("graphicsBackend"), graphicsBackendKey(graphicsBackend));
        o.insert(QStringLiteral("resolution"), resolutionKey(resolution));
        o.insert(QStringLiteral("windowMode"), windowModeKey(windowMode));
        o.insert(QStringLiteral("fpsCap"), fpsCapValue(fpsCap));
        o.insert(QStringLiteral("drsMode"), drsModeKey(drsMode));
        o.insert(QStringLiteral("steamMode"), steamModeKey(steamMode));
        o.insert(QStringLiteral("faceButtonLayout"), gamepadFaceLayoutKey(faceButtonLayout));
        if (!customButtonMap.isEmpty()) {
            QJsonObject bmObj;
            for (auto it = customButtonMap.cbegin(); it != customButtonMap.cend(); ++it) {
                if (isValidInputPlumberTarget(it.value()))
                    bmObj.insert(it.key(), it.value());
            }
            if (!bmObj.isEmpty())
                o.insert(QStringLiteral("customButtonMap"), bmObj);
        }
        if (!controllerProfileName.trimmed().isEmpty())
            o.insert(QStringLiteral("controllerProfileName"), controllerProfileName.trimmed());
        o.insert(QStringLiteral("pinA73BigCores"), pinA73BigCores);
        o.insert(QStringLiteral("shaderDynarecCache"), shaderDynarecCache);
        o.insert(QStringLiteral("mangohudEnabled"), mangohudEnabled);
        o.insert(QStringLiteral("autoUnpackSteamless"), autoUnpackSteamless);
        o.insert(QStringLiteral("tuDebugFlags"), tuDebugFlags);
        o.insert(QStringLiteral("customLaunchArgs"), customLaunchArgs);
        o.insert(QStringLiteral("customEnvVars"), customEnvVars);
        o.insert(QStringLiteral("prefixDir"), prefixDir);
        o.insert(QStringLiteral("detectedArch"), peArchKey(detectedArch));
        return o;
    }

    static GameLaunchConfig fromJson(const QJsonObject &o) {
        GameLaunchConfig c;
        if (o.contains(QStringLiteral("cpuBackend")))
            c.cpuBackend = parseCpuBackend(o.value(QStringLiteral("cpuBackend")).toString());
        if (o.contains(QStringLiteral("graphicsBackend")))
            c.graphicsBackend = parseGraphicsBackend(o.value(QStringLiteral("graphicsBackend")).toString());
        if (o.contains(QStringLiteral("resolution")))
            c.resolution = parseResolutionPreset(o.value(QStringLiteral("resolution")).toString());
        if (o.contains(QStringLiteral("windowMode")))
            c.windowMode = parseWindowMode(o.value(QStringLiteral("windowMode")).toString());
        if (o.contains(QStringLiteral("fpsCap")))
            c.fpsCap = parseFpsCap(o.value(QStringLiteral("fpsCap")).toInt(60));
        if (o.contains(QStringLiteral("drsMode")))
            c.drsMode = parseDrsMode(o.value(QStringLiteral("drsMode")).toString());
        if (o.contains(QStringLiteral("steamMode")))
            c.steamMode = parseSteamMode(o.value(QStringLiteral("steamMode")).toString());
        if (o.contains(QStringLiteral("faceButtonLayout")))
            c.faceButtonLayout = parseGamepadFaceLayout(o.value(QStringLiteral("faceButtonLayout")).toString());
        if (o.value(QStringLiteral("customButtonMap")).isObject()) {
            const QJsonObject bmObj = o.value(QStringLiteral("customButtonMap")).toObject();
            for (auto it = bmObj.constBegin(); it != bmObj.constEnd(); ++it) {
                const QString target = it.value().toString().trimmed();
                if (isValidInputPlumberTarget(target))
                    c.customButtonMap.insert(it.key(), target);
            }
        }
        c.controllerProfileName = o.value(QStringLiteral("controllerProfileName")).toString().trimmed();
        c.pinA73BigCores = o.value(QStringLiteral("pinA73BigCores")).toBool(true);
        c.shaderDynarecCache = o.value(QStringLiteral("shaderDynarecCache")).toBool(true);
        c.mangohudEnabled = o.value(QStringLiteral("mangohudEnabled")).toBool(true);
        c.autoUnpackSteamless = o.value(QStringLiteral("autoUnpackSteamless")).toBool(true);
        if (o.contains(QStringLiteral("tuDebugFlags")))
            c.tuDebugFlags = o.value(QStringLiteral("tuDebugFlags")).toString(QStringLiteral("noconform"));
        c.customLaunchArgs = o.value(QStringLiteral("customLaunchArgs")).toString();
        c.customEnvVars = o.value(QStringLiteral("customEnvVars")).toString();
        c.prefixDir = o.value(QStringLiteral("prefixDir")).toString();
        if (o.contains(QStringLiteral("detectedArch")))
            c.detectedArch = parsePeArch(o.value(QStringLiteral("detectedArch")).toString());
        return c;
    }

    QString summaryString() const {
        QString base = QStringLiteral("%1 · %2 · %3 · %4")
                           .arg(graphicsBackendLabel(graphicsBackend),
                                resolutionKey(resolution),
                                windowMode == WindowMode::BorderlessFullscreen ? QStringLiteral("Borderless") : QStringLiteral("Windowed"),
                                fpsCapLabel(fpsCap));
        if (drsMode == DrsMode::Auto)
            base += QStringLiteral(" · DRS Auto");
        return base;
    }

    QString playerSummaryString() const {
        return QStringLiteral("%1 · %2")
            .arg(resolutionKey(resolution), fpsCapLabel(fpsCap));
    }
};

struct SteamGameEntry {
    QString id;
    quint32 appId = 0;
    QString title;
    QString installDir;
    QString exePath;
    QStringList candidateExes;
    bool installed = false;
    bool favorite = false;
    bool isLocalExe = false;
    qint64 playtimeMinutes = 0;
    qint64 lastPlayedEpoch = 0;
    qint64 installSizeBytes = 0;
    CompatTestStatus compatStatus = CompatTestStatus::Untested;
    HardwareTestRecord hardwareTest;
    FeasibilityReport feasibility;
    QString compatNotes;
    QString boxArtUrl;
    QString heroArtUrl;
    QString boxArtPath;
    QString heroArtPath;
    PeBinaryProfile binaryProfile;
    GameLaunchConfig launchCfg;

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("id"), id);
        o.insert(QStringLiteral("appId"), static_cast<qint64>(appId));
        o.insert(QStringLiteral("title"), title);
        o.insert(QStringLiteral("installDir"), installDir);
        o.insert(QStringLiteral("exePath"), exePath);
        o.insert(QStringLiteral("candidateExes"), QJsonArray::fromStringList(candidateExes));
        o.insert(QStringLiteral("installed"), installed);
        o.insert(QStringLiteral("favorite"), favorite);
        o.insert(QStringLiteral("isLocalExe"), isLocalExe);
        o.insert(QStringLiteral("playtimeMinutes"), playtimeMinutes);
        o.insert(QStringLiteral("lastPlayedEpoch"), lastPlayedEpoch);
        o.insert(QStringLiteral("installSizeBytes"), installSizeBytes);
        o.insert(QStringLiteral("compatStatus"), compatTestStatusKey(compatStatus));
        if (hardwareTest.isTested())
            o.insert(QStringLiteral("hardwareTest"), hardwareTest.toJson());
        if (feasibility.screened)
            o.insert(QStringLiteral("feasibility"), feasibility.toJson());
        o.insert(QStringLiteral("compatNotes"), compatNotes);
        o.insert(QStringLiteral("boxArtUrl"), boxArtUrl);
        o.insert(QStringLiteral("heroArtUrl"), heroArtUrl);
        o.insert(QStringLiteral("boxArtPath"), boxArtPath);
        o.insert(QStringLiteral("heroArtPath"), heroArtPath);
        if (binaryProfile.valid)
            o.insert(QStringLiteral("binaryProfile"), binaryProfile.toJson());
        o.insert(QStringLiteral("launchCfg"), launchCfg.toJson());
        return o;
    }

    static SteamGameEntry fromJson(const QJsonObject &o) {
        SteamGameEntry g;
        g.id = o.value(QStringLiteral("id")).toString();
        g.appId = static_cast<quint32>(o.value(QStringLiteral("appId")).toVariant().toULongLong());
        g.title = o.value(QStringLiteral("title")).toString();
        g.installDir = o.value(QStringLiteral("installDir")).toString();
        g.exePath = o.value(QStringLiteral("exePath")).toString();
        for (const QJsonValue &v : o.value(QStringLiteral("candidateExes")).toArray())
            g.candidateExes.append(v.toString());
        g.installed = o.value(QStringLiteral("installed")).toBool(false);
        g.favorite = o.value(QStringLiteral("favorite")).toBool(false);
        g.isLocalExe = o.value(QStringLiteral("isLocalExe")).toBool(false);
        g.playtimeMinutes = o.value(QStringLiteral("playtimeMinutes")).toVariant().toLongLong();
        g.lastPlayedEpoch = o.value(QStringLiteral("lastPlayedEpoch")).toVariant().toLongLong();
        g.installSizeBytes = o.value(QStringLiteral("installSizeBytes")).toVariant().toLongLong();
        if (o.contains(QStringLiteral("feasibility")))
            g.feasibility = FeasibilityReport::fromJson(o.value(QStringLiteral("feasibility")).toObject());
        if (o.contains(QStringLiteral("hardwareTest"))) {
            g.hardwareTest = HardwareTestRecord::fromJson(o.value(QStringLiteral("hardwareTest")).toObject());
            g.compatStatus = g.hardwareTest.isTested()
                                 ? g.hardwareTest.status
                                 : (g.feasibility.screened && g.feasibility.unlikelyPlayable
                                        ? CompatTestStatus::UnlikelyPlayable
                                        : CompatTestStatus::Untested);
        } else {
            // Never inherit legacy fake compatTier guesses; default strictly to Untested (or UnlikelyPlayable if screened).
            g.compatStatus = (g.feasibility.screened && g.feasibility.unlikelyPlayable)
                                 ? CompatTestStatus::UnlikelyPlayable
                                 : CompatTestStatus::Untested;
        }
        g.compatNotes = o.value(QStringLiteral("compatNotes")).toString();
        g.boxArtUrl = o.value(QStringLiteral("boxArtUrl")).toString();
        g.heroArtUrl = o.value(QStringLiteral("heroArtUrl")).toString();
        g.boxArtPath = o.value(QStringLiteral("boxArtPath")).toString();
        g.heroArtPath = o.value(QStringLiteral("heroArtPath")).toString();
        if (o.contains(QStringLiteral("binaryProfile")))
            g.binaryProfile = PeBinaryProfile::fromJson(o.value(QStringLiteral("binaryProfile")).toObject());
        g.launchCfg = GameLaunchConfig::fromJson(o.value(QStringLiteral("launchCfg")).toObject());
        return g;
    }
};

// ---------------------------------------------------------------------------
// 100% QR-Only Steam Account Metadata (Zero password / 2FA / WebAPI key!)
// Refresh & access tokens live ONLY in memory + 0600 AES-256-GCM session.vault.
// ---------------------------------------------------------------------------
struct SteamAccountState {
    QString accountName;
    QString steamId64;
    QString personaName;
    QString avatarUrl;
    bool authenticated = false;
    bool offlineCachedSession = false;
    qint64 lastSyncEpoch = 0;
    qint64 lastValidatedEpochMs = 0;
    qint64 refreshTokenExpiresEpoch = 0;
    qint64 accessTokenExpiresEpoch = 0;

    QString displayName() const {
        if (!personaName.trimmed().isEmpty())
            return personaName.trimmed();
        if (!accountName.trimmed().isEmpty())
            return accountName.trimmed();
        return steamId64;
    }

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("accountName"), accountName);
        o.insert(QStringLiteral("steamId64"), steamId64);
        o.insert(QStringLiteral("personaName"), personaName);
        o.insert(QStringLiteral("avatarUrl"), avatarUrl);
        o.insert(QStringLiteral("authenticated"), authenticated);
        o.insert(QStringLiteral("offlineCachedSession"), offlineCachedSession);
        o.insert(QStringLiteral("lastSyncEpoch"), lastSyncEpoch);
        o.insert(QStringLiteral("lastValidatedEpochMs"), lastValidatedEpochMs);
        o.insert(QStringLiteral("refreshTokenExpiresEpoch"), refreshTokenExpiresEpoch);
        o.insert(QStringLiteral("accessTokenExpiresEpoch"), accessTokenExpiresEpoch);
        return o;
    }

    static SteamAccountState fromJson(const QJsonObject &o) {
        SteamAccountState a;
        a.accountName = o.value(QStringLiteral("accountName")).toString();
        if (a.accountName.isEmpty())
            a.accountName = o.value(QStringLiteral("username")).toString();
        a.steamId64 = o.value(QStringLiteral("steamId64")).toString();
        a.personaName = o.value(QStringLiteral("personaName")).toString();
        a.avatarUrl = o.value(QStringLiteral("avatarUrl")).toString();
        a.authenticated = o.value(QStringLiteral("authenticated")).toBool(false);
        a.offlineCachedSession = o.value(QStringLiteral("offlineCachedSession")).toBool(false);
        a.lastSyncEpoch = o.value(QStringLiteral("lastSyncEpoch")).toVariant().toLongLong();
        a.lastValidatedEpochMs = o.value(QStringLiteral("lastValidatedEpochMs")).toVariant().toLongLong();
        a.refreshTokenExpiresEpoch = o.value(QStringLiteral("refreshTokenExpiresEpoch")).toVariant().toLongLong();
        a.accessTokenExpiresEpoch = o.value(QStringLiteral("accessTokenExpiresEpoch")).toVariant().toLongLong();
        return a;
    }
};

// ---------------------------------------------------------------------------
// Persistent Download Queue Item (SQLite steam_downloads table, P4A / P4B)
// ---------------------------------------------------------------------------
struct DownloadQueueItem {
    QString jobId;
    quint32 appId = 0;
    QString title;
    QString targetDir;
    QString status = QStringLiteral("queued"); // queued, downloading, verifying, paused, completed, failed, cancelled
    bool validateMode = false;
    double progressPct = 0.0;
    double speedMBps = 0.0;
    qint64 etaSeconds = -1;
    qint64 downloadedBytes = 0;
    qint64 totalBytes = 0;
    int retryCount = 0;
    qint64 createdEpochMs = 0;
    qint64 updatedEpochMs = 0;
    QString errorMsg;
    QString errorCode; // "", "token_rejected", "no_subscription", "disk_full", "network", "binary_missing"
};

using DepotDownloadItem = DownloadQueueItem;

struct DuoSteamConfig {
    QString themeMode = QStringLiteral("midnight");
    QString runnerScriptPath = QStringLiteral("/usr/local/bin/duosteam-run");
    QString depotDownloaderCmd;
    QString steamApiBaseUrl = QStringLiteral("https://api.steampowered.com");
    QString steamCdnBaseUrl = QStringLiteral("https://shared.fastly.steamstatic.com/store_item_assets/steam/apps");
    QString steamCommunityBaseUrl = QStringLiteral("https://steamcommunity.com");
    QString steamStoreBaseUrl = QStringLiteral("https://store.steampowered.com");
    QString libraryInstallRoot;
    QString sdLibraryRoot;
    bool useSdForNewInstalls = false;
    QString prefixesRoot;
    bool autoSleepDarkTrackpad = false;
    int autoSleepSeconds = 20;
    bool hapticsEnabled = true;
    bool useGamemode = true;
    QString gamepadFaceLayout = QStringLiteral("labels"); // "labels" (Match Retroid A/B/X/Y) or "xbox" (positional)
    bool autoSnapshotSaves = true;
    int maxSnapshotsPerGame = 5;
    bool autoSyncCloudSaves = true;
    QString steamCmWsUrlOverride;
    bool prewarmWineserver = true;
    bool hideUnlikelyPlayable = false;
    bool autoScreenSpecs = true;
    // Configurable Telemetry Deck toggles (Frame-Time Graph is primary!)
    bool telemetryShowFrameTimeGraph = true;
    bool telemetryShowFps = true;
    bool telemetryShowCpu = true;
    bool telemetryShowGpu = true;
    bool telemetryShowMemory = true;
    QVector<ControllerProfilePreset> controllerProfiles;
    GameLaunchConfig globalDefaultLaunch;

    bool darkTheme() const { return themeMode.compare(QLatin1String("soft_dark"), Qt::CaseInsensitive) != 0; }
    void setDarkTheme(bool midnight) { themeMode = midnight ? QStringLiteral("midnight") : QStringLiteral("soft_dark"); }
    bool autoSleepEnabled() const { return autoSleepDarkTrackpad; }

    QString activeInstallRoot() const {
        if (useSdForNewInstalls && !sdLibraryRoot.trimmed().isEmpty())
            return sdLibraryRoot.trimmed();
        return libraryInstallRoot;
    }

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("themeMode"), themeMode);
        o.insert(QStringLiteral("runnerScriptPath"), runnerScriptPath);
        o.insert(QStringLiteral("depotDownloaderCmd"), depotDownloaderCmd);
        o.insert(QStringLiteral("steamApiBaseUrl"), steamApiBaseUrl);
        o.insert(QStringLiteral("steamCdnBaseUrl"), steamCdnBaseUrl);
        o.insert(QStringLiteral("steamCommunityBaseUrl"), steamCommunityBaseUrl);
        o.insert(QStringLiteral("steamStoreBaseUrl"), steamStoreBaseUrl);
        o.insert(QStringLiteral("libraryInstallRoot"), libraryInstallRoot);
        o.insert(QStringLiteral("sdLibraryRoot"), sdLibraryRoot);
        o.insert(QStringLiteral("useSdForNewInstalls"), useSdForNewInstalls);
        o.insert(QStringLiteral("prefixesRoot"), prefixesRoot);
        o.insert(QStringLiteral("autoSleepDeckV2"), autoSleepDarkTrackpad);
        o.insert(QStringLiteral("autoSleepDarkTrackpad"), autoSleepDarkTrackpad);
        o.insert(QStringLiteral("autoSleepSeconds"), autoSleepSeconds);
        o.insert(QStringLiteral("hapticsEnabled"), hapticsEnabled);
        o.insert(QStringLiteral("useGamemode"), useGamemode);
        o.insert(QStringLiteral("gamepadFaceLayout"), gamepadFaceLayout);
        o.insert(QStringLiteral("autoSnapshotSaves"), autoSnapshotSaves);
        o.insert(QStringLiteral("maxSnapshotsPerGame"), maxSnapshotsPerGame);
        o.insert(QStringLiteral("autoSyncCloudSaves"), autoSyncCloudSaves);
        if (!steamCmWsUrlOverride.trimmed().isEmpty())
            o.insert(QStringLiteral("steamCmWsUrlOverride"), steamCmWsUrlOverride.trimmed());
        o.insert(QStringLiteral("prewarmWineserver"), prewarmWineserver);
        o.insert(QStringLiteral("hideUnlikelyPlayable"), hideUnlikelyPlayable);
        o.insert(QStringLiteral("autoScreenSpecs"), autoScreenSpecs);
        o.insert(QStringLiteral("telemetryShowFrameTimeGraph"), telemetryShowFrameTimeGraph);
        o.insert(QStringLiteral("telemetryShowFps"), telemetryShowFps);
        o.insert(QStringLiteral("telemetryShowCpu"), telemetryShowCpu);
        o.insert(QStringLiteral("telemetryShowGpu"), telemetryShowGpu);
        o.insert(QStringLiteral("telemetryShowMemory"), telemetryShowMemory);
        o.insert(QStringLiteral("globalDefaultLaunch"), globalDefaultLaunch.toJson());
        return o;
    }

    static DuoSteamConfig fromJson(const QJsonObject &o) {
        DuoSteamConfig c;
        if (o.contains(QStringLiteral("themeMode"))) {
            const QString raw = o.value(QStringLiteral("themeMode")).toString(QStringLiteral("midnight")).trimmed().toLower();
            c.themeMode = (raw == QLatin1String("soft_dark") || raw == QLatin1String("softdark"))
                              ? QStringLiteral("soft_dark")
                              : QStringLiteral("midnight");
        }
        if (o.contains(QStringLiteral("runnerScriptPath")))
            c.runnerScriptPath = o.value(QStringLiteral("runnerScriptPath")).toString(QStringLiteral("/usr/local/bin/duosteam-run"));
        c.depotDownloaderCmd = o.value(QStringLiteral("depotDownloaderCmd")).toString();
        if (o.contains(QStringLiteral("steamApiBaseUrl")))
            c.steamApiBaseUrl = o.value(QStringLiteral("steamApiBaseUrl")).toString(c.steamApiBaseUrl);
        if (o.contains(QStringLiteral("steamCdnBaseUrl")))
            c.steamCdnBaseUrl = o.value(QStringLiteral("steamCdnBaseUrl")).toString(c.steamCdnBaseUrl);
        if (o.contains(QStringLiteral("steamCommunityBaseUrl")))
            c.steamCommunityBaseUrl = o.value(QStringLiteral("steamCommunityBaseUrl")).toString(c.steamCommunityBaseUrl);
        if (o.contains(QStringLiteral("steamStoreBaseUrl")))
            c.steamStoreBaseUrl = o.value(QStringLiteral("steamStoreBaseUrl")).toString(c.steamStoreBaseUrl);
        c.libraryInstallRoot = o.value(QStringLiteral("libraryInstallRoot")).toString();
        c.sdLibraryRoot = o.value(QStringLiteral("sdLibraryRoot")).toString();
        c.useSdForNewInstalls = o.value(QStringLiteral("useSdForNewInstalls")).toBool(false);
        c.prefixesRoot = o.value(QStringLiteral("prefixesRoot")).toString();
        // v2 default OFF: never inherit legacy autoSleepDarkTrackpad:true that surprised users every 20s
        c.autoSleepDarkTrackpad = o.contains(QStringLiteral("autoSleepDeckV2"))
                                      ? o.value(QStringLiteral("autoSleepDeckV2")).toBool(false)
                                      : false;
        c.autoSleepSeconds = o.value(QStringLiteral("autoSleepSeconds")).toInt(20);
        c.hapticsEnabled = o.value(QStringLiteral("hapticsEnabled")).toBool(true);
        c.useGamemode = o.value(QStringLiteral("useGamemode")).toBool(true);
        if (o.contains(QStringLiteral("gamepadFaceLayout"))) {
            const QString raw = o.value(QStringLiteral("gamepadFaceLayout")).toString(QStringLiteral("labels")).trimmed().toLower();
            c.gamepadFaceLayout = (raw == QLatin1String("xbox") || raw == QLatin1String("positional"))
                                      ? QStringLiteral("xbox")
                                      : QStringLiteral("labels");
        }
        c.autoSnapshotSaves = o.value(QStringLiteral("autoSnapshotSaves")).toBool(true);
        c.maxSnapshotsPerGame = o.value(QStringLiteral("maxSnapshotsPerGame")).toInt(5);
        c.autoSyncCloudSaves = o.value(QStringLiteral("autoSyncCloudSaves")).toBool(true);
        c.steamCmWsUrlOverride = o.value(QStringLiteral("steamCmWsUrlOverride")).toString().trimmed();
        c.prewarmWineserver = o.value(QStringLiteral("prewarmWineserver")).toBool(true);
        c.hideUnlikelyPlayable = o.value(QStringLiteral("hideUnlikelyPlayable")).toBool(false);
        c.autoScreenSpecs = o.value(QStringLiteral("autoScreenSpecs")).toBool(true);
        c.telemetryShowFrameTimeGraph = o.value(QStringLiteral("telemetryShowFrameTimeGraph")).toBool(true);
        c.telemetryShowFps = o.value(QStringLiteral("telemetryShowFps")).toBool(true);
        c.telemetryShowCpu = o.value(QStringLiteral("telemetryShowCpu")).toBool(true);
        c.telemetryShowGpu = o.value(QStringLiteral("telemetryShowGpu")).toBool(true);
        c.telemetryShowMemory = o.value(QStringLiteral("telemetryShowMemory")).toBool(true);
        if (o.contains(QStringLiteral("globalDefaultLaunch")))
            c.globalDefaultLaunch = GameLaunchConfig::fromJson(o.value(QStringLiteral("globalDefaultLaunch")).toObject());
        return c;
    }
};

// ---------------------------------------------------------------------------
// Bidirectional Steam Cloud Sync State & Models (Stage 2A)
// ---------------------------------------------------------------------------
enum class CloudSyncStatus {
    Idle = 0,
    Synced = 1,
    Syncing = 2,
    PendingUpload = 3,
    Conflict = 4,
    Offline = 5,
    Unsupported = 6,
    Error = 7,
};

inline QString cloudSyncStatusKey(CloudSyncStatus s) {
    switch (s) {
    case CloudSyncStatus::Synced: return QStringLiteral("synced");
    case CloudSyncStatus::Syncing: return QStringLiteral("syncing");
    case CloudSyncStatus::PendingUpload: return QStringLiteral("pending_upload");
    case CloudSyncStatus::Conflict: return QStringLiteral("conflict");
    case CloudSyncStatus::Offline: return QStringLiteral("offline");
    case CloudSyncStatus::Unsupported: return QStringLiteral("unsupported");
    case CloudSyncStatus::Error: return QStringLiteral("error");
    case CloudSyncStatus::Idle: break;
    }
    return QStringLiteral("idle");
}

inline QString cloudSyncStatusLabel(CloudSyncStatus s) {
    switch (s) {
    case CloudSyncStatus::Synced: return QStringLiteral("Cloud Synced");
    case CloudSyncStatus::Syncing: return QStringLiteral("Syncing...");
    case CloudSyncStatus::PendingUpload: return QStringLiteral("Pending Upload");
    case CloudSyncStatus::Conflict: return QStringLiteral("Cloud Conflict");
    case CloudSyncStatus::Offline: return QStringLiteral("Cloud Offline");
    case CloudSyncStatus::Unsupported: return QStringLiteral("Not Supported");
    case CloudSyncStatus::Error: return QStringLiteral("Sync Error");
    case CloudSyncStatus::Idle: break;
    }
    return QStringLiteral("Idle");
}

inline QString cloudSyncStatusColorHex(CloudSyncStatus s) {
    switch (s) {
    case CloudSyncStatus::Synced: return QStringLiteral("#22C55E");
    case CloudSyncStatus::Syncing: return QStringLiteral("#38BDF8");
    case CloudSyncStatus::PendingUpload: return QStringLiteral("#F59E0B");
    case CloudSyncStatus::Conflict: return QStringLiteral("#EF4444");
    case CloudSyncStatus::Offline: return QStringLiteral("#94A3B8");
    case CloudSyncStatus::Unsupported: return QStringLiteral("#64748B");
    case CloudSyncStatus::Error: return QStringLiteral("#F97316");
    case CloudSyncStatus::Idle: break;
    }
    return QStringLiteral("#94A3B8");
}

inline CloudSyncStatus parseCloudSyncStatus(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("synced")) return CloudSyncStatus::Synced;
    if (low == QLatin1String("syncing")) return CloudSyncStatus::Syncing;
    if (low == QLatin1String("pending_upload")) return CloudSyncStatus::PendingUpload;
    if (low == QLatin1String("conflict")) return CloudSyncStatus::Conflict;
    if (low == QLatin1String("offline")) return CloudSyncStatus::Offline;
    if (low == QLatin1String("unsupported")) return CloudSyncStatus::Unsupported;
    if (low == QLatin1String("error")) return CloudSyncStatus::Error;
    return CloudSyncStatus::Idle;
}

struct CloudUfsCacheEntry {
    quint32 appId = 0;
    quint32 changeNumber = 0;
    QString ufsJson;
    qint64 fetchedEpochMs = 0;
    bool valid = false;
};

struct CloudGameState {
    quint32 appId = 0;
    QString steamId64;
    quint64 lastChangeNumber = 0;
    qint64 lastSyncEpochMs = 0;
    CloudSyncStatus status = CloudSyncStatus::Idle;
    QString statusDetail;
    qint64 quotaUsedBytes = 0;
    qint64 quotaMaxBytes = 0;
    int fileCount = 0;
};

struct CloudFileBaseline {
    quint32 appId = 0;
    QString cloudPath;
    QString localPath;
    QString baselineSha1;
    qint64 baselineSize = 0;
    qint64 baselineMtime = 0;
    qint64 lastSyncedEpochMs = 0;
};

struct CloudConflictFileInfo {
    QString cloudPath;
    QString localPath;
    QString localSha1;
    qint64 localSize = 0;
    qint64 localMtime = 0;
    bool localExists = false;
    QString cloudSha1;
    qint64 cloudSize = 0;
    qint64 cloudMtime = 0;
    bool cloudExists = false;
    QString cloudMachineName;
};

struct CloudConflictSummary {
    quint32 appId = 0;
    QString gameId;
    QString gameTitle;
    int localFileCount = 0;
    qint64 localTotalBytes = 0;
    qint64 localLatestMtime = 0;
    int cloudFileCount = 0;
    qint64 cloudTotalBytes = 0;
    qint64 cloudLatestMtime = 0;
    QString cloudMachineName;
    QVector<CloudConflictFileInfo> conflictedFiles;
};

struct CloudSyncResult {
    quint32 appId = 0;
    CloudSyncStatus status = CloudSyncStatus::Idle;
    bool ok = false;
    bool cancelled = false;
    int downloadedCount = 0;
    int uploadedCount = 0;
    int deletedLocalCount = 0;
    int deletedCloudCount = 0;
    int mappedCloudFileCount = 0;
    QString message;
    QString backupSnapshotId;
    QStringList pendingRemoteMachines;
    QVector<QPair<QString, QString>> mappedCloudToLocal;
};

struct RuntimeTelemetry {
    double fps = 0.0;
    double frameTimeMs = 0.0;
    QVector<double> recentFrameTimesMs;
    int cpuA73Mhz = 0;
    int cpuA53Mhz = 0;
    int cpuTempC = 0;
    int gpuMhz = 0;
    int gpuTempC = 0;
    int ramUsedMb = 0;
    int ramTotalMb = 0;
    int zramUsedMb = 0;
    int zramTotalMb = 0;
    double zramRatio = 0.0;
    int gameRssMb = 0;
    double gameCpuPct = 0.0;
    bool liveGameFpsAvailable = false;
};

} // namespace duosteam
