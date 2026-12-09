#pragma once

#include "romm_models.h"

#include <QColor>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace duoretroid {

enum class FrontendThemePreset {
    CocoonDual,     // Default: blurred hero + metadata + save strip on DSI-1, 4x3 cartridge grid on DP-1
    IisuNostalgia,  // 3DS/Wii U glossy framed tiles on DP-1, console diorama on DSI-1, optional SFX
    EsdeCompact,    // High-density alphabetical list on DP-1 + split box-art/synopsis on DSI-1
};

inline FrontendThemePreset parseFrontendTheme(const QString &v) {
    const QString s = v.trimmed().toLower();
    if (s == QLatin1String("iisu") || s == QLatin1String("iisu_nostalgia"))
        return FrontendThemePreset::IisuNostalgia;
    if (s == QLatin1String("esde") || s == QLatin1String("esde_compact"))
        return FrontendThemePreset::EsdeCompact;
    return FrontendThemePreset::CocoonDual;
}

inline QString frontendThemeKey(FrontendThemePreset p) {
    switch (p) {
    case FrontendThemePreset::IisuNostalgia: return QStringLiteral("iisu");
    case FrontendThemePreset::EsdeCompact:   return QStringLiteral("esde");
    default:                                 return QStringLiteral("cocoon");
    }
}

inline QString frontendThemeLabel(FrontendThemePreset p) {
    switch (p) {
    case FrontendThemePreset::IisuNostalgia: return QStringLiteral("iiSU Nostalgia");
    case FrontendThemePreset::EsdeCompact:   return QStringLiteral("ES-DE Compact");
    default:                                 return QStringLiteral("Cocoon Dual");
    }
}

enum class ShaderPreset {
    SharpBilinear,  // Crisp GL_NEAREST / sharp pixels filling height preserving aspect
    IntegerPixel,   // Exact integer multiple scaling for ultra-crisp 8/16-bit pixels
    LcdGrid,        // Subtle retro handheld subpixel LCD grid (GB/GBC/GBA/NDS)
    CrtScanlines,   // Subtle warm CRT scanlines (NES/SNES/Genesis/PS1/Arcade)
};

inline ShaderPreset parseShaderPreset(const QString &v) {
    const QString s = v.trimmed().toLower();
    if (s == QLatin1String("integer")) return ShaderPreset::IntegerPixel;
    if (s == QLatin1String("lcd"))     return ShaderPreset::LcdGrid;
    if (s == QLatin1String("crt"))     return ShaderPreset::CrtScanlines;
    return ShaderPreset::SharpBilinear;
}

inline QString shaderPresetKey(ShaderPreset s) {
    switch (s) {
    case ShaderPreset::IntegerPixel: return QStringLiteral("integer");
    case ShaderPreset::LcdGrid:      return QStringLiteral("lcd");
    case ShaderPreset::CrtScanlines: return QStringLiteral("crt");
    default:                         return QStringLiteral("sharp");
    }
}

inline QString shaderPresetLabel(ShaderPreset s) {
    switch (s) {
    case ShaderPreset::IntegerPixel: return QStringLiteral("Integer");
    case ShaderPreset::LcdGrid:      return QStringLiteral("LCD Grid");
    case ShaderPreset::CrtScanlines: return QStringLiteral("CRT");
    default:                         return QStringLiteral("Sharp");
    }
}

enum class PerformanceMode {
    Auto = 0,      // Activates duo-gamemode on demanding 3D/NDS; runs 2D cores in Eco-60 LITTLE-only mode
    Always = 1,    // Activates duo-gamemode for all systems
    Balanced = 2,  // Never activates duo-gamemode (whisper-quiet balanced clocks)
    EcoLittle = 3, // Strict LITTLE Cortex-A53 cluster (0-3) Eco-60 mode (never wakes A73 or gamemode)
};

inline PerformanceMode parsePerformanceMode(const QString &v) {
    const QString s = v.trimmed().toLower();
    if (s == QLatin1String("always") || s == QLatin1String("on") || s == QLatin1String("performance"))
        return PerformanceMode::Always;
    if (s == QLatin1String("balanced") || s == QLatin1String("off"))
        return PerformanceMode::Balanced;
    if (s == QLatin1String("eco") || s == QLatin1String("eco_little") || s == QLatin1String("ecolittle"))
        return PerformanceMode::EcoLittle;
    return PerformanceMode::Auto;
}

