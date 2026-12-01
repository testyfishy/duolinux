#pragma once

#include <QJsonArray>
#include <QJsonObject>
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
};

enum class CompatTier {
    Verified = 0,
    Playable = 1,
    Experimental = 2,
    LocalExe = 3,
};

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
    case CpuBackend::Box64Tuned: return QStringLiteral("Box64 Tuned (SM6125)");
    case CpuBackend::Box64Safe: return QStringLiteral("Box64 Safe");
    case CpuBackend::FexEmu: return QStringLiteral("FEX-Emu (Hangover)");
    }
    return QStringLiteral("Box64 Tuned (SM6125)");
}

inline CpuBackend parseCpuBackend(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("box64-safe") || low == QLatin1String("safe"))
        return CpuBackend::Box64Safe;
    if (low == QLatin1String("fex") || low == QLatin1String("fex-emu") || low == QLatin1String("hangover-fex"))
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
    return QStringLiteral("dxvk-sarek");
}

inline QString graphicsBackendLabel(GraphicsBackend g) {
    switch (g) {
    case GraphicsBackend::DxvkSarek: return QStringLiteral("DXVK-Sarek 1.14 (Turnip)");
    case GraphicsBackend::DxvkMainline: return QStringLiteral("DXVK 2.7.1 ARM64EC");
    case GraphicsBackend::WineD3dGl: return QStringLiteral("WineD3D (Freedreno GL)");
    case GraphicsBackend::Native: return QStringLiteral("Native GL/VK");
    }
    return QStringLiteral("DXVK-Sarek 1.14 (Turnip)");
}

inline GraphicsBackend parseGraphicsBackend(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("dxvk") || low == QLatin1String("dxvk-gpl"))
        return GraphicsBackend::DxvkMainline;
    if (low == QLatin1String("wined3d-gl") || low == QLatin1String("wined3d") || low == QLatin1String("gl"))
        return GraphicsBackend::WineD3dGl;
    if (low == QLatin1String("native"))
        return GraphicsBackend::Native;
    return GraphicsBackend::DxvkSarek;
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
    case ResolutionPreset::Res675p: return QStringLiteral("675p (1200×675 Native)");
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
    case FpsCap::Fps40: return QStringLiteral("40 FPS");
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
    return (m == SteamMode::RealSteam) ? QStringLiteral("real") : QStringLiteral("shim");
}

inline QString steamModeLabel(SteamMode m) {
    return (m == SteamMode::RealSteam) ? QStringLiteral("Real Steam Fallback") : QStringLiteral("Low-RAM Steam Shim");
}

inline SteamMode parseSteamMode(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low.contains(QLatin1String("real")))
        return SteamMode::RealSteam;
    return SteamMode::LowRamShim;
}

inline QString compatTierKey(CompatTier t) {
    switch (t) {
    case CompatTier::Verified: return QStringLiteral("verified");
    case CompatTier::Playable: return QStringLiteral("playable");
    case CompatTier::Experimental: return QStringLiteral("experimental");
    case CompatTier::LocalExe: return QStringLiteral("local");
    }
    return QStringLiteral("playable");
}

inline QString compatTierLabel(CompatTier t) {
    switch (t) {
    case CompatTier::Verified: return QStringLiteral("SM6125 Verified");
    case CompatTier::Playable: return QStringLiteral("SM6125 Playable");
    case CompatTier::Experimental: return QStringLiteral("Experimental");
    case CompatTier::LocalExe: return QStringLiteral("Local Windows EXE");
    }
    return QStringLiteral("SM6125 Playable");
}

inline QString compatTierColorHex(CompatTier t) {
    switch (t) {
    case CompatTier::Verified: return QStringLiteral("#22C55E");
    case CompatTier::Playable: return QStringLiteral("#38BDF8");
    case CompatTier::Experimental: return QStringLiteral("#F59E0B");
    case CompatTier::LocalExe: return QStringLiteral("#A855F7");
    }
    return QStringLiteral("#38BDF8");
}