inline QString performanceModeKey(PerformanceMode m) {
    switch (m) {
    case PerformanceMode::Always:    return QStringLiteral("always");
    case PerformanceMode::Balanced:  return QStringLiteral("balanced");
    case PerformanceMode::EcoLittle: return QStringLiteral("eco_little");
    default:                         return QStringLiteral("auto");
    }
}

inline QString performanceModeLabel(PerformanceMode m) {
    switch (m) {
    case PerformanceMode::Always:    return QStringLiteral("Always On");
    case PerformanceMode::Balanced:  return QStringLiteral("Balanced");
    case PerformanceMode::EcoLittle: return QStringLiteral("Eco-60 (LITTLE 0-3)");
    default:                         return QStringLiteral("Auto (3D & Dual-Screen)");
    }
}

inline bool isDemandingSystem(const QString &systemId) {
    const QString s = systemId.trimmed().toLower();
    return s == QLatin1String("nds") || s == QLatin1String("dsi") || s == QLatin1String("3ds") ||
           s == QLatin1String("psp") || s == QLatin1String("n64") || s == QLatin1String("dc") ||
           s == QLatin1String("psx") || s == QLatin1String("gc") || s == QLatin1String("wii") ||
           s == QLatin1String("saturn") || s == QLatin1String("ps2") || s == QLatin1String("vita") ||
           s == QLatin1String("arcade") || s == QLatin1String("ports");
}

inline bool isLightweight2DSystem(const QString &systemId) {
    const QString s = systemId.trimmed().toLower();
    return s == QLatin1String("gb") || s == QLatin1String("gbc") || s == QLatin1String("gba") ||
           s == QLatin1String("snes") || s == QLatin1String("nes") || s == QLatin1String("megadrive") ||
           s == QLatin1String("sms") || s == QLatin1String("gg") || s == QLatin1String("sega32x");
}

inline bool shouldActivateGamemode(PerformanceMode mode, const QString &systemId) {
    switch (mode) {
    case PerformanceMode::Always:    return true;
    case PerformanceMode::Balanced:  return false;
    case PerformanceMode::EcoLittle: return false;
    case PerformanceMode::Auto:
    default:
        return isDemandingSystem(systemId);
    }
}

struct BiosRequirement {
    QString systemId;
    QString fileName;
    QString expectedMd5; // lowercase hex, optional if empty
    bool required = false;
    QString description;
};

struct BiosStatus {
    BiosRequirement req;
    bool found = false;
    bool md5Match = false;
    QString actualMd5;
    QString resolvedPath;
};

struct SystemSpec {
    QString id;                   // nes, snes, gb, gbc, gba, nds, n64, psx, megadrive, psp, dc, arcade, gc, 3ds
    QString shortName;            // SNES, GBA, NDS, PS1...
    QString fullName;             // Super Nintendo Entertainment System
    QString thumbnailRepoName;    // Exact thumbnails.libretro.com repo name
    QString accentHex;            // Dynamic Cocoon/iiSU per-system accent glow
    QString defaultShader;        // sharp | integer | lcd | crt
    QStringList extensions;       // Lowercase without dot
    QStringList preferredCores;   // Libretro core basenames (without _libretro.so) in priority order
    QStringList standaloneBins;   // Optional standalone emulator executables (launched via duo-gamemode)
    bool dualScreen = false;      // True for NDS / 3DS
    bool preferStandalone = false;// True for GC / 3DS / heavy PSP when standalone exists
    bool prefersVulkanHw = false; // True for 3D HW-render cores routed to RetroArch Turnip Vulkan 1.3 + UDP Pod
    bool browseOnly = false;      // True for non-playable SM6125 RomM systems (Wii U / Switch / PS3)
};

struct RomEntry {
    QString id;          // Stable hash of canonical path (or "romm_<id>" if cloud-only)
    QString systemId;
    QString title;       // Clean No-Intro display title
    QString fileName;
    QString filePath;
    QString boxArtPath;
    QString snapPath;
    QString preferredCoreOverride; // Optional per-game core override
    QString shaderOverride;        // Optional per-game shader override
    bool favorite = false;
    qint64 lastPlayedEpochMs = 0;
    qint64 playTimeSeconds = 0;
    qint64 fileSizeBytes = 0;
    // RomM 5.4.1 cloud integration metadata (optional, zero overhead when unused)
    int rommId = 0;
    QString rommSlug;
    bool installedLocally = true;
    bool playableOnDevice = true;
    bool hasMultipleFiles = false;
    QString coverUrlSmall;
    QString coverUrlLarge;
    QString summary;
    QStringList regions;
    QStringList genres;
    QString portSlug;    // Optional recompiled port slug (e.g., "nfsu2")
};

struct PortSettings {
    int renderScalePercent = 100;                          // 25..100 -> NFSU2_RENDER_SCALE (100% locked 30 FPS default)
    int fpsCap = 30;                                       // 30 | 60 -> --cap30 / --cap60 (30 = 29.85 FPS / 0.02 ms SD)
    QString graphicsBackend = QStringLiteral("gles32");    // gles32 | gles20 | vulkan
    QString graphicsQuality = QStringLiteral("balanced");  // performance | balanced | quality
    int drawDistanceMeters = 200;                          // 0 = engine default, 100..400
    QString language = QStringLiteral("English");          // English | Spanish | French | German | Italian
    bool widescreen = true;                                // NFSU2_ASPECT=auto (v1.0 keeps NFSU2_WIDESCREEN=0 for unclipped HUD)
    bool showOnScreenFps = false;                          // NFSU2_SHOW_FPS=1
    bool nintendoFaceLayout = false;                       // Optional B/A <-> A/B face swap
    QString downloadScope = QStringLiteral("all");         // all | gamedata | runtime
};

struct SaveSlotInfo {
    int slot = 0;            // 0..5
    bool exists = false;
    QString statePath;
    QString thumbPath;
    qint64 modifiedEpochMs = 0;
};

struct CoreInfo {
    QString coreName;       // e.g. mgba, nestopia, snes9x, melonds_ds
    QString displayName;
    QString systemIds;      // Display tag e.g. "GBA / GB / GBC"
    QString installedPath;  // Empty if not installed locally
    QString sourceKind;     // user-buildbot | system-apt | missing
    QString buildbotZipName;// e.g. mgba_libretro.so.zip
};

struct RetroidConfig {
    QString frontendTheme = QStringLiteral("cocoon");   // cocoon | iisu | esde
    QString colorTheme = QStringLiteral("softdark");    // softdark | midnight
    QString defaultShader = QStringLiteral("sharp");    // sharp | integer | lcd | crt
    QStringList extraRomRoots;                          // Optional MicroSD / external ROM roots
    bool autoDimBottomInGame = false;
    int autoDimSeconds = 20;
    QString performanceMode = QStringLiteral("auto");   // auto | always | balanced
    bool useDuoGamemode = true;                         // Synchronized with performanceMode != balanced
    bool showFrameTimeGraph = true;                     // Live horizontal ms graph on DP-1
    bool showHardwareMetrics = true;                    // FPS / CPU / GPU / RAM metrics on DP-1
    bool uiHaptics = true;
    bool menuSfx = false;
    bool rewindEnabled = true;
    bool runAhead2D = true; // 1-frame predictive Run-Ahead for fast 2D cores (SNES/GBA/GB/GBC)
    int fastForwardRate = 3; // 2x / 3x / 4x
    int audioVolume = 90;
    // Optional RetroAchievements & ScreenScraper credentials
    bool retroAchievementsEnabled = false;
    QString raUsername;
    QString raToken;
    QString screenScraperUser;
    QString screenScraperPass;
    // Custom URLs (overridable for tests or mirrors)
    QString thumbnailBaseUrl = QStringLiteral("https://thumbnails.libretro.com");
    QString buildbotBaseUrl = QStringLiteral("https://buildbot.libretro.com/nightly/linux/aarch64/latest");
    // Per-system preferred core overrides (systemId -> coreName or "standalone:<bin>")
    QHash<QString, QString> systemCoreOverrides;
    // RomM 5.4.1 non-secret server configuration (API token stored strictly in 0600 romm_auth.json!)
    RommConfig romm;
    // Recompiled native ports per-slug settings (e.g., "nfsu2")
    QHash<QString, PortSettings> portSettings;
};