inline CompatTier parseCompatTier(const QString &s) {
    const QString low = s.trimmed().toLower();
    if (low == QLatin1String("verified")) return CompatTier::Verified;
    if (low == QLatin1String("experimental")) return CompatTier::Experimental;
    if (low == QLatin1String("local")) return CompatTier::LocalExe;
    return CompatTier::Playable;
}

struct GameLaunchConfig {
    CpuBackend cpuBackend = CpuBackend::Box64Tuned;
    GraphicsBackend graphicsBackend = GraphicsBackend::DxvkSarek;
    ResolutionPreset resolution = ResolutionPreset::Res540p;
    FpsCap fpsCap = FpsCap::Fps30;
    SteamMode steamMode = SteamMode::LowRamShim;
    bool pinA73BigCores = true;
    bool shaderDynarecCache = true;
    QString customLaunchArgs;
    QString customEnvVars;
    QString prefixDir;

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("cpuBackend"), cpuBackendKey(cpuBackend));
        o.insert(QStringLiteral("graphicsBackend"), graphicsBackendKey(graphicsBackend));
        o.insert(QStringLiteral("resolution"), resolutionKey(resolution));
        o.insert(QStringLiteral("fpsCap"), fpsCapValue(fpsCap));
        o.insert(QStringLiteral("steamMode"), steamModeKey(steamMode));
        o.insert(QStringLiteral("pinA73BigCores"), pinA73BigCores);
        o.insert(QStringLiteral("shaderDynarecCache"), shaderDynarecCache);
        o.insert(QStringLiteral("customLaunchArgs"), customLaunchArgs);
        o.insert(QStringLiteral("customEnvVars"), customEnvVars);
        o.insert(QStringLiteral("prefixDir"), prefixDir);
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
        if (o.contains(QStringLiteral("fpsCap")))
            c.fpsCap = parseFpsCap(o.value(QStringLiteral("fpsCap")).toInt(30));
        if (o.contains(QStringLiteral("steamMode")))
            c.steamMode = parseSteamMode(o.value(QStringLiteral("steamMode")).toString());
        c.pinA73BigCores = o.value(QStringLiteral("pinA73BigCores")).toBool(true);
        c.shaderDynarecCache = o.value(QStringLiteral("shaderDynarecCache")).toBool(true);
        c.customLaunchArgs = o.value(QStringLiteral("customLaunchArgs")).toString();
        c.customEnvVars = o.value(QStringLiteral("customEnvVars")).toString();
        c.prefixDir = o.value(QStringLiteral("prefixDir")).toString();
        return c;
    }

    QString summaryString() const {
        return QStringLiteral("%1 · %2 · %3 · %4%5")
            .arg(cpuBackendLabel(cpuBackend),
                 graphicsBackendLabel(graphicsBackend),
                 resolutionKey(resolution),
                 fpsCapLabel(fpsCap),
                 pinA73BigCores ? QStringLiteral(" · A73") : QString());
    }
};