inline QVector<SystemSpec> defaultSystemSpecs() {
    return {
        {QStringLiteral("ports"), QStringLiteral("Ports"), QStringLiteral("Recompiled Native Ports"),
         QString{}, QStringLiteral("#F97316"), QStringLiteral("sharp"),
         {QStringLiteral("exe")},
         {}, {}, false, true, false, false},

        {QStringLiteral("nes"), QStringLiteral("NES"), QStringLiteral("Nintendo Entertainment System"),
         QStringLiteral("Nintendo - Nintendo Entertainment System"), QStringLiteral("#EF4444"), QStringLiteral("crt"),
         {QStringLiteral("nes"), QStringLiteral("fds"), QStringLiteral("unf"), QStringLiteral("zip")},
         {QStringLiteral("nestopia"), QStringLiteral("fceumm"), QStringLiteral("mesen")},
         {QStringLiteral("retroarch")}, false, false, false},

        {QStringLiteral("snes"), QStringLiteral("SNES"), QStringLiteral("Super Nintendo"),
         QStringLiteral("Nintendo - Super Nintendo Entertainment System"), QStringLiteral("#8B5CF6"), QStringLiteral("crt"),
         {QStringLiteral("sfc"), QStringLiteral("smc"), QStringLiteral("fig"), QStringLiteral("zip")},
         {QStringLiteral("snes9x"), QStringLiteral("bsnes_mercury_performance"), QStringLiteral("bsnes_mercury_balanced"), QStringLiteral("snes9x2010")},
         {QStringLiteral("retroarch")}, false, false, false},

        {QStringLiteral("gb"), QStringLiteral("GB"), QStringLiteral("Game Boy"),
         QStringLiteral("Nintendo - Game Boy"), QStringLiteral("#84CC16"), QStringLiteral("lcd"),
         {QStringLiteral("gb"), QStringLiteral("zip")},
         {QStringLiteral("gambatte"), QStringLiteral("mgba")},
         {QStringLiteral("retroarch")}, false, false, false},

        {QStringLiteral("gbc"), QStringLiteral("GBC"), QStringLiteral("Game Boy Color"),
         QStringLiteral("Nintendo - Game Boy Color"), QStringLiteral("#22C55E"), QStringLiteral("lcd"),
         {QStringLiteral("gbc"), QStringLiteral("zip")},
         {QStringLiteral("gambatte"), QStringLiteral("mgba")},
         {QStringLiteral("retroarch")}, false, false, false},

        {QStringLiteral("gba"), QStringLiteral("GBA"), QStringLiteral("Game Boy Advance"),
         QStringLiteral("Nintendo - Game Boy Advance"), QStringLiteral("#6366F1"), QStringLiteral("lcd"),
         {QStringLiteral("gba"), QStringLiteral("zip")},
         {QStringLiteral("mgba"), QStringLiteral("gpsp")},
         {QStringLiteral("mgba-qt"), QStringLiteral("retroarch")}, false, false, false},

        {QStringLiteral("nds"), QStringLiteral("NDS"), QStringLiteral("Nintendo DS"),
         QStringLiteral("Nintendo - Nintendo DS"), QStringLiteral("#06B6D4"), QStringLiteral("lcd"),
         {QStringLiteral("nds"), QStringLiteral("dsi"), QStringLiteral("zip")},
         {QStringLiteral("melondsds"), QStringLiteral("melonds"), QStringLiteral("desmume")},
         {QStringLiteral("melonds"), QStringLiteral("retroarch")}, true, false, false},

        {QStringLiteral("n64"), QStringLiteral("N64"), QStringLiteral("Nintendo 64"),
         QStringLiteral("Nintendo - Nintendo 64"), QStringLiteral("#10B981"), QStringLiteral("sharp"),
         {QStringLiteral("z64"), QStringLiteral("n64"), QStringLiteral("v64"), QStringLiteral("zip")},
         {QStringLiteral("mupen64plus_next"), QStringLiteral("parallel_n64")},
         {QStringLiteral("mupen64plus"), QStringLiteral("retroarch")}, false, false, true},

        {QStringLiteral("psx"), QStringLiteral("PS1"), QStringLiteral("Sony PlayStation"),
         QStringLiteral("Sony - PlayStation"), QStringLiteral("#3B82F6"), QStringLiteral("crt"),
         {QStringLiteral("chd"), QStringLiteral("cue"), QStringLiteral("bin"), QStringLiteral("pbp"), QStringLiteral("m3u"), QStringLiteral("iso")},
         {QStringLiteral("swanstation"), QStringLiteral("pcsx_rearmed"), QStringLiteral("mednafen_psx")},
         {QStringLiteral("duckstation-qt"), QStringLiteral("retroarch")}, false, false, true},

        {QStringLiteral("ps2"), QStringLiteral("PS2"), QStringLiteral("Sony PlayStation 2"),
         QStringLiteral("Sony - PlayStation 2"), QStringLiteral("#1D4ED8"), QStringLiteral("sharp"),
         {QStringLiteral("chd"), QStringLiteral("iso"), QStringLiteral("cso"), QStringLiteral("gz"), QStringLiteral("bin"), QStringLiteral("elf")},
         {QStringLiteral("play")},
         {QStringLiteral("ps2-duo"), QStringLiteral("armsx2"), QStringLiteral("Play")}, false, true, true},

        {QStringLiteral("psp"), QStringLiteral("PSP"), QStringLiteral("PlayStation Portable"),
         QStringLiteral("Sony - PlayStation Portable"), QStringLiteral("#F43F5E"), QStringLiteral("sharp"),
         {QStringLiteral("iso"), QStringLiteral("cso"), QStringLiteral("chd"), QStringLiteral("pbp")},
         {QStringLiteral("ppsspp")},
         {QStringLiteral("PPSSPPSDL"), QStringLiteral("ppsspp"), QStringLiteral("retroarch")}, false, true, true},

        {QStringLiteral("vita"), QStringLiteral("PS Vita"), QStringLiteral("PlayStation Vita"),
         QStringLiteral("Sony - PlayStation Vita"), QStringLiteral("#0EA5E9"), QStringLiteral("sharp"),
         {QStringLiteral("vpk"), QStringLiteral("zip")},
         {},
         {QStringLiteral("vita3k-duo"), QStringLiteral("Vita3K")}, false, true, true},

        {QStringLiteral("megadrive"), QStringLiteral("Genesis"), QStringLiteral("Sega Genesis / Mega Drive / CD"),
         QStringLiteral("Sega - Mega Drive - Genesis"), QStringLiteral("#0EA5E9"), QStringLiteral("crt"),
         {QStringLiteral("md"), QStringLiteral("gen"), QStringLiteral("smd"), QStringLiteral("bin"), QStringLiteral("chd"), QStringLiteral("cue"), QStringLiteral("zip")},
         {QStringLiteral("genesis_plus_gx"), QStringLiteral("picodrive")},
         {QStringLiteral("retroarch")}, false, false, false},

        {QStringLiteral("sega32x"), QStringLiteral("32X"), QStringLiteral("Sega 32X"),
         QStringLiteral("Sega - 32X"), QStringLiteral("#F59E0B"), QStringLiteral("crt"),
         {QStringLiteral("32x"), QStringLiteral("bin"), QStringLiteral("md"), QStringLiteral("zip")},
         {QStringLiteral("picodrive")},
         {QStringLiteral("retroarch")}, false, false, false},

        {QStringLiteral("sms"), QStringLiteral("SMS"), QStringLiteral("Sega Master System"),
         QStringLiteral("Sega - Master System - Mark III"), QStringLiteral("#2563EB"), QStringLiteral("crt"),
         {QStringLiteral("sms"), QStringLiteral("sg"), QStringLiteral("zip")},
         {QStringLiteral("genesis_plus_gx"), QStringLiteral("picodrive")},
         {QStringLiteral("retroarch")}, false, false, false},

        {QStringLiteral("gg"), QStringLiteral("GG"), QStringLiteral("Sega Game Gear"),
         QStringLiteral("Sega - Game Gear"), QStringLiteral("#14B8A6"), QStringLiteral("lcd"),
         {QStringLiteral("gg"), QStringLiteral("zip")},
         {QStringLiteral("genesis_plus_gx")},
         {QStringLiteral("retroarch")}, false, false, false},

        {QStringLiteral("saturn"), QStringLiteral("Saturn"), QStringLiteral("Sega Saturn"),
         QStringLiteral("Sega - Saturn"), QStringLiteral("#6366F1"), QStringLiteral("sharp"),
         {QStringLiteral("chd"), QStringLiteral("cue"), QStringLiteral("iso"), QStringLiteral("mds"), QStringLiteral("zip")},
         {QStringLiteral("yabasanshiro"), QStringLiteral("yabause"), QStringLiteral("kronos"), QStringLiteral("mednafen_saturn")},
         {QStringLiteral("retroarch")}, false, false, true},

        {QStringLiteral("dc"), QStringLiteral("Dreamcast"), QStringLiteral("Sega Dreamcast"),
         QStringLiteral("Sega - Dreamcast"), QStringLiteral("#F97316"), QStringLiteral("sharp"),
         {QStringLiteral("chd"), QStringLiteral("cdi"), QStringLiteral("gdi"), QStringLiteral("cue")},
         {QStringLiteral("flycast")},
         {QStringLiteral("flycast"), QStringLiteral("retroarch")}, false, false, true},

        {QStringLiteral("arcade"), QStringLiteral("Arcade"), QStringLiteral("Arcade"),
         QStringLiteral("FBNeo - Arcade Games"), QStringLiteral("#F59E0B"), QStringLiteral("crt"),
         {QStringLiteral("zip"), QStringLiteral("7z")},
         {QStringLiteral("fbneo"), QStringLiteral("mame2003_plus")},
         {QStringLiteral("retroarch")}, false, false, false},

        {QStringLiteral("gc"), QStringLiteral("GameCube"), QStringLiteral("Nintendo GameCube"),
         QStringLiteral("Nintendo - GameCube"), QStringLiteral("#A855F7"), QStringLiteral("sharp"),
         {QStringLiteral("rvz"), QStringLiteral("iso"), QStringLiteral("gcm"), QStringLiteral("ciso"), QStringLiteral("gcz"), QStringLiteral("dol"), QStringLiteral("elf")},
         {QStringLiteral("dolphin")},
         {QStringLiteral("dolphin-duo"), QStringLiteral("dolphin-emu-nogui"), QStringLiteral("dolphin-emu")}, false, true, true},

        {QStringLiteral("wii"), QStringLiteral("Wii"), QStringLiteral("Nintendo Wii"),
         QStringLiteral("Nintendo - Wii"), QStringLiteral("#38BDF8"), QStringLiteral("sharp"),
         {QStringLiteral("rvz"), QStringLiteral("wbfs"), QStringLiteral("iso"), QStringLiteral("wad"), QStringLiteral("gcz"), QStringLiteral("ciso"), QStringLiteral("dol"), QStringLiteral("elf")},
         {QStringLiteral("dolphin")},
         {QStringLiteral("dolphin-duo"), QStringLiteral("dolphin-emu-nogui"), QStringLiteral("dolphin-emu")}, false, true, true},

        {QStringLiteral("3ds"), QStringLiteral("3DS"), QStringLiteral("Nintendo 3DS"),
         QStringLiteral("Nintendo - Nintendo 3DS"), QStringLiteral("#EC4899"), QStringLiteral("sharp"),
         {QStringLiteral("3ds"), QStringLiteral("cci"), QStringLiteral("cxi"), QStringLiteral("cia"), QStringLiteral("3dsx")},
         {QStringLiteral("citra")},
         {QStringLiteral("azahar"), QStringLiteral("citra-qt"), QStringLiteral("citra")}, true, true, true, false},

        // Browse / Download-Only RomM platforms on SM6125 (clearly marked non-playable on device)
        {QStringLiteral("wiiu"), QStringLiteral("Wii U"), QStringLiteral("Nintendo Wii U"),
         QStringLiteral("Nintendo - Wii U"), QStringLiteral("#0284C7"), QStringLiteral("sharp"),
         {QStringLiteral("wua"), QStringLiteral("wux"), QStringLiteral("wud"), QStringLiteral("rpx")},
         {}, {}, false, false, false, true},

        {QStringLiteral("switch"), QStringLiteral("Switch"), QStringLiteral("Nintendo Switch"),
         QStringLiteral("Nintendo - Nintendo Switch"), QStringLiteral("#EF4444"), QStringLiteral("sharp"),
         {QStringLiteral("nsp"), QStringLiteral("xci"), QStringLiteral("nsz"), QStringLiteral("xcz")},
         {}, {}, false, false, false, true},

        {QStringLiteral("ps3"), QStringLiteral("PS3"), QStringLiteral("Sony PlayStation 3"),
         QStringLiteral("Sony - PlayStation 3"), QStringLiteral("#3B82F6"), QStringLiteral("sharp"),
         {QStringLiteral("iso"), QStringLiteral("pkg"), QStringLiteral("bin")},
         {}, {}, false, false, false, true},
    };
}