struct SteamGameEntry {
    QString id;
    quint32 appId = 0;
    QString title;
    QString installDir;
    QString exePath;
    bool installed = false;
    bool favorite = false;
    bool isLocalExe = false;
    qint64 playtimeMinutes = 0;
    qint64 lastPlayedEpoch = 0;
    qint64 installSizeBytes = 0;
    CompatTier compatTier = CompatTier::Playable;
    QString compatNotes;
    QString boxArtUrl;
    QString heroArtUrl;
    QString boxArtPath;
    QString heroArtPath;
    GameLaunchConfig launchCfg;

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("id"), id);
        o.insert(QStringLiteral("appId"), static_cast<qint64>(appId));
        o.insert(QStringLiteral("title"), title);
        o.insert(QStringLiteral("installDir"), installDir);
        o.insert(QStringLiteral("exePath"), exePath);
        o.insert(QStringLiteral("installed"), installed);
        o.insert(QStringLiteral("favorite"), favorite);
        o.insert(QStringLiteral("isLocalExe"), isLocalExe);
        o.insert(QStringLiteral("playtimeMinutes"), playtimeMinutes);
        o.insert(QStringLiteral("lastPlayedEpoch"), lastPlayedEpoch);
        o.insert(QStringLiteral("installSizeBytes"), installSizeBytes);
        o.insert(QStringLiteral("compatTier"), compatTierKey(compatTier));
        o.insert(QStringLiteral("compatNotes"), compatNotes);
        o.insert(QStringLiteral("boxArtUrl"), boxArtUrl);
        o.insert(QStringLiteral("heroArtUrl"), heroArtUrl);
        o.insert(QStringLiteral("boxArtPath"), boxArtPath);
        o.insert(QStringLiteral("heroArtPath"), heroArtPath);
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
        g.installed = o.value(QStringLiteral("installed")).toBool(false);
        g.favorite = o.value(QStringLiteral("favorite")).toBool(false);
        g.isLocalExe = o.value(QStringLiteral("isLocalExe")).toBool(false);
        g.playtimeMinutes = o.value(QStringLiteral("playtimeMinutes")).toVariant().toLongLong();
        g.lastPlayedEpoch = o.value(QStringLiteral("lastPlayedEpoch")).toVariant().toLongLong();
        g.installSizeBytes = o.value(QStringLiteral("installSizeBytes")).toVariant().toLongLong();
        g.compatTier = parseCompatTier(o.value(QStringLiteral("compatTier")).toString());
        g.compatNotes = o.value(QStringLiteral("compatNotes")).toString();
        g.boxArtUrl = o.value(QStringLiteral("boxArtUrl")).toString();
        g.heroArtUrl = o.value(QStringLiteral("heroArtUrl")).toString();
        g.boxArtPath = o.value(QStringLiteral("boxArtPath")).toString();
        g.heroArtPath = o.value(QStringLiteral("heroArtPath")).toString();
        g.launchCfg = GameLaunchConfig::fromJson(o.value(QStringLiteral("launchCfg")).toObject());
        return g;
    }
};

struct SteamAccountState {
    QString username;
    QString steamId64;
    QString personaName;
    QString webApiKey;
    bool authenticated = false;
    QString authMethod;
    qint64 lastSyncEpoch = 0;

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("username"), username);
        o.insert(QStringLiteral("steamId64"), steamId64);
        o.insert(QStringLiteral("personaName"), personaName);
        o.insert(QStringLiteral("webApiKey"), webApiKey);
        o.insert(QStringLiteral("authenticated"), authenticated);
        o.insert(QStringLiteral("authMethod"), authMethod);
        o.insert(QStringLiteral("lastSyncEpoch"), lastSyncEpoch);
        return o;
    }

    static SteamAccountState fromJson(const QJsonObject &o) {
        SteamAccountState a;
        a.username = o.value(QStringLiteral("username")).toString();
        a.steamId64 = o.value(QStringLiteral("steamId64")).toString();
        a.personaName = o.value(QStringLiteral("personaName")).toString();
        a.webApiKey = o.value(QStringLiteral("webApiKey")).toString();
        a.authenticated = o.value(QStringLiteral("authenticated")).toBool(false);
        a.authMethod = o.value(QStringLiteral("authMethod")).toString();
        a.lastSyncEpoch = o.value(QStringLiteral("lastSyncEpoch")).toVariant().toLongLong();
        return a;
    }
};

struct DepotDownloadItem {
    QString jobId;
    quint32 appId = 0;
    QString title;
    QString targetDir;
    QString status = QStringLiteral("queued"); // queued, downloading, paused, completed, failed, cancelled
    double progressPct = 0.0;
    double speedMBps = 0.0;
    qint64 downloadedBytes = 0;
    qint64 totalBytes = 0;
    QString errorMsg;
};