inline QVector<BiosRequirement> defaultBiosRequirements() {
    return {
        {QStringLiteral("gb"), QStringLiteral("gb_bios.bin"), QStringLiteral("32fbbd84168d3482956eb3c5051637f5"), false, QStringLiteral("Game Boy Boot ROM")},
        {QStringLiteral("gbc"), QStringLiteral("gbc_bios.bin"), QStringLiteral("dbfce9db9deaa2567f6a84fde55f9680"), false, QStringLiteral("Game Boy Color Boot ROM")},
        {QStringLiteral("gba"), QStringLiteral("gba_bios.bin"), QStringLiteral("a860e8c0b6d573d191e4ec7db1b1e4f6"), false, QStringLiteral("GBA BIOS")},
        {QStringLiteral("nds"), QStringLiteral("bios7.bin"), QStringLiteral("df692a80a5b1bc90728bc3dfc76cd948"), false, QStringLiteral("NDS ARM7 BIOS")},
        {QStringLiteral("nds"), QStringLiteral("bios9.bin"), QStringLiteral("a392174eb3e572fed6447e956bde4b25"), false, QStringLiteral("NDS ARM9 BIOS")},
        {QStringLiteral("nds"), QStringLiteral("firmware.bin"), QString{}, false, QStringLiteral("NDS Firmware")},
        {QStringLiteral("nds"), QStringLiteral("dsi_bios7.bin"), QString{}, false, QStringLiteral("DSi ARM7 BIOS")},
        {QStringLiteral("nds"), QStringLiteral("dsi_bios9.bin"), QString{}, false, QStringLiteral("DSi ARM9 BIOS")},
        {QStringLiteral("nds"), QStringLiteral("dsi_firmware.bin"), QString{}, false, QStringLiteral("DSi Firmware")},
        {QStringLiteral("nds"), QStringLiteral("dsi_nand.bin"), QString{}, false, QStringLiteral("DSi NAND")},
        {QStringLiteral("psx"), QStringLiteral("scph5501.bin"), QStringLiteral("490f666e1afb15b7362b406ed1cea246"), true, QStringLiteral("PS1 USA BIOS")},
        {QStringLiteral("psx"), QStringLiteral("scph5500.bin"), QStringLiteral("8dd7d5296a650fac7319bce665a6a53c"), false, QStringLiteral("PS1 JPN BIOS")},
        {QStringLiteral("psx"), QStringLiteral("scph5502.bin"), QStringLiteral("32736f17079d0b2b7024407c39bd3050"), false, QStringLiteral("PS1 EUR BIOS")},
        {QStringLiteral("ps2"), QStringLiteral("scph39001.bin"), QStringLiteral("d5ce2c7d119f563ce04bc04dbc3a323e"), false, QStringLiteral("PS2 USA BIOS (ARMSX2; Play! HLE works without BIOS)")},
        {QStringLiteral("saturn"), QStringLiteral("saturn_bios.bin"), QStringLiteral("85ec9ca47d8f6807718151cbcca8b964"), false, QStringLiteral("Sega Saturn BIOS (YabaSanshiro/Kronos; Yabause HLE optional)")},
        {QStringLiteral("dc"), QStringLiteral("dc_boot.bin"), QStringLiteral("e10c53c2f8b90bab96ead2d368858623"), false, QStringLiteral("Dreamcast Boot BIOS")},
        {QStringLiteral("dc"), QStringLiteral("dc_flash.bin"), QStringLiteral("0a93f7940c455905bea6e392dfde92a4"), false, QStringLiteral("Dreamcast Flash")},
        {QStringLiteral("megadrive"), QStringLiteral("bios_CD_U.bin"), QStringLiteral("2efd74e3232ff260e371b99f84024f7f"), false, QStringLiteral("Sega CD USA BIOS")},
        {QStringLiteral("megadrive"), QStringLiteral("bios_CD_E.bin"), QStringLiteral("e66fa1dc5820d254611fdcdba0662372"), false, QStringLiteral("Mega-CD EUR BIOS")},
        {QStringLiteral("megadrive"), QStringLiteral("bios_CD_J.bin"), QStringLiteral("278a9397d192149e84e820ac621a8edd"), false, QStringLiteral("Mega-CD JPN BIOS")},
    };
}

} // namespace duoretroid