struct DuoSteamConfig {
    QString themeMode = QStringLiteral("amoled");
    QString runnerScriptPath = QStringLiteral("/usr/local/bin/duosteam-run");
    QString depotDownloaderCmd;
    QString steamApiBaseUrl = QStringLiteral("https://api.steampowered.com");
    QString steamCdnBaseUrl = QStringLiteral("https://shared.fastly.steamstatic.com/store_item_assets/steam/apps");
    QString steamCommunityBaseUrl = QStringLiteral("https://steamcommunity.com");
    QString libraryInstallRoot;
    QString prefixesRoot;
    bool autoSleepDarkTrackpad = true;
    int autoSleepSeconds = 20;
    bool hapticsEnabled = true;
    bool useGamemode = true;
    GameLaunchConfig globalDefaultLaunch;

    QJsonObject toJson() const {
        QJsonObject o;
        o.insert(QStringLiteral("themeMode"), themeMode);
        o.insert(QStringLiteral("runnerScriptPath"), runnerScriptPath);
        o.insert(QStringLiteral("depotDownloaderCmd"), depotDownloaderCmd);
        o.insert(QStringLiteral("steamApiBaseUrl"), steamApiBaseUrl);
        o.insert(QStringLiteral("steamCdnBaseUrl"), steamCdnBaseUrl);
        o.insert(QStringLiteral("steamCommunityBaseUrl"), steamCommunityBaseUrl);
        o.insert(QStringLiteral("libraryInstallRoot"), libraryInstallRoot);
        o.insert(QStringLiteral("prefixesRoot"), prefixesRoot);
        o.insert(QStringLiteral("autoSleepDarkTrackpad"), autoSleepDarkTrackpad);
        o.insert(QStringLiteral("autoSleepSeconds"), autoSleepSeconds);
        o.insert(QStringLiteral("hapticsEnabled"), hapticsEnabled);
        o.insert(QStringLiteral("useGamemode"), useGamemode);
        o.insert(QStringLiteral("globalDefaultLaunch"), globalDefaultLaunch.toJson());
        return o;
    }

    static DuoSteamConfig fromJson(const QJsonObject &o) {
        DuoSteamConfig c;
        if (o.contains(QStringLiteral("themeMode")))
            c.themeMode = o.value(QStringLiteral("themeMode")).toString(QStringLiteral("amoled"));
        if (o.contains(QStringLiteral("runnerScriptPath")))
            c.runnerScriptPath = o.value(QStringLiteral("runnerScriptPath")).toString(QStringLiteral("/usr/local/bin/duosteam-run"));
        c.depotDownloaderCmd = o.value(QStringLiteral("depotDownloaderCmd")).toString();
        if (o.contains(QStringLiteral("steamApiBaseUrl")))
            c.steamApiBaseUrl = o.value(QStringLiteral("steamApiBaseUrl")).toString(c.steamApiBaseUrl);
        if (o.contains(QStringLiteral("steamCdnBaseUrl")))
            c.steamCdnBaseUrl = o.value(QStringLiteral("steamCdnBaseUrl")).toString(c.steamCdnBaseUrl);
        if (o.contains(QStringLiteral("steamCommunityBaseUrl")))
            c.steamCommunityBaseUrl = o.value(QStringLiteral("steamCommunityBaseUrl")).toString(c.steamCommunityBaseUrl);
        c.libraryInstallRoot = o.value(QStringLiteral("libraryInstallRoot")).toString();
        c.prefixesRoot = o.value(QStringLiteral("prefixesRoot")).toString();
        c.autoSleepDarkTrackpad = o.value(QStringLiteral("autoSleepDarkTrackpad")).toBool(true);
        c.autoSleepSeconds = o.value(QStringLiteral("autoSleepSeconds")).toInt(20);
        c.hapticsEnabled = o.value(QStringLiteral("hapticsEnabled")).toBool(true);
        c.useGamemode = o.value(QStringLiteral("useGamemode")).toBool(true);
        if (o.contains(QStringLiteral("globalDefaultLaunch")))
            c.globalDefaultLaunch = GameLaunchConfig::fromJson(o.value(QStringLiteral("globalDefaultLaunch")).toObject());
        return c;
    }
};

struct RuntimeTelemetry {
    double fps = 0.0;
    double frameTimeMs = 0.0;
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
    bool liveGameFpsAvailable = false;
};

} // namespace duosteam
