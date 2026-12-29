#include "duosteam_app.h"
#include "duo_gamepad.h"
#include "duo_haptics.h"
#include "duo_icon.h"
#include "duo_paths.h"
#include "duo_stage_gestures.h"
#include "duo_ui.h"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QListView>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPlainTextEdit>
#include <QProcessEnvironment>
#include <QProgressBar>
#include <QPushButton>
#include <QRadialGradient>
#include <QResizeEvent>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#if defined(__linux__)
#include <csignal>
#include <sys/prctl.h>
#include <unistd.h>
#endif

namespace duosteam {

namespace {

constexpr const char *kAccentHex = "#66C0F4";
constexpr const char *kPrimaryBgHex = "#1B4F72";
constexpr const char *kPrimaryHoverHex = "#2471A3";
constexpr int kMaxLogRingBytes = 65536;

QString formatPlaytime(qint64 minutes) {
    if (minutes <= 0)
        return QStringLiteral("Unplayed");
    if (minutes < 60)
        return QStringLiteral("%1m").arg(minutes);
    return QStringLiteral("%1.%2h").arg(minutes / 60).arg((minutes % 60) / 6);
}

QString formatPlaytimePlain(qint64 minutes) {
    if (minutes <= 0)
        return QStringLiteral("Never played");
    if (minutes < 60)
        return QStringLiteral("%1 min played").arg(minutes);
    return QStringLiteral("%1.%2 hrs played").arg(minutes / 60).arg((minutes % 60) / 6);
}

QString readActivePowerPresetName() {
    static const QStringList kProfilePaths = {
        QStringLiteral("/run/duo-gamemode/active-profile"),
        QStringLiteral("/run/duo-gamemode/profile-override"),
        QStringLiteral("/etc/duo/fan-profile"),
    };
    for (const QString &path : kProfilePaths) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QString val = QString::fromUtf8(f.read(64)).trimmed().toLower();
        if (val.isEmpty())
            continue;
        if (val == QLatin1String("quiet") || val == QLatin1String("eco") ||
            val == QLatin1String("power-saver") || val == QLatin1String("powersave")) {
            return QStringLiteral("Eco");
        }
        if (val == QLatin1String("performance") || val == QLatin1String("max"))
            return QStringLiteral("Max");
        return QStringLiteral("Balanced");
    }
    return QStringLiteral("Balanced");
}

QString formatPerformancePresetPrimary(const GameLaunchConfig &cfg) {
    const QString preset = readActivePowerPresetName();
    if (cfg.fpsCap == FpsCap::FpsOff) {
        return (preset == QLatin1String("Eco"))
                   ? QStringLiteral("Eco · Quiet")
                   : QStringLiteral("%1 · Uncapped").arg(preset);
    }
    return QStringLiteral("%1 · %2").arg(preset, fpsCapLabel(cfg.fpsCap));
}

QString formatPerformanceDisplaySecondary(const GameLaunchConfig &cfg) {
    QString res;
    switch (cfg.resolution) {
    case ResolutionPreset::Res675p: res = QStringLiteral("675p Native"); break;
    case ResolutionPreset::Res720p: res = QStringLiteral("720p"); break;
    case ResolutionPreset::Res576p: res = QStringLiteral("576p"); break;
    case ResolutionPreset::Res540p: res = QStringLiteral("540p"); break;
    }
    const QString win = (cfg.windowMode == WindowMode::Windowed)
                            ? QStringLiteral("Windowed")
                            : QStringLiteral("Fullscreen");
    return QStringLiteral("%1 · %2").arg(res, win);
}

bool containsTechnicalJargon(const QString &text) {
    if (text.isEmpty())
        return false;
    const QString low = text.toLower();
    static const QStringList kJargonTokens = {
        QStringLiteral("fex"), QStringLiteral("arm64"), QStringLiteral("wow64"),
        QStringLiteral("dxvk"), QStringLiteral("turnip"), QStringLiteral("freedreno"),
        QStringLiteral("tu_debug"), QStringLiteral("evmd"), QStringLiteral("tso"),
        QStringLiteral("qseed3"), QStringLiteral("xb24"), QStringLiteral("ntsync"),
        QStringLiteral("wine"), QStringLiteral("wined3d"), QStringLiteral("tier 1"),
        QStringLiteral("tier 2"), QStringLiteral("openjdk"), QStringLiteral("zgc"),
        QStringLiteral("lwjgl"), QStringLiteral("libgdx"), QStringLiteral("godot"),
        QStringLiteral("nw.js"), QStringLiteral("nwjs"), QStringLiteral("chromium"),
        QStringLiteral("ozone"), QStringLiteral("angle"), QStringLiteral("vblank"),
        QStringLiteral("glthread"), QStringLiteral("pwm"), QStringLiteral("choros"),
        QStringLiteral("cef"), QStringLiteral("pm qos"), QStringLiteral("sm6125"),
        QStringLiteral("adreno"), QStringLiteral("rdtsc"), QStringLiteral("boehm"),
        QStringLiteral("uclamp"), QStringLiteral("pipewire"), QStringLiteral("wayland"),
        QStringLiteral("wp_viewporter"), QStringLiteral("ubwc"), QStringLiteral("d3d11"),
        QStringLiteral("d3d9"), QStringLiteral("d3d12"), QStringLiteral("vkd3d"),
        QStringLiteral("win64"), QStringLiteral("win32"), QStringLiteral("mesa"),
        QStringLiteral("/opt/"), QStringLiteral("/usr/"), QStringLiteral("p99"),
        QStringLiteral("p50"), QStringLiteral("gib"), QStringLiteral("mib"),
        QStringLiteral("0001-"), QStringLiteral("libduo_"), QStringLiteral("duo_unity_opt"),
        QStringLiteral("steam shim"), QStringLiteral("goldberg"), QStringLiteral("steamless"),
    };
    for (const QString &tok : kJargonTokens) {
        if (low.contains(tok))
            return true;
    }
    return false;
}

QString formatPlayerStageNote(const SteamGameEntry &game) {
    if (!game.hardwareTest.isTested())
        return {};

    // Preserve a user's own short plain-English note; always summarize verbose/technical ledger notes.
    const QString rawNote = game.hardwareTest.notes.trimmed();
    if (game.hardwareTest.source != QLatin1String("bundled") &&
        !rawNote.isEmpty() && rawNote.size() <= 140 && !containsTechnicalJargon(rawNote)) {
        return rawNote;
    }

    const int roundedFps = static_cast<int>(std::lround(game.hardwareTest.avgFps));
    switch (game.hardwareTest.status) {
    case CompatTestStatus::Verified:
        if (roundedFps >= 55)
            return QStringLiteral("Runs smoothly at 60 FPS on Duo Lite.");
        if (roundedFps >= 25)
            return QStringLiteral("Verified on Duo Lite — runs smoothly around %1 FPS.").arg(roundedFps);
        return QStringLiteral("Verified to run smoothly on Duo Lite.");
    case CompatTestStatus::Playable:
        if (roundedFps >= 45)
            return QStringLiteral("Playable on Duo Lite — runs well around %1 FPS in Balanced mode.").arg(roundedFps);
        if (roundedFps >= 25)
            return QStringLiteral("Playable on Duo Lite — tested around %1 FPS. Adjust settings in Config if needed.").arg(roundedFps);
        return QStringLiteral("Playable on Duo Lite. Adjust resolution or FPS cap in Config if needed.");
    case CompatTestStatus::Issues:
        return QStringLiteral("Runs on Duo Lite with minor issues — tweak settings in Config if needed.");
    case CompatTestStatus::Unsupported:
        return QStringLiteral("Not currently supported on Duo Lite.");
    case CompatTestStatus::Untested:
    case CompatTestStatus::UnlikelyPlayable:
        break;
    }
    return {};
}

QString formatSizeBytes(qint64 bytes) {
    if (bytes <= 0)
        return QStringLiteral("--");
    if (bytes >= 1024LL * 1024LL * 1024LL)
        return QStringLiteral("%1 GB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    if (bytes >= 1024LL * 1024LL)
        return QStringLiteral("%1 MB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 KB").arg(std::max<qint64>(1, bytes / 1024));
}

QString formatRelativeTime(qint64 epochMs) {
    if (epochMs <= 0)
        return {};
    const qint64 diffSec = std::max<qint64>(0, (QDateTime::currentMSecsSinceEpoch() - epochMs) / 1000LL);
    if (diffSec < 60)
        return QStringLiteral("just now");
    if (diffSec < 3600)
        return QStringLiteral("%1m ago").arg(diffSec / 60);
    if (diffSec < 86400)
        return QStringLiteral("%1h ago").arg(diffSec / 3600);
    return QStringLiteral("%1d ago").arg(diffSec / 86400);
}

QString formatUnixTimestamp(qint64 epochSecs) {
    if (epochSecs <= 0)
        return QStringLiteral("Unknown time");
    return QDateTime::fromSecsSinceEpoch(epochSecs).toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

void applyCloudTileState(QLabel *valLbl,
                         QLabel *subLbl,
                         quint32 appId,
                         bool installed,
                         bool online,
                         bool autoSync,
                         const CloudGameState *state) {
    if (!valLbl)
        return;

    QString primary;
    QString detail;
    QString fg = QStringLiteral("#CBD5E1");

    if (appId == 0) {
        primary = QStringLiteral("Local Only");
        detail = QStringLiteral("Saved on this device");
        fg = QStringLiteral("#94A3B8");
    } else if (!state || (state->status == CloudSyncStatus::Idle && state->lastSyncEpochMs <= 0)) {
        if (!online) {
            primary = QStringLiteral("Offline Mode");
            detail = QStringLiteral("Syncs when back online");
            fg = QStringLiteral("#CBD5E1");
        } else if (installed) {
            primary = autoSync ? QStringLiteral("Cloud Ready") : QStringLiteral("Manual Sync");
            detail = autoSync ? QStringLiteral("Auto-syncs on launch") : QStringLiteral("Sync in Config tab");
            fg = QStringLiteral("#7DD3FC");
        } else {
            primary = QStringLiteral("Steam Cloud");
            detail = QStringLiteral("Syncs after install");
            fg = QStringLiteral("#CBD5E1");
        }
    } else {
        switch (state->status) {
        case CloudSyncStatus::Synced: {
            primary = QStringLiteral("Cloud Synced");
            const QString rel = formatRelativeTime(state->lastSyncEpochMs);
            detail = rel.isEmpty() ? QStringLiteral("Saves up to date")
                                   : QStringLiteral("Updated %1").arg(rel);
            fg = QStringLiteral("#86EFAC");
            break;
        }
        case CloudSyncStatus::Syncing:
            primary = QStringLiteral("Syncing...");
            detail = QStringLiteral("Updating Steam Cloud");
            fg = QStringLiteral("#7DD3FC");
            break;
        case CloudSyncStatus::PendingUpload:
            primary = QStringLiteral("Pending Upload");
            detail = QStringLiteral("Uploads when online");
            fg = QStringLiteral("#FCD34D");
            break;
        case CloudSyncStatus::Conflict:
            primary = QStringLiteral("Sync Conflict");
            detail = QStringLiteral("Choose save before play");
            fg = QStringLiteral("#FCA5A5");
            break;
        case CloudSyncStatus::Offline:
            primary = QStringLiteral("Offline Mode");
            detail = QStringLiteral("Saves stored locally");
            fg = QStringLiteral("#CBD5E1");
            break;
        case CloudSyncStatus::Error: {
            const bool authErr = state->statusDetail.contains(QLatin1String("EResult=15")) ||
                                 state->statusDetail.contains(QLatin1String("EResult=5")) ||
                                 state->statusDetail.contains(QLatin1String("EResult=27")) ||
                                 state->statusDetail.contains(QLatin1String("authentication rejected"), Qt::CaseInsensitive);
            primary = authErr ? QStringLiteral("Sign In Required") : QStringLiteral("Sync Error");
            detail = authErr ? QStringLiteral("Re-scan Steam QR to sync") : QStringLiteral("Retry in Config tab");
            fg = QStringLiteral("#FDBA74");
            break;
        }
        case CloudSyncStatus::Unsupported:
            primary = QStringLiteral("Local Only");
            detail = QStringLiteral("Saved on this device");
            fg = QStringLiteral("#94A3B8");
            break;
        case CloudSyncStatus::Idle: {
            if (!online) {
                primary = QStringLiteral("Offline Mode");
                detail = QStringLiteral("Saves stored locally");
                fg = QStringLiteral("#CBD5E1");
            } else {
                primary = QStringLiteral("Cloud Synced");
                const QString rel = formatRelativeTime(state->lastSyncEpochMs);
                detail = rel.isEmpty() ? QStringLiteral("Saves up to date")
                                       : QStringLiteral("Updated %1").arg(rel);
                fg = QStringLiteral("#86EFAC");
            }
            break;
        }
        }
    }

    valLbl->setText(primary);
    valLbl->setStyleSheet(QStringLiteral(
        "color: %1; font-size: 16px; font-weight: 800; background: transparent; border: none;").arg(fg));
    if (subLbl)
        subLbl->setText(detail);
}

QString sanitizeKey(const QString &raw) {
    QString out;
    out.reserve(std::min<int>(static_cast<int>(raw.size()), 48));
    for (const QChar c : raw) {
        if (c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('-'))
            out.append(c);
        else
            out.append(QLatin1Char('_'));
        if (out.size() >= 48)
            break;
    }
    return out.isEmpty() ? QStringLiteral("game") : out;
}

int readSysIntFile(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    return QString::fromUtf8(f.readAll()).trimmed().toInt();
}

qint64 readSysLongFile(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    return QString::fromUtf8(f.readAll()).trimmed().toLongLong();
}

int readCpuTempC() {
    int maxC = 0;
    for (int z = 3; z <= 6; ++z) {
        const int v = readSysIntFile(QStringLiteral("/sys/class/thermal/thermal_zone%1/temp").arg(z));
        const int c = (v > 1000 && v < 130000) ? (v / 1000) : ((v > 10 && v < 130) ? v : 0);
        if (c > maxC)
            maxC = c;
    }
    if (maxC > 0)
        return maxC;
    const int v0 = readSysIntFile(QStringLiteral("/sys/class/thermal/thermal_zone0/temp"));
    return (v0 > 1000) ? (v0 / 1000) : v0;
}

int readGpuTempC() {
    const int v = readSysIntFile(QStringLiteral("/sys/class/thermal/thermal_zone7/temp"));
    if (v > 1000 && v < 130000)
        return v / 1000;
    return (v > 10 && v < 130) ? v : 0;
}

double readZramCompressionRatio() {
    QFile f(QStringLiteral("/sys/block/zram0/mm_stat"));
    if (!f.open(QIODevice::ReadOnly))
        return 0.0;
    const QList<QByteArray> parts = f.readAll().trimmed().simplified().split(' ');
    if (parts.size() >= 2) {
        const double orig = parts[0].toDouble();
        const double compr = parts[1].toDouble();
        if (orig > 0.0 && compr > 0.0)
            return orig / compr;
    }
    return 0.0;
}

int readGpuMhz() {
    static const QStringList kPaths = {
        QStringLiteral("/sys/class/devfreq/5900000.gpu/cur_freq"),
        QStringLiteral("/sys/class/kgsl/kgsl-3d0/devfreq/cur_freq"),
    };
    for (const QString &p : kPaths) {
        const qint64 hz = readSysLongFile(p);
        if (hz > 1000000LL)
            return static_cast<int>(hz / 1000000LL);
    }
    return 0;
}

void readMemAndZramMb(int &ramUsedMb, int &ramTotalMb, int &zramUsedMb, int &zramTotalMb) {
    ramUsedMb = 0;
    ramTotalMb = 0;
    zramUsedMb = 0;
    zramTotalMb = 0;
    QFile f(QStringLiteral("/proc/meminfo"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    qint64 memTotalKb = 0;
    qint64 memAvailKb = 0;
    qint64 swapTotalKb = 0;
    qint64 swapFreeKb = 0;
    const QByteArray raw = f.readAll();
    for (const QByteArray &line : raw.split('\n')) {
        if (line.startsWith("MemTotal:"))
            memTotalKb = line.mid(9).trimmed().split(' ').first().toLongLong();
        else if (line.startsWith("MemAvailable:"))
            memAvailKb = line.mid(13).trimmed().split(' ').first().toLongLong();
        else if (line.startsWith("SwapTotal:"))
            swapTotalKb = line.mid(10).trimmed().split(' ').first().toLongLong();
        else if (line.startsWith("SwapFree:"))
            swapFreeKb = line.mid(9).trimmed().split(' ').first().toLongLong();
    }
    ramTotalMb = static_cast<int>(memTotalKb / 1024LL);
    ramUsedMb = static_cast<int>(std::max<qint64>(0, memTotalKb - memAvailKb) / 1024LL);
    zramTotalMb = static_cast<int>(swapTotalKb / 1024LL);
    zramUsedMb = static_cast<int>(std::max<qint64>(0, swapTotalKb - swapFreeKb) / 1024LL);
}

QString topBacklightPath() {
    static const QStringList kCandidates = {
        QStringLiteral("/sys/class/backlight/backlight/brightness"),
        QStringLiteral("/sys/class/backlight/panel0-backlight/brightness"),
        QStringLiteral("/sys/class/backlight/ae94000.dsi.0/brightness"),
    };
    for (const QString &p : kCandidates) {
        if (QFileInfo::exists(p))
            return p;
    }
    QDir bd(QStringLiteral("/sys/class/backlight"));
    for (const QString &entry : bd.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (entry.contains(QLatin1String("serial0")))
            continue;
        return bd.filePath(entry + QStringLiteral("/brightness"));
    }
    return {};
}

QString topBacklightDeviceName() {
    const QString bPath = topBacklightPath();
    if (bPath.isEmpty())
        return QStringLiteral("backlight");
    return QFileInfo(QFileInfo(bPath).absolutePath()).fileName();
}

QString formatCountdown(int remainingSec) {
    if (remainingSec < 0)
        return QStringLiteral("Connecting...");
    const int mins = remainingSec / 60;
    const int secs = remainingSec % 60;
    return QStringLiteral("Expires in %1:%2")
        .arg(mins)
        .arg(secs, 2, 10, QLatin1Char('0'));
}

QString resolvePrefixDirForGame(const SteamGameEntry &game, const DuoSteamConfig &cfg) {
    if (!game.launchCfg.prefixDir.trimmed().isEmpty())
        return game.launchCfg.prefixDir.trimmed();
    if (game.launchCfg.steamMode == SteamMode::RealSteam) {
        const QString envReal = qEnvironmentVariable("DUOSTEAM_REAL_PREFIX").trimmed();
        if (!envReal.isEmpty())
            return envReal;
        return QDir::homePath() + QStringLiteral("/.local/share/duosteam/steam-real-prefix");
    }
    const QString root = cfg.prefixesRoot.trimmed().isEmpty()
                             ? SteamLibrary::defaultPrefixesRoot()
                             : cfg.prefixesRoot.trimmed();
    if (!game.id.isEmpty())
        return root + QLatin1Char('/') + sanitizeKey(game.id);
    return root;
}

QPixmap roundStageCoverPixmap(const QPixmap &src, const QSize &targetSize) {
    if (src.isNull() || !targetSize.isValid())
        return src;
    const QSize inner(std::max(1, targetSize.width() - 4), std::max(1, targetSize.height() - 4));
    QPixmap out(inner);
    out.fill(Qt::transparent);
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, inner.width(), inner.height()), 11.5, 11.5);
    p.setClipPath(clip);
    const QPixmap fitted = (src.size() == inner)
                               ? src
                               : src.scaled(inner, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const QPoint topLeft((inner.width() - fitted.width()) / 2, (inner.height() - fitted.height()) / 2);
    p.drawPixmap(topLeft, fitted);
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// DuoToggleCheckBox (Custom Vector QPainter: White ✓ ON / Red ✕ OFF)
// ---------------------------------------------------------------------------

DuoToggleCheckBox::DuoToggleCheckBox(const QString &text, QWidget *parent)
    : QCheckBox(text, parent) {
    setMinimumHeight(44);
    setMaximumHeight(46);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_StyledBackground, false);
}

void DuoToggleCheckBox::setLightMode(bool light) {
    if (m_lightMode != light) {
        m_lightMode = light;
        update();
    }
}

QRect DuoToggleCheckBox::indicatorRect() const {
    constexpr int kBoxSize = 28;
    const int y = (height() - kBoxSize) / 2;
    return QRect(2, std::max(0, y), kBoxSize, kBoxSize);
}

QSize DuoToggleCheckBox::sizeHint() const {
    const QFontMetrics fm(font());
    const int textW = fm.horizontalAdvance(text());
    return QSize(std::max(140, 42 + textW + 8), 44);
}

QSize DuoToggleCheckBox::minimumSizeHint() const {
    return QSize(110, 44);
}

bool DuoToggleCheckBox::hitButton(const QPoint &pos) const {
    return rect().contains(pos);
}

void DuoToggleCheckBox::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool checked = isChecked();
    const bool enabled = isEnabled();
    const bool hovered = underMouse();
    const bool pressed = isDown();
    const bool lightTheme = m_lightMode;

    const QRect box = indicatorRect();
    const QRectF boxF(box.x() + 0.75, box.y() + 0.75, box.width() - 1.5, box.height() - 1.5);

    if (!enabled)
        p.setOpacity(0.45);

    // Optional focus ring for gamepad / keyboard navigation
    if (hasFocus()) {
        p.setPen(QPen(QColor(QStringLiteral("#66C0F4")), 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(1.0, 2.0, -1.0, -2.0), 10.0, 10.0);
    }

    if (checked) {
        // ON: Vibrant accent blue rounded box (#2563EB / #3B82F6) + crisp bold white checkmark (✓)
        const QColor fill = pressed ? QColor(QStringLiteral("#1D4ED8"))
                                    : (hovered ? QColor(QStringLiteral("#3B82F6"))
                                               : QColor(QStringLiteral("#2563EB")));
        p.setBrush(fill);
        p.setPen(QPen(QColor(QStringLiteral("#60A5FA")), 1.5));
        p.drawRoundedRect(boxF, 7.5, 7.5);

        QPainterPath checkPath;
        const qreal bx = box.x();
        const qreal by = box.y();
        const qreal bw = box.width();
        const qreal bh = box.height();
        checkPath.moveTo(bx + bw * 0.22, by + bh * 0.52);
        checkPath.lineTo(bx + bw * 0.42, by + bh * 0.73);
        checkPath.lineTo(bx + bw * 0.78, by + bh * 0.29);

        QPen checkPen(QColor(255, 255, 255), 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(checkPen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(checkPath);
    } else {
        // OFF: Subtle dark/bordered rounded box (#1E293B / #475569 dark, #E2E8F0 / #94A3B8 light) + bold red X (✕)
        const QColor fill = lightTheme
                                ? (hovered ? QColor(QStringLiteral("#CBD5E1")) : QColor(QStringLiteral("#E2E8F0")))
                                : (hovered ? QColor(QStringLiteral("#26354B")) : QColor(QStringLiteral("#1E293B")));
        const QColor border = lightTheme ? QColor(QStringLiteral("#94A3B8")) : QColor(QStringLiteral("#475569"));
        p.setBrush(fill);
        p.setPen(QPen(border, 1.5));
        p.drawRoundedRect(boxF, 7.5, 7.5);

        QPainterPath xPath;
        const qreal bx = box.x();
        const qreal by = box.y();
        const qreal bw = box.width();
        const qreal bh = box.height();
        xPath.moveTo(bx + bw * 0.28, by + bh * 0.28);
        xPath.lineTo(bx + bw * 0.72, by + bh * 0.72);
        xPath.moveTo(bx + bw * 0.72, by + bh * 0.28);
        xPath.lineTo(bx + bw * 0.28, by + bh * 0.72);

        QPen xPen(QColor(QStringLiteral("#EF4444")), 2.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(xPen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(xPath);
    }

    // Label text to the right of the indicator box
    QFont tf = font();
    tf.setPixelSize(13);
    tf.setWeight(checked ? QFont::DemiBold : QFont::Medium);
    p.setFont(tf);

    const QColor textCol = lightTheme
                               ? QColor(QStringLiteral("#0F172A"))
                               : (checked ? QColor(QStringLiteral("#F1F5F9")) : QColor(QStringLiteral("#CBD5E1")));
    p.setPen(textCol);

    const QRect textRect(box.right() + 10, 0, std::max(0, width() - box.right() - 14), height());
    const QFontMetrics fm(tf);
    const QString elided = fm.elidedText(text(), Qt::ElideRight, textRect.width());
    p.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, elided);
}

// ---------------------------------------------------------------------------
// QrMatrixWidget (Crisp Native Vector QPainter QR with 4-module quiet zone)
// ---------------------------------------------------------------------------

QrMatrixWidget::QrMatrixWidget(QWidget *parent)
    : QWidget(parent),
      m_placeholderText(QStringLiteral("Generating QR...")) {
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

void QrMatrixWidget::setChallenge(const QrAuthChallenge &challenge) {
    m_challenge = challenge;
    update();
}

void QrMatrixWidget::clearChallenge(const QString &placeholderText) {
    m_challenge = QrAuthChallenge{};
    if (!placeholderText.isEmpty())
        m_placeholderText = placeholderText;
    update();
}

void QrMatrixWidget::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);

    if (!m_challenge.hasMatrix()) {
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setBrush(QColor(QStringLiteral("#0E1726")));
        p.setPen(QPen(QColor(QStringLiteral("#1E3A5F")), 2));
        p.drawRoundedRect(rect().adjusted(2, 2, -2, -2), 14, 14);
        p.setPen(QColor(QStringLiteral("#94A3B8")));
        QFont f = font();
        f.setPixelSize(13);
        f.setBold(true);
        p.setFont(f);
        p.drawText(rect().adjusted(12, 12, -12, -12), Qt::AlignCenter | Qt::TextWordWrap, m_placeholderText);
        return;
    }

    const int n = m_challenge.qrWidth;
    constexpr int kQuietModules = 4;
    const int totalModules = n + (kQuietModules * 2);
    const int avail = std::max(1, std::min(width(), height()) - 4);
    const int modPx = std::max(1, avail / totalModules);
    const int cardSize = totalModules * modPx;
    const int ox = (width() - cardSize) / 2;
    const int oy = (height() - cardSize) / 2;

    // Rounded pure-white quiet-zone card
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(Qt::white);
    p.setPen(QPen(QColor(QStringLiteral("#66C0F4")), 2));
    p.drawRoundedRect(QRectF(ox - 2, oy - 2, cardSize + 4, cardSize + 4), 12, 12);

    // Razor-sharp integer-scaled black modules (Antialiasing OFF!)
    p.setRenderHint(QPainter::Antialiasing, false);
    const QColor black(0, 0, 0);
    for (int y = 0; y < n; ++y) {
        const int py = oy + (y + kQuietModules) * modPx;
        for (int x = 0; x < n; ++x) {
            if (m_challenge.isDarkModule(x, y)) {
                const int px = ox + (x + kQuietModules) * modPx;
                p.fillRect(px, py, modPx, modPx, black);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// FrameTimeGraphWidget (Horizontal Live Anti-Aliased MangoHud Frame-Time Graph)
// ---------------------------------------------------------------------------

FrameTimeGraphWidget::FrameTimeGraphWidget(QWidget *parent)
    : QWidget(parent) {
    setMinimumHeight(132);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
}

void FrameTimeGraphWidget::pushSample(double frameTimeMs) {
    if (!std::isfinite(frameTimeMs) || frameTimeMs <= 0.05)
        return;
    const double clamped = std::clamp(frameTimeMs, 0.5, 250.0);
    m_samples.push_back(clamped);
    while (static_cast<int>(m_samples.size()) > kMaxSamples)
        m_samples.pop_front();
    update();
}

void FrameTimeGraphWidget::pushSamples(const QVector<double> &samplesMs) {
    bool changed = false;
    for (double ft : samplesMs) {
        if (!std::isfinite(ft) || ft <= 0.05)
            continue;
        m_samples.push_back(std::clamp(ft, 0.5, 250.0));
        while (static_cast<int>(m_samples.size()) > kMaxSamples)
            m_samples.pop_front();
        changed = true;
    }
    if (changed)
        update();
}

void FrameTimeGraphWidget::clearSamples() {
    if (m_samples.empty())
        return;
    m_samples.clear();
    update();
}

double FrameTimeGraphWidget::avgFrameTimeMs() const {
    if (m_samples.empty())
        return 0.0;
    double sum = 0.0;
    for (double v : m_samples)
        sum += v;
    return sum / static_cast<double>(m_samples.size());
}

double FrameTimeGraphWidget::p99FrameTimeMs() const {
    if (m_samples.empty())
        return 0.0;
    QVector<double> sorted;
    sorted.reserve(static_cast<int>(m_samples.size()));
    for (double v : m_samples)
        sorted.append(v);
    std::sort(sorted.begin(), sorted.end());
    const int idx = std::clamp(static_cast<int>(std::ceil(sorted.size() * 0.99)) - 1,
                               0, static_cast<int>(sorted.size()) - 1);
    return sorted.at(idx);
}

double FrameTimeGraphWidget::latestFrameTimeMs() const {
    return m_samples.empty() ? 0.0 : m_samples.back();
}

double FrameTimeGraphWidget::avgFps() const {
    const double avg = avgFrameTimeMs();
    return (avg > 0.1) ? (1000.0 / avg) : 0.0;
}

double FrameTimeGraphWidget::scaleMaxMs() const {
    double peak = 0.0;
    for (double v : m_samples)
        peak = std::max(peak, v);
    return (peak > 46.0) ? 66.7 : 50.0;
}

void FrameTimeGraphWidget::setThemeMode(duoshared::ThemeMode mode) {
    if (m_themeMode != mode) {
        m_themeMode = mode;
        update();
    }
}

QSize FrameTimeGraphWidget::sizeHint() const {
    return QSize(760, 156);
}

QSize FrameTimeGraphWidget::minimumSizeHint() const {
    return QSize(320, 132);
}

void FrameTimeGraphWidget::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF outer = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const bool softDark = (m_themeMode == duoshared::ThemeMode::SoftDark);
    const QColor bgCol = softDark ? QColor(QStringLiteral("#151924")) : QColor(QStringLiteral("#0B1220"));
    const QColor borderCol = softDark ? QColor(QStringLiteral("#2D3548")) : QColor(QStringLiteral("#1E2C42"));

    p.setBrush(bgCol);
    p.setPen(QPen(borderCol, 1.0));
    p.drawRoundedRect(outer, 11.0, 11.0);

    // Header strip inside the graph card: title on left, crisp inline Avg/p99 stats on right
    const QRectF hdrRect(outer.left() + 12.0, outer.top() + 5.0, outer.width() - 24.0, 20.0);
    QFont hdrFont = font();
    hdrFont.setPixelSize(11);
    hdrFont.setBold(true);
    p.setFont(hdrFont);
    p.setPen(QColor(QStringLiteral("#94A3B8")));
    p.drawText(hdrRect, Qt::AlignLeft | Qt::AlignVCenter, QStringLiteral("FRAME TIME (ms)"));

    const double avgMs = avgFrameTimeMs();
    const double p99Ms = p99FrameTimeMs();
    const double curMs = latestFrameTimeMs();

    auto colorForMs = [](double ms) -> QColor {
        if (ms <= 18.0)
            return QColor(QStringLiteral("#22C55E")); // Emerald <= 18 ms
        if (ms <= 35.0)
            return QColor(QStringLiteral("#F59E0B")); // Amber 18-35 ms
        return QColor(QStringLiteral("#EF4444"));     // Crimson > 35 ms
    };

    if (!m_samples.empty()) {
        const QString statsTxt = QStringLiteral("Now %1 ms  ·  Avg %2 ms  ·  p99 %3 ms")
                                     .arg(curMs, 0, 'f', 1)
                                     .arg(avgMs, 0, 'f', 1)
                                     .arg(p99Ms, 0, 'f', 1);
        p.setPen(colorForMs(curMs));
        p.drawText(hdrRect, Qt::AlignRight | Qt::AlignVCenter, statsTxt);
    } else {
        p.setPen(QColor(QStringLiteral("#64748B")));
        p.drawText(hdrRect, Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("Waiting for frames..."));
    }

    // Plot region (leave crisp right-side axis margin for 16.7ms / 33.3ms labels)
    const QRectF plot(outer.left() + 10.0, hdrRect.bottom() + 4.0,
                      std::max(40.0, outer.width() - 78.0),
                      std::max(40.0, outer.height() - 36.0));
    const double maxMs = scaleMaxMs();

    auto yForMs = [&](double ms) -> double {
        const double clamped = std::clamp(ms, 0.0, maxMs);
        return plot.bottom() - (clamped / maxMs) * plot.height();
    };

    // Subtle plot background box
    p.setBrush(softDark ? QColor(14, 18, 28, 175) : QColor(7, 11, 20, 185));
    p.setPen(QPen(QColor(30, 41, 59, 140), 1.0));
    p.drawRoundedRect(plot, 6.0, 6.0);

    // Subtle dashed horizontal guide lines at 16.7 ms (60 fps), 33.3 ms (30 fps), and top ceiling
    QFont axisFont = font();
    axisFont.setPixelSize(10);
    axisFont.setWeight(QFont::DemiBold);
    p.setFont(axisFont);

    auto drawGuide = [&](double msVal, const QString &label, const QColor &lineCol, const QColor &textCol) {
        const double y = yForMs(msVal);
        QPen dashPen(lineCol, 1.0, Qt::DashLine);
        dashPen.setDashPattern({4.0, 4.0});
        p.setPen(dashPen);
        p.drawLine(QPointF(plot.left() + 2.0, y), QPointF(plot.right() - 2.0, y));
        p.setPen(textCol);
        p.drawText(QRectF(plot.right() + 5.0, y - 8.0, 62.0, 16.0), Qt::AlignLeft | Qt::AlignVCenter, label);
    };

    drawGuide(16.7, QStringLiteral("16.7·60"), QColor(34, 197, 94, 95), QColor(QStringLiteral("#4ADE80")));
    drawGuide(33.3, QStringLiteral("33.3·30"), QColor(245, 158, 11, 95), QColor(QStringLiteral("#FBBF24")));
    p.setPen(QColor(QStringLiteral("#64748B")));
    p.drawText(QRectF(plot.right() + 5.0, plot.top() - 2.0, 62.0, 14.0), Qt::AlignLeft | Qt::AlignTop,
               maxMs > 55.0 ? QStringLiteral("66.7ms") : QStringLiteral("50.0ms"));
    p.drawText(QRectF(plot.right() + 5.0, plot.bottom() - 12.0, 62.0, 14.0), Qt::AlignLeft | Qt::AlignBottom,
               QStringLiteral("0ms"));

    if (m_samples.empty())
        return;

    // Build point coordinates across horizontal plot (right-aligned rolling stream)
    const int n = static_cast<int>(m_samples.size());
    const double stepX = plot.width() / static_cast<double>(std::max(1, kMaxSamples - 1));
    const double startX = plot.right() - static_cast<double>(n - 1) * stepX;

    QVector<QPointF> pts;
    pts.reserve(n);
    for (int i = 0; i < n; ++i) {
        const double x = std::clamp(startX + static_cast<double>(i) * stepX, plot.left() + 1.0, plot.right() - 1.0);
        const double y = yForMs(m_samples[static_cast<std::size_t>(i)]);
        pts.append(QPointF(x, y));
    }

    p.save();
    QPainterPath clipPath;
    clipPath.addRoundedRect(plot.adjusted(1.0, 1.0, -1.0, -1.0), 5.0, 5.0);
    p.setClipPath(clipPath);

    // Smooth translucent gradient fill under the curve
    if (pts.size() >= 2) {
        QPainterPath fillPath;
        fillPath.moveTo(pts.first().x(), plot.bottom());
        fillPath.lineTo(pts.first());
        for (int i = 1; i < pts.size(); ++i)
            fillPath.lineTo(pts[i]);
        fillPath.lineTo(pts.last().x(), plot.bottom());
        fillPath.closeSubpath();

        const QColor topTint = colorForMs(avgMs);
        QLinearGradient fillGrad(0.0, plot.top(), 0.0, plot.bottom());
        fillGrad.setColorAt(0.0, QColor(topTint.red(), topTint.green(), topTint.blue(), 86));
        fillGrad.setColorAt(0.65, QColor(topTint.red(), topTint.green(), topTint.blue(), 34));
        fillGrad.setColorAt(1.0, QColor(topTint.red(), topTint.green(), topTint.blue(), 4));
        p.fillPath(fillPath, fillGrad);

        // Color-coded curve segments (emerald <=18ms, amber 18-35ms, crimson >35ms)
        for (int i = 1; i < pts.size(); ++i) {
            const double v0 = m_samples[static_cast<std::size_t>(i - 1)];
            const double v1 = m_samples[static_cast<std::size_t>(i)];
            const QColor segCol = colorForMs(std::max(v0, v1));
            QPen segPen(segCol, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(segPen);
            p.drawLine(pts[i - 1], pts[i]);
        }
    }

    // Crisp latest-sample indicator dot
    const QPointF &lastPt = pts.last();
    const QColor dotCol = colorForMs(curMs);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(dotCol.red(), dotCol.green(), dotCol.blue(), 75));
    p.drawEllipse(lastPt, 6.0, 6.0);
    p.setBrush(dotCol);
    p.drawEllipse(lastPt, 3.0, 3.0);
    p.restore();
}

// ---------------------------------------------------------------------------
// SteamGameListModel & SteamGameItemDelegate (Virtual QListView, Zero GUI Scale)
// ---------------------------------------------------------------------------

SteamGameListModel::SteamGameListModel(SteamLibrary *lib, QObject *parent)
    : QAbstractListModel(parent), m_lib(lib) {}

int SteamGameListModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_games.size());
}

QVariant SteamGameListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_games.size())
        return {};
    const SteamGameEntry &g = m_games.at(index.row());
    switch (role) {
    case Qt::DisplayRole:
        return g.title;
    case GameIdRole:
        return g.id;
    case AppIdRole:
        return g.appId;
    case InstalledRole:
        return g.installed;
    case FavoriteRole:
        return g.favorite;
    case CompatStatusRole:
        return static_cast<int>(g.compatStatus);
    case PlaytimeRole:
        return g.playtimeMinutes;
    case SummaryRole: {
        QStringList parts;
        parts << (g.installed ? QStringLiteral("Installed") : QStringLiteral("Cloud"));
        parts << compatTestStatusShortLabel(g.compatStatus);
        parts << formatPlaytime(g.playtimeMinutes);
        return parts.join(QStringLiteral(" · "));
    }
    default:
        return {};
    }
}

void SteamGameListModel::setGames(QVector<SteamGameEntry> games) {
    beginResetModel();
    m_games = std::move(games);
    m_idToRow.clear();
    m_idToRow.reserve(m_games.size());
    for (int i = 0; i < m_games.size(); ++i)
        m_idToRow.insert(m_games.at(i).id, i);
    endResetModel();
}

void SteamGameListModel::clear() {
    if (m_games.isEmpty())
        return;
    beginResetModel();
    m_games.clear();
    m_idToRow.clear();
    endResetModel();
}

const SteamGameEntry *SteamGameListModel::gameAt(int row) const {
    if (row < 0 || row >= m_games.size())
        return nullptr;
    return &m_games.at(row);
}

int SteamGameListModel::rowForGameId(const QString &gameId) const {
    auto it = m_idToRow.constFind(gameId);
    return (it != m_idToRow.constEnd()) ? it.value() : -1;
}

void SteamGameListModel::notifyArtworkReady(const QString &gameId) {
    const int row = rowForGameId(gameId);
    if (row >= 0) {
        const QModelIndex idx = index(row, 0);
        Q_EMIT dataChanged(idx, idx, {Qt::DecorationRole});
    }
}

SteamGameItemDelegate::SteamGameItemDelegate(SteamLibrary *lib, QObject *parent)
    : QStyledItemDelegate(parent), m_lib(lib) {}

QSize SteamGameItemDelegate::sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const {
    Q_UNUSED(option);
    Q_UNUSED(index);
    return QSize(0, 68);
}

void SteamGameItemDelegate::paint(QPainter *painter,
                                  const QStyleOptionViewItem &option,
                                  const QModelIndex &index) const {
    const auto *model = qobject_cast<const SteamGameListModel *>(index.model());
    const SteamGameEntry *g = model ? model->gameAt(index.row()) : nullptr;
    if (!g)
        return;

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const QRect itemRect = option.rect.adjusted(2, 2, -2, -2);
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const bool hovered = option.state.testFlag(QStyle::State_MouseOver);

    if (selected) {
        painter->setBrush(QColor(27, 79, 114, 115));
        painter->setPen(QPen(QColor(QStringLiteral("#66C0F4")), 1.5));
        painter->drawRoundedRect(itemRect, 10, 10);
    } else if (hovered) {
        painter->setBrush(QColor(24, 34, 48, 175));
        painter->setPen(QPen(QColor(42, 54, 75), 1.0));
        painter->drawRoundedRect(itemRect, 10, 10);
    } else {
        painter->setBrush(QColor(12, 16, 24, 165));
        painter->setPen(QPen(QColor(26, 32, 46), 1.0));
        painter->drawRoundedRect(itemRect, 10, 10);
    }

    // Pre-baked 76x112 thumbnail drawn into 38x56 slot (ZERO GUI-thread scaling!)
    const QRect coverRect(itemRect.left() + 8, itemRect.top() + (itemRect.height() - 54) / 2, 37, 54);
    const QPixmap pm = m_lib ? m_lib->cachedArtwork(g->id, false, QSize(76, 112)) : QPixmap();
    if (!pm.isNull()) {
        painter->save();
        QPainterPath clip;
        clip.addRoundedRect(coverRect, 6, 6);
        painter->setClipPath(clip);
        painter->drawPixmap(coverRect, pm);
        painter->restore();
    } else {
        const QColor statusCol(compatTestStatusColorHex(g->compatStatus));
        painter->setBrush(QColor(15, 23, 42));
        painter->setPen(QPen(QColor(statusCol.red(), statusCol.green(), statusCol.blue(), 130), 1.0));
        painter->drawRoundedRect(coverRect, 6, 6);
        painter->setPen(statusCol);
        QFont pf = option.font;
        pf.setPixelSize(11);
        pf.setBold(true);
        painter->setFont(pf);
        const QString initials = g->title.trimmed().left(2).toUpper();
        painter->drawText(coverRect, Qt::AlignCenter, initials.isEmpty() ? QStringLiteral("PC") : initials);
    }

    // Unmistakable green "Installed" pill on right edge (or subtle "Cloud" when not installed)
    const QString statusTxt = g->installed ? QStringLiteral("Installed") : QStringLiteral("Cloud");
    const QRect pillRect(itemRect.right() - 84, itemRect.top() + (itemRect.height() - 24) / 2, 74, 24);
    painter->setBrush(g->installed ? QColor(34, 197, 94, 54) : QColor(56, 189, 248, 28));
    painter->setPen(QPen(g->installed ? QColor(QStringLiteral("#22C55E")) : QColor(QStringLiteral("#38BDF8")), 1.2));
    painter->drawRoundedRect(pillRect, 7, 7);
    QFont pillFont = option.font;
    pillFont.setPixelSize(10);
    pillFont.setBold(true);
    painter->setFont(pillFont);
    painter->setPen(g->installed ? QColor(QStringLiteral("#86EFAC")) : QColor(QStringLiteral("#7DD3FC")));
    painter->drawText(pillRect, Qt::AlignCenter, statusTxt);

    // Title & subtitle
    const int textLeft = coverRect.right() + 12;
    const int textW = std::max(40, pillRect.left() - textLeft - 10);

    QFont titleFont = option.font;
    titleFont.setPixelSize(14);
    titleFont.setBold(true);
    painter->setFont(titleFont);
    painter->setPen(QColor(QStringLiteral("#F1F5F9")));
    const QString displayTitle = (g->favorite ? QStringLiteral("★ ") : QString()) + g->title;
    const QString elidedTitle = QFontMetrics(titleFont).elidedText(displayTitle, Qt::ElideRight, textW);
    painter->drawText(QRect(textLeft, itemRect.top() + 8, textW, 24), Qt::AlignLeft | Qt::AlignVCenter, elidedTitle);

    QString statusPart;
    if (g->hardwareTest.isTested() && g->hardwareTest.avgFps > 0.1) {
        statusPart = QStringLiteral("%1 (%2 FPS)")
                         .arg(compatTestStatusShortLabel(g->compatStatus))
                         .arg(g->hardwareTest.avgFps, 0, 'f', 0);
    } else {
        statusPart = compatTestStatusShortLabel(g->compatStatus);
    }

    QFont statusFont = option.font;
    statusFont.setPixelSize(11);
    statusFont.setWeight(g->compatStatus == CompatTestStatus::Untested ? QFont::Medium : QFont::Bold);
    painter->setFont(statusFont);
    painter->setPen(QColor(compatTestStatusColorHex(g->compatStatus)));

    const QFontMetrics statusFm(statusFont);
    const QString elidedStatus = statusFm.elidedText(statusPart, Qt::ElideRight, textW);
    const int statusW = statusFm.horizontalAdvance(elidedStatus);
    const int subY = itemRect.top() + 34;
    painter->drawText(QRect(textLeft, subY, std::min(textW, statusW + 2), 22),
                      Qt::AlignLeft | Qt::AlignVCenter, elidedStatus);

    const int tailLeft = textLeft + statusW;
    const int tailW = textW - statusW;
    if (tailW > 12) {
        QFont subFont = option.font;
        subFont.setPixelSize(11);
        subFont.setWeight(QFont::Medium);
        painter->setFont(subFont);
        painter->setPen(QColor(QStringLiteral("#94A3B8")));

        QStringList tailParts;
        tailParts << formatPlaytime(g->playtimeMinutes);
        if (g->installed && g->installSizeBytes > 0)
            tailParts << formatSizeBytes(g->installSizeBytes);
        const QString tailStr = QStringLiteral(" · ") + tailParts.join(QStringLiteral(" · "));
        const QString elidedTail = QFontMetrics(subFont).elidedText(tailStr, Qt::ElideRight, tailW);
        painter->drawText(QRect(tailLeft, subY, tailW, 22), Qt::AlignLeft | Qt::AlignVCenter, elidedTail);
    }

    painter->restore();
}

// ---------------------------------------------------------------------------
// CloudConflictDialog (Touch-Friendly Modal strictly inside DP-1 800x520)
// ---------------------------------------------------------------------------

CloudConflictDialog::CloudConflictDialog(const CloudConflictSummary &summary,
                                         duoshared::ThemeMode themeMode,
                                         QWidget *parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("Steam Cloud Conflict"));
    setModal(true);

    const int maxW = parent ? std::min(744, std::max(540, parent->width() - 32)) : 744;
    const int maxH = parent ? std::min(436, std::max(340, parent->height() - 40)) : 436;
    setFixedSize(maxW, maxH);

    setStyleSheet(duoshared::duoAppStyleSheet(themeMode, QString::fromLatin1(kAccentHex),
                                              QString::fromLatin1(kPrimaryBgHex),
                                              QString::fromLatin1(kPrimaryHoverHex)));

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);

    const QString titleText = summary.gameTitle.trimmed().isEmpty()
                                  ? QStringLiteral("App %1").arg(summary.appId)
                                  : summary.gameTitle.trimmed();
    m_headerLabel = new QLabel(QStringLiteral("☁ Steam Cloud Conflict — %1").arg(titleText), this);
    m_headerLabel->setWordWrap(true);
    m_headerLabel->setStyleSheet(QStringLiteral(
        "color: #F8FAFC; font-size: 18px; font-weight: 800; background: transparent; border: none;"));
    lay->addWidget(m_headerLabel);

    auto *subLbl = new QLabel(
        QStringLiteral("Both local and Steam Cloud saves changed since your last sync (%1 conflicted file%2). "
                       "Choose which saves to keep, or Cancel to return to the library without launching. "
                       "Choosing Cloud saves creates an automatic local backup first.")
            .arg(summary.conflictedFiles.size())
            .arg(summary.conflictedFiles.size() == 1 ? QString() : QStringLiteral("s")),
        this);
    subLbl->setWordWrap(true);
    subLbl->setStyleSheet(QStringLiteral(
        "color: #CBD5E1; font-size: 12px; font-weight: 600; background: transparent; border: none;"));
    lay->addWidget(subLbl);

    // Side-by-side Local vs Steam Cloud summary cards
    auto *cardsRow = new QHBoxLayout();
    cardsRow->setSpacing(10);

    auto buildCard = [&](const QString &heading, const QString &accentHex,
                         const QString &bodyText, QLabel *&bodyOut) -> QFrame * {
        auto *card = new QFrame(this);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *cLay = new QVBoxLayout(card);
        cLay->setContentsMargins(12, 10, 12, 10);
        cLay->setSpacing(6);

        auto *hLbl = new QLabel(heading, card);
        hLbl->setWordWrap(true);
        hLbl->setStyleSheet(QStringLiteral(
            "color: %1; font-size: 13px; font-weight: 800; background: transparent; border: none;").arg(accentHex));
        cLay->addWidget(hLbl);

        bodyOut = new QLabel(bodyText, card);
        bodyOut->setWordWrap(true);
        bodyOut->setAlignment(Qt::AlignTop | Qt::AlignLeft);
        bodyOut->setStyleSheet(QStringLiteral(
            "color: #E2E8F0; font-size: 12px; font-weight: 600; background: transparent; border: none;"));
        cLay->addWidget(bodyOut, 1);
        return card;
    };

    QStringList sampleFiles;
    const int previewMax = std::min<int>(3, static_cast<int>(summary.conflictedFiles.size()));
    for (int i = 0; i < previewMax; ++i)
        sampleFiles.append(QFileInfo(summary.conflictedFiles.at(i).cloudPath).fileName());
    if (summary.conflictedFiles.size() > previewMax)
        sampleFiles.append(QStringLiteral("+%1 more").arg(summary.conflictedFiles.size() - previewMax));
    const QString filesLine = sampleFiles.isEmpty()
                                  ? QString()
                                  : QStringLiteral("\nConflicted: %1").arg(sampleFiles.join(QStringLiteral(", ")));

    const QString localBody = QStringLiteral("Latest: %1\nFiles: %2\nTotal Size: %3%4")
                                  .arg(formatUnixTimestamp(summary.localLatestMtime))
                                  .arg(summary.localFileCount)
                                  .arg(summary.localTotalBytes > 0 ? formatSizeBytes(summary.localTotalBytes) : QStringLiteral("0 B"),
                                       filesLine);

    const QString machineLabel = summary.cloudMachineName.trimmed().isEmpty()
                                     ? QStringLiteral("Steam Cloud")
                                     : summary.cloudMachineName.trimmed();
    const QString cloudBody = QStringLiteral("Latest: %1\nFiles: %2\nTotal Size: %3\nSource: %4")
                                  .arg(formatUnixTimestamp(summary.cloudLatestMtime))
                                  .arg(summary.cloudFileCount)
                                  .arg(summary.cloudTotalBytes > 0 ? formatSizeBytes(summary.cloudTotalBytes) : QStringLiteral("0 B"),
                                       machineLabel);

    cardsRow->addWidget(buildCard(QStringLiteral("This Device (Local)"), QStringLiteral("#F59E0B"),
                                  localBody, m_localCardBody), 1);
    cardsRow->addWidget(buildCard(QStringLiteral("Steam Cloud (%1)").arg(machineLabel), QStringLiteral("#66C0F4"),
                                  cloudBody, m_cloudCardBody), 1);
    lay->addLayout(cardsRow, 1);

    // Touch buttons strictly within 744px width — NO skip / "Play Without Syncing" bypass!
    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);

    m_useCloudBtn = new QPushButton(QStringLiteral("Use Cloud Saves"), this);
    m_useCloudBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_useCloudBtn->setMinimumHeight(48);
    m_useCloudBtn->setMaximumHeight(52);
    m_useCloudBtn->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 800; padding: 6px 12px;"));
    connect(m_useCloudBtn, &QPushButton::clicked, this, [this]() {
        m_resolution = SteamCloudManager::ConflictResolution::UseCloud;
        accept();
    });

    m_keepLocalBtn = new QPushButton(QStringLiteral("Keep Local Saves"), this);
    m_keepLocalBtn->setMinimumHeight(48);
    m_keepLocalBtn->setMaximumHeight(52);
    m_keepLocalBtn->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 800; padding: 6px 12px;"));
    connect(m_keepLocalBtn, &QPushButton::clicked, this, [this]() {
        m_resolution = SteamCloudManager::ConflictResolution::KeepLocal;
        accept();
    });

    m_cancelBtn = new QPushButton(QStringLiteral("Cancel"), this);
    m_cancelBtn->setMinimumHeight(48);
    m_cancelBtn->setMaximumHeight(52);
    m_cancelBtn->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 700; padding: 6px 12px;"));
    connect(m_cancelBtn, &QPushButton::clicked, this, [this]() {
        m_resolution = SteamCloudManager::ConflictResolution::Cancel;
        reject();
    });

    btnRow->addWidget(m_useCloudBtn, 2);
    btnRow->addWidget(m_keepLocalBtn, 2);
    btnRow->addWidget(m_cancelBtn, 1);
    lay->addLayout(btnRow);
}

// ---------------------------------------------------------------------------
// SteamStageWindow (DSI-1 Top Screen 1200x675)
// ---------------------------------------------------------------------------

SteamStageWindow::SteamStageWindow(SteamLibrary *lib, QWidget *parent)
    : QWidget(parent), m_lib(lib) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoSteam Stage"));
    buildUi();
}

void SteamStageWindow::buildUi() {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_rootStack = new QStackedWidget(this);
    m_rootStack->setObjectName(QStringLiteral("SteamStageStack"));
    m_rootStack->setStyleSheet(QStringLiteral("#SteamStageStack { background: transparent; border: none; }"));
    outer->addWidget(m_rootStack);

    // -----------------------------------------------------------------------
    // Page 0: Hard QR Login Gate Stage Card (ZERO internal content when logged out!)
    // -----------------------------------------------------------------------
    m_gatePage = new QWidget(this);
    m_gatePage->setObjectName(QStringLiteral("SteamGatePage"));
    m_gatePage->setAttribute(Qt::WA_TranslucentBackground, true);
    m_gatePage->setStyleSheet(QStringLiteral("#SteamGatePage { background: transparent; border: none; }"));
    auto *gLay = new QVBoxLayout(m_gatePage);
    gLay->setContentsMargins(54, 36, 54, 36);
    gLay->setSpacing(18);
    gLay->addStretch(1);

    auto *gateCard = new QFrame(m_gatePage);
    gateCard->setStyleSheet(QStringLiteral(
        "QFrame { background: rgba(11,16,26,0.92); border: 1px solid rgba(102,192,244,0.42); border-radius: 24px; }"));
    auto *gcLay = new QVBoxLayout(gateCard);
    gcLay->setContentsMargins(38, 30, 38, 30);
    gcLay->setSpacing(14);

    auto *gateBrand = new QLabel(QStringLiteral("DUOSTEAM"), gateCard);
    gateBrand->setAlignment(Qt::AlignCenter);
    gateBrand->setStyleSheet(QStringLiteral(
        "color: #66C0F4; background: rgba(27,79,114,0.48); border: 1px solid #66C0F4;"
        "border-radius: 12px; padding: 6px 18px; font-size: 13px; font-weight: 800;"));
    gcLay->addWidget(gateBrand, 0, Qt::AlignHCenter);

    m_gateStageStack = new QStackedWidget(gateCard);
    m_gateStageStack->setStyleSheet(QStringLiteral("background: transparent; border: none;"));

    // Gate Subpage 0: Locked Standby
    auto *standbyW = new QWidget(m_gateStageStack);
    standbyW->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    auto *stLay = new QVBoxLayout(standbyW);
    stLay->setContentsMargins(16, 20, 16, 20);
    stLay->setSpacing(16);

    auto *standbyTitle = new QLabel(QStringLiteral("Sign in to Steam"), standbyW);
    standbyTitle->setAlignment(Qt::AlignCenter);
    standbyTitle->setStyleSheet(QStringLiteral(
        "color: #F8FAFC; font-size: 36px; font-weight: 800; background: transparent; border: none;"));

    m_gateStatusLabel = new QLabel(standbyW);
    m_gateStatusLabel->setAlignment(Qt::AlignCenter);
    m_gateStatusLabel->setWordWrap(false);
    m_gateStatusLabel->setMinimumHeight(40);
    m_gateStatusLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    m_gateStatusLabel->setStyleSheet(QStringLiteral(
        "color: #7DD3FC; background: rgba(15,23,42,0.72); border: 1px solid #263248;"
        "border-radius: 12px; padding: 8px 22px; font-size: 14px; font-weight: 600;"));
    m_gateStatusLabel->hide();

    stLay->addStretch(1);
    stLay->addWidget(standbyTitle);
    stLay->addWidget(m_gateStatusLabel, 0, Qt::AlignHCenter);
    stLay->addStretch(1);
    m_gateStageStack->addWidget(standbyW);

    // Gate Subpage 1: Large Live Scannable QR Code Card
    auto *liveQrW = new QWidget(m_gateStageStack);
    liveQrW->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    auto *qrRow = new QHBoxLayout(liveQrW);
    qrRow->setContentsMargins(12, 8, 12, 8);
    qrRow->setSpacing(36);

    m_stageQrWidget = new QrMatrixWidget(liveQrW);
    m_stageQrWidget->setFixedSize(336, 336);
    qrRow->addWidget(m_stageQrWidget, 0, Qt::AlignCenter);

    auto *qrInfo = new QVBoxLayout();
    qrInfo->setSpacing(16);
    auto *qrTitle = new QLabel(QStringLiteral("Scan with Steam App"), liveQrW);
    qrTitle->setStyleSheet(QStringLiteral(
        "color: #F8FAFC; font-size: 30px; font-weight: 800; background: transparent; border: none;"));

    m_stageQrCountdownLabel = new QLabel(QStringLiteral("Connecting..."), liveQrW);
    m_stageQrCountdownLabel->setStyleSheet(QStringLiteral(
        "color: #66C0F4; background: rgba(27,79,114,0.38); border: 1px solid #66C0F4;"
        "border-radius: 10px; padding: 8px 16px; font-size: 16px; font-weight: 800;"));

    m_stageQrStatusLabel = new QLabel(liveQrW);
    m_stageQrStatusLabel->setWordWrap(true);
    m_stageQrStatusLabel->setStyleSheet(QStringLiteral(
        "color: #94A3B8; font-size: 14px; font-weight: 600; background: transparent; border: none;"));
    m_stageQrStatusLabel->hide();

    qrInfo->addStretch(1);
    qrInfo->addWidget(qrTitle);
    qrInfo->addWidget(m_stageQrCountdownLabel, 0, Qt::AlignLeft);
    qrInfo->addWidget(m_stageQrStatusLabel);
    qrInfo->addStretch(1);
    qrRow->addLayout(qrInfo, 1);
    m_gateStageStack->addWidget(liveQrW);

    gcLay->addWidget(m_gateStageStack, 1);
    gLay->addWidget(gateCard, 1);
    gLay->addStretch(1);
    m_rootStack->addWidget(m_gatePage);

    // -----------------------------------------------------------------------
    // Page 1: Steam Hero Browse Showcase (Clean Console-Grade, Zero Jargon!)
    // -----------------------------------------------------------------------
    m_browsePage = new QWidget(this);
    m_browsePage->setObjectName(QStringLiteral("SteamBrowsePage"));
    m_browsePage->setAttribute(Qt::WA_TranslucentBackground, true);
    m_browsePage->setStyleSheet(QStringLiteral("#SteamBrowsePage { background: transparent; border: none; }"));
    auto *bLay = new QVBoxLayout(m_browsePage);
    bLay->setContentsMargins(40, 26, 40, 28);
    bLay->setSpacing(18);

    // Minimal, uncluttered top header: Brand pill on left, Account summary on right
    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(12);
    auto *brandPill = new QLabel(QStringLiteral("DUOSTEAM"), m_browsePage);
    brandPill->setStyleSheet(QStringLiteral(
        "background: rgba(27,79,114,0.58); color: #66C0F4; border: 1px solid rgba(102,192,244,0.55);"
        "border-radius: 12px; padding: 6px 16px; font-size: 12px; font-weight: 800; letter-spacing: 0.6px;"));
    m_accountBadge = new QLabel(QStringLiteral("Steam"), m_browsePage);
    m_accountBadge->setStyleSheet(QStringLiteral(
        "background: rgba(15,23,42,0.68); color: #CBD5E1; border: 1px solid rgba(148,163,184,0.22);"
        "border-radius: 12px; padding: 6px 16px; font-size: 13px; font-weight: 600;"));
    topRow->addWidget(brandPill);
    topRow->addStretch(1);
    topRow->addWidget(m_accountBadge);
    bLay->addLayout(topRow);

    auto *heroCard = new QFrame(m_browsePage);
    heroCard->setStyleSheet(QStringLiteral(
        "QFrame { background: rgba(11,16,26,0.76); border: 1px solid rgba(102,192,244,0.28); border-radius: 22px; }"));
    auto *hLay = new QHBoxLayout(heroCard);
    hLay->setContentsMargins(34, 28, 34, 28);
    hLay->setSpacing(34);

    m_coverLabel = new QLabel(heroCard);
    m_coverLabel->setFixedSize(256, 384);
    m_coverLabel->setAlignment(Qt::AlignCenter);
    m_coverLabel->setStyleSheet(QStringLiteral(
        "background: #0A0F1A; border: 2px solid rgba(102,192,244,0.40); border-radius: 14px;"));
    hLay->addWidget(m_coverLabel, 0, Qt::AlignVCenter);

    auto *infoCol = new QVBoxLayout();
    infoCol->setSpacing(18);
    infoCol->addStretch(1);

    // 1. Clean Hero Title + Single Concise Status Pill
    auto *headerBlock = new QVBoxLayout();
    headerBlock->setSpacing(12);

    m_titleLabel = new QLabel(QStringLiteral("DuoSteam"), heroCard);
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setStyleSheet(QStringLiteral(
        "color: #F8FAFC; font-size: 36px; font-weight: 800; background: transparent; border: none;"));
    headerBlock->addWidget(m_titleLabel);

    auto *statusRow = new QHBoxLayout();
    statusRow->setSpacing(12);
    m_compatBadge = new QLabel(QStringLiteral("Untested"), heroCard);
    m_compatBadge->setStyleSheet(QStringLiteral(
        "background: rgba(15,23,42,0.74); color: #94A3B8; border: 1px solid #475569;"
        "border-radius: 11px; padding: 5px 14px; font-size: 13px; font-weight: 700;"));
    m_testedCueLabel = new QLabel(heroCard);
    m_testedCueLabel->setStyleSheet(QStringLiteral(
        "color: #CBD5E1; font-size: 14px; font-weight: 600; background: transparent; border: none;"));
    m_testedCueLabel->hide();
    statusRow->addWidget(m_compatBadge);
    statusRow->addWidget(m_testedCueLabel);
    statusRow->addStretch(1);
    headerBlock->addLayout(statusRow);
    infoCol->addLayout(headerBlock);

    // 2. Structured 3-Tile Quick Summary Row (Status & Storage | Performance | Cloud Saves)
    m_summaryTilesRow = new QWidget(heroCard);
    m_summaryTilesRow->setStyleSheet(QStringLiteral("background: transparent; border: none;"));
    auto *tilesLay = new QHBoxLayout(m_summaryTilesRow);
    tilesLay->setContentsMargins(0, 4, 0, 4);
    tilesLay->setSpacing(14);

    auto makeSummaryTile = [&](const QString &eyebrow, QLabel *&valOut, QLabel *&subOut) -> QFrame * {
        auto *tile = new QFrame(m_summaryTilesRow);
        tile->setStyleSheet(QStringLiteral(
            "QFrame { background: rgba(15,23,42,0.74); border: 1px solid rgba(148,163,184,0.18);"
            "border-radius: 14px; }"));
        tile->setMinimumHeight(96);
        auto *tLay = new QVBoxLayout(tile);
        tLay->setContentsMargins(16, 14, 16, 14);
        tLay->setSpacing(5);

        auto *kLbl = new QLabel(eyebrow, tile);
        kLbl->setStyleSheet(QStringLiteral(
            "color: #94A3B8; font-size: 11px; font-weight: 800; letter-spacing: 0.7px;"
            "background: transparent; border: none;"));

        valOut = new QLabel(QStringLiteral("--"), tile);
        valOut->setStyleSheet(QStringLiteral(
            "color: #F8FAFC; font-size: 16px; font-weight: 800; background: transparent; border: none;"));

        subOut = new QLabel(QString(), tile);
        subOut->setStyleSheet(QStringLiteral(
            "color: #94A3B8; font-size: 13px; font-weight: 500; background: transparent; border: none;"));

        tLay->addWidget(kLbl);
        tLay->addWidget(valOut);
        tLay->addWidget(subOut);
        tLay->addStretch(1);
        return tile;
    };

    tilesLay->addWidget(makeSummaryTile(QStringLiteral("STATUS & STORAGE"), m_installBadge, m_storageSubLabel), 1);
    tilesLay->addWidget(makeSummaryTile(QStringLiteral("PERFORMANCE"), m_perfPresetLabel, m_perfDisplayLabel), 1);
    tilesLay->addWidget(makeSummaryTile(QStringLiteral("CLOUD SAVES"), m_cloudSyncBadge, m_cloudSubLabel), 1);
    infoCol->addWidget(m_summaryTilesRow);

    // 3. Optional 1-2 Line Plain-English Note (ONLY shown when genuinely helpful)
    m_notesLabel = new QLabel(heroCard);
    m_notesLabel->setWordWrap(true);
    m_notesLabel->setMaximumHeight(68);
    m_notesLabel->setStyleSheet(QStringLiteral(
        "color: #CBD5E1; background: rgba(15,23,42,0.56); border: 1px solid rgba(148,163,184,0.16);"
        "border-radius: 13px; padding: 12px 16px; font-size: 14px; font-weight: 500;"));
    m_notesLabel->hide();
    infoCol->addWidget(m_notesLabel);

    infoCol->addStretch(2);
    hLay->addLayout(infoCol, 1);

    bLay->addWidget(heroCard, 1);
    m_rootStack->addWidget(m_browsePage);

    // -----------------------------------------------------------------------
    // Page 2: Active Game Running Status Backdrop
    // -----------------------------------------------------------------------
    m_runningPage = new QWidget(this);
    m_runningPage->setStyleSheet(QStringLiteral("background: #000000;"));
    auto *rLay = new QVBoxLayout(m_runningPage);
    rLay->setContentsMargins(60, 60, 60, 60);
    rLay->setSpacing(18);
    rLay->addStretch(1);

    auto *rCard = new QFrame(m_runningPage);
    rCard->setStyleSheet(QStringLiteral(
        "QFrame { background: #0B111C; border: 1px solid rgba(102,192,244,0.45); border-radius: 20px; }"));
    auto *rcLay = new QVBoxLayout(rCard);
    rcLay->setContentsMargins(32, 28, 32, 28);
    rcLay->setSpacing(12);

    m_runTitleLabel = new QLabel(QStringLiteral("Launching..."), rCard);
    m_runTitleLabel->setAlignment(Qt::AlignCenter);
    m_runTitleLabel->setStyleSheet(QStringLiteral("color: #F8FAFC; font-size: 32px; font-weight: 800; border: none;"));

    m_runBackendLabel = new QLabel(rCard);
    m_runBackendLabel->setAlignment(Qt::AlignCenter);
    m_runBackendLabel->setStyleSheet(QStringLiteral("color: #66C0F4; font-size: 16px; font-weight: 700; border: none;"));

    m_runTelemetryLabel = new QLabel(rCard);
    m_runTelemetryLabel->setAlignment(Qt::AlignCenter);
    m_runTelemetryLabel->setStyleSheet(QStringLiteral(
        "color: #E2E8F0; background: #111927; border: 1px solid #263449; border-radius: 12px;"
        "padding: 12px 18px; font-size: 16px; font-weight: 700;"));

    rcLay->addWidget(m_runTitleLabel);
    rcLay->addWidget(m_runBackendLabel);
    rcLay->addWidget(m_runTelemetryLabel);
    rLay->addWidget(rCard);
    rLay->addStretch(1);
    m_rootStack->addWidget(m_runningPage);

    // -----------------------------------------------------------------------
    // Page 3: Interactive OSK Dock Host (Fixed AppId::DuoSteam!)
    // -----------------------------------------------------------------------
    m_oskDock = new duoshared::DuoOskDockHost(duoshared::AppId::DuoSteam, this);
    connect(m_oskDock, &duoshared::DuoOskDockHost::hideKeyboardRequested,
            this, &SteamStageWindow::hideKeyboardRequested);
    m_rootStack->addWidget(m_oskDock);

    m_toast = new duoshared::DuoToastPill(this, QColor(kAccentHex));
    m_toast->hide();

    // Default safely to Hard Login Gate until authenticated!
    m_rootStack->setCurrentWidget(m_gatePage);
}

void SteamStageWindow::applyTheme(duoshared::ThemeMode mode) {
    m_themeMode = mode;
    setStyleSheet(duoshared::duoAppStyleSheet(mode, QString::fromLatin1(kAccentHex),
                                              QString::fromLatin1(kPrimaryBgHex),
                                              QString::fromLatin1(kPrimaryHoverHex)));
    if (m_oskDock)
        m_oskDock->applyTheme(mode);
    update();
}

void SteamStageWindow::showLoginGate(bool qrActive, const QString &statusText, int remainingSec) {
    m_currentGameId.clear();
    m_heroBackdrop = QPixmap();
    if (!isOskDocked())
        m_rootStack->setCurrentWidget(m_gatePage);
    m_preOskPage = m_gatePage;

    m_gateStageStack->setCurrentIndex(qrActive ? 1 : 0);
    if (qrActive) {
        m_stageQrStatusLabel->setText(statusText);
        m_stageQrStatusLabel->setVisible(!statusText.trimmed().isEmpty());
        m_stageQrCountdownLabel->setText(formatCountdown(remainingSec));
    } else {
        m_gateStatusLabel->setText(statusText);
        m_gateStatusLabel->setVisible(!statusText.trimmed().isEmpty());
        m_stageQrWidget->clearChallenge(QStringLiteral("Loading..."));
    }
    update();
}

void SteamStageWindow::setQrChallenge(const QrAuthChallenge &challenge, const QString &statusText, int remainingSec) {
    if (!isOskDocked())
        m_rootStack->setCurrentWidget(m_gatePage);
    m_preOskPage = m_gatePage;
    m_gateStageStack->setCurrentIndex(1);
    m_stageQrWidget->setChallenge(challenge);
    m_stageQrStatusLabel->setText(statusText);
    m_stageQrStatusLabel->setVisible(!statusText.trimmed().isEmpty());
    m_stageQrCountdownLabel->setText(formatCountdown(remainingSec));
    update();
}

bool SteamStageWindow::isShowingLoginGate() const {
    return m_rootStack && m_rootStack->currentWidget() == m_gatePage;
}

QPixmap SteamStageWindow::renderCoverPlaceholder(const SteamGameEntry *game, const QSize &sz) const {
    QPixmap pm(sz);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, sz.width(), sz.height()), 12, 12);
    p.setClipPath(clip);

    const QColor accent(game ? compatTestStatusColorHex(game->compatStatus) : QString::fromLatin1(kAccentHex));
    QLinearGradient grad(0, 0, sz.width(), sz.height());
    grad.setColorAt(0.0, QColor(18, 34, 54));
    grad.setColorAt(0.55, QColor(10, 17, 30));
    grad.setColorAt(1.0, QColor(accent.red() / 4, accent.green() / 4, accent.blue() / 4));
    p.fillRect(pm.rect(), grad);

    p.setPen(QPen(QColor(102, 192, 244, 90), 2));
    p.drawRoundedRect(QRectF(10, 10, sz.width() - 20, sz.height() - 20), 10, 10);

    p.setPen(QColor(102, 192, 244));
    QFont tagFont = font();
    tagFont.setPixelSize(12);
    tagFont.setBold(true);
    p.setFont(tagFont);
    p.drawText(QRect(20, 24, sz.width() - 40, 28), Qt::AlignLeft | Qt::AlignVCenter,
               game && game->appId > 0 ? QStringLiteral("STEAM")
                                       : QStringLiteral("LOCAL"));

    p.setPen(QColor(248, 250, 252));
    QFont titleFont = font();
    titleFont.setPixelSize(22);
    titleFont.setBold(true);
    p.setFont(titleFont);
    p.drawText(QRect(20, 76, sz.width() - 40, sz.height() - 140),
               Qt::AlignCenter | Qt::TextWordWrap,
               game ? game->title : QStringLiteral("DuoSteam"));

    p.setPen(QColor(148, 163, 184));
    tagFont.setPixelSize(11);
    p.setFont(tagFont);
    p.drawText(QRect(20, sz.height() - 46, sz.width() - 40, 24),
               Qt::AlignCenter,
               QStringLiteral("DUOSTEAM"));
    return pm;
}

void SteamStageWindow::showBrowseShowcase(const SteamGameEntry *game,
                                          int totalGames,
                                          int installedGames,
                                          const SteamAccountState &acc,
                                          const QString &downloadSummary,
                                          const CloudGameState *cloudState) {
    if (!isOskDocked())
        m_rootStack->setCurrentWidget(m_browsePage);
    m_preOskPage = m_browsePage;

    const bool sessionOnline = acc.authenticated && !acc.offlineCachedSession;
    m_currentSessionOnline = sessionOnline;

    if (acc.authenticated) {
        const QString offlineTag = acc.offlineCachedSession ? QStringLiteral(" (Offline)") : QString();
        m_accountBadge->setText(QStringLiteral("%1%2 · %3/%4 Installed")
                                    .arg(acc.displayName(), offlineTag)
                                    .arg(installedGames)
                                    .arg(totalGames));
    } else {
        m_accountBadge->setText(QStringLiteral("Offline Mode · %1 Installed").arg(installedGames));
    }

    if (!game) {
        m_currentGameId.clear();
        m_currentAppId = 0;
        m_currentGameInstalled = false;
        m_heroBackdrop = QPixmap();
        m_titleLabel->setText(QStringLiteral("DuoSteam"));
        m_compatBadge->setText(QStringLiteral("Ready"));
        m_compatBadge->setStyleSheet(QStringLiteral(
            "background: rgba(27,79,114,0.44); color: #7DD3FC; border: 1px solid rgba(102,192,244,0.45);"
            "border-radius: 11px; padding: 5px 14px; font-size: 13px; font-weight: 700;"));
        m_testedCueLabel->hide();
        m_summaryTilesRow->hide();
        if (downloadSummary.isEmpty()) {
            m_notesLabel->setText(QStringLiteral("Select a game on the bottom screen to view details or launch."));
            m_notesLabel->setStyleSheet(QStringLiteral(
                "color: #CBD5E1; background: rgba(15,23,42,0.56); border: 1px solid rgba(148,163,184,0.16);"
                "border-radius: 13px; padding: 12px 16px; font-size: 14px; font-weight: 500;"));
            m_notesLabel->show();
        } else {
            m_notesLabel->setText(downloadSummary);
            m_notesLabel->setStyleSheet(QStringLiteral(
                "color: #BAE6FD; background: rgba(27,79,114,0.38); border: 1px solid rgba(102,192,244,0.45);"
                "border-radius: 13px; padding: 12px 16px; font-size: 14px; font-weight: 600;"));
            m_notesLabel->show();
        }
        m_coverLabel->setPixmap(renderCoverPlaceholder(nullptr, m_coverLabel->size()));
        update();
        return;
    }

    const bool changedGame = (m_currentGameId != game->id);
    m_currentGameId = game->id;
    m_currentAppId = game->appId;
    m_currentGameInstalled = game->installed;

    // 1. Clean Hero Title & Single Honest Compatibility Status Pill (ZERO internal stack jargon!)
    m_titleLabel->setText(game->title);

    const QString statusHex = compatTestStatusColorHex(game->compatStatus);
    m_compatBadge->setText(compatTestStatusLabel(game->compatStatus));
    if (game->compatStatus == CompatTestStatus::Untested) {
        m_compatBadge->setStyleSheet(QStringLiteral(
            "background: rgba(15,23,42,0.74); color: #94A3B8; border: 1px solid #475569;"
            "border-radius: 11px; padding: 5px 14px; font-size: 13px; font-weight: 700;"));
    } else if (game->compatStatus == CompatTestStatus::UnlikelyPlayable) {
        m_compatBadge->setStyleSheet(QStringLiteral(
            "background: rgba(244,132,95,0.22); color: #FDA4AF; border: 1px solid #F4845F;"
            "border-radius: 11px; padding: 5px 14px; font-size: 13px; font-weight: 800;"));
    } else {
        m_compatBadge->setStyleSheet(QStringLiteral(
            "background: rgba(15,23,42,0.78); color: %1; border: 1px solid %1;"
            "border-radius: 11px; padding: 5px 14px; font-size: 13px; font-weight: 800;").arg(statusHex));
    }

    if (game->hardwareTest.isTested() && game->hardwareTest.avgFps > 0.1) {
        const double avgFps = game->hardwareTest.avgFps;
        const QString fpsText = (avgFps >= 58.5 && avgFps <= 62.0)
                                    ? QStringLiteral("Tested at 60 FPS")
                                    : QStringLiteral("Tested at ~%1 FPS").arg(static_cast<int>(std::lround(avgFps)));
        m_testedCueLabel->setText(fpsText);
        m_testedCueLabel->show();
    } else {
        m_testedCueLabel->hide();
    }

    // 2. Structured 3-Tile Quick Summary Row (Pertinent Player Info Only)
    m_summaryTilesRow->show();

    // Tile 1: Status & Storage + Playtime
    if (game->installed) {
        m_installBadge->setText(game->installSizeBytes > 0
                                    ? QStringLiteral("Installed · %1").arg(formatSizeBytes(game->installSizeBytes))
                                    : QStringLiteral("Installed"));
        m_installBadge->setStyleSheet(QStringLiteral(
            "color: #86EFAC; font-size: 16px; font-weight: 800; background: transparent; border: none;"));
        m_storageSubLabel->setText(formatPlaytimePlain(game->playtimeMinutes));
    } else {
        m_installBadge->setText(QStringLiteral("Not Installed"));
        m_installBadge->setStyleSheet(QStringLiteral(
            "color: #7DD3FC; font-size: 16px; font-weight: 800; background: transparent; border: none;"));
        if (game->playtimeMinutes > 0) {
            m_storageSubLabel->setText(QStringLiteral("Download Ready · %1").arg(formatPlaytime(game->playtimeMinutes)));
        } else {
            m_storageSubLabel->setText(sessionOnline ? QStringLiteral("Download Ready")
                                                     : QStringLiteral("Sign in to download"));
        }
    }

    // Tile 2: Performance Preset (Plain English active power preset + FPS + Resolution)
    m_perfPresetLabel->setText(formatPerformancePresetPrimary(game->launchCfg));
    m_perfDisplayLabel->setText(formatPerformanceDisplaySecondary(game->launchCfg));

    // Tile 3: Cloud Saves (Plain English sync state)
    const bool autoSync = !m_lib || m_lib->config().autoSyncCloudSaves;
    applyCloudTileState(m_cloudSyncBadge, m_cloudSubLabel, game->appId,
                        game->installed, sessionOnline, autoSync, cloudState);

    // 3. Short, Plain-English Note (1-2 lines max, ONLY when helpful; ZERO developer/stack dumps!)
    QString noteText = downloadSummary.trimmed();
    bool isDownloadNote = !noteText.isEmpty();
    bool isUnlikelyInfoBox = false;
    if (noteText.isEmpty() && game->hardwareTest.isTested()) {
        noteText = formatPlayerStageNote(*game);
    } else if (noteText.isEmpty() && !game->hardwareTest.isTested() &&
               game->compatStatus == CompatTestStatus::UnlikelyPlayable) {
        isUnlikelyInfoBox = true;
        QString reason = game->feasibility.reasonSummary.trimmed();
        const int parenIdx = reason.indexOf(QStringLiteral(" (exceeds"));
        if (parenIdx > 0)
            reason = reason.left(parenIdx).trimmed();
        if (reason.startsWith(QLatin1String("Min: ")))
            reason = QStringLiteral("Requires ") + reason.mid(5);
        noteText = reason.isEmpty()
                       ? QStringLiteral("Heavy PC requirements — may not run smoothly on Duo Lite.")
                       : QStringLiteral("May not run smoothly on Duo Lite · %1").arg(reason);
    }

    if (!noteText.isEmpty()) {
        if (isUnlikelyInfoBox) {
            m_notesLabel->setStyleSheet(QStringLiteral(
                "color: #FED7AA; background: rgba(124,45,18,0.44); border: 1px solid rgba(244,132,95,0.55);"
                "border-radius: 13px; padding: 12px 16px; font-size: 14px; font-weight: 600;"));
        } else if (isDownloadNote) {
            m_notesLabel->setStyleSheet(QStringLiteral(
                "color: #BAE6FD; background: rgba(27,79,114,0.38); border: 1px solid rgba(102,192,244,0.45);"
                "border-radius: 13px; padding: 12px 16px; font-size: 14px; font-weight: 600;"));
        } else {
            m_notesLabel->setStyleSheet(QStringLiteral(
                "color: #CBD5E1; background: rgba(15,23,42,0.56); border: 1px solid rgba(148,163,184,0.16);"
                "border-radius: 13px; padding: 12px 16px; font-size: 14px; font-weight: 500;"));
        }
        m_notesLabel->setText(noteText);
        m_notesLabel->show();
    } else {
        m_notesLabel->hide();
    }

    if (changedGame) {
        m_heroBackdrop = QPixmap();
        const QPixmap cachedBox = m_lib ? m_lib->cachedArtwork(game->id, false, QSize(300, 450)) : QPixmap();
        if (!cachedBox.isNull())
            m_coverLabel->setPixmap(roundStageCoverPixmap(cachedBox, m_coverLabel->size()));
        else
            m_coverLabel->setPixmap(renderCoverPlaceholder(game, m_coverLabel->size()));

        const QPixmap cachedHero = m_lib ? m_lib->cachedArtwork(game->id, true, QSize(600, 338)) : QPixmap();
        if (!cachedHero.isNull())
            m_heroBackdrop = cachedHero;

        if (m_lib) {
            if (cachedBox.isNull())
                m_lib->requestArtwork(*game, false, QSize(300, 450));
            if (cachedHero.isNull())
                m_lib->requestArtwork(*game, true, QSize(600, 338));
        }
        update();
    }
}

void SteamStageWindow::setArtworkPixmap(const QString &gameId, bool hero, const QPixmap &pm) {
    if (gameId != m_currentGameId || pm.isNull() || isShowingLoginGate())
        return;
    if (hero) {
        // Pre-baked 600x338 smooth multi-pass blurred + vignette hero backdrop (ZERO pixelation!)
        if (pm.width() >= 320) {
            m_heroBackdrop = pm;
            update();
        }
    } else if (pm.width() >= 200) {
        // Pre-baked 300x450 crisp HiDPI stage cover — clipped cleanly to rounded border!
        m_coverLabel->setPixmap(roundStageCoverPixmap(pm, m_coverLabel->size()));
    }
}

void SteamStageWindow::updateCloudSyncBadge(quint32 appId, const CloudGameState &state) {
    if (appId == 0 || appId != m_currentAppId)
        return;
    const bool autoSync = !m_lib || m_lib->config().autoSyncCloudSaves;
    applyCloudTileState(m_cloudSyncBadge, m_cloudSubLabel, appId,
                        m_currentGameInstalled, m_currentSessionOnline, autoSync, &state);
}

void SteamStageWindow::showRunningOverlay(const SteamGameEntry &game, const RuntimeTelemetry &tel, qint64 elapsedSec) {
    if (!isOskDocked())
        m_rootStack->setCurrentWidget(m_runningPage);
    m_preOskPage = m_runningPage;

    m_runTitleLabel->setText(QStringLiteral("▶  %1").arg(game.title));
    m_runBackendLabel->setText(QStringLiteral("%1  ·  %2")
                                   .arg(formatPerformancePresetPrimary(game.launchCfg),
                                        resolutionKey(game.launchCfg.resolution)));
    const QString fpsStr = tel.liveGameFpsAvailable
                               ? QStringLiteral("%1 FPS").arg(static_cast<int>(std::lround(tel.fps)))
                               : QStringLiteral("Playing");
    m_runTelemetryLabel->setText(QStringLiteral("%1  ·  Session %2")
                                     .arg(fpsStr,
                                          duoshared::formatDuration(static_cast<double>(elapsedSec))));
}

void SteamStageWindow::showToast(const QString &text, int durationMs) {
    if (m_toast)
        m_toast->showToast(text, durationMs);
}

void SteamStageWindow::dockDeckForOsk(QWidget *deckContent) {
    if (!m_oskDock || !deckContent)
        return;
    if (m_rootStack && m_rootStack->currentWidget() != m_oskDock)
        m_preOskPage = m_rootStack->currentWidget();
    m_oskDock->dockWidget(deckContent);
    m_rootStack->setCurrentWidget(m_oskDock);
}

void SteamStageWindow::undockDeckFromOsk(QLayout *originalLayout, QWidget *originalParent) {
    if (!m_oskDock || !m_oskDock->isDocked())
        return;
    m_oskDock->undockWidget(originalLayout, originalParent);
    if (m_preOskPage && m_rootStack->indexOf(m_preOskPage) >= 0)
        m_rootStack->setCurrentWidget(m_preOskPage);
    else
        m_rootStack->setCurrentWidget(m_gatePage);
}

bool SteamStageWindow::isOskDocked() const {
    return m_oskDock && m_oskDock->isDocked();
}

void SteamStageWindow::closeEvent(QCloseEvent *event) {
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void SteamStageWindow::paintEvent(QPaintEvent *event) {
    QWidget *cur = m_rootStack ? m_rootStack->currentWidget() : nullptr;
    if (cur != m_browsePage && cur != m_gatePage) {
        QWidget::paintEvent(event);
        return;
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    if (cur == m_browsePage && !m_heroBackdrop.isNull()) {
        // Draw pre-baked 600x338 smooth blurred + vignette hero cleanly stretched to 1200x675
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawPixmap(rect(), m_heroBackdrop);
        p.fillRect(rect(), QColor(6, 10, 18, 52));
    } else {
        QLinearGradient bg(0, 0, width(), height());
        if (m_themeMode == duoshared::ThemeMode::SoftDark) {
            bg.setColorAt(0.0, QColor(27, 31, 42));
            bg.setColorAt(1.0, QColor(22, 25, 34));
        } else {
            bg.setColorAt(0.0, QColor(19, 27, 46));
            bg.setColorAt(1.0, QColor(15, 23, 42));
        }
        p.fillRect(rect(), bg);
    }

    QRadialGradient glow(width() * 0.18, height() * 0.15, width() * 0.55);
    glow.setColorAt(0.0, QColor(102, 192, 244, 42));
    glow.setColorAt(1.0, QColor(0, 0, 0, 0));
    p.fillRect(rect(), glow);
}

// ---------------------------------------------------------------------------
// SteamDeckWindow (DP-1 Bottom Screen — strictly inside 800x520 zero-clipping!)
// ---------------------------------------------------------------------------

SteamDeckWindow::SteamDeckWindow(SteamLibrary *lib,
                                 SteamAuthDepotManager *authDepot,
                                 SteamStageWindow *stage,
                                 QWidget *parent)
    : QWidget(parent),
      m_lib(lib),
      m_authDepot(authDepot),
      m_cloudMgr(new SteamCloudManager(lib, authDepot, this)),
      m_stage(stage),
      m_inputBridge(new PcInputBridge(this, false)), // Deferred uinput init (P5A)
      m_gamepad(new duoshared::DuoGamepad(this)),
      m_inhibitor(new duoshared::DuoScreenInhibitor(QStringLiteral("DuoSteam"), this)),
      m_oskWatcher(new duoshared::DuoOskWatcher(this)) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoSteam Deck"));

    const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR", QStringLiteral("/tmp"));
    m_liveTelemetryFile = runtimeDir + QStringLiteral("/duosteam-active.json");

    buildRootShell();
    applyThemeAll();

    // Shared DuoDarkTrackpadOverlay (0/255 DP-1 backlight off after idle in-game)
    m_darkTrackpad = new duoshared::DuoDarkTrackpadOverlay(this);
    m_darkTrackpad->setHapticsEnabled(m_lib ? m_lib->config().hapticsEnabled : true);
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpadOverlay::wakeUiRequested, this, [this]() {
        resetInGameIdleTimer();
        if (m_stage)
            m_stage->showToast(QStringLiteral("Screen Awake"), 1400);
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpadOverlay::pageStepRequested, this, [this](int delta) {
        if (m_inputBridge && isGameRunning())
            m_inputBridge->clickMouseButton(delta < 0 ? PcInputBridge::MouseButton::Left : PcInputBridge::MouseButton::Right);
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpadOverlay::smoothScrollDelta, this, [this](double dyPx) {
        if (!m_inputBridge || !isGameRunning())
            return;
        m_darkScrollAccum += dyPx;
        constexpr double kStepPx = 22.0;
        const int notches = static_cast<int>(m_darkScrollAccum / kStepPx);
        if (notches != 0) {
            m_darkScrollAccum -= notches * kStepPx;
            m_inputBridge->scrollWheel(-notches);
        }
    });

    // OSK watcher for interactive DSI-1 docking when duo-kbd opens on DP-1
    m_oskWatcher->attachBottomWindow(this);
    connect(m_oskWatcher, &duoshared::DuoOskWatcher::keyboardVisibilityChanged,
            this, &SteamDeckWindow::onOskVisibilityChanged);
    if (m_stage) {
        connect(m_stage, &SteamStageWindow::hideKeyboardRequested, this, []() {
            duoshared::DuoOskWatcher::hideOsk();
        });
    }

    // Wire Library signals (decoupled themeChanged vs lightweight configChanged!)
    if (m_lib) {
        connect(m_lib, &SteamLibrary::libraryChanged, this, [this]() {
            updateLoginGateOfflineButton();
            if (!isLockedBehindLoginGate() && m_tabBuilt[TabLibrary])
                refreshLibraryList();
        });
        connect(m_lib, &SteamLibrary::accountChanged, this, [this]() {
            if (!isLockedBehindLoginGate()) {
                if (m_tabBuilt[TabSettings])
                    refreshSettingsUi();
                if (m_tabBuilt[TabLibrary])
                    onSelectedGameChanged();
            }
        });
        connect(m_lib, &SteamLibrary::themeChanged, this, [this](const QString &) {
            applyThemeAll();
            if (m_tabBuilt[TabSettings])
                refreshSettingsUi();
        });
        connect(m_lib, &SteamLibrary::configChanged, this, &SteamDeckWindow::syncConfigBehaviorOnly);
        connect(m_lib, &SteamLibrary::artworkReady, this, [this](const QString &gameId, bool hero, const QPixmap &pm) {
            if (isLockedBehindLoginGate())
                return;
            if (m_stage)
                m_stage->setArtworkPixmap(gameId, hero, pm);
            if (!hero && m_gameModel)
                m_gameModel->notifyArtworkReady(gameId);
        });
        connect(m_lib, &SteamLibrary::installedScanFinished, this, [this](int discovered, int updated) {
            if (isLockedBehindLoginGate())
                return;
            if (m_tabBuilt[TabLibrary])
                refreshLibraryList();
            triggerRealSteamWarmPoolIfNeeded();
            if (m_stage && (discovered > 0 || updated > 0)) {
                m_stage->showToast(QStringLiteral("Scan complete: %1 new, %2 updated").arg(discovered).arg(updated), 2200);
            }
        });
        connect(m_lib, &SteamLibrary::feasibilityProgress, this, &SteamDeckWindow::updateFeasibilityProgressUi);
        m_lastHideUnlikely = m_lib->config().hideUnlikelyPlayable;
    }

    // Wire QR-Only SteamAuthDepotManager signals
    if (m_authDepot) {
        connect(m_authDepot, &SteamAuthDepotManager::qrChallengeReady, this, [this](const QrAuthChallenge &ch) {
            m_qrExpiresAtEpochMs = ch.expiresAtEpochMs;
            const int remSec = (m_qrExpiresAtEpochMs > 0)
                                   ? std::max(0, static_cast<int>((m_qrExpiresAtEpochMs - QDateTime::currentMSecsSinceEpoch()) / 1000LL))
                                   : 120;
            m_gateSubStack->setCurrentIndex(1);
            m_deckQrWidget->setChallenge(ch);
            m_deckQrStatusLabel->clear();
            m_deckQrStatusLabel->hide();
            m_deckQrCountdownLabel->setText(formatCountdown(remSec));
            if (m_stage)
                m_stage->setQrChallenge(ch, QString(), remSec);
            if (m_qrCountdownTimer && !m_qrCountdownTimer->isActive())
                m_qrCountdownTimer->start();
        });
        connect(m_authDepot, &SteamAuthDepotManager::qrChallengeExpired, this, [this]() {
            if (m_qrCountdownTimer)
                m_qrCountdownTimer->stop();
            const QString msg = QStringLiteral("QR code expired");
            m_deckQrStatusLabel->setText(msg);
            m_deckQrStatusLabel->show();
            m_deckQrCountdownLabel->setText(QStringLiteral("Expired"));
            if (m_stage)
                m_stage->showLoginGate(true, msg, 0);
        });
        connect(m_authDepot, &SteamAuthDepotManager::authStatusChanged, this, [this](bool ok, const QString &msg) {
            if (ok) {
                m_offlineBypassActive = false;
                if (m_qrCountdownTimer)
                    m_qrCountdownTimer->stop();
                syncAuthGateState(true);
                if (m_stage)
                    m_stage->showToast(msg, 2200);
            } else {
                const QString effectiveMsg =
                    (!msg.trimmed().isEmpty() || (m_authDepot && m_authDepot->isQrAuthInProgress()))
                        ? msg
                        : (m_authDepot ? m_authDepot->sessionNotice() : QString());
                m_gateStatusLabel->setText(effectiveMsg);
                m_gateStatusLabel->setVisible(!effectiveMsg.trimmed().isEmpty());
                if (m_deckQrStatusLabel) {
                    m_deckQrStatusLabel->setText(msg);
                    m_deckQrStatusLabel->setVisible(!msg.trimmed().isEmpty());
                }
                if (m_stage && isLockedBehindLoginGate()) {
                    m_stage->showLoginGate(m_gateSubStack->currentIndex() == 1,
                                           m_gateSubStack->currentIndex() == 1 ? msg : effectiveMsg,
                                           m_qrExpiresAtEpochMs > 0
                                               ? std::max(0, static_cast<int>((m_qrExpiresAtEpochMs - QDateTime::currentMSecsSinceEpoch()) / 1000LL))
                                               : -1);
                }
            }
        });
        connect(m_authDepot, &SteamAuthDepotManager::signedOut, this, &SteamDeckWindow::handleSignOutCleanup);
        connect(m_authDepot, &SteamAuthDepotManager::sessionExpired, this, [this](const QString &reason) {
            handleSignOutCleanup();
            const QString msg = reason.trimmed().isEmpty()
                                    ? (m_authDepot ? m_authDepot->sessionNotice().trimmed() : QString())
                                    : reason.trimmed();
            m_gateStatusLabel->setText(msg);
            m_gateStatusLabel->setVisible(!msg.isEmpty());
            if (m_stage) {
                m_stage->showLoginGate(false, msg);
                if (!msg.isEmpty())
                    m_stage->showToast(msg, 3000);
            }
        });
        connect(m_authDepot, &SteamAuthDepotManager::queueChanged, this, [this]() {
            if (!isLockedBehindLoginGate() && m_tabBuilt[TabDownloads])
                refreshDownloadsList();
        });
        connect(m_authDepot, &SteamAuthDepotManager::keepAwakeStateChanged, this, [this]() {
            if (!isLockedBehindLoginGate() && m_tabBuilt[TabDownloads])
                refreshDownloadsList();
        });
        connect(m_authDepot, &SteamAuthDepotManager::librarySyncFinished, this, [this](bool ok, int count, const QString &msg) {
            if (isLockedBehindLoginGate())
                return;
            if (ok && m_lib) {
                m_lib->scanInstalledFoldersAsync();
                if (m_lib->config().autoScreenSpecs)
                    m_lib->startFeasibilityScreening();
            }
            if (m_tabBuilt[TabLibrary])
                refreshLibraryList();
            if (m_tabBuilt[TabSettings])
                refreshSettingsUi();
            if (m_stage)
                m_stage->showToast(ok ? QStringLiteral("Synced %1 Steam games").arg(count) : msg, 2400);
        });
        connect(m_authDepot, &SteamAuthDepotManager::downloadCompleted, this,
                [this](quint32 appId, const QString &, const QString &) {
                    if (isLockedBehindLoginGate())
                        return;
                    if (m_tabBuilt[TabLibrary])
                        refreshLibraryList();
                    if (m_tabBuilt[TabDownloads])
                        refreshDownloadsList();
                    if (m_stage)
                        m_stage->showToast(QStringLiteral("Installed Steam App %1!").arg(appId), 2600);
                });
        connect(m_authDepot, &SteamAuthDepotManager::downloadFailed, this,
                [this](quint32 appId, const QString &errMsg) {
                    if (m_stage)
                        m_stage->showToast(QStringLiteral("App %1: %2").arg(appId).arg(errMsg), 3200);
                });
    }

    // Wire Automatic Bidirectional Steam Cloud Sync Engine (Stage 2B)
    if (m_cloudMgr) {
        connect(m_cloudMgr, &SteamCloudManager::syncStarted, this,
                [this](quint32 appId, SteamCloudManager::SyncMode mode) {
                    m_activeCloudSyncMode = mode;
                    const SteamGameEntry *g = m_lib ? m_lib->findByAppId(appId) : nullptr;
                    const QString name = g ? g->title : QStringLiteral("App %1").arg(appId);
                    const QString verb = (mode == SteamCloudManager::SyncMode::PostExit)
                                             ? QStringLiteral("Uploading")
                                             : QStringLiteral("Syncing");
                    showCloudSyncBanner(QStringLiteral("☁ %1 %2 saves...").arg(verb, name), 0, 0);
                    refreshCloudSyncActionGating();
                    if (m_tabBuilt[TabTuning])
                        refreshCloudStatusForSelected();
                });

        connect(m_cloudMgr, &SteamCloudManager::syncProgress, this,
                [this](quint32 appId, const QString &message, int current, int total) {
                    const SteamGameEntry *g = m_lib ? m_lib->findByAppId(appId) : nullptr;
                    const QString prefix = g ? QStringLiteral("☁ %1: ").arg(g->title) : QStringLiteral("☁ ");
                    showCloudSyncBanner(prefix + message, current, total);
                });

        connect(m_cloudMgr, &SteamCloudManager::gameCloudStateChanged, this,
                [this](quint32 appId, const CloudGameState &state) {
                    if (m_stage && !isLockedBehindLoginGate())
                        m_stage->updateCloudSyncBadge(appId, state);
                    if (m_tabBuilt[TabTuning])
                        refreshCloudStatusForSelected();
                });

        connect(m_cloudMgr, &SteamCloudManager::conflictDetected, this,
                [this](quint32 appId, const CloudConflictSummary &summary) {
                    presentCloudConflictDialog(appId, summary);
                });

        connect(m_cloudMgr, &SteamCloudManager::syncFinished, this,
                [this](quint32 appId, const CloudSyncResult &result) {
                    hideCloudSyncBanner();
                    if (m_tabBuilt[TabTuning]) {
                        refreshCloudStatusForSelected();
                        refreshSnapshotStatusForSelected();
                    }
                    if (!isLockedBehindLoginGate() && m_stage && m_cloudMgr) {
                        m_stage->updateCloudSyncBadge(appId, m_cloudMgr->cachedState(appId));
                    }

                    if (m_pendingLaunchActive && m_pendingLaunchGame.appId == appId) {
                        const SteamGameEntry toLaunch = m_pendingLaunchGame;
                        m_pendingLaunchActive = false;
                        refreshCloudSyncActionGating();

                        // Never silently launch when cancelled, conflicted, or failed with a sync error!
                        if (result.cancelled || result.status == CloudSyncStatus::Conflict) {
                            if (m_stage) {
                                m_stage->showToast(
                                    result.status == CloudSyncStatus::Conflict
                                        ? QStringLiteral("Launch cancelled — resolve Steam Cloud conflict before playing")
                                        : QStringLiteral("Launch cancelled — saves left untouched"),
                                    3200);
                            }
                            return;
                        }

                        if (result.status == CloudSyncStatus::Offline) {
                            if (m_stage)
                                m_stage->showToast(QStringLiteral("Offline — launching with local saves"), 2200);
                            startGameProcess(toLaunch);
                            return;
                        }

                        const bool syncSafeToLaunch =
                            result.ok && (result.status == CloudSyncStatus::Synced ||
                                          result.status == CloudSyncStatus::Unsupported);
                        if (!syncSafeToLaunch) {
                            if (m_stage) {
                                const bool authErr =
                                    result.message.contains(QLatin1String("EResult=15")) ||
                                    result.message.contains(QLatin1String("authentication rejected"), Qt::CaseInsensitive);
                                m_stage->showToast(
                                    authErr ? QStringLiteral("Steam session expired — re-sign in with QR to sync Cloud saves")
                                            : QStringLiteral("Cloud sync failed — launch blocked to protect saves (%1)")
                                                  .arg(result.message.isEmpty() ? QStringLiteral("try again") : result.message),
                                    4000);
                            }
                            return;
                        }

                        if (m_stage) {
                            if (result.downloadedCount > 0) {
                                m_stage->showToast(
                                    QStringLiteral("☁ Cloud saves updated (%1 file%2)")
                                        .arg(result.downloadedCount)
                                        .arg(result.downloadedCount == 1 ? QString() : QStringLiteral("s")),
                                    2200);
                            } else if (result.uploadedCount > 0) {
                                m_stage->showToast(
                                    QStringLiteral("☁ Synced %1 local save%2 to Steam Cloud")
                                        .arg(result.uploadedCount)
                                        .arg(result.uploadedCount == 1 ? QString() : QStringLiteral("s")),
                                    2200);
                            }
                        }
                        startGameProcess(toLaunch);
                        return;
                    }

                    refreshCloudSyncActionGating();

                    if (m_stage && !m_destroying && !isLockedBehindLoginGate()) {
                        const int uploadedTotal = result.uploadedCount + result.deletedCloudCount;
                        if (uploadedTotal > 0) {
                            m_stage->showToast(
                                QStringLiteral("☁ Synced %1 save change%2 to Steam Cloud")
                                    .arg(uploadedTotal)
                                    .arg(uploadedTotal == 1 ? QString() : QStringLiteral("s")),
                                2400);
                        } else if (result.downloadedCount > 0) {
                            m_stage->showToast(
                                QStringLiteral("☁ Downloaded %1 save file%2 from Steam Cloud")
                                    .arg(result.downloadedCount)
                                    .arg(result.downloadedCount == 1 ? QString() : QStringLiteral("s")),
                                2400);
                        } else if (result.status == CloudSyncStatus::PendingUpload) {
                            m_stage->showToast(QStringLiteral("Offline — saves queued for Steam Cloud upload"), 2400);
                        } else if (m_activeCloudSyncMode == SteamCloudManager::SyncMode::Manual) {
                            if (result.status == CloudSyncStatus::Synced && result.ok)
                                m_stage->showToast(QStringLiteral("☁ Steam Cloud saves up to date"), 2000);
                            else if (result.status == CloudSyncStatus::Unsupported)
                                m_stage->showToast(QStringLiteral("Steam Cloud not configured for this title"), 2200);
                            else if (result.status == CloudSyncStatus::Offline)
                                m_stage->showToast(QStringLiteral("Steam Cloud offline"), 2200);
                            else if (!result.cancelled && !result.message.isEmpty())
                                m_stage->showToast(QStringLiteral("Steam Cloud: %1").arg(result.message), 2800);
                        } else if (result.status == CloudSyncStatus::Error && !result.message.isEmpty()) {
                            m_stage->showToast(QStringLiteral("Steam Cloud: %1").arg(result.message), 2800);
                        }
                    }
                });
    }

    // Context-aware Gamepad Router (STRICTLY locked out while behind Hard Login Gate!)
    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button btn) {
        using B = duoshared::DuoGamepad::Button;
        if (isLockedBehindLoginGate()) {
            // ONLY allow South (A) to press Show QR Code / Refresh QR and East (B) to Cancel QR
            if (btn == B::South) {
                if (m_gateSubStack->currentIndex() == 0 && m_showQrBtn)
                    m_showQrBtn->click();
                else if (m_gateSubStack->currentIndex() == 1 && m_refreshQrBtn)
                    m_refreshQrBtn->click();
            } else if (btn == B::East && m_gateSubStack->currentIndex() == 1 && m_cancelQrBtn) {
                m_cancelQrBtn->click();
            }
            return; // Hard gate: ZERO L1/R1 tab switching or internal actions!
        }
        if (isGameRunning())
            return; // Let the Windows game own the controller while running!
        if (m_activeConflictDialog)
            return; // Do not drive background library/tabs while conflict modal is open!
        if (m_pendingLaunchActive || (m_cloudMgr && m_cloudMgr->isSyncing()))
            return; // Do not double-launch or navigate away during active Cloud Sync!
        if (!m_tabStack)
            return;

        const int curTab = m_tabStack->currentIndex();
        if (btn == B::R1) {
            setActiveTab(static_cast<DeckTab>((curTab + 1) % 4));
            return;
        }
        if (btn == B::L1) {
            setActiveTab(static_cast<DeckTab>((curTab + 3) % 4));
            return;
        }
        if (btn == B::East && curTab != TabLibrary) {
            setActiveTab(TabLibrary);
            return;
        }
        if (curTab == TabLibrary && m_gameView && m_gameModel && m_gameModel->rowCount() > 0) {
            const int cur = m_gameView->currentIndex().isValid() ? m_gameView->currentIndex().row() : 0;
            if (btn == B::DpadDown) {
                const int next = std::min(m_gameModel->rowCount() - 1, cur + 1);
                m_gameView->setCurrentIndex(m_gameModel->index(next, 0));
            } else if (btn == B::DpadUp) {
                const int prev = std::max(0, cur - 1);
                m_gameView->setCurrentIndex(m_gameModel->index(prev, 0));
            } else if (btn == B::South && m_primaryActionBtn) {
                m_primaryActionBtn->click();
            } else if (btn == B::North && m_favBtn) {
                m_favBtn->click();
            }
        } else if (curTab == TabDownloads && m_downloadList && m_downloadList->count() > 0) {
            if (btn == B::DpadDown)
                m_downloadList->setCurrentRow(std::min(m_downloadList->count() - 1, m_downloadList->currentRow() + 1));
            else if (btn == B::DpadUp)
                m_downloadList->setCurrentRow(std::max(0, m_downloadList->currentRow() - 1));
        }
    });

    // Timers: QR countdown (1s when QR active), Telemetry (1s ONLY when running/visible!), Clock (15s), Idle Dark Trackpad
    m_qrCountdownTimer = new QTimer(this);
    m_qrCountdownTimer->setInterval(1000);
    connect(m_qrCountdownTimer, &QTimer::timeout, this, &SteamDeckWindow::updateQrCountdown);

    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setInterval(500);
    connect(m_telemetryTimer, &QTimer::timeout, this, &SteamDeckWindow::updateLiveTelemetry);
    // Do NOT start m_telemetryTimer on boot (P5A)!

    m_clockTimer = new QTimer(this);
    m_clockTimer->setInterval(15000);
    connect(m_clockTimer, &QTimer::timeout, this, &SteamDeckWindow::updateHeaderClock);

    m_idleDarkTimer = new QTimer(this);
    m_idleDarkTimer->setSingleShot(true);
    connect(m_idleDarkTimer, &QTimer::timeout, this, [this]() {
        if (isGameRunning() && m_lib && m_lib->config().autoSleepDarkTrackpad &&
            m_darkTrackpad && !m_darkTrackpad->isActive()) {
            activateDarkTrackpad();
        }
    });

    qApp->installEventFilter(this);

    // Sync initial auth state (locks to Hard QR Gate if !isSignedIn(), or hydrates Library if valid session.vault loaded)
    syncAuthGateState(false);

    // Non-blocking hardware queries after initial paint
    readTopScreenBrightness();
    readSystemVolumeAsync();
}

SteamDeckWindow::~SteamDeckWindow() {
    m_destroying = true;
    m_pendingLaunchActive = false;
    if (m_activeConflictDialog) {
        m_activeConflictDialog->disconnect(this);
        m_activeConflictDialog->close();
        m_activeConflictDialog->deleteLater();
        m_activeConflictDialog = nullptr;
    }
    if (m_cloudMgr)
        m_cloudMgr->cancelActiveSync();
    if (m_lib)
        m_lib->stopFeasibilityScreening();
    releaseHeldInputsSafely();
    if (m_volQueryProc) {
        m_volQueryProc->disconnect(this);
        if (m_volQueryProc->state() != QProcess::NotRunning) {
            m_volQueryProc->kill();
            m_volQueryProc->waitForFinished(200);
        }
    }
    if (m_darkTrackpad)
        m_darkTrackpad->deactivate(true);
    forceExitGame();
}

bool SteamDeckWindow::isOfflineBypassActive() const {
    return m_offlineBypassActive && (!m_authDepot || !m_authDepot->isSignedIn());
}

bool SteamDeckWindow::isLockedBehindLoginGate() const {
    const bool signedIn = m_authDepot && m_authDepot->isSignedIn();
    if (!signedIn && !m_offlineBypassActive)
        return true;
    return (m_authStack && m_authStack->currentWidget() == m_loginGatePage);
}

QString SteamDeckWindow::recentLaunchLogs() const {
    return QString::fromUtf8(m_logRingBuffer);
}

void SteamDeckWindow::buildRootShell() {
    auto *outerLay = new QVBoxLayout(this);
    outerLay->setContentsMargins(0, 0, 0, 0);
    outerLay->setSpacing(0);

    m_outerStack = new QStackedWidget(this);
    outerLay->addWidget(m_outerStack);

    // Outer Page 0: Live Deck Container (dockable onto DSI-1 when duo-kbd opens)
    m_deckContainer = new QWidget(this);
    m_deckContainerLayout = new QVBoxLayout(m_deckContainer);
    m_deckContainerLayout->setContentsMargins(0, 0, 0, 0);
    m_deckContainerLayout->setSpacing(0);

    m_deckRoot = new QWidget(m_deckContainer);
    auto *rootLay = new QVBoxLayout(m_deckRoot);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(0);

    m_authStack = new QStackedWidget(m_deckRoot);
    m_loginGatePage = createLoginGatePane();
    m_mainShellPage = new QWidget(m_authStack); // Lazily populated when unlocked!
    m_authStack->addWidget(m_loginGatePage);
    m_authStack->addWidget(m_mainShellPage);
    m_authStack->setCurrentWidget(m_loginGatePage);
    rootLay->addWidget(m_authStack);

    m_deckContainerLayout->addWidget(m_deckRoot);
    m_outerStack->addWidget(m_deckContainer);

    // Outer Page 1: Clean AMOLED backdrop while Deck is docked on DSI-1 for duo-kbd
    m_oskPlaceholder = new duoshared::DuoOskDeckPlaceholder(QStringLiteral("DuoSteam"), this);
    connect(m_oskPlaceholder, &duoshared::DuoOskDeckPlaceholder::hideKeyboardRequested, this, []() {
        duoshared::DuoOskWatcher::hideOsk();
    });
    m_outerStack->addWidget(m_oskPlaceholder);
}

QWidget *SteamDeckWindow::createLoginGatePane() {
    auto *page = new QWidget(this);
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(18, 12, 18, 14);
    lay->setSpacing(10);

    // Minimal top bar: Brand badge + Quit ONLY (ZERO tabs / navigation!)
    auto *topRow = new QHBoxLayout();
    auto *badge = new QLabel(QStringLiteral("DUOSTEAM"), page);
    badge->setStyleSheet(QStringLiteral(
        "color: #66C0F4; background: rgba(27,79,114,0.45); border: 1px solid #66C0F4;"
        "border-radius: 10px; padding: 5px 14px; font-size: 13px; font-weight: 800;"));
    m_gateQuitBtn = new QPushButton(QStringLiteral("✕ Quit"), page);
    m_gateQuitBtn->setMinimumHeight(38);
    m_gateQuitBtn->setMaximumHeight(40);
    m_gateQuitBtn->setStyleSheet(QStringLiteral("padding: 4px 14px; font-size: 13px; font-weight: 700;"));
    connect(m_gateQuitBtn, &QPushButton::clicked, this, &SteamDeckWindow::quitRequested);
    topRow->addWidget(badge);
    topRow->addStretch(1);
    topRow->addWidget(m_gateQuitBtn);
    lay->addLayout(topRow);

    // Centered Gate Sub-Stack (0 = Initial Prompt + Show QR Code, 1 = Live QR Preview + Controls)
    m_gateSubStack = new QStackedWidget(page);

    // Subpage 0: Initial Sign-In Gate
    auto *initCard = new QFrame(m_gateSubStack);
    initCard->setObjectName(QStringLiteral("CardFrame"));
    auto *iLay = new QVBoxLayout(initCard);
    iLay->setContentsMargins(28, 20, 28, 20);
    iLay->setSpacing(12);
    iLay->addStretch(1);

    auto *titleLbl = new QLabel(QStringLiteral("Steam Sign-In"), initCard);
    titleLbl->setAlignment(Qt::AlignCenter);
    titleLbl->setStyleSheet(QStringLiteral("color: #F8FAFC; font-size: 28px; font-weight: 800;"));

    m_showQrBtn = new QPushButton(QStringLiteral("Show QR Code"), initCard);
    m_showQrBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_showQrBtn->setMinimumHeight(52);
    m_showQrBtn->setMaximumHeight(54);
    m_showQrBtn->setMinimumWidth(260);
    m_showQrBtn->setStyleSheet(QStringLiteral("font-size: 17px; font-weight: 800; border-radius: 12px; padding: 8px 28px;"));
    connect(m_showQrBtn, &QPushButton::clicked, this, &SteamDeckWindow::startQrSignInFlow);

    m_playOfflineBtn = new QPushButton(QStringLiteral("Play Installed (Offline)"), initCard);
    m_playOfflineBtn->setMinimumHeight(44);
    m_playOfflineBtn->setMaximumHeight(46);
    m_playOfflineBtn->setMinimumWidth(260);
    m_playOfflineBtn->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 700; border-radius: 10px; padding: 6px 22px;"));
    connect(m_playOfflineBtn, &QPushButton::clicked, this, &SteamDeckWindow::enterOfflineInstalledMode);
    m_playOfflineBtn->setVisible(m_lib && m_lib->installedCount() > 0);

    m_gateStatusLabel = new QLabel(initCard);
    m_gateStatusLabel->setAlignment(Qt::AlignCenter);
    m_gateStatusLabel->setWordWrap(true);
    m_gateStatusLabel->setStyleSheet(QStringLiteral("color: #7DD3FC; font-size: 12px; font-weight: 600;"));
    m_gateStatusLabel->hide();

    iLay->addWidget(titleLbl);
    iLay->addSpacing(4);
    iLay->addWidget(m_showQrBtn, 0, Qt::AlignHCenter);
    iLay->addWidget(m_playOfflineBtn, 0, Qt::AlignHCenter);
    iLay->addWidget(m_gateStatusLabel);
    iLay->addStretch(1);
    m_gateSubStack->addWidget(initCard);

    // Subpage 1: Compact Crisp QR Preview + Countdown + Refresh/Cancel
    auto *qrCard = new QFrame(m_gateSubStack);
    qrCard->setObjectName(QStringLiteral("CardFrame"));
    auto *qLay = new QHBoxLayout(qrCard);
    qLay->setContentsMargins(20, 14, 20, 14);
    qLay->setSpacing(20);

    m_deckQrWidget = new QrMatrixWidget(qrCard);
    m_deckQrWidget->setFixedSize(216, 216);
    qLay->addWidget(m_deckQrWidget, 0, Qt::AlignVCenter);

    auto *rightCol = new QVBoxLayout();
    rightCol->setSpacing(12);
    auto *qrHeading = new QLabel(QStringLiteral("Scan with Steam App"), qrCard);
    qrHeading->setStyleSheet(QStringLiteral("color: #F8FAFC; font-size: 20px; font-weight: 800;"));

    m_deckQrStatusLabel = new QLabel(qrCard);
    m_deckQrStatusLabel->setWordWrap(true);
    m_deckQrStatusLabel->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 13px;"));
    m_deckQrStatusLabel->hide();

    m_deckQrCountdownLabel = new QLabel(QStringLiteral("Connecting..."), qrCard);
    m_deckQrCountdownLabel->setStyleSheet(QStringLiteral(
        "color: #66C0F4; background: rgba(27,79,114,0.35); border: 1px solid #66C0F4;"
        "border-radius: 8px; padding: 6px 12px; font-size: 14px; font-weight: 800;"));

    auto *qrBtns = new QHBoxLayout();
    qrBtns->setSpacing(10);
    m_refreshQrBtn = new QPushButton(QStringLiteral("Refresh"), qrCard);
    m_refreshQrBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_refreshQrBtn->setMinimumHeight(44);
    m_refreshQrBtn->setMaximumHeight(46);
    connect(m_refreshQrBtn, &QPushButton::clicked, this, &SteamDeckWindow::startQrSignInFlow);

    m_cancelQrBtn = new QPushButton(QStringLiteral("Cancel"), qrCard);
    m_cancelQrBtn->setMinimumHeight(44);
    m_cancelQrBtn->setMaximumHeight(46);
    connect(m_cancelQrBtn, &QPushButton::clicked, this, &SteamDeckWindow::cancelQrSignInFlow);

    qrBtns->addWidget(m_refreshQrBtn, 1);
    qrBtns->addWidget(m_cancelQrBtn, 1);

    rightCol->addStretch(1);
    rightCol->addWidget(qrHeading);
    rightCol->addWidget(m_deckQrStatusLabel);
    rightCol->addWidget(m_deckQrCountdownLabel, 0, Qt::AlignLeft);
    rightCol->addSpacing(4);
    rightCol->addLayout(qrBtns);
    rightCol->addStretch(1);
    qLay->addLayout(rightCol, 1);
    m_gateSubStack->addWidget(qrCard);

    lay->addWidget(m_gateSubStack, 1);
    return page;
}

void SteamDeckWindow::ensureMainShellBuilt() {
    if (m_mainShellBuilt)
        return;
    m_mainShellBuilt = true;

    auto *shellLay = new QVBoxLayout(m_mainShellPage);
    shellLay->setContentsMargins(8, 6, 8, 6);
    shellLay->setSpacing(6);

    m_header = new duoshared::DuoHeaderBar(m_mainShellPage);
    m_header->addTab(TabLibrary, QStringLiteral("Library"));
    m_header->addTab(TabTuning, QStringLiteral("Config"));
    m_header->addTab(TabDownloads, QStringLiteral("Downloads"));
    m_header->addTab(TabSettings, QStringLiteral("Settings"));
    m_header->addTab(TabInGameTelemetry, QStringLiteral("Telemetry"));
    m_header->addTab(TabInGameControls, QStringLiteral("Controls"));
    m_header->addTab(TabInGameTrackpad, QStringLiteral("Trackpad"));
    // Theme toggle lives strictly inside Settings — ZERO theme button in the top navigation bar!
    m_header->setThemeButtonVisible(false);

    const duoshared::ThemeMode mode = duoshared::parseThemeMode(
        m_lib ? m_lib->config().themeMode : QStringLiteral("midnight"));
    m_header->setThemeMode(mode);

    connect(m_header, &duoshared::DuoHeaderBar::tabSelected, this, [this](int id) {
        setActiveTab(static_cast<DeckTab>(id));
    });
    connect(m_header, &duoshared::DuoHeaderBar::quitClicked, this, &SteamDeckWindow::quitRequested);
    shellLay->addWidget(m_header);

    m_tabStack = new QStackedWidget(m_mainShellPage);
    m_tabStack->setMinimumWidth(0);
    m_tabStack->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
    for (int i = 0; i < 7; ++i) {
        m_tabPlaceholders[i] = new QWidget(m_tabStack);
        m_tabStack->addWidget(m_tabPlaceholders[i]);
    }
    shellLay->addWidget(m_tabStack, 1);

    // Hydrate Library tab immediately; defer Config/Downloads/Settings/Telemetry/Controls/Trackpad until first visit!
    ensureTabBuilt(TabLibrary);
    updateHeaderMode();
    updateHeaderClock();
    if (m_clockTimer && !m_clockTimer->isActive())
        m_clockTimer->start();
}

void SteamDeckWindow::ensureTabBuilt(DeckTab tab) {
    const int idx = static_cast<int>(tab);
    if (idx < 0 || idx >= 7 || m_tabBuilt[idx] || !m_tabStack)
        return;

    QWidget *pane = nullptr;
    switch (tab) {
    case TabLibrary:         pane = createLibraryPane(); break;
    case TabTuning:          pane = createTuningPane(); break;
    case TabDownloads:       pane = createDownloadsPane(); break;
    case TabSettings:        pane = createSettingsPane(); break;
    case TabInGameTelemetry: pane = createInGameTelemetryPane(); break;
    case TabInGameControls:  pane = createInGameControlsPane(); break;
    case TabInGameTrackpad:  pane = createInGameTrackpadPane(); break;
    }
    if (!pane)
        return;

    QWidget *oldPh = m_tabPlaceholders[idx];
    m_tabStack->insertWidget(idx, pane);
    if (oldPh) {
        m_tabStack->removeWidget(oldPh);
        oldPh->deleteLater();
        m_tabPlaceholders[idx] = nullptr;
    }
    m_tabBuilt[idx] = true;
}

void SteamDeckWindow::updateLoginGateOfflineButton() {
    if (m_playOfflineBtn)
        m_playOfflineBtn->setVisible(m_lib && m_lib->installedCount() > 0);
}

void SteamDeckWindow::enterOfflineInstalledMode() {
    if (!m_lib || m_lib->installedCount() <= 0)
        return;
    if (m_qrCountdownTimer)
        m_qrCountdownTimer->stop();
    if (m_authDepot && m_authDepot->isQrAuthInProgress())
        m_authDepot->cancelQrAuth();
    m_offlineBypassActive = true;
    m_activeFilter = QStringLiteral("installed");
    syncAuthGateState(false);
    if (m_stage)
        m_stage->showToast(QStringLiteral("Offline Mode — playing installed games"), 2200);
}

void SteamDeckWindow::returnToLoginGateForSignIn() {
    m_offlineBypassActive = false;
    syncAuthGateState(false);
}

void SteamDeckWindow::syncAuthGateState(bool triggerPostLoginSync) {
    const bool signedIn = m_authDepot && m_authDepot->isSignedIn();
    if (signedIn)
        m_offlineBypassActive = false;

    if (!signedIn && !m_offlineBypassActive) {
        updateLoginGateOfflineButton();
        m_authStack->setCurrentWidget(m_loginGatePage);
        if (m_gateStatusLabel && m_gateStatusLabel->text().trimmed().isEmpty() &&
            m_authDepot && !m_authDepot->sessionNotice().trimmed().isEmpty()) {
            m_gateStatusLabel->setText(m_authDepot->sessionNotice());
            m_gateStatusLabel->show();
        }
        if (m_clockTimer)
            m_clockTimer->stop();
        updateTelemetryTimerGating();
        if (m_stage) {
            const bool qrOn = m_authDepot && m_authDepot->isQrAuthInProgress();
            m_stage->showLoginGate(qrOn,
                                   qrOn ? m_deckQrStatusLabel->text() : m_gateStatusLabel->text());
        }
        return;
    }

    ensureMainShellBuilt();
    m_authStack->setCurrentWidget(m_mainShellPage);
    if (m_gateSubStack)
        m_gateSubStack->setCurrentIndex(0);
    if (m_qrCountdownTimer)
        m_qrCountdownTimer->stop();

    if (m_filterAllBtn)
        m_filterAllBtn->setChecked(m_activeFilter == QLatin1String("all"));
    if (m_filterInstalledBtn)
        m_filterInstalledBtn->setChecked(m_activeFilter == QLatin1String("installed"));
    if (m_filterFavsBtn)
        m_filterFavsBtn->setChecked(m_activeFilter == QLatin1String("favorites"));
    if (m_filterLocalBtn)
        m_filterLocalBtn->setChecked(m_activeFilter == QLatin1String("local"));
    if (m_offlineBannerFrame)
        m_offlineBannerFrame->setVisible(isOfflineBypassActive());

    updateHeaderMode();
    setActiveTab(TabLibrary);
    refreshLibraryList();
    if (m_tabBuilt[TabSettings])
        refreshSettingsUi();

    if (m_lib && !m_initialScanTriggered) {
        m_initialScanTriggered = true;
        m_lib->scanInstalledFoldersAsync();
    }
    if (signedIn && m_lib && m_lib->config().autoScreenSpecs && m_lib->totalCount() > 0)
        m_lib->startFeasibilityScreening();
    if (signedIn && triggerPostLoginSync && m_authDepot && m_lib && m_lib->totalCount() == 0)
        m_authDepot->syncOwnedLibrary();
    triggerRealSteamWarmPoolIfNeeded();
}

void SteamDeckWindow::startQrSignInFlow() {
    if (!m_authDepot)
        return;
    m_qrExpiresAtEpochMs = 0;
    m_gateSubStack->setCurrentIndex(1);
    m_deckQrWidget->clearChallenge(QStringLiteral("Connecting..."));
    m_deckQrStatusLabel->clear();
    m_deckQrStatusLabel->hide();
    m_deckQrCountdownLabel->setText(QStringLiteral("Connecting..."));
    if (m_stage)
        m_stage->showLoginGate(true, QString(), -1);
    m_authDepot->beginQrAuth();
}

void SteamDeckWindow::cancelQrSignInFlow() {
    if (m_qrCountdownTimer)
        m_qrCountdownTimer->stop();
    if (m_authDepot)
        m_authDepot->cancelQrAuth();
    m_qrExpiresAtEpochMs = 0;
    m_gateSubStack->setCurrentIndex(0);
    m_gateStatusLabel->clear();
    m_gateStatusLabel->hide();
    if (m_stage)
        m_stage->showLoginGate(false, QString());
}

void SteamDeckWindow::updateQrCountdown() {
    if (!m_authDepot || !m_authDepot->isQrAuthInProgress() || m_qrExpiresAtEpochMs <= 0) {
        if (m_qrCountdownTimer)
            m_qrCountdownTimer->stop();
        return;
    }
    const int remSec = std::max(0, static_cast<int>((m_qrExpiresAtEpochMs - QDateTime::currentMSecsSinceEpoch()) / 1000LL));
    const QString txt = formatCountdown(remSec);
    if (m_deckQrCountdownLabel)
        m_deckQrCountdownLabel->setText(txt);
    if (m_stage && m_stage->isShowingLoginGate())
        m_stage->showLoginGate(true, m_deckQrStatusLabel ? m_deckQrStatusLabel->text() : QString(), remSec);
}

void SteamDeckWindow::handleSignOutCleanup() {
    m_pendingLaunchActive = false;
    if (m_activeConflictDialog) {
        m_activeConflictDialog->disconnect(this);
        m_activeConflictDialog->close();
        m_activeConflictDialog->deleteLater();
        m_activeConflictDialog = nullptr;
    }
    if (m_cloudMgr)
        m_cloudMgr->cancelActiveSync();
    hideCloudSyncBanner();
    if (m_lib)
        m_lib->stopFeasibilityScreening();
    releaseHeldInputsSafely();
    if (isGameRunning())
        forceExitGame();
    if (m_qrCountdownTimer)
        m_qrCountdownTimer->stop();
    if (m_clockTimer)
        m_clockTimer->stop();
    if (m_telemetryTimer)
        m_telemetryTimer->stop();

    m_selectedGameId.clear();
    m_initialScanTriggered = false;
    m_offlineBypassActive = false;
    if (m_gameModel)
        m_gameModel->clear();
    if (m_downloadList)
        m_downloadList->clear();
    if (m_offlineBannerFrame)
        m_offlineBannerFrame->hide();

    // Preserve any active sessionNotice (e.g. genuine session expiry) so signedOut() never hides m_gateStatusLabel!
    const QString notice = m_authDepot ? m_authDepot->sessionNotice().trimmed() : QString();
    m_gateSubStack->setCurrentIndex(0);
    m_gateStatusLabel->setText(notice);
    m_gateStatusLabel->setVisible(!notice.isEmpty());
    updateLoginGateOfflineButton();
    m_authStack->setCurrentWidget(m_loginGatePage);
    if (m_stage)
        m_stage->showLoginGate(false, notice);
}

// ---------------------------------------------------------------------------
// Tab 0: Virtual Library Pane (QListView + 120ms debounce + viewport cover priority)
// ---------------------------------------------------------------------------

QWidget *SteamDeckWindow::createLibraryPane() {
    auto *w = new QWidget(this);
    auto *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(6);

    auto makeFilterBtn = [&](const QString &label, const QString &mode) {
        auto *btn = new QPushButton(label, w);
        btn->setCheckable(true);
        btn->setMinimumHeight(36);
        btn->setMaximumHeight(40);
        btn->setStyleSheet(QStringLiteral("padding: 4px 10px; font-size: 12px; font-weight: 700;"));
        connect(btn, &QPushButton::clicked, this, [this, mode]() {
            m_activeFilter = mode;
            m_filterAllBtn->setChecked(mode == QLatin1String("all"));
            m_filterInstalledBtn->setChecked(mode == QLatin1String("installed"));
            m_filterFavsBtn->setChecked(mode == QLatin1String("favorites"));
            m_filterLocalBtn->setChecked(mode == QLatin1String("local"));
            refreshLibraryList();
        });
        return btn;
    };

    m_filterAllBtn = makeFilterBtn(QStringLiteral("All"), QStringLiteral("all"));
    m_filterInstalledBtn = makeFilterBtn(QStringLiteral("Installed"), QStringLiteral("installed"));
    m_filterFavsBtn = makeFilterBtn(QStringLiteral("★"), QStringLiteral("favorites"));
    m_filterLocalBtn = makeFilterBtn(QStringLiteral("Local"), QStringLiteral("local"));
    m_filterAllBtn->setChecked(true);

    m_searchDebounceTimer = new QTimer(this);
    m_searchDebounceTimer->setSingleShot(true);
    m_searchDebounceTimer->setInterval(120);
    connect(m_searchDebounceTimer, &QTimer::timeout, this, &SteamDeckWindow::refreshLibraryList);

    m_artViewportTimer = new QTimer(this);
    m_artViewportTimer->setSingleShot(true);
    m_artViewportTimer->setInterval(40);
    connect(m_artViewportTimer, &QTimer::timeout, this, &SteamDeckWindow::requestVisibleRowArtwork);

    m_searchEdit = new QLineEdit(w);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search games..."));
    m_searchEdit->setMinimumHeight(36);
    m_searchEdit->setMaximumHeight(40);
    m_searchEdit->setClearButtonEnabled(true);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this]() {
        if (m_searchDebounceTimer)
            m_searchDebounceTimer->start();
    });

    m_addExeBtn = new QPushButton(QStringLiteral("+ Local"), w);
    m_addExeBtn->setMinimumHeight(36);
    m_addExeBtn->setMaximumHeight(40);
    m_addExeBtn->setStyleSheet(QStringLiteral("padding: 4px 10px; font-size: 12px; font-weight: 700;"));
    connect(m_addExeBtn, &QPushButton::clicked, this, [this]() {
        const QString startDir = m_lib ? m_lib->config().activeInstallRoot() : QDir::homePath();
        const QString file = QFileDialog::getOpenFileName(
            this, QStringLiteral("Select Game Executable"), startDir,
            QStringLiteral("Executables (*.exe *.EXE);;All Files (*)"));
        if (!file.isEmpty() && m_lib) {
            const SteamGameEntry added = m_lib->addLocalExeGame(file);
            m_selectedGameId = added.id;
            refreshLibraryList();
            if (m_stage)
                m_stage->showToast(QStringLiteral("Added %1").arg(added.title), 2000);
        }
    });

    topRow->addWidget(m_filterAllBtn);
    topRow->addWidget(m_filterInstalledBtn);
    topRow->addWidget(m_filterFavsBtn);
    topRow->addWidget(m_filterLocalBtn);
    topRow->addWidget(m_searchEdit, 1);
    topRow->addWidget(m_addExeBtn);
    lay->addLayout(topRow);

    // Virtual QListView + Model + Custom Delegate (O(1) uniform rows, zero GUI scaling!)
    m_gameModel = new SteamGameListModel(m_lib, w);
    m_gameDelegate = new SteamGameItemDelegate(m_lib, w);
    m_gameView = new QListView(w);
    m_gameView->setModel(m_gameModel);
    m_gameView->setItemDelegate(m_gameDelegate);
    m_gameView->setUniformItemSizes(true);
    m_gameView->setSelectionMode(QAbstractItemView::SingleSelection);
    m_gameView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_gameView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_gameView->setStyleSheet(QStringLiteral(
        "QListView { background: transparent; border: 1px solid #1A2232; border-radius: 10px; padding: 3px; outline: none; }"));
    duoshared::enableTouchScroll(m_gameView);

    connect(m_gameView->selectionModel(), &QItemSelectionModel::currentRowChanged,
            this, [this](const QModelIndex &, const QModelIndex &) { onSelectedGameChanged(); });
    connect(m_gameView, &QListView::doubleClicked, this, [this](const QModelIndex &) {
        if (m_primaryActionBtn)
            m_primaryActionBtn->click();
    });
    connect(m_gameView->verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int) {
        if (m_artViewportTimer)
            m_artViewportTimer->start();
    });
    lay->addWidget(m_gameView, 1);

    // Slim non-skippable 36px collapsible Steam Cloud Sync Banner (hidden when idle)
    m_cloudBannerFrame = new QFrame(w);
    m_cloudBannerFrame->setObjectName(QStringLiteral("CloudSyncBanner"));
    m_cloudBannerFrame->setFixedHeight(36);
    m_cloudBannerFrame->setStyleSheet(QStringLiteral(
        "#CloudSyncBanner { background: rgba(14,32,54,0.92); border: 1px solid #38BDF8; border-radius: 9px; }"));
    auto *cbLay = new QHBoxLayout(m_cloudBannerFrame);
    cbLay->setContentsMargins(10, 3, 10, 3);
    cbLay->setSpacing(10);

    m_cloudBannerLabel = new QLabel(QStringLiteral("☁ Syncing saves..."), m_cloudBannerFrame);
    m_cloudBannerLabel->setStyleSheet(QStringLiteral(
        "color: #BAE6FD; font-size: 12px; font-weight: 700; background: transparent; border: none;"));
    m_cloudBannerProgress = new QProgressBar(m_cloudBannerFrame);
    m_cloudBannerProgress->setFixedWidth(120);
    m_cloudBannerProgress->setFixedHeight(10);
    m_cloudBannerProgress->setTextVisible(false);
    m_cloudBannerProgress->setRange(0, 0);

    cbLay->addWidget(m_cloudBannerLabel, 1);
    cbLay->addWidget(m_cloudBannerProgress);
    m_cloudBannerFrame->hide();
    lay->addWidget(m_cloudBannerFrame);

    // Slim 44px Offline Installed Mode banner with one-tap "Sign In with Steam" button (hidden when signed in)
    m_offlineBannerFrame = new QFrame(w);
    m_offlineBannerFrame->setObjectName(QStringLiteral("OfflineModeBanner"));
    m_offlineBannerFrame->setFixedHeight(44);
    m_offlineBannerFrame->setStyleSheet(QStringLiteral(
        "#OfflineModeBanner { background: rgba(30,41,59,0.92); border: 1px solid #F59E0B; border-radius: 9px; }"));
    auto *obLay = new QHBoxLayout(m_offlineBannerFrame);
    obLay->setContentsMargins(12, 4, 8, 4);
    obLay->setSpacing(10);

    auto *obLbl = new QLabel(QStringLiteral("Offline Mode — Playing installed games"), m_offlineBannerFrame);
    obLbl->setStyleSheet(QStringLiteral(
        "color: #FCD34D; font-size: 12px; font-weight: 700; background: transparent; border: none;"));
    m_offlineSignInBtn = new QPushButton(QStringLiteral("Sign In with Steam"), m_offlineBannerFrame);
    m_offlineSignInBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_offlineSignInBtn->setFixedHeight(32);
    m_offlineSignInBtn->setStyleSheet(QStringLiteral(
        "padding: 0px 14px; font-size: 12px; font-weight: 800; border-radius: 7px;"));
    connect(m_offlineSignInBtn, &QPushButton::clicked, this, &SteamDeckWindow::returnToLoginGateForSignIn);

    obLay->addWidget(obLbl, 1);
    obLay->addWidget(m_offlineSignInBtn, 0, Qt::AlignVCenter);
    m_offlineBannerFrame->setVisible(isOfflineBypassActive());
    lay->addWidget(m_offlineBannerFrame);

    // Bottom tactile action strip (strictly inside 800x520)
    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(8);

    m_primaryActionBtn = new QPushButton(QStringLiteral("▶ Play"), w);
    m_primaryActionBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_primaryActionBtn->setMinimumHeight(42);
    m_primaryActionBtn->setMaximumHeight(44);
    connect(m_primaryActionBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib || m_selectedGameId.isEmpty())
            return;
        const SteamGameEntry *g = m_lib->findById(m_selectedGameId);
        if (!g)
            return;
        if (g->installed) {
            launchGame(*g);
        } else if (isOfflineBypassActive()) {
            if (m_stage)
                m_stage->showToast(QStringLiteral("Sign in with Steam to install games"), 2200);
            returnToLoginGateForSignIn();
        } else if (m_authDepot && g->appId > 0) {
            m_authDepot->enqueueDownload(g->appId, g->title);
            setActiveTab(TabDownloads);
            if (m_stage)
                m_stage->showToast(QStringLiteral("Queued: %1").arg(g->title), 2200);
        }
    });

    m_tuneJumpBtn = new QPushButton(QStringLiteral("⚙ Config"), w);
    m_tuneJumpBtn->setMinimumHeight(42);
    m_tuneJumpBtn->setMaximumHeight(44);
    connect(m_tuneJumpBtn, &QPushButton::clicked, this, [this]() {
        setActiveTab(TabTuning);
    });

    m_favBtn = new QPushButton(QStringLiteral("★ Fav"), w);
    m_favBtn->setMinimumHeight(42);
    m_favBtn->setMaximumHeight(44);
    connect(m_favBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib || m_selectedGameId.isEmpty())
            return;
        if (const SteamGameEntry *g = m_lib->findById(m_selectedGameId))
            m_lib->setFavorite(g->id, !g->favorite);
    });

    m_libraryStatusLabel = new QLabel(QStringLiteral("0 games"), w);
    m_libraryStatusLabel->setStyleSheet(QStringLiteral("color: #8B95A7; font-size: 11px; font-weight: 600;"));
    m_libraryStatusLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    actRow->addWidget(m_primaryActionBtn, 2);
    actRow->addWidget(m_tuneJumpBtn, 1);
    actRow->addWidget(m_favBtn, 1);
    actRow->addWidget(m_libraryStatusLabel, 3);
    lay->addLayout(actRow);
    return w;
}

// ---------------------------------------------------------------------------
// Tab 1: Per-Game Config, PE Auto-Profile, Alternate EXE, Snapshots & Logs
// ---------------------------------------------------------------------------

QWidget *SteamDeckWindow::createTuningPane() {
    auto *w = new QWidget(this);
    auto *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // Pinned Header Strip: Title + Profile pill + Verify + Logs
    auto *hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(6);
    m_tuningHeaderLabel = new QLabel(QStringLiteral("Game Config"), w);
    m_tuningHeaderLabel->setStyleSheet(QStringLiteral(
        "color: #66C0F4; background: #0B1220; border: 1px solid #1E3A5F; border-radius: 9px;"
        "padding: 5px 10px; font-size: 12px; font-weight: 800;"));
    m_tuningPePill = new QLabel(w);
    m_tuningPePill->setStyleSheet(QStringLiteral(
        "color: #E9D5FF; background: rgba(168,85,247,0.18); border: 1px solid #A855F7; border-radius: 9px;"
        "padding: 5px 9px; font-size: 11px; font-weight: 700;"));
    m_tuningPePill->hide();

    m_verifyGameBtn = new QPushButton(QStringLiteral("✓ Verify"), w);
    m_verifyGameBtn->setMinimumHeight(34);
    m_verifyGameBtn->setMaximumHeight(36);
    m_verifyGameBtn->setStyleSheet(QStringLiteral("padding: 3px 10px; font-size: 12px; font-weight: 700;"));
    connect(m_verifyGameBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib || !m_authDepot || m_selectedGameId.isEmpty())
            return;
        const SteamGameEntry *g = m_lib->findById(m_selectedGameId);
        if (!g || g->appId == 0)
            return;
        m_authDepot->verifyGame(g->appId, g->title, g->installDir);
        setActiveTab(TabDownloads);
        if (m_stage)
            m_stage->showToast(QStringLiteral("Verifying %1...").arg(g->title), 2200);
    });

    m_viewLogsBtn = new QPushButton(QStringLiteral("Logs"), w);
    m_viewLogsBtn->setMinimumHeight(34);
    m_viewLogsBtn->setMaximumHeight(36);
    m_viewLogsBtn->setStyleSheet(QStringLiteral("padding: 3px 10px; font-size: 12px; font-weight: 700;"));
    connect(m_viewLogsBtn, &QPushButton::clicked, this, &SteamDeckWindow::showLogsDialog);

    hdrRow->addWidget(m_tuningHeaderLabel, 2);
    hdrRow->addWidget(m_tuningPePill, 2);
    hdrRow->addWidget(m_verifyGameBtn);
    hdrRow->addWidget(m_viewLogsBtn);
    lay->addLayout(hdrRow);

    // Touch-scrollable Config Area (guarantees ZERO clipping inside 800x520!)
    auto *scroll = new QScrollArea(w);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    duoshared::enableTouchScroll(scroll);

    auto *scrollContent = new QWidget(scroll);
    scrollContent->setObjectName(QStringLiteral("ScrollContent"));
    auto *scLay = new QVBoxLayout(scrollContent);
    scLay->setContentsMargins(0, 0, 4, 0);
    scLay->setSpacing(6);

    auto *gridCard = new QFrame(scrollContent);
    gridCard->setObjectName(QStringLiteral("CardFrame"));
    auto *grid = new QGridLayout(gridCard);
    grid->setContentsMargins(10, 6, 10, 6);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(4);

    auto addComboField = [&](int row, int col, const QString &labelText, const QStringList &items) -> QComboBox * {
        auto *box = new QVBoxLayout();
        box->setSpacing(1);
        auto *lbl = new QLabel(labelText, gridCard);
        lbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 10px; font-weight: 800;"));
        auto *cb = new QComboBox(gridCard);
        cb->addItems(items);
        cb->setMinimumHeight(34);
        cb->setMaximumHeight(36);
        duoshared::enableTouchCombo(cb);
        box->addWidget(lbl);
        box->addWidget(cb);
        grid->addLayout(box, row, col);
        return cb;
    };

    // Compatibility mode (with automatic 64-bit indicator)
    {
        auto *cpuBox = new QVBoxLayout();
        cpuBox->setSpacing(1);
        auto *lbl = new QLabel(QStringLiteral("COMPATIBILITY"), gridCard);
        lbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 10px; font-weight: 800;"));
        m_cpuCombo = new QComboBox(gridCard);
        m_cpuCombo->addItems({cpuBackendLabel(CpuBackend::Box64Tuned),
                              cpuBackendLabel(CpuBackend::Box64Safe),
                              cpuBackendLabel(CpuBackend::FexEmu)});
        m_cpuCombo->setMinimumHeight(34);
        m_cpuCombo->setMaximumHeight(36);
        duoshared::enableTouchCombo(m_cpuCombo);

        m_cpuLockedLabel = new QLabel(QStringLiteral("Auto (64-bit)"), gridCard);
        m_cpuLockedLabel->setMinimumHeight(34);
        m_cpuLockedLabel->setMaximumHeight(36);
        m_cpuLockedLabel->setStyleSheet(QStringLiteral(
            "color: #7DD3FC; background: rgba(27,79,114,0.34); border: 1px solid #1E3A5F;"
            "border-radius: 9px; padding: 4px 10px; font-size: 12px; font-weight: 700;"));
        m_cpuLockedLabel->hide();

        cpuBox->addWidget(lbl);
        cpuBox->addWidget(m_cpuCombo);
        cpuBox->addWidget(m_cpuLockedLabel);
        grid->addLayout(cpuBox, 0, 0);
    }

    m_gpuCombo = addComboField(0, 1, QStringLiteral("GRAPHICS"), {});
    m_gpuCombo->addItem(graphicsBackendLabel(GraphicsBackend::DxvkMainline), static_cast<int>(GraphicsBackend::DxvkMainline));
    m_gpuCombo->addItem(graphicsBackendLabel(GraphicsBackend::WineD3dGl), static_cast<int>(GraphicsBackend::WineD3dGl));
    m_gpuCombo->addItem(graphicsBackendLabel(GraphicsBackend::Native), static_cast<int>(GraphicsBackend::Native));
    m_gpuCombo->addItem(graphicsBackendLabel(GraphicsBackend::DxvkSarek), static_cast<int>(GraphicsBackend::DxvkSarek));
    m_resCombo = addComboField(1, 0, QStringLiteral("RESOLUTION"),
                               {resolutionLabel(ResolutionPreset::Res540p),
                                resolutionLabel(ResolutionPreset::Res576p),
                                resolutionLabel(ResolutionPreset::Res675p),
                                resolutionLabel(ResolutionPreset::Res720p)});
    m_windowModeCombo = addComboField(1, 1, QStringLiteral("WINDOW MODE"),
                                      {windowModeLabel(WindowMode::BorderlessFullscreen),
                                       windowModeLabel(WindowMode::Windowed)});
    m_fpsCombo = addComboField(2, 0, QStringLiteral("FPS CAP"),
                               {fpsCapLabel(FpsCap::Fps30),
                                fpsCapLabel(FpsCap::Fps40),
                                fpsCapLabel(FpsCap::Fps60),
                                fpsCapLabel(FpsCap::FpsOff)});
    m_steamModeCombo = addComboField(2, 1, QStringLiteral("STEAM MODE"),
                                     {steamModeLabel(SteamMode::LowRamShim),
                                      steamModeLabel(SteamMode::RealSteam),
                                      steamModeLabel(SteamMode::None)});
    m_exeCombo = addComboField(3, 0, QStringLiteral("EXECUTABLE"), {});
    connect(m_exeCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (!m_lib || m_selectedGameId.isEmpty() || idx < 0)
            return;
        const QString path = m_exeCombo->itemData(idx).toString();
        if (!path.isEmpty() && m_lib->setGameExecutable(m_selectedGameId, path)) {
            refreshTuningFields();
            onSelectedGameChanged();
            if (m_stage)
                m_stage->showToast(QStringLiteral("Executable set: %1").arg(QFileInfo(path).fileName()), 1800);
        }
    });
    m_faceLayoutCombo = addComboField(3, 1, QStringLiteral("FACE BUTTONS"),
                                      {gamepadFaceLayoutLabel(GamepadFaceLayout::GlobalDefault),
                                       gamepadFaceLayoutLabel(GamepadFaceLayout::MatchLabels),
                                       gamepadFaceLayoutLabel(GamepadFaceLayout::XboxPositional),
                                       gamepadFaceLayoutLabel(GamepadFaceLayout::SwapABOnly),
                                       gamepadFaceLayoutLabel(GamepadFaceLayout::Custom)});

    scLay->addWidget(gridCard);

    // 2x2 Vector DuoToggleCheckBox Hardware & Runtime Flags (White ✓ ON / Red ✕ OFF!)
    auto *toggleCard = new QFrame(scrollContent);
    toggleCard->setObjectName(QStringLiteral("CardFrame"));
    auto *tGrid = new QGridLayout(toggleCard);
    tGrid->setContentsMargins(10, 4, 10, 4);
    tGrid->setHorizontalSpacing(10);
    tGrid->setVerticalSpacing(2);

    m_a73PinCheck = new DuoToggleCheckBox(QStringLiteral("Performance Cores"), toggleCard);
    m_shaderCacheCheck = new DuoToggleCheckBox(QStringLiteral("Shader Cache"), toggleCard);
    m_mangohudCheck = new DuoToggleCheckBox(QStringLiteral("FPS Overlay"), toggleCard);
    m_steamlessCheck = new DuoToggleCheckBox(QStringLiteral("DRM Compatibility"), toggleCard);
    m_drsCheck = new DuoToggleCheckBox(QStringLiteral("Adaptive DRS (Match FPS Target)"), toggleCard);
    m_a73PinCheck->setChecked(true);
    m_shaderCacheCheck->setChecked(true);
    m_mangohudCheck->setChecked(true);
    m_steamlessCheck->setChecked(true);
    m_drsCheck->setChecked(false);

    tGrid->addWidget(m_a73PinCheck, 0, 0);
    tGrid->addWidget(m_shaderCacheCheck, 0, 1);
    tGrid->addWidget(m_mangohudCheck, 1, 0);
    tGrid->addWidget(m_steamlessCheck, 1, 1);
    tGrid->addWidget(m_drsCheck, 2, 0, 1, 2);
    scLay->addWidget(toggleCard);

    // Honest Hardware Compatibility Test Card (auto-filled from last MangoHud session!)
    auto *compatCard = new QFrame(scrollContent);
    compatCard->setObjectName(QStringLiteral("CardFrame"));
    auto *cLay = new QVBoxLayout(compatCard);
    cLay->setContentsMargins(10, 6, 10, 6);
    cLay->setSpacing(5);

    auto *cTop = new QHBoxLayout();
    cTop->setSpacing(8);
    auto *cTitle = new QLabel(QStringLiteral("HARDWARE TEST STATUS"), compatCard);
    cTitle->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 10px; font-weight: 800;"));
    m_testMetricsLabel = new QLabel(QStringLiteral("Untested on this device"), compatCard);
    m_testMetricsLabel->setStyleSheet(QStringLiteral("color: #7DD3FC; font-size: 11px; font-weight: 700;"));
    m_testMetricsLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_testMetricsLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_testMetricsLabel->setMinimumWidth(0);
    cTop->addWidget(cTitle);
    cTop->addWidget(m_testMetricsLabel, 1);
    cLay->addLayout(cTop);

    auto *cRow = new QHBoxLayout();
    cRow->setSpacing(8);
    m_testStatusCombo = new QComboBox(compatCard);
    m_testStatusCombo->addItem(compatTestStatusLabel(CompatTestStatus::Untested), static_cast<int>(CompatTestStatus::Untested));
    m_testStatusCombo->addItem(compatTestStatusLabel(CompatTestStatus::Verified), static_cast<int>(CompatTestStatus::Verified));
    m_testStatusCombo->addItem(compatTestStatusLabel(CompatTestStatus::Playable), static_cast<int>(CompatTestStatus::Playable));
    m_testStatusCombo->addItem(compatTestStatusLabel(CompatTestStatus::Issues), static_cast<int>(CompatTestStatus::Issues));
    m_testStatusCombo->addItem(compatTestStatusLabel(CompatTestStatus::Unsupported), static_cast<int>(CompatTestStatus::Unsupported));
    m_testStatusCombo->setMinimumHeight(36);
    m_testStatusCombo->setMaximumHeight(38);
    m_testStatusCombo->setMinimumWidth(148);
    duoshared::enableTouchCombo(m_testStatusCombo);

    m_testNotesEdit = new QLineEdit(compatCard);
    m_testNotesEdit->setPlaceholderText(QStringLiteral("Optional test notes (e.g. smooth 60fps)..."));
    m_testNotesEdit->setMinimumHeight(36);
    m_testNotesEdit->setMaximumHeight(38);

    m_saveTestBtn = new QPushButton(QStringLiteral("Save Test"), compatCard);
    m_saveTestBtn->setMinimumHeight(36);
    m_saveTestBtn->setMaximumHeight(38);
    connect(m_saveTestBtn, &QPushButton::clicked, this, &SteamDeckWindow::saveHardwareTestFromUi);

    cRow->addWidget(m_testStatusCombo);
    cRow->addWidget(m_testNotesEdit, 1);
    cRow->addWidget(m_saveTestBtn);
    cLay->addLayout(cRow);
    scLay->addWidget(compatCard);

    // Save Backups & Steam Cloud Sync Card
    auto *snapCard = new QFrame(scrollContent);
    snapCard->setObjectName(QStringLiteral("CardFrame"));
    auto *snapLay = new QHBoxLayout(snapCard);
    snapLay->setContentsMargins(10, 6, 10, 6);
    snapLay->setSpacing(8);

    auto *snapInfoCol = new QVBoxLayout();
    snapInfoCol->setContentsMargins(0, 0, 0, 0);
    snapInfoCol->setSpacing(2);

    m_snapshotStatusLabel = new QLabel(QStringLiteral("Save Backups: 0"), snapCard);
    m_snapshotStatusLabel->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 12px; font-weight: 700;"));
    m_snapshotStatusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_snapshotStatusLabel->setMinimumWidth(0);
    m_cloudStatusLabel = new QLabel(QStringLiteral("Cloud: Not synced yet"), snapCard);
    m_cloudStatusLabel->setStyleSheet(QStringLiteral("color: #7DD3FC; font-size: 11px; font-weight: 700;"));
    m_cloudStatusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_cloudStatusLabel->setMinimumWidth(0);
    snapInfoCol->addWidget(m_snapshotStatusLabel);
    snapInfoCol->addWidget(m_cloudStatusLabel);

    m_cloudSyncBtn = new QPushButton(QStringLiteral("☁ Sync"), snapCard);
    m_cloudSyncBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_cloudSyncBtn->setMinimumHeight(44);
    m_cloudSyncBtn->setMaximumHeight(44);
    m_cloudSyncBtn->setStyleSheet(QStringLiteral("padding: 4px 12px; font-size: 12px; font-weight: 800;"));
    connect(m_cloudSyncBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib || !m_cloudMgr || m_selectedGameId.isEmpty())
            return;
        const SteamGameEntry *g = m_lib->findById(m_selectedGameId);
        if (!g || g->appId == 0)
            return;
        if (!m_authDepot || !m_authDepot->isSignedIn()) {
            if (m_stage)
                m_stage->showToast(QStringLiteral("Sign in to Steam to sync Cloud saves"), 2200);
            return;
        }
        m_cloudMgr->syncGame(*g, SteamCloudManager::SyncMode::Manual);
    });

    m_snapshotNowBtn = new QPushButton(QStringLiteral("Backup Now"), snapCard);
    m_snapshotNowBtn->setMinimumHeight(44);
    m_snapshotNowBtn->setMaximumHeight(44);
    connect(m_snapshotNowBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib || m_selectedGameId.isEmpty())
            return;
        if (const SteamGameEntry *g = m_lib->findById(m_selectedGameId))
            triggerSaveSnapshotAsync(*g, QStringLiteral("manual"), true);
    });

    m_restoreSnapBtn = new QPushButton(QStringLiteral("Restore"), snapCard);
    m_restoreSnapBtn->setMinimumHeight(44);
    m_restoreSnapBtn->setMaximumHeight(44);
    connect(m_restoreSnapBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib || m_selectedGameId.isEmpty() || (m_cloudMgr && m_cloudMgr->isSyncing()))
            return;
        const SteamGameEntry *g = m_lib->findById(m_selectedGameId);
        if (!g)
            return;
        const auto snaps = SaveSnapshotter::listSnapshots(g->id);
        if (snaps.isEmpty()) {
            if (m_stage)
                m_stage->showToast(QStringLiteral("No save backups found"), 2200);
            return;
        }
        const QString pfx = resolvePrefixDirForGame(*g, m_lib->config());
        QString err;
        const bool ok = SaveSnapshotter::restoreSnapshot(snaps.first(), pfx, &err);
        if (m_stage) {
            m_stage->showToast(ok ? QStringLiteral("Save backup restored")
                                  : QStringLiteral("Restore failed: %1").arg(err), 2600);
        }
    });

    snapLay->addLayout(snapInfoCol, 1);
    snapLay->addWidget(m_cloudSyncBtn);
    snapLay->addWidget(m_snapshotNowBtn);
    snapLay->addWidget(m_restoreSnapBtn);
    scLay->addWidget(snapCard);

    // Advanced Launch Arguments & Custom Env Vars (touch-scrollable below primary controls)
    auto *advCard = new QFrame(scrollContent);
    advCard->setObjectName(QStringLiteral("CardFrame"));
    auto *advGrid = new QGridLayout(advCard);
    advGrid->setContentsMargins(10, 6, 10, 6);
    advGrid->setHorizontalSpacing(12);
    advGrid->setVerticalSpacing(4);

    auto *argsCol = new QVBoxLayout();
    argsCol->setSpacing(2);
    auto *argsLbl = new QLabel(QStringLiteral("LAUNCH ARGUMENTS"), advCard);
    argsLbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 10px; font-weight: 800;"));
    m_launchArgsEdit = new QLineEdit(advCard);
    m_launchArgsEdit->setPlaceholderText(QStringLiteral("-windowed"));
    m_launchArgsEdit->setMinimumHeight(36);
    m_launchArgsEdit->setMaximumHeight(38);
    argsCol->addWidget(argsLbl);
    argsCol->addWidget(m_launchArgsEdit);
    advGrid->addLayout(argsCol, 0, 0);

    auto *envCol = new QVBoxLayout();
    envCol->setSpacing(2);
    auto *envLbl = new QLabel(QStringLiteral("ENVIRONMENT"), advCard);
    envLbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 10px; font-weight: 800;"));
    m_envVarsEdit = new QLineEdit(advCard);
    m_envVarsEdit->setPlaceholderText(QStringLiteral("KEY=VALUE"));
    m_envVarsEdit->setMinimumHeight(36);
    m_envVarsEdit->setMaximumHeight(38);
    envCol->addWidget(envLbl);
    envCol->addWidget(m_envVarsEdit);
    advGrid->addLayout(envCol, 0, 1);
    scLay->addWidget(advCard);

    scroll->setWidget(scrollContent);
    lay->addWidget(scroll, 1);

    // Pinned Bottom Save/Play Bar (always visible inside 800x520!)
    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);
    m_saveTuningBtn = new QPushButton(QStringLiteral("Save"), w);
    m_saveTuningBtn->setMinimumHeight(42);
    m_saveTuningBtn->setMaximumHeight(44);
    connect(m_saveTuningBtn, &QPushButton::clicked, this, [this]() { saveCurrentTuningFromUi(false); });

    m_saveLaunchBtn = new QPushButton(QStringLiteral("▶ Save && Play"), w);
    m_saveLaunchBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_saveLaunchBtn->setMinimumHeight(42);
    m_saveLaunchBtn->setMaximumHeight(44);
    connect(m_saveLaunchBtn, &QPushButton::clicked, this, [this]() { saveCurrentTuningFromUi(true); });

    m_resetTuningBtn = new QPushButton(QStringLiteral("Reset"), w);
    m_resetTuningBtn->setMinimumHeight(42);
    m_resetTuningBtn->setMaximumHeight(44);
    connect(m_resetTuningBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib || m_selectedGameId.isEmpty())
            return;
        GameLaunchConfig def = m_lib->config().globalDefaultLaunch;
        if (const SteamGameEntry *g = m_lib->findById(m_selectedGameId)) {
            if (g->binaryProfile.valid)
                PeInspector::applyRecommendations(def, g->binaryProfile);
            const HardwareTestRecord &rec = g->hardwareTest;
            if (rec.source == QLatin1String("bundled")) {
                if (!rec.ledgerBackend.isEmpty())
                    def.graphicsBackend = parseGraphicsBackend(rec.ledgerBackend);
                if (!rec.ledgerCpu.isEmpty())
                    def.cpuBackend = parseCpuBackend(rec.ledgerCpu);
                if (!rec.ledgerSteamMode.isEmpty())
                    def.steamMode = parseSteamMode(rec.ledgerSteamMode);
                if (!rec.ledgerRes.isEmpty()) {
                    const QString lowRes = rec.ledgerRes.trimmed().toLower();
                    if (lowRes.contains(QLatin1String("540")) || lowRes.contains(QLatin1String("576")) ||
                        lowRes.contains(QLatin1String("675")) || lowRes.contains(QLatin1String("720"))) {
                        def.resolution = parseResolutionPreset(lowRes);
                    }
                }
                if (rec.ledgerFpsCap >= 0)
                    def.fpsCap = parseFpsCap(rec.ledgerFpsCap);
                if (!rec.ledgerDrsMode.isEmpty())
                    def.drsMode = parseDrsMode(rec.ledgerDrsMode);
                if (!rec.ledgerFaceButtonLayout.isEmpty())
                    def.faceButtonLayout = parseGamepadFaceLayout(rec.ledgerFaceButtonLayout);
            }
            if (g->appId == 1761390u) {
                if (rec.source != QLatin1String("bundled") || rec.ledgerDrsMode.isEmpty())
                    def.drsMode = DrsMode::Auto;
                if (rec.source != QLatin1String("bundled") || rec.ledgerSteamMode.isEmpty())
                    def.steamMode = SteamMode::RealSteam;
                if (def.faceButtonLayout == GamepadFaceLayout::GlobalDefault)
                    def.faceButtonLayout = GamepadFaceLayout::XboxPositional;
            }
        }
        def.customButtonMap.clear();
        def.controllerProfileName.clear();
        m_lib->updateLaunchConfig(m_selectedGameId, def);
        refreshTuningFields();
        onSelectedGameChanged();
    });

    btnRow->addWidget(m_saveTuningBtn, 1);
    btnRow->addWidget(m_saveLaunchBtn, 2);
    btnRow->addWidget(m_resetTuningBtn, 1);
    lay->addLayout(btnRow);
    return w;
}

// ---------------------------------------------------------------------------
// Tab 2: Persistent Depot Downloads Queue Pane
// ---------------------------------------------------------------------------

QWidget *SteamDeckWindow::createDownloadsPane() {
    auto *w = new QWidget(this);
    auto *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(8);
    m_keepAwakePill = new QLabel(QStringLiteral("Keep-Awake: Standby"), w);
    m_keepAwakePill->setStyleSheet(QStringLiteral(
        "color: #94A3B8; background: #0B111C; border: 1px solid #263248; border-radius: 9px;"
        "padding: 5px 10px; font-size: 12px; font-weight: 700;"));
    m_downloaderBinPill = new QLabel(w);
    m_downloaderBinPill->setStyleSheet(QStringLiteral(
        "color: #FCD34D; background: rgba(245,158,11,0.16); border: 1px solid #F59E0B; border-radius: 9px;"
        "padding: 5px 10px; font-size: 12px; font-weight: 700;"));
    m_downloaderBinPill->hide();
    topRow->addWidget(m_keepAwakePill, 1);
    topRow->addWidget(m_downloaderBinPill);
    lay->addLayout(topRow);

    m_downloadList = new QListWidget(w);
    m_downloadList->setSpacing(3);
    duoshared::enableTouchScroll(m_downloadList);
    lay->addWidget(m_downloadList, 1);

    m_activeDlProgress = new QProgressBar(w);
    m_activeDlProgress->setRange(0, 1000);
    m_activeDlProgress->setValue(0);
    m_activeDlProgress->setFixedHeight(26);
    m_activeDlProgress->setStyleSheet(QStringLiteral(
        "QProgressBar { background: #0B1220; color: #F8FAFC; border: 1px solid #263248; "
        "font-size: 12px; font-weight: 800; text-align: center; border-radius: 7px; }"
        "QProgressBar::chunk { background: #2563EB; border-radius: 6px; }"));
    m_activeDlProgress->setFormat(QStringLiteral("Idle"));
    lay->addWidget(m_activeDlProgress);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);

    auto selectedJobId = [this]() -> QString {
        QListWidgetItem *it = m_downloadList ? m_downloadList->currentItem() : nullptr;
        return it ? it->data(Qt::UserRole).toString() : QString();
    };

    m_dlPauseBtn = new QPushButton(QStringLiteral("⏸ Pause"), w);
    m_dlPauseBtn->setMinimumHeight(40);
    m_dlPauseBtn->setMaximumHeight(42);
    connect(m_dlPauseBtn, &QPushButton::clicked, this, [this, selectedJobId]() {
        if (m_authDepot)
            m_authDepot->pauseDownload(selectedJobId());
    });

    m_dlResumeBtn = new QPushButton(QStringLiteral("▶ Resume"), w);
    m_dlResumeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_dlResumeBtn->setMinimumHeight(40);
    m_dlResumeBtn->setMaximumHeight(42);
    connect(m_dlResumeBtn, &QPushButton::clicked, this, [this, selectedJobId]() {
        if (m_authDepot)
            m_authDepot->resumeDownload(selectedJobId());
    });

    m_dlCancelBtn = new QPushButton(QStringLiteral("✕ Cancel"), w);
    m_dlCancelBtn->setObjectName(QStringLiteral("DangerButton"));
    m_dlCancelBtn->setMinimumHeight(40);
    m_dlCancelBtn->setMaximumHeight(42);
    connect(m_dlCancelBtn, &QPushButton::clicked, this, [this, selectedJobId]() {
        if (m_authDepot)
            m_authDepot->cancelDownload(selectedJobId());
    });

    m_dlClearBtn = new QPushButton(QStringLiteral("Clear Done"), w);
    m_dlClearBtn->setMinimumHeight(40);
    m_dlClearBtn->setMaximumHeight(42);
    connect(m_dlClearBtn, &QPushButton::clicked, this, [this]() {
        if (m_authDepot)
            m_authDepot->clearFinishedDownloads();
    });

    btnRow->addWidget(m_dlPauseBtn, 1);
    btnRow->addWidget(m_dlResumeBtn, 1);
    btnRow->addWidget(m_dlCancelBtn, 1);
    btnRow->addWidget(m_dlClearBtn, 1);
    lay->addLayout(btnRow);
    return w;
}

// ---------------------------------------------------------------------------
// Tab 3: Settings & Session Pane (QR-Only Session Card + DuoToggleCheckBox)
//   ZERO password / username / 2FA / WebAPI key inputs!
//   Strictly fits inside 800x520 with zero clipping!
// ---------------------------------------------------------------------------

QWidget *SteamDeckWindow::createSettingsPane() {
    auto *w = new QWidget(this);
    auto *cols = new QHBoxLayout(w);
    cols->setContentsMargins(0, 0, 0, 0);
    cols->setSpacing(10);

    // Left Card: Authenticated Steam Session + Storage / SD Root + Top Brightness
    auto *leftCard = new QFrame(w);
    leftCard->setObjectName(QStringLiteral("CardFrame"));
    auto *lLay = new QVBoxLayout(leftCard);
    lLay->setContentsMargins(10, 8, 10, 8);
    lLay->setSpacing(7);

    auto *accHeading = new QLabel(QStringLiteral("ACCOUNT"), leftCard);
    accHeading->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 10px; font-weight: 800;"));
    lLay->addWidget(accHeading);

    m_sessionPersonaLabel = new QLabel(QStringLiteral("Signed in"), leftCard);
    m_sessionPersonaLabel->setWordWrap(true);
    m_sessionPersonaLabel->setStyleSheet(QStringLiteral("color: #F8FAFC; font-size: 15px; font-weight: 800;"));
    lLay->addWidget(m_sessionPersonaLabel);

    m_sessionStatusPill = new QLabel(QStringLiteral("● Online"), leftCard);
    m_sessionStatusPill->setStyleSheet(QStringLiteral(
        "color: #86EFAC; background: rgba(34,197,94,0.16); border: 1px solid #22C55E;"
        "border-radius: 8px; padding: 4px 10px; font-size: 11px; font-weight: 700;"));
    lLay->addWidget(m_sessionStatusPill);

    auto *sessBtns = new QHBoxLayout();
    sessBtns->setSpacing(6);
    m_syncLibBtn = new QPushButton(QStringLiteral("Sync Library"), leftCard);
    m_syncLibBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_syncLibBtn->setMinimumHeight(38);
    m_syncLibBtn->setMaximumHeight(40);
    connect(m_syncLibBtn, &QPushButton::clicked, this, [this]() {
        if (m_authDepot)
            m_authDepot->syncOwnedLibrary();
    });

    m_signOutBtn = new QPushButton(QStringLiteral("Sign Out"), leftCard);
    m_signOutBtn->setObjectName(QStringLiteral("DangerButton"));
    m_signOutBtn->setMinimumHeight(38);
    m_signOutBtn->setMaximumHeight(40);
    connect(m_signOutBtn, &QPushButton::clicked, this, [this]() {
        if (m_authDepot && m_authDepot->isSignedIn()) {
            m_authDepot->signOut();
        } else {
            returnToLoginGateForSignIn();
        }
    });
    sessBtns->addWidget(m_syncLibBtn, 3);
    sessBtns->addWidget(m_signOutBtn, 2);
    lLay->addLayout(sessBtns);

    m_scanFolderBtn = new QPushButton(QStringLiteral("Scan Games"), leftCard);
    m_scanFolderBtn->setMinimumHeight(38);
    m_scanFolderBtn->setMaximumHeight(40);
    connect(m_scanFolderBtn, &QPushButton::clicked, this, [this]() {
        if (m_lib) {
            m_lib->scanInstalledFoldersAsync();
            if (m_stage)
                m_stage->showToast(QStringLiteral("Scanning game folders..."), 1800);
        }
    });
    lLay->addWidget(m_scanFolderBtn);

    // Storage Selector
    auto *sdTitle = new QLabel(QStringLiteral("STORAGE"), leftCard);
    sdTitle->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 10px; font-weight: 800;"));
    lLay->addWidget(sdTitle);

    m_sdRootCombo = new QComboBox(leftCard);
    m_sdRootCombo->setMinimumHeight(36);
    m_sdRootCombo->setMaximumHeight(38);
    duoshared::enableTouchCombo(m_sdRootCombo);
    connect(m_sdRootCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (!m_lib || idx < 0)
            return;
        DuoSteamConfig c = m_lib->config();
        c.sdLibraryRoot = m_sdRootCombo->itemData(idx).toString();
        m_lib->setConfig(c);
        refreshSettingsUi();
    });
    lLay->addWidget(m_sdRootCombo);

    m_useSdCheck = new DuoToggleCheckBox(QStringLiteral("Install to SD Card"), leftCard);
    connect(m_useSdCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (!m_lib)
            return;
        DuoSteamConfig c = m_lib->config();
        c.useSdForNewInstalls = checked;
        m_lib->setConfig(c);
        refreshSettingsUi();
    });
    lLay->addWidget(m_useSdCheck);

    m_storageFreeLabel = new QLabel(QStringLiteral("-- free"), leftCard);
    m_storageFreeLabel->setStyleSheet(QStringLiteral("color: #64748B; font-size: 11px; font-weight: 600;"));
    lLay->addWidget(m_storageFreeLabel);

    // Top Screen Brightness Slider
    auto *brRow = new QHBoxLayout();
    brRow->setSpacing(6);
    auto *brLbl = new QLabel(QStringLiteral("☀ Brightness"), leftCard);
    brLbl->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 12px; font-weight: 700;"));
    m_settingsBrightSlider = new duoshared::TouchSlider(Qt::Horizontal, leftCard);
    m_settingsBrightSlider->setRange(5, 100);
    m_settingsBrightSlider->setValue(m_cachedBrightnessPct);
    m_settingsBrightVal = new QLabel(QStringLiteral("%1%").arg(m_cachedBrightnessPct), leftCard);
    m_settingsBrightVal->setFixedWidth(38);
    m_settingsBrightVal->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_settingsBrightSlider, &QSlider::valueChanged, this, [this](int v) {
        m_cachedBrightnessPct = v;
        m_settingsBrightVal->setText(QStringLiteral("%1%").arg(v));
        if (m_brightSlider) {
            const QSignalBlocker b(m_brightSlider);
            m_brightSlider->setValue(v);
            if (m_brightValLabel)
                m_brightValLabel->setText(QStringLiteral("%1%").arg(v));
        }
        writeTopScreenBrightness(v);
    });
    brRow->addWidget(brLbl);
    brRow->addWidget(m_settingsBrightSlider, 1);
    brRow->addWidget(m_settingsBrightVal);
    lLay->addLayout(brRow);
    lLay->addStretch(1);

    // Right Card: Preferences & About (ALL DuoToggleCheckBox — White ✓ ON / Red ✕ OFF!)
    auto *rightCard = new QFrame(w);
    rightCard->setObjectName(QStringLiteral("CardFrame"));
    auto *rOuter = new QVBoxLayout(rightCard);
    rOuter->setContentsMargins(8, 8, 8, 8);
    rOuter->setSpacing(6);

    auto *rTopRow = new QHBoxLayout();
    auto *cfgTitle = new QLabel(QStringLiteral("SETTINGS"), rightCard);
    cfgTitle->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 10px; font-weight: 800;"));
    m_themeToggleBtn = new QPushButton(QStringLiteral("Theme: Midnight Slate"), rightCard);
    m_themeToggleBtn->setMinimumHeight(34);
    m_themeToggleBtn->setMaximumHeight(36);
    m_themeToggleBtn->setStyleSheet(QStringLiteral("padding: 3px 10px; font-size: 12px; font-weight: 700;"));
    connect(m_themeToggleBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib)
            return;
        DuoSteamConfig c = m_lib->config();
        c.themeMode = duoshared::themeModeKey(duoshared::toggleThemeMode(duoshared::parseThemeMode(c.themeMode)));
        m_lib->setConfig(c);
    });
    rTopRow->addWidget(cfgTitle);
    rTopRow->addStretch(1);
    rTopRow->addWidget(m_themeToggleBtn);
    rOuter->addLayout(rTopRow);

    auto *scroll = new QScrollArea(rightCard);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    duoshared::enableTouchScroll(scroll);

    auto *togglesBox = new QWidget(scroll);
    togglesBox->setObjectName(QStringLiteral("ScrollContent"));
    auto *tLay = new QVBoxLayout(togglesBox);
    tLay->setContentsMargins(2, 0, 4, 0);
    tLay->setSpacing(2);

    // PC Spec Screener (Honest Asymmetric Fuzzy Filter — NEVER guesses Playable/Verified!)
    auto *screenHdr = new QLabel(QStringLiteral("PC SPEC SCREENER"), togglesBox);
    screenHdr->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 10px; font-weight: 800;"));
    tLay->addWidget(screenHdr);

    m_hideUnlikelyCheck = new DuoToggleCheckBox(QStringLiteral("Hide Unlikely Playable"), togglesBox);
    m_autoScreenSpecsCheck = new DuoToggleCheckBox(QStringLiteral("Auto-Screen PC Specs"), togglesBox);
    tLay->addWidget(m_hideUnlikelyCheck);
    tLay->addWidget(m_autoScreenSpecsCheck);

    auto *screenRow = new QHBoxLayout();
    screenRow->setSpacing(6);
    m_screenSpecsProgressLabel = new QLabel(QStringLiteral("Specs: 0/0 screened · 0 unlikely"), togglesBox);
    m_screenSpecsProgressLabel->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px; font-weight: 600;"));
    m_screenSpecsBtn = new QPushButton(QStringLiteral("Screen Specs"), togglesBox);
    m_screenSpecsBtn->setMinimumHeight(34);
    m_screenSpecsBtn->setMaximumHeight(36);
    m_screenSpecsBtn->setStyleSheet(QStringLiteral("padding: 3px 10px; font-size: 11px; font-weight: 700;"));
    connect(m_screenSpecsBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib)
            return;
        m_lib->startFeasibilityScreening();
        if (m_stage) {
            m_stage->showToast(m_lib->isFeasibilityScreeningActive()
                                   ? QStringLiteral("Screening Steam PC requirements...")
                                   : QStringLiteral("All Steam PC specs already screened"),
                               2000);
        }
        updateFeasibilityProgressUi(m_lib->screenedCount(), m_lib->screenableTotalCount(), m_lib->unlikelyCount());
    });
    screenRow->addWidget(m_screenSpecsProgressLabel, 1);
    screenRow->addWidget(m_screenSpecsBtn);
    tLay->addLayout(screenRow);

    auto *faceRow = new QHBoxLayout();
    faceRow->setSpacing(6);
    auto *faceLbl = new QLabel(QStringLiteral("Controller Face Buttons"), togglesBox);
    faceLbl->setStyleSheet(QStringLiteral("color: #E2E8F0; font-size: 13px; font-weight: 700;"));
    m_globalFaceLayoutCombo = new QComboBox(togglesBox);
    m_globalFaceLayoutCombo->addItem(QStringLiteral("Match Labels (A/B/X/Y)"), QStringLiteral("labels"));
    m_globalFaceLayoutCombo->addItem(QStringLiteral("Xbox Positional (B=Confirm)"), QStringLiteral("xbox"));
    m_globalFaceLayoutCombo->setMinimumWidth(210);
    m_globalFaceLayoutCombo->setMinimumHeight(36);
    m_globalFaceLayoutCombo->setMaximumHeight(38);
    m_globalFaceLayoutCombo->setStyleSheet(QStringLiteral(
        "QComboBox { padding: 4px 8px; font-size: 13px; font-weight: 700; }"
        "QComboBox::drop-down { width: 22px; }"));
    duoshared::enableTouchCombo(m_globalFaceLayoutCombo);
    connect(m_globalFaceLayoutCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (!m_lib || idx < 0)
            return;
        const QString layout = m_globalFaceLayoutCombo->itemData(idx).toString();
        DuoSteamConfig c = m_lib->config();
        c.gamepadFaceLayout = layout;
        m_lib->setConfig(c);
        const QString helper = QStringLiteral("/usr/local/sbin/duo-gamemode-ctl");
        if (QFileInfo::exists(helper)) {
            QProcess::startDetached(QStringLiteral("sudo"),
                                    {QStringLiteral("-n"), helper, QStringLiteral("set-layout"), layout});
        }
        if (m_stage) {
            m_stage->showToast(layout == QLatin1String("xbox")
                                   ? QStringLiteral("Face buttons: Xbox Positional")
                                   : QStringLiteral("Face buttons: Match Retroid Labels (A/B/X/Y)"),
                               1800);
        }
    });
    faceRow->addWidget(faceLbl, 1);
    faceRow->addWidget(m_globalFaceLayoutCombo);
    tLay->addLayout(faceRow);

    auto *sleepRow = new QHBoxLayout();
    sleepRow->setSpacing(6);
    m_autoSleepCheck = new DuoToggleCheckBox(QStringLiteral("Auto-Sleep Screen"), togglesBox);
    m_autoSleepSecCombo = new QComboBox(togglesBox);
    m_autoSleepSecCombo->addItem(QStringLiteral("10s"), 10);
    m_autoSleepSecCombo->addItem(QStringLiteral("20s"), 20);
    m_autoSleepSecCombo->addItem(QStringLiteral("30s"), 30);
    m_autoSleepSecCombo->addItem(QStringLiteral("60s"), 60);
    m_autoSleepSecCombo->setFixedWidth(92);
    m_autoSleepSecCombo->setMinimumHeight(36);
    m_autoSleepSecCombo->setMaximumHeight(38);
    m_autoSleepSecCombo->setStyleSheet(QStringLiteral(
        "QComboBox { padding: 4px 8px; font-size: 13px; font-weight: 700; }"
        "QComboBox::drop-down { width: 22px; }"));
    duoshared::enableTouchCombo(m_autoSleepSecCombo);
    connect(m_autoSleepSecCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (!m_lib || idx < 0)
            return;
        DuoSteamConfig c = m_lib->config();
        c.autoSleepSeconds = m_autoSleepSecCombo->itemData(idx).toInt();
        m_lib->setConfig(c);
    });
    sleepRow->addWidget(m_autoSleepCheck, 1);
    sleepRow->addWidget(m_autoSleepSecCombo);
    tLay->addLayout(sleepRow);

    m_hapticsCheck = new DuoToggleCheckBox(QStringLiteral("Haptics"), togglesBox);
    m_gamemodeCheck = new DuoToggleCheckBox(QStringLiteral("Performance Mode"), togglesBox);
    m_autoSnapshotCheck = new DuoToggleCheckBox(QStringLiteral("Save Backups"), togglesBox);
    m_autoSyncCloudCheck = new DuoToggleCheckBox(QStringLiteral("Auto-Sync Steam Cloud Saves"), togglesBox);
    m_prewarmCheck = new DuoToggleCheckBox(QStringLiteral("Fast Relaunch"), togglesBox);

    auto bindConfigCheck = [this](DuoToggleCheckBox *cb, auto setter) {
        connect(cb, &QCheckBox::toggled, this, [this, setter](bool checked) {
            if (!m_lib)
                return;
            DuoSteamConfig c = m_lib->config();
            setter(c, checked);
            m_lib->setConfig(c);
        });
    };
    bindConfigCheck(m_hideUnlikelyCheck, [](DuoSteamConfig &c, bool v) { c.hideUnlikelyPlayable = v; });
    bindConfigCheck(m_autoScreenSpecsCheck, [](DuoSteamConfig &c, bool v) { c.autoScreenSpecs = v; });
    bindConfigCheck(m_autoSleepCheck, [](DuoSteamConfig &c, bool v) { c.autoSleepDarkTrackpad = v; });
    bindConfigCheck(m_hapticsCheck, [](DuoSteamConfig &c, bool v) { c.hapticsEnabled = v; });
    bindConfigCheck(m_gamemodeCheck, [](DuoSteamConfig &c, bool v) { c.useGamemode = v; });
    bindConfigCheck(m_autoSnapshotCheck, [](DuoSteamConfig &c, bool v) { c.autoSnapshotSaves = v; });
    bindConfigCheck(m_autoSyncCloudCheck, [](DuoSteamConfig &c, bool v) { c.autoSyncCloudSaves = v; });
    bindConfigCheck(m_prewarmCheck, [](DuoSteamConfig &c, bool v) { c.prewarmWineserver = v; });

    connect(m_autoScreenSpecsCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (!m_lib)
            return;
        if (checked)
            m_lib->startFeasibilityScreening();
        else
            m_lib->stopFeasibilityScreening();
    });

    connect(m_autoSleepCheck, &QCheckBox::toggled, this, [this](bool checked) {
        if (m_autoSleepSecCombo)
            m_autoSleepSecCombo->setEnabled(checked);
    });

    tLay->addWidget(m_hapticsCheck);
    tLay->addWidget(m_gamemodeCheck);
    tLay->addWidget(m_autoSnapshotCheck);
    tLay->addWidget(m_autoSyncCloudCheck);
    tLay->addWidget(m_prewarmCheck);

    // Configurable In-Game Telemetry Deck widgets (Frame-Time Graph is primary!)
    auto *telHdr = new QLabel(QStringLiteral("TELEMETRY DECK"), togglesBox);
    telHdr->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 10px; font-weight: 800; padding-top: 6px;"));
    tLay->addWidget(telHdr);

    m_telShowGraphCheck = new DuoToggleCheckBox(QStringLiteral("Show Frame-Time Graph"), togglesBox);
    m_telShowFpsCheck = new DuoToggleCheckBox(QStringLiteral("Show FPS"), togglesBox);
    m_telShowCpuCheck = new DuoToggleCheckBox(QStringLiteral("Show CPU & Temp"), togglesBox);
    m_telShowGpuCheck = new DuoToggleCheckBox(QStringLiteral("Show GPU"), togglesBox);
    m_telShowMemCheck = new DuoToggleCheckBox(QStringLiteral("Show Memory"), togglesBox);

    bindConfigCheck(m_telShowGraphCheck, [](DuoSteamConfig &c, bool v) { c.telemetryShowFrameTimeGraph = v; });
    bindConfigCheck(m_telShowFpsCheck, [](DuoSteamConfig &c, bool v) { c.telemetryShowFps = v; });
    bindConfigCheck(m_telShowCpuCheck, [](DuoSteamConfig &c, bool v) { c.telemetryShowCpu = v; });
    bindConfigCheck(m_telShowGpuCheck, [](DuoSteamConfig &c, bool v) { c.telemetryShowGpu = v; });
    bindConfigCheck(m_telShowMemCheck, [](DuoSteamConfig &c, bool v) { c.telemetryShowMemory = v; });

    tLay->addWidget(m_telShowGraphCheck);
    auto *telGrid = new QGridLayout();
    telGrid->setContentsMargins(0, 0, 0, 0);
    telGrid->setHorizontalSpacing(6);
    telGrid->setVerticalSpacing(2);
    telGrid->addWidget(m_telShowFpsCheck, 0, 0);
    telGrid->addWidget(m_telShowCpuCheck, 0, 1);
    telGrid->addWidget(m_telShowGpuCheck, 1, 0);
    telGrid->addWidget(m_telShowMemCheck, 1, 1);
    tLay->addLayout(telGrid);
    tLay->addStretch(1);

    scroll->setWidget(togglesBox);
    rOuter->addWidget(scroll, 1);

    auto *rBottomRow = new QHBoxLayout();
    rBottomRow->setSpacing(6);
    m_settingsOskBtn = new QPushButton(QStringLiteral("⌨ Keyboard"), rightCard);
    m_settingsOskBtn->setMinimumHeight(38);
    m_settingsOskBtn->setMaximumHeight(40);
    connect(m_settingsOskBtn, &QPushButton::clicked, this, []() {
        duoshared::DuoOskWatcher::toggleOsk();
    });

    m_aboutBtn = new QPushButton(QStringLiteral("About DuoSteam"), rightCard);
    m_aboutBtn->setMinimumHeight(38);
    m_aboutBtn->setMaximumHeight(40);
    connect(m_aboutBtn, &QPushButton::clicked, this, &SteamDeckWindow::showAboutDialog);

    rBottomRow->addWidget(m_settingsOskBtn, 1);
    rBottomRow->addWidget(m_aboutBtn, 1);
    rOuter->addLayout(rBottomRow);

    cols->addWidget(leftCard, 10);
    cols->addWidget(rightCard, 11);
    return w;
}

// ---------------------------------------------------------------------------
// Tab 4: In-Game Telemetry & Tuning Pane
// ---------------------------------------------------------------------------

QWidget *SteamDeckWindow::createInGameTelemetryPane() {
    auto *w = new QWidget(this);
    auto *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // Row 1 (Primary): Full-width horizontal live Frame-Time Graph (~776x156 px)
    m_frameTimeGraph = new FrameTimeGraphWidget(w);
    m_frameTimeGraph->setThemeMode(duoshared::parseThemeMode(
        m_lib ? m_lib->config().themeMode : QStringLiteral("midnight")));
    lay->addWidget(m_frameTimeGraph, 1);

    // Row 2 (Secondary, individually configurable in Settings): Compact live hardware tiles
    m_telTilesContainer = new QWidget(w);
    auto *tilesRow = new QHBoxLayout(m_telTilesContainer);
    tilesRow->setContentsMargins(0, 0, 0, 0);
    tilesRow->setSpacing(6);

    auto makeTile = [&](const QString &title, QLabel *&valOut, QLabel *&subOut, const QString &accentHex) -> QFrame * {
        auto *card = new QFrame(m_telTilesContainer);
        card->setObjectName(QStringLiteral("CardFrame"));
        card->setFixedHeight(68);
        card->setMinimumWidth(0);
        auto *v = new QVBoxLayout(card);
        v->setContentsMargins(9, 4, 9, 4);
        v->setSpacing(1);
        auto *t = new QLabel(title, card);
        t->setMinimumWidth(0);
        t->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        t->setStyleSheet(QStringLiteral("color: #8B95A7; font-size: 9px; font-weight: 800;"));
        valOut = new QLabel(QStringLiteral("--"), card);
        valOut->setMinimumWidth(0);
        valOut->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        valOut->setStyleSheet(QStringLiteral("color: %1; font-size: 16px; font-weight: 800;").arg(accentHex));
        subOut = new QLabel(QStringLiteral("--"), card);
        subOut->setMinimumWidth(0);
        subOut->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        subOut->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 10px; font-weight: 600;"));
        v->addWidget(t);
        v->addWidget(valOut);
        v->addWidget(subOut);
        tilesRow->addWidget(card, 1);
        return card;
    };

    m_telFpsCard = makeTile(QStringLiteral("FPS"), m_telFpsVal, m_telFpsSub, QStringLiteral("#4ADE80"));
    m_telCpuCard = makeTile(QStringLiteral("CPU & TEMP"), m_telCpuVal, m_telCpuSub, QStringLiteral("#66C0F4"));
    m_telGpuCard = makeTile(QStringLiteral("GPU"), m_telGpuVal, m_telGpuSub, QStringLiteral("#F59E0B"));

    m_telRamCard = new QFrame(m_telTilesContainer);
    m_telRamCard->setObjectName(QStringLiteral("CardFrame"));
    m_telRamCard->setFixedHeight(68);
    m_telRamCard->setMinimumWidth(0);
    auto *ramLay = new QVBoxLayout(m_telRamCard);
    ramLay->setContentsMargins(9, 4, 9, 4);
    ramLay->setSpacing(3);
    auto *ramTitle = new QLabel(QStringLiteral("MEMORY"), m_telRamCard);
    ramTitle->setMinimumWidth(0);
    ramTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    ramTitle->setStyleSheet(QStringLiteral("color: #8B95A7; font-size: 9px; font-weight: 800;"));
    m_telRamVal = new QLabel(QStringLiteral("-- / -- GB"), m_telRamCard);
    m_telRamVal->setMinimumWidth(0);
    m_telRamVal->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_telRamVal->setStyleSheet(QStringLiteral("color: #E2E8F0; font-size: 13px; font-weight: 800;"));
    m_telRamBar = new QProgressBar(m_telRamCard);
    m_telRamBar->setRange(0, 100);
    m_telRamBar->setValue(0);
    m_telRamBar->setFixedHeight(10);
    m_telRamBar->setTextVisible(false);
    ramLay->addWidget(ramTitle);
    ramLay->addWidget(m_telRamVal);
    ramLay->addWidget(m_telRamBar);
    tilesRow->addWidget(m_telRamCard, 1);
    lay->addWidget(m_telTilesContainer);

    // Row 3: 1-Tap FPS Cap Strip
    auto *fpsCard = new QFrame(w);
    fpsCard->setObjectName(QStringLiteral("CardFrame"));
    auto *fpsRow = new QHBoxLayout(fpsCard);
    fpsRow->setContentsMargins(10, 4, 10, 4);
    fpsRow->setSpacing(8);
    auto *fpsLbl = new QLabel(QStringLiteral("FPS CAP"), fpsCard);
    fpsLbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 10px; font-weight: 800;"));
    fpsRow->addWidget(fpsLbl);

    const QVector<FpsCap> caps = {FpsCap::Fps30, FpsCap::Fps40, FpsCap::Fps60, FpsCap::FpsOff};
    for (FpsCap cap : caps) {
        const QString btnLabel = (cap == FpsCap::Fps40) ? QStringLiteral("40 Tear-Free") : fpsCapLabel(cap);
        auto *btn = new QPushButton(btnLabel, fpsCard);
        btn->setCheckable(true);
        btn->setMinimumHeight(34);
        btn->setMaximumHeight(36);
        btn->setProperty("fpsCapVal", fpsCapValue(cap));
        if (cap == FpsCap::Fps40) {
            btn->setToolTip(QStringLiteral("Locked 40 FPS via Wayland MAILBOX atomic scanout (zero tearing, 25.0 ms pacing)"));
        }
        connect(btn, &QPushButton::clicked, this, [this, cap]() {
            applyDynamicFpsCap(cap);
            if (m_lib && m_lib->config().hapticsEnabled)
                duoshared::DuoHaptics::instance().playTick();
        });
        m_quickFpsBtns.append(btn);
        fpsRow->addWidget(btn, 1);
    }
    lay->addWidget(fpsCard);

    // Row 4: Compact side-by-side Top Brightness + Volume TouchSliders (keeps DP-1 strictly inside 800x520!)
    auto *sliderCard = new QFrame(w);
    sliderCard->setObjectName(QStringLiteral("CardFrame"));
    auto *sLay = new QHBoxLayout(sliderCard);
    sLay->setContentsMargins(10, 5, 10, 5);
    sLay->setSpacing(14);

    auto *brRow = new QHBoxLayout();
    brRow->setSpacing(6);
    auto *brLbl = new QLabel(QStringLiteral("☀"), sliderCard);
    brLbl->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 13px; font-weight: 700;"));
    m_brightSlider = new duoshared::TouchSlider(Qt::Horizontal, sliderCard);
    m_brightSlider->setRange(5, 100);
    m_brightSlider->setValue(m_cachedBrightnessPct);
    m_brightValLabel = new QLabel(QStringLiteral("%1%").arg(m_cachedBrightnessPct), sliderCard);
    m_brightValLabel->setFixedWidth(38);
    m_brightValLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_brightSlider, &QSlider::valueChanged, this, [this](int v) {
        m_cachedBrightnessPct = v;
        m_brightValLabel->setText(QStringLiteral("%1%").arg(v));
        if (m_settingsBrightSlider) {
            const QSignalBlocker b(m_settingsBrightSlider);
            m_settingsBrightSlider->setValue(v);
            if (m_settingsBrightVal)
                m_settingsBrightVal->setText(QStringLiteral("%1%").arg(v));
        }
        writeTopScreenBrightness(v);
    });
    brRow->addWidget(brLbl);
    brRow->addWidget(m_brightSlider, 1);
    brRow->addWidget(m_brightValLabel);

    auto *volRow = new QHBoxLayout();
    volRow->setSpacing(6);
    auto *volLbl = new QLabel(QStringLiteral("🔊"), sliderCard);
    volLbl->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 13px; font-weight: 700;"));
    m_volSlider = new duoshared::TouchSlider(Qt::Horizontal, sliderCard);
    m_volSlider->setRange(0, 100);
    m_volSlider->setValue(m_cachedVolumePct);
    m_volValLabel = new QLabel(QStringLiteral("%1%").arg(m_cachedVolumePct), sliderCard);
    m_volValLabel->setFixedWidth(38);
    m_volValLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_volSlider, &QSlider::valueChanged, this, [this](int v) {
        m_cachedVolumePct = v;
        m_volValLabel->setText(QStringLiteral("%1%").arg(v));
        writeSystemVolume(v);
    });
    volRow->addWidget(volLbl);
    volRow->addWidget(m_volSlider, 1);
    volRow->addWidget(m_volValLabel);

    sLay->addLayout(brRow, 1);
    sLay->addLayout(volRow, 1);
    lay->addWidget(sliderCard);

    // Row 5: Active Game Status Banner + Logs button (strictly Ignored width so long titles NEVER push DP-1 > 800px!)
    auto *bannerRow = new QHBoxLayout();
    bannerRow->setSpacing(8);
    m_activeGameBanner = new QLabel(QStringLiteral("No active game"), w);
    m_activeGameBanner->setMinimumWidth(0);
    m_activeGameBanner->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_activeGameBanner->setMinimumHeight(32);
    m_activeGameBanner->setMaximumHeight(34);
    m_activeGameBanner->setStyleSheet(QStringLiteral(
        "color: #94A3B8; background: #0A101B; border: 1px solid #1E293B; border-radius: 9px;"
        "padding: 5px 12px; font-size: 12px; font-weight: 600;"));
    m_telLogsBtn = new QPushButton(QStringLiteral("Logs"), w);
    m_telLogsBtn->setMinimumHeight(32);
    m_telLogsBtn->setMaximumHeight(34);
    connect(m_telLogsBtn, &QPushButton::clicked, this, &SteamDeckWindow::showLogsDialog);
    bannerRow->addWidget(m_activeGameBanner, 1);
    bannerRow->addWidget(m_telLogsBtn);
    lay->addLayout(bannerRow);

    // Row 6: Bottom Action Strip (clean 2-button bar — zero redundant Trackpad jump button!)
    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(8);

    m_darkTrackpadBtn = new QPushButton(QStringLiteral("🌙 Dim Screen"), w);
    m_darkTrackpadBtn->setMinimumHeight(42);
    m_darkTrackpadBtn->setMaximumHeight(44);
    connect(m_darkTrackpadBtn, &QPushButton::clicked, this, &SteamDeckWindow::activateDarkTrackpad);

    m_forceExitBtn = new QPushButton(QStringLiteral("Exit Game"), w);
    m_forceExitBtn->setObjectName(QStringLiteral("DangerButton"));
    m_forceExitBtn->setMinimumHeight(42);
    m_forceExitBtn->setMaximumHeight(44);
    connect(m_forceExitBtn, &QPushButton::clicked, this, &SteamDeckWindow::forceExitGame);

    actRow->addWidget(m_darkTrackpadBtn, 1);
    actRow->addWidget(m_forceExitBtn, 1);
    lay->addLayout(actRow);

    applyTelemetryVisibility();
    return w;
}

// ---------------------------------------------------------------------------
// Tab 5: In-Game On-The-Fly Per-Game Controls & Button Remapping Pane
//   Fits cleanly inside DP-1 800x520 (784x454 usable) with zero clipping!
// ---------------------------------------------------------------------------

QWidget *SteamDeckWindow::createInGameControlsPane() {
    auto *w = new QWidget(this);
    auto *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // Row 1: Active Game/Profile Status Pill + Saved Named Presets Dropdown + Save as Preset
    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(6);

    m_ctrlStatusLabel = new QLabel(QStringLiteral("🎮 Controls · Global Default"), w);
    m_ctrlStatusLabel->setStyleSheet(QStringLiteral(
        "color: #66C0F4; background: #0B1220; border: 1px solid #1E3A5F; border-radius: 9px;"
        "padding: 5px 10px; font-size: 11px; font-weight: 800;"));
    m_ctrlStatusLabel->setMinimumHeight(34);
    m_ctrlStatusLabel->setMaximumHeight(36);
    m_ctrlStatusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    m_ctrlSavedProfileCombo = new QComboBox(w);
    m_ctrlSavedProfileCombo->setMinimumWidth(168);
    m_ctrlSavedProfileCombo->setMaximumWidth(210);
    m_ctrlSavedProfileCombo->setMinimumHeight(34);
    m_ctrlSavedProfileCombo->setMaximumHeight(36);
    m_ctrlSavedProfileCombo->setStyleSheet(QStringLiteral(
        "QComboBox { padding: 3px 8px; font-size: 11px; font-weight: 700; }"
        "QComboBox::drop-down { width: 22px; }"));
    duoshared::enableTouchCombo(m_ctrlSavedProfileCombo);
    connect(m_ctrlSavedProfileCombo, QOverload<int>::of(&QComboBox::activated), this, [this](int idx) {
        if (m_ctrlSyncingUi || !m_lib || idx <= 0)
            return;
        const QString presetName = m_ctrlSavedProfileCombo->itemData(idx).toString();
        if (presetName.isEmpty())
            return;
        for (const ControllerProfilePreset &p : m_lib->config().controllerProfiles) {
            if (p.name.compare(presetName, Qt::CaseInsensitive) == 0) {
                m_ctrlDraftLayout = p.faceButtonLayout;
                m_ctrlDraftCustomMap = p.buttonMap;
                m_ctrlDraftProfileName = p.name;
                syncControlsGridFromDraft();
                applyControlsLive(true);
                break;
            }
        }
    });

    m_ctrlSavePresetBtn = new QPushButton(QStringLiteral("Save Preset"), w);
    m_ctrlSavePresetBtn->setMinimumHeight(34);
    m_ctrlSavePresetBtn->setMaximumHeight(36);
    m_ctrlSavePresetBtn->setStyleSheet(QStringLiteral("padding: 3px 10px; font-size: 11px; font-weight: 700;"));
    connect(m_ctrlSavePresetBtn, &QPushButton::clicked, this, &SteamDeckWindow::openSaveControllerPresetDialog);

    topRow->addWidget(m_ctrlStatusLabel, 1);
    topRow->addWidget(m_ctrlSavedProfileCombo);
    topRow->addWidget(m_ctrlSavePresetBtn);
    lay->addLayout(topRow);

    // Row 2: 1-Tap Quick Presets Strip (hot-swaps InputPlumber live!)
    auto *presetCard = new QFrame(w);
    presetCard->setObjectName(QStringLiteral("CardFrame"));
    auto *pRow = new QHBoxLayout(presetCard);
    pRow->setContentsMargins(8, 4, 8, 4);
    pRow->setSpacing(6);

    auto makePresetBtn = [&](const QString &label, GamepadFaceLayout layout) {
        auto *btn = new QPushButton(label, presetCard);
        btn->setCheckable(true);
        btn->setMinimumHeight(34);
        btn->setMaximumHeight(36);
        btn->setStyleSheet(QStringLiteral("padding: 2px 6px; font-size: 11px; font-weight: 700;"));
        connect(btn, &QPushButton::clicked, this, [this, layout]() {
            resetInGameIdleTimer();
            if (m_lib && m_lib->config().hapticsEnabled)
                duoshared::DuoHaptics::instance().playTick();
            applyControlsQuickPreset(layout, true);
        });
        return btn;
    };

    m_ctrlPresetGlobalBtn = makePresetBtn(QStringLiteral("Global Default"), GamepadFaceLayout::GlobalDefault);
    m_ctrlPresetLabelsBtn = makePresetBtn(QStringLiteral("Match Labels (A/B/X/Y)"), GamepadFaceLayout::MatchLabels);
    m_ctrlPresetXboxBtn = makePresetBtn(QStringLiteral("Positional / PS (×○□△)"), GamepadFaceLayout::XboxPositional);
    m_ctrlPresetSwapABBtn = makePresetBtn(QStringLiteral("Swap A↔B Only"), GamepadFaceLayout::SwapABOnly);

    pRow->addWidget(m_ctrlPresetGlobalBtn, 2);
    pRow->addWidget(m_ctrlPresetLabelsBtn, 3);
    pRow->addWidget(m_ctrlPresetXboxBtn, 3);
    pRow->addWidget(m_ctrlPresetSwapABBtn, 2);
    lay->addWidget(presetCard);

    // Row 3: Compact Touch-Scrollable 2-Column Per-Button Remap Grid (all 14 buttons!)
    auto *scroll = new QScrollArea(w);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    duoshared::enableTouchScroll(scroll);

    auto *gridCard = new QFrame(scroll);
    gridCard->setObjectName(QStringLiteral("CardFrame"));
    auto *grid = new QGridLayout(gridCard);
    grid->setContentsMargins(8, 6, 8, 6);
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(5);

    const auto &specs = remappableGamepadButtons();
    const auto &targets = inputPlumberTargetButtons();
    m_ctrlButtonCombos.clear();
    m_ctrlButtonLabels.clear();

    for (int i = 0; i < specs.size(); ++i) {
        const auto &sp = specs.at(i);
        const int row = i / 2;
        const int col = (i % 2) * 2;

        auto *lbl = new QLabel(sp.displayLabel, gridCard);
        lbl->setFixedWidth(114);
        lbl->setStyleSheet(QStringLiteral("color: #E2E8F0; font-size: 11px; font-weight: 700;"));

        auto *cb = new QComboBox(gridCard);
        cb->setMinimumHeight(34);
        cb->setMaximumHeight(36);
        cb->setStyleSheet(QStringLiteral(
            "QComboBox { padding: 3px 8px; font-size: 11px; font-weight: 700; }"
            "QComboBox::drop-down { width: 22px; }"));
        for (const auto &t : targets)
            cb->addItem(t.displayLabel, t.key);
        duoshared::enableTouchCombo(cb);

        connect(cb, QOverload<int>::of(&QComboBox::activated), this, [this](int) {
            if (m_ctrlSyncingUi)
                return;
            resetInGameIdleTimer();
            readControlsDraftFromGrid();
            syncControlsGridFromDraft();
        });

        grid->addWidget(lbl, row, col);
        grid->addWidget(cb, row, col + 1);
        m_ctrlButtonLabels.insert(sp.key, lbl);
        m_ctrlButtonCombos.insert(sp.key, cb);
    }
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);

    scroll->setWidget(gridCard);
    lay->addWidget(scroll, 1);

    // Row 4: Pinned Bottom Action Strip (Apply Live | Save for Game | Reset)
    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(8);

    m_ctrlApplyLiveBtn = new QPushButton(QStringLiteral("⚡ Apply Live"), w);
    m_ctrlApplyLiveBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_ctrlApplyLiveBtn->setMinimumHeight(40);
    m_ctrlApplyLiveBtn->setMaximumHeight(42);
    connect(m_ctrlApplyLiveBtn, &QPushButton::clicked, this, [this]() {
        resetInGameIdleTimer();
        if (m_lib && m_lib->config().hapticsEnabled)
            duoshared::DuoHaptics::instance().playTick();
        applyControlsLive(true);
    });

    m_ctrlSaveGameBtn = new QPushButton(QStringLiteral("💾 Save for Game"), w);
    m_ctrlSaveGameBtn->setMinimumHeight(40);
    m_ctrlSaveGameBtn->setMaximumHeight(42);
    connect(m_ctrlSaveGameBtn, &QPushButton::clicked, this, [this]() {
        resetInGameIdleTimer();
        if (m_lib && m_lib->config().hapticsEnabled)
            duoshared::DuoHaptics::instance().playTick();
        saveControlsForCurrentGame();
    });

    m_ctrlResetBtn = new QPushButton(QStringLiteral("↺ Reset"), w);
    m_ctrlResetBtn->setMinimumHeight(40);
    m_ctrlResetBtn->setMaximumHeight(42);
    connect(m_ctrlResetBtn, &QPushButton::clicked, this, [this]() {
        resetInGameIdleTimer();
        if (m_lib && m_lib->config().hapticsEnabled)
            duoshared::DuoHaptics::instance().playTick();
        resetControlsForCurrentGame();
    });

    actRow->addWidget(m_ctrlApplyLiveBtn, 2);
    actRow->addWidget(m_ctrlSaveGameBtn, 2);
    actRow->addWidget(m_ctrlResetBtn, 1);
    lay->addLayout(actRow);

    refreshControlsPane();
    return w;
}

// ---------------------------------------------------------------------------
// Tab 5: In-Game Trackpad (L/M/R-Click) & Dual-Page Hotkey Macro Deck (P8A/P8B)
// ---------------------------------------------------------------------------

QWidget *SteamDeckWindow::createInGameTrackpadPane() {
    auto *w = new QWidget(this);
    auto *split = new QHBoxLayout(w);
    split->setContentsMargins(0, 0, 0, 0);
    split->setSpacing(10);

    // Left: Capacitive PC Mouse Trackpad + L / M / R Click buttons
    auto *leftCol = new QVBoxLayout();
    leftCol->setSpacing(6);

    m_trackpadWidget = new PcTrackpadWidget(m_inputBridge, w);
    m_trackpadWidget->setHapticsEnabled(m_lib ? m_lib->config().hapticsEnabled : true);
    connect(m_trackpadWidget, &PcTrackpadWidget::userActivity, this, &SteamDeckWindow::resetInGameIdleTimer);
    leftCol->addWidget(m_trackpadWidget, 1);

    auto *clickRow = new QHBoxLayout();
    clickRow->setSpacing(6);

    auto makeMouseBtn = [&](const QString &label, PcInputBridge::MouseButton mb) {
        auto *btn = new QPushButton(label, w);
        btn->setMinimumHeight(42);
        btn->setMaximumHeight(44);
        connect(btn, &QPushButton::pressed, this, [this, mb]() {
            resetInGameIdleTimer();
            if (m_inputBridge)
                m_inputBridge->setMouseButton(mb, true);
            if (m_lib && m_lib->config().hapticsEnabled)
                duoshared::DuoHaptics::instance().playTick();
        });
        connect(btn, &QPushButton::released, this, [this, mb]() {
            if (m_inputBridge)
                m_inputBridge->setMouseButton(mb, false);
        });
        return btn;
    };

    m_lClickBtn = makeMouseBtn(QStringLiteral("L-Click"), PcInputBridge::MouseButton::Left);
    m_mClickBtn = makeMouseBtn(QStringLiteral("M-Click"), PcInputBridge::MouseButton::Middle);
    m_rClickBtn = makeMouseBtn(QStringLiteral("R-Click"), PcInputBridge::MouseButton::Right);

    clickRow->addWidget(m_lClickBtn, 3);
    clickRow->addWidget(m_mClickBtn, 2);
    clickRow->addWidget(m_rClickBtn, 3);
    leftCol->addLayout(clickRow);

    // Right: Dual-Page 3x3 Hotkey & Nav Macro Pad
    auto *rightCard = new QFrame(w);
    rightCard->setObjectName(QStringLiteral("CardFrame"));
    auto *rightCol = new QVBoxLayout(rightCard);
    rightCol->setContentsMargins(10, 8, 10, 8);
    rightCol->setSpacing(6);

    auto *mhRow = new QHBoxLayout();
    mhRow->setSpacing(6);
    auto *mTitle = new QLabel(QStringLiteral("MACROS"), rightCard);
    mTitle->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px; font-weight: 800;"));

    m_macroPageToggleBtn = new QPushButton(QStringLiteral("Keys ▸"), rightCard);
    m_macroPageToggleBtn->setMinimumHeight(34);
    m_macroPageToggleBtn->setMaximumHeight(36);
    m_macroPageToggleBtn->setStyleSheet(QStringLiteral("padding: 2px 10px; font-size: 11px; font-weight: 700;"));

    m_trackpadDarkBtn = new QPushButton(QStringLiteral("🌙 Dim"), rightCard);
    m_trackpadDarkBtn->setMinimumHeight(34);
    m_trackpadDarkBtn->setMaximumHeight(36);
    m_trackpadDarkBtn->setStyleSheet(QStringLiteral("padding: 2px 10px; font-size: 11px; font-weight: 700;"));
    connect(m_trackpadDarkBtn, &QPushButton::clicked, this, &SteamDeckWindow::activateDarkTrackpad);

    mhRow->addWidget(mTitle);
    mhRow->addStretch(1);
    mhRow->addWidget(m_macroPageToggleBtn);
    mhRow->addWidget(m_trackpadDarkBtn);
    rightCol->addLayout(mhRow);

    struct MacroSpec {
        const char *label;
        const char *code;
        bool isOsk;
    };
    static const MacroSpec kPage1[9] = {
        {"Esc", "esc", false},
        {"Tab", "tab", false},
        {"Enter", "enter", false},
        {"F5", "f5", false},
        {"F9", "f9", false},
        {"Space", "space", false},
        {"Shift+Tab", "shift+tab", false},
        {"Alt+F4", "alt+f4", false},
        {"⌨ Keys", "osk", true},
    };
    static const MacroSpec kPage2[9] = {
        {"I", "i", false},
        {"↑", "up", false},
        {"M", "m", false},
        {"←", "left", false},
        {"E", "e", false},
        {"→", "right", false},
        {"PgUp", "pgup", false},
        {"↓", "down", false},
        {"PgDn", "pgdn", false},
    };

    m_macroPages = new QStackedWidget(rightCard);
    auto buildMacroGrid = [&](const MacroSpec specs[9], bool trackInPrimaryList) -> QWidget * {
        auto *pg = new QWidget(m_macroPages);
        auto *mGrid = new QGridLayout(pg);
        mGrid->setContentsMargins(0, 0, 0, 0);
        mGrid->setSpacing(6);
        for (int i = 0; i < 9; ++i) {
            auto *btn = new QPushButton(QString::fromUtf8(specs[i].label), pg);
            btn->setMinimumHeight(56);
            btn->setMaximumHeight(74);
            const QString code = QString::fromLatin1(specs[i].code);
            const bool isOsk = specs[i].isOsk;
            if (code == QLatin1String("alt+f4"))
                btn->setObjectName(QStringLiteral("DangerButton"));
            connect(btn, &QPushButton::clicked, this, [this, code, isOsk]() {
                resetInGameIdleTimer();
                if (m_lib && m_lib->config().hapticsEnabled)
                    duoshared::DuoHaptics::instance().playTick();
                if (isOsk) {
                    duoshared::DuoOskWatcher::toggleOsk();
                    m_macroFeedbackLabel->setText(QStringLiteral("Keyboard"));
                    m_macroFeedbackLabel->show();
                } else if (m_inputBridge) {
                    m_inputBridge->sendMacro(code);
                    m_macroFeedbackLabel->setText(QStringLiteral("Sent: %1").arg(code.toUpper()));
                    m_macroFeedbackLabel->show();
                }
            });
            if (trackInPrimaryList)
                m_macroButtons.append(btn);
            mGrid->addWidget(btn, i / 3, i % 3);
        }
        return pg;
    };

    m_macroPages->addWidget(buildMacroGrid(kPage1, true));
    m_macroPages->addWidget(buildMacroGrid(kPage2, false));
    connect(m_macroPageToggleBtn, &QPushButton::clicked, this, [this]() {
        const int next = (m_macroPages->currentIndex() + 1) % 2;
        m_macroPages->setCurrentIndex(next);
        m_macroPageToggleBtn->setText(next == 0 ? QStringLiteral("Keys ▸") : QStringLiteral("◂ Macros"));
    });
    rightCol->addWidget(m_macroPages, 1);

    m_macroFeedbackLabel = new QLabel(rightCard);
    m_macroFeedbackLabel->setStyleSheet(QStringLiteral("color: #66C0F4; font-size: 11px; font-weight: 600;"));
    m_macroFeedbackLabel->hide();
    rightCol->addWidget(m_macroFeedbackLabel);

    split->addLayout(leftCol, 11);
    split->addWidget(rightCard, 9);
    return w;
}

// ---------------------------------------------------------------------------
// Theme, Config, Header & Navigation
// ---------------------------------------------------------------------------

void SteamDeckWindow::applyThemeAll() {
    const duoshared::ThemeMode mode = duoshared::parseThemeMode(
        m_lib ? m_lib->config().themeMode : QStringLiteral("midnight"));
    setStyleSheet(duoshared::duoAppStyleSheet(mode, QString::fromLatin1(kAccentHex),
                                              QString::fromLatin1(kPrimaryBgHex),
                                              QString::fromLatin1(kPrimaryHoverHex)));
    if (m_header)
        m_header->setThemeMode(mode);
    if (m_stage)
        m_stage->applyTheme(mode);
    if (m_frameTimeGraph)
        m_frameTimeGraph->setThemeMode(mode);
    syncConfigBehaviorOnly();
}

void SteamDeckWindow::syncConfigBehaviorOnly() {
    const bool haptics = m_lib ? m_lib->config().hapticsEnabled : true;
    if (m_darkTrackpad)
        m_darkTrackpad->setHapticsEnabled(haptics);
    if (m_trackpadWidget)
        m_trackpadWidget->setHapticsEnabled(haptics);
    applyTelemetryVisibility();
    resetInGameIdleTimer();
    if (m_lib) {
        const bool curHide = m_lib->config().hideUnlikelyPlayable;
        if (curHide != m_lastHideUnlikely) {
            m_lastHideUnlikely = curHide;
            if (!isLockedBehindLoginGate() && m_tabBuilt[TabLibrary])
                refreshLibraryList();
        }
    }
}

void SteamDeckWindow::applyTelemetryVisibility() {
    if (!m_tabBuilt[TabInGameTelemetry])
        return;
    const DuoSteamConfig cfg = m_lib ? m_lib->config() : DuoSteamConfig{};
    if (m_frameTimeGraph)
        m_frameTimeGraph->setVisible(cfg.telemetryShowFrameTimeGraph);
    if (m_telFpsCard)
        m_telFpsCard->setVisible(cfg.telemetryShowFps);
    if (m_telCpuCard)
        m_telCpuCard->setVisible(cfg.telemetryShowCpu);
    if (m_telGpuCard)
        m_telGpuCard->setVisible(cfg.telemetryShowGpu);
    if (m_telRamCard)
        m_telRamCard->setVisible(cfg.telemetryShowMemory);
    if (m_telTilesContainer) {
        const bool anyTile = cfg.telemetryShowFps || cfg.telemetryShowCpu ||
                             cfg.telemetryShowGpu || cfg.telemetryShowMemory;
        m_telTilesContainer->setVisible(anyTile);
    }
}

void SteamDeckWindow::updateHeaderMode() {
    if (!m_header)
        return;
    const bool running = isGameRunning();
    m_header->setTabVisible(TabLibrary, true);
    m_header->setTabVisible(TabTuning, !running);
    m_header->setTabVisible(TabDownloads, !running);
    m_header->setTabVisible(TabSettings, !running);
    m_header->setTabVisible(TabInGameTelemetry, running);
    m_header->setTabVisible(TabInGameControls, running);
    m_header->setTabVisible(TabInGameTrackpad, running);
}

void SteamDeckWindow::setActiveTab(DeckTab tab) {
    if (isLockedBehindLoginGate())
        return; // Hard Login Gate: never expose tabs while signed out!
    ensureMainShellBuilt();
    if (!m_tabStack || !m_header)
        return;

    const int prevTab = m_tabStack->currentIndex();
    if (prevTab == TabInGameTrackpad && tab != TabInGameTrackpad)
        releaseHeldInputsSafely();

    ensureTabBuilt(tab);
    m_tabStack->setCurrentIndex(static_cast<int>(tab));
    m_header->setActiveTab(static_cast<int>(tab));

    if (tab == TabTuning)
        refreshTuningFields();
    else if (tab == TabDownloads)
        refreshDownloadsList();
    else if (tab == TabSettings)
        refreshSettingsUi();
    else if (tab == TabInGameTelemetry)
        updateLiveTelemetry();
    else if (tab == TabInGameControls)
        refreshControlsPane();

    updateTelemetryTimerGating();
}

void SteamDeckWindow::updateTelemetryTimerGating() {
    if (!m_telemetryTimer)
        return;
    const bool needTelemetry = !isLockedBehindLoginGate() &&
                               (isGameRunning() ||
                                (m_tabStack && m_tabStack->currentIndex() == TabInGameTelemetry));
    if (needTelemetry && !m_telemetryTimer->isActive())
        m_telemetryTimer->start();
    else if (!needTelemetry && m_telemetryTimer->isActive())
        m_telemetryTimer->stop();
}

// ---------------------------------------------------------------------------
// Fast Indexed Virtual Library & Viewport-Priority Cover Art (P3A/P3B)
// ---------------------------------------------------------------------------

void SteamDeckWindow::refreshLibraryList() {
    if (!m_lib || !m_gameModel || !m_gameView || isLockedBehindLoginGate())
        return;

    const QString queryText = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
    const bool hideUnlikely = m_lib->config().hideUnlikelyPlayable;
    const QString queryKey = m_activeFilter + QLatin1Char('|') + queryText + QLatin1Char('|') + (hideUnlikely ? QLatin1Char('1') : QLatin1Char('0'));
    const bool sameQuery = (queryKey == m_lastListQueryKey);
    m_lastListQueryKey = queryKey;
    const int prevScroll = (sameQuery && m_gameView->verticalScrollBar()) ? m_gameView->verticalScrollBar()->value() : 0;

    QVector<SteamGameEntry> rows = m_lib->queryGames(m_activeFilter, queryText);
    const QString prevSelected = m_selectedGameId;

    m_gameModel->setGames(std::move(rows));
    const int shownCount = m_gameModel->rowCount();
    const int installed = m_lib->installedCount();
    const int unlikely = m_lib->unlikelyCount();
    if (hideUnlikely && unlikely > 0) {
        m_libraryStatusLabel->setText(QStringLiteral("%1 shown (%2 unlikely hidden)")
                                          .arg(shownCount)
                                          .arg(unlikely));
    } else if (unlikely > 0) {
        m_libraryStatusLabel->setText(QStringLiteral("%1 shown · %2 installed · %3 unlikely")
                                          .arg(shownCount)
                                          .arg(installed)
                                          .arg(unlikely));
    } else {
        m_libraryStatusLabel->setText(QStringLiteral("%1 shown · %2 installed")
                                          .arg(shownCount)
                                          .arg(installed));
    }

    if (m_gameModel->rowCount() > 0) {
        int restoreRow = prevSelected.isEmpty() ? 0 : m_gameModel->rowForGameId(prevSelected);
        if (restoreRow < 0)
            restoreRow = 0;
        const QModelIndex idx = m_gameModel->index(restoreRow, 0);
        m_gameView->setCurrentIndex(idx);
        if (const SteamGameEntry *g = m_gameModel->gameAt(restoreRow))
            m_selectedGameId = g->id;
        if (sameQuery && m_gameView->verticalScrollBar())
            m_gameView->verticalScrollBar()->setValue(prevScroll);
    } else {
        m_selectedGameId.clear();
    }

    onSelectedGameChanged();
    requestVisibleRowArtwork();
}

void SteamDeckWindow::requestVisibleRowArtwork() {
    if (!m_lib || !m_gameView || !m_gameModel || m_gameModel->rowCount() == 0 || isLockedBehindLoginGate())
        return;

    const QWidget *vp = m_gameView->viewport();
    const int vpH = vp ? std::max(1, vp->height()) : 360;
    const QModelIndex topIdx = m_gameView->indexAt(QPoint(12, 4));
    const QModelIndex botIdx = m_gameView->indexAt(QPoint(12, vpH - 4));

    const int firstRow = topIdx.isValid() ? topIdx.row() : 0;
    const int lastVisible = botIdx.isValid() ? botIdx.row() : std::min(m_gameModel->rowCount() - 1, firstRow + 7);
    const int endRow = std::min(m_gameModel->rowCount() - 1, lastVisible + 4);

    QStringList prioIds;
    QVector<quint32> prioAppIds;
    prioIds.reserve(endRow - firstRow + 1);
    prioAppIds.reserve(endRow - firstRow + 1);
    for (int r = firstRow; r <= endRow; ++r) {
        if (const SteamGameEntry *g = m_gameModel->gameAt(r)) {
            prioIds.append(g->id);
            if (g->appId > 0)
                prioAppIds.append(g->appId);
        }
    }
    m_lib->prioritizeVisible(prioIds);
    if (!prioAppIds.isEmpty())
        m_lib->prioritizeFeasibilityAppIds(prioAppIds);

    for (int r = firstRow; r <= endRow; ++r) {
        if (const SteamGameEntry *g = m_gameModel->gameAt(r)) {
            if (m_lib->cachedArtwork(g->id, false, QSize(76, 112)).isNull())
                m_lib->requestArtwork(*g, false, QSize(76, 112));
        }
    }
}

void SteamDeckWindow::onSelectedGameChanged() {
    if (!m_lib || isLockedBehindLoginGate())
        return;

    const int row = (m_gameView && m_gameView->currentIndex().isValid()) ? m_gameView->currentIndex().row() : -1;
    const SteamGameEntry *g = nullptr;
    if (m_gameModel && row >= 0 && row < m_gameModel->rowCount()) {
        if (const SteamGameEntry *rowEntry = m_gameModel->gameAt(row)) {
            m_selectedGameId = rowEntry->id;
            g = m_lib->findById(m_selectedGameId);
        }
    }
    if (g && g->appId > 0)
        m_lib->prioritizeFeasibilityAppId(g->appId);

    if (m_primaryActionBtn) {
        const bool cloudSyncing = m_pendingLaunchActive || (m_cloudMgr && m_cloudMgr->isSyncing());
        if (!g) {
            m_primaryActionBtn->setText(QStringLiteral("▶ Play"));
            m_primaryActionBtn->setEnabled(false);
        } else if (g->installed) {
            m_primaryActionBtn->setText(m_pendingLaunchActive ? QStringLiteral("☁ Syncing...") : QStringLiteral("▶ Play"));
            m_primaryActionBtn->setEnabled(!cloudSyncing);
        } else if (isOfflineBypassActive()) {
            m_primaryActionBtn->setText(QStringLiteral("Sign In"));
            m_primaryActionBtn->setEnabled(true);
        } else {
            m_primaryActionBtn->setText(QStringLiteral("⬇ Install"));
            m_primaryActionBtn->setEnabled(g->appId > 0);
        }
    }
    if (m_favBtn)
        m_favBtn->setText((g && g->favorite) ? QStringLiteral("★ Unfav") : QStringLiteral("☆ Fav"));

    QString dlSummary;
    if (m_authDepot) {
        for (const auto &job : m_authDepot->queue()) {
            if (job.status == QLatin1String("downloading") || job.status == QLatin1String("verifying")) {
                dlSummary = QStringLiteral("%1 %2: %3% (%4 MB/s)")
                                .arg(job.validateMode ? QStringLiteral("Verifying") : QStringLiteral("Downloading"),
                                     job.title)
                                .arg(job.progressPct, 0, 'f', 1)
                                .arg(job.speedMBps, 0, 'f', 1);
                break;
            }
        }
    }

    // O(1) counts — zero allGames() copy/sort on row selection!
    if (m_stage && !isGameRunning()) {
        CloudGameState cloudSt;
        const CloudGameState *cloudPtr = nullptr;
        if (g && g->appId > 0 && m_cloudMgr) {
            cloudSt = m_cloudMgr->cachedState(g->appId);
            cloudPtr = &cloudSt;
        }
        m_stage->showBrowseShowcase(g, m_lib->totalCount(), m_lib->installedCount(),
                                    m_lib->account(), dlSummary, cloudPtr);
    }
}

// ---------------------------------------------------------------------------
// Per-Game Config, PE Auto-Profile & Save Snapshots
// ---------------------------------------------------------------------------

void SteamDeckWindow::refreshTuningFields() {
    if (!m_lib || !m_tabBuilt[TabTuning])
        return;

    const SteamGameEntry *g = m_selectedGameId.isEmpty() ? nullptr : m_lib->findById(m_selectedGameId);
    const GameLaunchConfig cfg = g ? g->launchCfg : m_lib->config().globalDefaultLaunch;

    m_tuningHeaderLabel->setText(g ? g->title : QStringLiteral("Default Profile"));

    const PeArch arch = (g && g->binaryProfile.valid) ? g->binaryProfile.arch : cfg.detectedArch;
    if (g && g->binaryProfile.valid) {
        m_tuningPePill->setText(g->binaryProfile.summaryString());
        m_tuningPePill->show();
    } else if (arch != PeArch::Unknown) {
        m_tuningPePill->setText(peArchLabel(arch));
        m_tuningPePill->show();
    } else {
        m_tuningPePill->hide();
    }

    // Honest Win64 CPU labeling: Hangover 11.16 routes ALL Win64 PEs via FEX ARM64EC!
    const bool win64 = isWin64Arch(arch);
    m_cpuCombo->setVisible(!win64);
    m_cpuCombo->setEnabled(!win64);
    m_cpuLockedLabel->setVisible(win64);
    if (win64) {
        m_cpuLockedLabel->setText(cpuBackendLabelForArch(cfg.cpuBackend, arch));
    } else {
        m_cpuCombo->setCurrentIndex(static_cast<int>(cfg.cpuBackend));
    }

    const int gpuIdx = m_gpuCombo->findData(static_cast<int>(cfg.graphicsBackend));
    m_gpuCombo->setCurrentIndex(gpuIdx >= 0 ? gpuIdx : 0);
    m_resCombo->setCurrentIndex(static_cast<int>(cfg.resolution));
    if (m_windowModeCombo)
        m_windowModeCombo->setCurrentIndex(static_cast<int>(cfg.windowMode));
    m_fpsCombo->setCurrentIndex(static_cast<int>(cfg.fpsCap));
    m_steamModeCombo->setCurrentIndex(static_cast<int>(cfg.steamMode));
    if (m_faceLayoutCombo) {
        const QSignalBlocker bf(m_faceLayoutCombo);
        m_faceLayoutCombo->setCurrentIndex(static_cast<int>(cfg.faceButtonLayout));
    }
    m_launchArgsEdit->setText(cfg.customLaunchArgs);
    m_envVarsEdit->setText(cfg.customEnvVars);

    {
        const QSignalBlocker b1(m_a73PinCheck);
        const QSignalBlocker b2(m_shaderCacheCheck);
        const QSignalBlocker b3(m_mangohudCheck);
        const QSignalBlocker b4(m_steamlessCheck);
        const QSignalBlocker b5(m_drsCheck);
        m_a73PinCheck->setChecked(cfg.pinA73BigCores);
        m_shaderCacheCheck->setChecked(cfg.shaderDynarecCache);
        m_mangohudCheck->setChecked(cfg.mangohudEnabled);
        m_steamlessCheck->setChecked(cfg.autoUnpackSteamless);
        if (m_drsCheck)
            m_drsCheck->setChecked(cfg.drsMode == DrsMode::Auto);
    }

    // Populate Alternate .exe selector
    {
        const QSignalBlocker bExe(m_exeCombo);
        m_exeCombo->clear();
        if (g) {
            QStringList exes = g->candidateExes;
            if (!g->exePath.isEmpty() && !exes.contains(g->exePath))
                exes.prepend(g->exePath);
            int curIdx = 0;
            for (int i = 0; i < exes.size(); ++i) {
                const QString &p = exes.at(i);
                const QString rel = (!g->installDir.isEmpty() && p.startsWith(g->installDir))
                                        ? QDir(g->installDir).relativeFilePath(p)
                                        : QFileInfo(p).fileName();
                m_exeCombo->addItem(rel, p);
                if (p == g->exePath)
                    curIdx = i;
            }
            if (m_exeCombo->count() > 0) {
                m_exeCombo->setCurrentIndex(curIdx);
                m_exeCombo->setEnabled(true);
            } else {
                m_exeCombo->addItem(QStringLiteral("(Not installed)"));
                m_exeCombo->setEnabled(false);
            }
        } else {
            m_exeCombo->addItem(QStringLiteral("(Select a game)"));
            m_exeCombo->setEnabled(false);
        }
    }

    m_verifyGameBtn->setEnabled(g && g->appId > 0 && g->installed);
    m_snapshotNowBtn->setEnabled(g && g->installed);

    // Populate Honest Hardware Test Card (auto-filled from last MangoHud session if available!)
    if (m_testStatusCombo && m_testMetricsLabel && m_testNotesEdit && m_saveTestBtn) {
        const QSignalBlocker bTest(m_testStatusCombo);
        if (g) {
            const HardwareTestRecord rec = g->hardwareTest;
            const int statusIdx = m_testStatusCombo->findData(static_cast<int>(rec.status));
            m_testStatusCombo->setCurrentIndex(statusIdx >= 0 ? statusIdx : 0);
            m_testStatusCombo->setEnabled(true);
            m_testNotesEdit->setText(rec.notes);
            m_testNotesEdit->setEnabled(true);
            m_saveTestBtn->setEnabled(true);

            auto sit = m_lastSessionMetrics.constFind(g->id);
            if (sit != m_lastSessionMetrics.constEnd() && sit->avgFrameMs > 0.1) {
                m_testMetricsLabel->setText(QStringLiteral("Last run: %1 FPS · %2 ms avg · %3 ms p99")
                                                .arg(sit->avgFps, 0, 'f', 1)
                                                .arg(sit->avgFrameMs, 0, 'f', 1)
                                                .arg(sit->p99FrameMs, 0, 'f', 1));
            } else if (rec.isTested() && !rec.compactMetricsSummary().isEmpty()) {
                m_testMetricsLabel->setText(QStringLiteral("%1: %2")
                                                .arg(rec.source == QLatin1String("bundled")
                                                         ? QStringLiteral("Ledger")
                                                         : QStringLiteral("Measured"),
                                                     rec.compactMetricsSummary()));
            } else {
                m_testMetricsLabel->setText(QStringLiteral("Untested on this device"));
            }
        } else {
            m_testStatusCombo->setCurrentIndex(0);
            m_testStatusCombo->setEnabled(false);
            m_testNotesEdit->clear();
            m_testNotesEdit->setEnabled(false);
            m_saveTestBtn->setEnabled(false);
            m_testMetricsLabel->setText(QStringLiteral("Select a game"));
        }
    }

    refreshSnapshotStatusForSelected();
    refreshCloudStatusForSelected();
}

void SteamDeckWindow::saveHardwareTestFromUi() {
    if (!m_lib || m_selectedGameId.isEmpty() || !m_testStatusCombo)
        return;
    const SteamGameEntry *g = m_lib->findById(m_selectedGameId);
    if (!g)
        return;

    HardwareTestRecord rec = g->hardwareTest;
    rec.gameId = g->id;
    rec.appId = g->appId;
    rec.title = g->title;
    rec.status = static_cast<CompatTestStatus>(m_testStatusCombo->currentData().toInt());
    rec.notes = m_testNotesEdit ? m_testNotesEdit->text().trimmed() : QString();
    rec.source = QStringLiteral("user");
    rec.testedEpochMs = QDateTime::currentMSecsSinceEpoch();

    // Auto-fill measured MangoHud session metrics if a recent run was recorded
    auto sit = m_lastSessionMetrics.constFind(g->id);
    if (sit != m_lastSessionMetrics.constEnd() && sit->avgFrameMs > 0.1) {
        rec.avgFps = sit->avgFps;
        rec.avgFrameMs = sit->avgFrameMs;
        rec.p99FrameMs = sit->p99FrameMs;
        rec.testedProfile = sit->profile;
    } else if (rec.testedProfile.isEmpty()) {
        rec.testedProfile = g->launchCfg.summaryString();
    }

    m_lib->saveHardwareTestRecord(rec);
    refreshTuningFields();
    onSelectedGameChanged();
    if (m_stage) {
        m_stage->showToast(QStringLiteral("Saved hardware test: %1 (%2)")
                               .arg(g->title, compatTestStatusLabel(rec.status)), 2200);
    }
}

void SteamDeckWindow::refreshSnapshotStatusForSelected() {
    if (!m_tabBuilt[TabTuning] || !m_snapshotStatusLabel)
        return;
    if (m_selectedGameId.isEmpty()) {
        m_snapshotStatusLabel->setText(QStringLiteral("Save Backups: --"));
        if (m_restoreSnapBtn)
            m_restoreSnapBtn->setEnabled(false);
        return;
    }
    const auto snaps = SaveSnapshotter::listSnapshots(m_selectedGameId);
    if (snaps.isEmpty()) {
        m_snapshotStatusLabel->setText(QStringLiteral("Save Backups: 0"));
        if (m_restoreSnapBtn)
            m_restoreSnapBtn->setEnabled(false);
    } else {
        const auto &latest = snaps.first();
        m_snapshotStatusLabel->setText(QStringLiteral("Save Backups: %1 (%2)")
                                           .arg(snaps.size())
                                           .arg(formatSizeBytes(latest.sizeBytes)));
        if (m_restoreSnapBtn)
            m_restoreSnapBtn->setEnabled(!(m_cloudMgr && m_cloudMgr->isSyncing()));
    }
}

void SteamDeckWindow::refreshCloudStatusForSelected() {
    if (!m_tabBuilt[TabTuning] || !m_cloudStatusLabel || !m_cloudSyncBtn)
        return;
    const SteamGameEntry *g = (m_lib && !m_selectedGameId.isEmpty()) ? m_lib->findById(m_selectedGameId) : nullptr;
    if (!g || g->appId == 0) {
        m_cloudStatusLabel->setText(QStringLiteral("Cloud: Local game (no Steam Cloud)"));
        m_cloudStatusLabel->setStyleSheet(QStringLiteral("color: #64748B; font-size: 11px; font-weight: 600;"));
        m_cloudSyncBtn->setEnabled(false);
        return;
    }

    const bool canSync = g->installed && m_authDepot && m_authDepot->isSignedIn() && m_cloudMgr && !m_cloudMgr->isSyncing();
    m_cloudSyncBtn->setEnabled(canSync);

    const CloudGameState st = m_cloudMgr ? m_cloudMgr->cachedState(g->appId) : CloudGameState{};
    const QString quotaPart = (st.quotaMaxBytes > 0)
                                  ? QStringLiteral(" · %1 / %2")
                                        .arg(st.quotaUsedBytes > 0 ? formatSizeBytes(st.quotaUsedBytes) : QStringLiteral("0 B"),
                                             formatSizeBytes(st.quotaMaxBytes))
                                  : QString();

    QString line;
    QString color = QStringLiteral("#7DD3FC");
    switch (st.status) {
    case CloudSyncStatus::Synced: {
        const QString rel = formatRelativeTime(st.lastSyncEpochMs);
        line = QStringLiteral("Cloud: Synced%1%2")
                   .arg(rel.isEmpty() ? QString() : (QStringLiteral(" ") + rel), quotaPart);
        color = QStringLiteral("#86EFAC");
        break;
    }
    case CloudSyncStatus::Syncing:
        line = QStringLiteral("Cloud: Syncing...");
        color = QStringLiteral("#38BDF8");
        break;
    case CloudSyncStatus::PendingUpload:
        line = QStringLiteral("Cloud: Pending Upload%1").arg(quotaPart);
        color = QStringLiteral("#FCD34D");
        break;
    case CloudSyncStatus::Conflict:
        line = QStringLiteral("Cloud: Conflict — tap ☁ Sync to resolve");
        color = QStringLiteral("#FCA5A5");
        break;
    case CloudSyncStatus::Offline:
        line = QStringLiteral("Cloud: Offline%1").arg(quotaPart);
        color = QStringLiteral("#94A3B8");
        break;
    case CloudSyncStatus::Unsupported:
        line = QStringLiteral("Cloud: Not Supported");
        color = QStringLiteral("#64748B");
        break;
    case CloudSyncStatus::Error:
        line = st.statusDetail.trimmed().isEmpty()
                   ? QStringLiteral("Cloud: Sync Error")
                   : QStringLiteral("Cloud: %1").arg(st.statusDetail.trimmed());
        color = QStringLiteral("#FDBA74");
        break;
    case CloudSyncStatus::Idle:
    default:
        line = st.lastSyncEpochMs > 0
                   ? QStringLiteral("Cloud: Synced %1%2").arg(formatRelativeTime(st.lastSyncEpochMs), quotaPart)
                   : QStringLiteral("Cloud: Not synced yet");
        color = QStringLiteral("#94A3B8");
        break;
    }

    m_cloudStatusLabel->setText(line);
    m_cloudStatusLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 11px; font-weight: 700;").arg(color));
}

void SteamDeckWindow::showCloudSyncBanner(const QString &message, int current, int total) {
    if (!m_tabBuilt[TabLibrary] || !m_cloudBannerFrame || !m_cloudBannerLabel || !m_cloudBannerProgress) {
        return;
    }
    m_cloudBannerLabel->setText(message);
    if (total > 0) {
        m_cloudBannerProgress->setRange(0, total);
        m_cloudBannerProgress->setValue(std::clamp(current, 0, total));
    } else {
        m_cloudBannerProgress->setRange(0, 0);
    }
    m_cloudBannerFrame->show();
}

void SteamDeckWindow::hideCloudSyncBanner() {
    if (m_cloudBannerFrame)
        m_cloudBannerFrame->hide();
}

void SteamDeckWindow::refreshCloudSyncActionGating() {
    const bool cloudSyncing = m_pendingLaunchActive || (m_cloudMgr && m_cloudMgr->isSyncing());
    const SteamGameEntry *g = (m_lib && !m_selectedGameId.isEmpty()) ? m_lib->findById(m_selectedGameId) : nullptr;
    if (m_primaryActionBtn && g && g->installed) {
        m_primaryActionBtn->setText(m_pendingLaunchActive ? QStringLiteral("☁ Syncing...") : QStringLiteral("▶ Play"));
        m_primaryActionBtn->setEnabled(!cloudSyncing);
    }
    if (m_saveLaunchBtn)
        m_saveLaunchBtn->setEnabled(!cloudSyncing);
    if (m_tabBuilt[TabTuning]) {
        refreshCloudStatusForSelected();
        refreshSnapshotStatusForSelected();
    }
}

std::unique_ptr<CloudConflictDialog> SteamDeckWindow::createCloudConflictDialog(const CloudConflictSummary &summary) {
    const duoshared::ThemeMode mode = duoshared::parseThemeMode(
        m_lib ? m_lib->config().themeMode : QStringLiteral("midnight"));
    auto dlg = std::make_unique<CloudConflictDialog>(summary, mode, this);
    const QPoint center = mapToGlobal(rect().center());
    dlg->move(center.x() - dlg->width() / 2, center.y() - dlg->height() / 2);
    return dlg;
}

void SteamDeckWindow::presentCloudConflictDialog(quint32 appId, const CloudConflictSummary &summary) {
    if (m_destroying)
        return;
    if (m_activeConflictDialog) {
        m_activeConflictDialog->disconnect(this);
        m_activeConflictDialog->close();
        m_activeConflictDialog->deleteLater();
        m_activeConflictDialog = nullptr;
    }

    auto dlgPtr = createCloudConflictDialog(summary);
    CloudConflictDialog *dlg = dlgPtr.release();
    m_activeConflictDialog = dlg;
    connect(dlg, &QDialog::finished, this, [this, dlg, appId](int) {
        const auto choice = dlg->resolution();
        if (m_activeConflictDialog == dlg)
            m_activeConflictDialog = nullptr;
        dlg->deleteLater();
        if (m_cloudMgr && !m_destroying)
            m_cloudMgr->resolveConflict(appId, choice);
    });
    dlg->open();
}

void SteamDeckWindow::triggerSaveSnapshotAsync(const SteamGameEntry &game, const QString &reason, bool showToastOnDone) {
    if (!m_lib)
        return;
    const DuoSteamConfig cfg = m_lib->config();
    const QString pfx = resolvePrefixDirForGame(game, cfg);
    if (!QDir(pfx).exists()) {
        if (showToastOnDone && m_stage)
            m_stage->showToast(QStringLiteral("No save folder yet"), 2000);
        return;
    }

    QPointer<SteamDeckWindow> self(this);
    SaveSnapshotter::createSnapshotAsync(
        game.id, game.appId, pfx, reason, cfg.maxSnapshotsPerGame,
        [self, showToastOnDone](const SaveSnapshotMeta &meta, bool dedupSkipped, const QString &error) {
            if (!self)
                return;
            if (self->m_tabBuilt[TabTuning])
                self->refreshSnapshotStatusForSelected();
            if (showToastOnDone && self->m_stage) {
                if (!error.isEmpty())
                    self->m_stage->showToast(QStringLiteral("Backup failed: %1").arg(error), 2600);
                else if (dedupSkipped)
                    self->m_stage->showToast(QStringLiteral("Saves up to date"), 2000);
                else
                    self->m_stage->showToast(QStringLiteral("Save backup created (%1)").arg(formatSizeBytes(meta.sizeBytes)), 2200);
            }
        });
}

void SteamDeckWindow::saveCurrentTuningFromUi(bool launchAfter) {
    if (!m_lib || !m_tabBuilt[TabTuning])
        return;

    const SteamGameEntry *existing = m_selectedGameId.isEmpty() ? nullptr : m_lib->findById(m_selectedGameId);
    GameLaunchConfig cfg = existing ? existing->launchCfg : m_lib->config().globalDefaultLaunch;

    if (m_cpuCombo->isVisible())
        cfg.cpuBackend = static_cast<CpuBackend>(std::max(0, m_cpuCombo->currentIndex()));
    else
        cfg.cpuBackend = CpuBackend::FexEmu;
    const QVariant gpuData = m_gpuCombo->currentData();
    cfg.graphicsBackend = gpuData.isValid()
                              ? static_cast<GraphicsBackend>(gpuData.toInt())
                              : GraphicsBackend::DxvkMainline;
    cfg.resolution = static_cast<ResolutionPreset>(std::max(0, m_resCombo->currentIndex()));
    if (m_windowModeCombo)
        cfg.windowMode = static_cast<WindowMode>(std::max(0, m_windowModeCombo->currentIndex()));
    cfg.fpsCap = static_cast<FpsCap>(std::max(0, m_fpsCombo->currentIndex()));
    cfg.steamMode = static_cast<SteamMode>(std::max(0, m_steamModeCombo->currentIndex()));
    if (m_faceLayoutCombo) {
        cfg.faceButtonLayout = static_cast<GamepadFaceLayout>(std::max(0, m_faceLayoutCombo->currentIndex()));
        if (cfg.faceButtonLayout != GamepadFaceLayout::Custom) {
            cfg.customButtonMap.clear();
            cfg.controllerProfileName.clear();
        }
    }
    cfg.customLaunchArgs = m_launchArgsEdit->text().trimmed();
    cfg.customEnvVars = m_envVarsEdit->text().trimmed();
    cfg.pinA73BigCores = m_a73PinCheck->isChecked();
    cfg.shaderDynarecCache = m_shaderCacheCheck->isChecked();
    cfg.mangohudEnabled = m_mangohudCheck->isChecked();
    cfg.autoUnpackSteamless = m_steamlessCheck->isChecked();
    if (m_drsCheck)
        cfg.drsMode = m_drsCheck->isChecked() ? DrsMode::Auto : DrsMode::Off;

    if (!m_selectedGameId.isEmpty()) {
        m_lib->updateLaunchConfig(m_selectedGameId, cfg);
        onSelectedGameChanged();
        if (m_stage)
            m_stage->showToast(QStringLiteral("Saved settings: %1").arg(cfg.playerSummaryString()), 2000);
        if (launchAfter) {
            if (const SteamGameEntry *updated = m_lib->findById(m_selectedGameId)) {
                if (updated->installed)
                    launchGame(*updated);
            }
        }
    } else {
        DuoSteamConfig globalCfg = m_lib->config();
        globalCfg.globalDefaultLaunch = cfg;
        m_lib->setConfig(globalCfg);
        if (m_stage)
            m_stage->showToast(QStringLiteral("Saved default profile"), 2000);
    }
}

void SteamDeckWindow::showLogsDialog() {
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Diagnostics & Launch Logs"));
    dlg.resize(std::min(760, width() - 20), std::min(460, height() - 20));
    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(12, 10, 12, 10);
    lay->setSpacing(8);

    auto *lbl = new QLabel(QStringLiteral("Diagnostics & Recent Output"), &dlg);
    lbl->setStyleSheet(QStringLiteral("color: #66C0F4; font-size: 13px; font-weight: 800;"));
    lay->addWidget(lbl);

    auto *edit = new QPlainTextEdit(&dlg);
    edit->setReadOnly(true);
    edit->setLineWrapMode(QPlainTextEdit::WidgetWidth);
    edit->setStyleSheet(QStringLiteral(
        "QPlainTextEdit { background: #070B12; color: #CBD5E1; border: 1px solid #263248;"
        "border-radius: 8px; font-family: monospace; font-size: 11px; }"));
    QStringList sections;
    if (m_lib && !m_selectedGameId.isEmpty()) {
        if (const SteamGameEntry *g = m_lib->findById(m_selectedGameId)) {
            QStringList diag;
            diag << QStringLiteral("Game: %1 (AppID %2)").arg(g->title).arg(g->appId);
            if (g->binaryProfile.valid)
                diag << QStringLiteral("Binary: %1").arg(g->binaryProfile.summaryString());
            diag << QStringLiteral("Launch Stack: %1 · %2").arg(g->launchCfg.summaryString(), steamModeLabel(g->launchCfg.steamMode));
            if (g->hardwareTest.isTested()) {
                if (!g->hardwareTest.testedProfile.trimmed().isEmpty())
                    diag << QStringLiteral("Tested Profile: %1").arg(g->hardwareTest.testedProfile.trimmed());
                if (!g->hardwareTest.notes.trimmed().isEmpty())
                    diag << QStringLiteral("Compat Notes: %1").arg(g->hardwareTest.notes.trimmed());
            }
            sections << QStringLiteral("=== Game Diagnostics ===\n") + diag.join(QLatin1Char('\n'));
        }
    }
    const QString logs = recentLaunchLogs();
    sections << QStringLiteral("=== Recent Launch Output ===\n") +
                    (logs.isEmpty() ? QStringLiteral("No launch logs yet.") : logs);
    edit->setPlainText(sections.join(QStringLiteral("\n\n")));
    edit->moveCursor(QTextCursor::End);
    lay->addWidget(edit, 1);

    auto *closeBtn = new QPushButton(QStringLiteral("Close"), &dlg);
    closeBtn->setMinimumHeight(44);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    lay->addWidget(closeBtn);
    dlg.exec();
}

std::unique_ptr<QDialog> SteamDeckWindow::createAboutDialog() {
    auto dlg = std::make_unique<QDialog>(this);
    dlg->setWindowTitle(QStringLiteral("About DuoSteam"));
    const int dlgW = std::min(680, std::max(460, width() - 40));
    const int dlgH = std::min(440, std::max(340, height() - 36));
    dlg->resize(dlgW, dlgH);

    const duoshared::ThemeMode mode = duoshared::parseThemeMode(
        m_lib ? m_lib->config().themeMode : QStringLiteral("midnight"));
    dlg->setStyleSheet(duoshared::duoAppStyleSheet(mode, QString::fromLatin1(kAccentHex),
                                                   QString::fromLatin1(kPrimaryBgHex),
                                                   QString::fromLatin1(kPrimaryHoverHex)));

    auto *lay = new QVBoxLayout(dlg.get());
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);

    auto *scroll = new QScrollArea(dlg.get());
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    duoshared::enableTouchScroll(scroll);

    auto *content = new QWidget(scroll);
    content->setObjectName(QStringLiteral("ScrollContent"));
    auto *cLay = new QVBoxLayout(content);
    cLay->setContentsMargins(2, 2, 6, 2);
    cLay->setSpacing(10);

    auto *titleLbl = new QLabel(QStringLiteral("DuoSteam %1").arg(QStringLiteral(DUOSTEAM_VERSION)), content);
    titleLbl->setStyleSheet(QStringLiteral("color: #F8FAFC; font-size: 20px; font-weight: 800;"));
    cLay->addWidget(titleLbl);

    auto *summaryLbl = new QLabel(
        QStringLiteral("Dual-screen PC and Steam game launcher with integrated companion controls."),
        content);
    summaryLbl->setWordWrap(true);
    summaryLbl->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 13px;"));
    cLay->addWidget(summaryLbl);

    auto *techCard = new QFrame(content);
    techCard->setObjectName(QStringLiteral("CardFrame"));
    auto *tLay = new QVBoxLayout(techCard);
    tLay->setContentsMargins(12, 10, 12, 10);
    tLay->setSpacing(6);

    auto *techHeading = new QLabel(QStringLiteral("Technical Details"), techCard);
    techHeading->setStyleSheet(QStringLiteral("color: #66C0F4; font-size: 13px; font-weight: 800;"));
    tLay->addWidget(techHeading);

    auto *techBody = new QLabel(
        QStringLiteral(
            "• Native Qt6 / C++20 dual-screen architecture (zero Electron) for Wayland DSI-1 + DP-1\n"
            "• Passwordless Steam QR authentication (IAuthenticationService) stored in a 0600 AES-256-GCM local session vault\n"
            "• Indexed SQLite WAL library database and persistent headless DepotDownloader queue with lid-closed keep-awake\n"
            "• Compatibility stack: Native ARM64 OpenJDK / libGDX runtime, Hangover / FEX ARM64EC (Win64), Box64 (Win32 / Linux x64), DXVK-Sarek, DXVK 2, and WineD3D (Turnip Vulkan / Freedreno GL)\n"
            "• Static PE/ELF binary auto-profiler, hardlink Wine prefixes, pre-warmed wineserver, Goldberg (gbe_fork) Steam shim, and Steamless .bind support\n"
            "• Content-addressed Zstd save snapshots with SHA-256 deduplication and automatic bidirectional Steam Cloud Sync (native Steam CM WebSocket, universal PICS ufs + Root 0, 3-way conflict protection)\n"
            "• Kernel uinput virtual PC trackpad and non-blocking hotkey macros, MangoHud FPS telemetry, aw86927 LRA haptics, and duo-gamemode Cortex-A73 boost"),
        techCard);
    techBody->setWordWrap(true);
    techBody->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 12px; line-height: 1.4;"));
    tLay->addWidget(techBody);
    cLay->addWidget(techCard);
    cLay->addStretch(1);

    scroll->setWidget(content);
    lay->addWidget(scroll, 1);

    auto *closeBtn = new QPushButton(QStringLiteral("Close"), dlg.get());
    closeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    closeBtn->setMinimumHeight(44);
    connect(closeBtn, &QPushButton::clicked, dlg.get(), &QDialog::accept);
    lay->addWidget(closeBtn);

    return dlg;
}

void SteamDeckWindow::showAboutDialog() {
    auto dlg = createAboutDialog();
    dlg->exec();
}

// ---------------------------------------------------------------------------
// Downloads & Settings Refresh
// ---------------------------------------------------------------------------

void SteamDeckWindow::refreshDownloadsList() {
    if (!m_authDepot || !m_tabBuilt[TabDownloads] || !m_downloadList)
        return;

    const bool ka = m_authDepot->keepAwakeActive();
    m_keepAwakePill->setText(ka ? QStringLiteral("Keep-Awake: Active")
                                : QStringLiteral("Keep-Awake: Standby"));
    m_keepAwakePill->setStyleSheet(ka ? QStringLiteral("color: #86EFAC; background: rgba(34,197,94,0.18); border: 1px solid #22C55E; border-radius: 9px; padding: 5px 10px; font-size: 12px; font-weight: 800;")
                                      : QStringLiteral("color: #94A3B8; background: #0B111C; border: 1px solid #263248; border-radius: 9px; padding: 5px 10px; font-size: 12px; font-weight: 700;"));

    const QString bin = m_authDepot->resolveDepotDownloaderBinary();
    if (bin.isEmpty()) {
        m_downloaderBinPill->setText(QStringLiteral("Downloader Missing"));
        m_downloaderBinPill->show();
    } else {
        m_downloaderBinPill->hide();
    }

    const QString prevId = m_downloadList->currentItem() ? m_downloadList->currentItem()->data(Qt::UserRole).toString() : QString();
    m_downloadList->clear();

    const auto q = m_authDepot->queue();
    bool hasActive = false;
    int restoreRow = 0;
    for (int i = 0; i < q.size(); ++i) {
        const auto &job = q[i];
        QString line = QStringLiteral("[%1] %2 — %3%")
                           .arg(job.status.toUpper(), job.title)
                           .arg(job.progressPct, 0, 'f', 1);
        if (job.speedMBps > 0.05)
            line += QStringLiteral(" · %1 MB/s").arg(job.speedMBps, 0, 'f', 1);
        if (!job.errorMsg.isEmpty())
            line += QStringLiteral(" · %1").arg(job.errorMsg);

        auto *it = new QListWidgetItem(line, m_downloadList);
        it->setData(Qt::UserRole, job.jobId);
        if (job.jobId == prevId)
            restoreRow = i;
        if (job.status == QLatin1String("downloading") || job.status == QLatin1String("verifying")) {
            hasActive = true;
            m_activeDlProgress->setValue(static_cast<int>(job.progressPct * 10.0));
            m_activeDlProgress->setFormat(QStringLiteral("%1 — %2% (%3 MB/s)")
                                              .arg(job.title)
                                              .arg(job.progressPct, 0, 'f', 1)
                                              .arg(job.speedMBps, 0, 'f', 1));
        }
    }
    if (!q.isEmpty())
        m_downloadList->setCurrentRow(restoreRow);
    if (!hasActive) {
        m_activeDlProgress->setValue(0);
        m_activeDlProgress->setFormat(q.isEmpty() ? QStringLiteral("No downloads")
                                                  : QStringLiteral("Idle (%1 queued)").arg(q.size()));
    }
}

void SteamDeckWindow::refreshSettingsUi() {
    if (!m_lib || !m_tabBuilt[TabSettings])
        return;

    const SteamAccountState acc = m_lib->account();
    const DuoSteamConfig cfg = m_lib->config();

    const bool signedIn = m_authDepot && m_authDepot->isSignedIn();
    if (!signedIn) {
        m_sessionPersonaLabel->setText(QStringLiteral("Offline Mode"));
        m_sessionStatusPill->setText(QStringLiteral("● Not Signed In"));
        m_sessionStatusPill->setStyleSheet(QStringLiteral(
            "color: #FCD34D; background: rgba(245,158,11,0.16); border: 1px solid #F59E0B;"
            "border-radius: 8px; padding: 4px 10px; font-size: 11px; font-weight: 700;"));
        if (m_syncLibBtn)
            m_syncLibBtn->setEnabled(false);
        if (m_signOutBtn) {
            m_signOutBtn->setText(QStringLiteral("Sign In with Steam"));
            m_signOutBtn->setObjectName(QStringLiteral("PrimaryButton"));
            if (m_signOutBtn->style()) {
                m_signOutBtn->style()->unpolish(m_signOutBtn);
                m_signOutBtn->style()->polish(m_signOutBtn);
            }
        }
    } else {
        m_sessionPersonaLabel->setText(acc.displayName().isEmpty() ? QStringLiteral("Steam Account") : acc.displayName());
        if (m_syncLibBtn)
            m_syncLibBtn->setEnabled(true);
        if (m_signOutBtn) {
            m_signOutBtn->setText(QStringLiteral("Sign Out"));
            m_signOutBtn->setObjectName(QStringLiteral("DangerButton"));
            if (m_signOutBtn->style()) {
                m_signOutBtn->style()->unpolish(m_signOutBtn);
                m_signOutBtn->style()->polish(m_signOutBtn);
            }
        }

        if (acc.offlineCachedSession) {
            m_sessionStatusPill->setText(QStringLiteral("● Offline"));
            m_sessionStatusPill->setStyleSheet(QStringLiteral(
                "color: #FCD34D; background: rgba(245,158,11,0.16); border: 1px solid #F59E0B;"
                "border-radius: 8px; padding: 4px 10px; font-size: 11px; font-weight: 700;"));
        } else {
            m_sessionStatusPill->setText(QStringLiteral("● Online"));
            m_sessionStatusPill->setStyleSheet(QStringLiteral(
                "color: #86EFAC; background: rgba(34,197,94,0.16); border: 1px solid #22C55E;"
                "border-radius: 8px; padding: 4px 10px; font-size: 11px; font-weight: 700;"));
        }
    }

    const duoshared::ThemeMode mode = duoshared::parseThemeMode(cfg.themeMode);
    m_themeToggleBtn->setText(QStringLiteral("Theme: %1").arg(duoshared::themeModeDisplayName(mode)));

    // Populate detected SD roots
    {
        const QSignalBlocker bSd(m_sdRootCombo);
        m_sdRootCombo->clear();
        m_sdRootCombo->addItem(QStringLiteral("Internal Storage"), QString());
        const QStringList sdRoots = SteamLibrary::detectMountedSdRoots();
        int selIdx = 0;
        for (const QString &root : sdRoots) {
            const QString target = root + QStringLiteral("/DuoLibrary/Games/Steam");
            const qint64 freeB = SteamAuthDepotManager::freeBytesForPath(root);
            const QString label = QStringLiteral("SD: %1 (%2 free)")
                                      .arg(QFileInfo(root).fileName(), formatSizeBytes(freeB));
            m_sdRootCombo->addItem(label, target);
            if (!cfg.sdLibraryRoot.isEmpty() && (cfg.sdLibraryRoot == target || cfg.sdLibraryRoot == root))
                selIdx = m_sdRootCombo->count() - 1;
        }
        if (!cfg.sdLibraryRoot.isEmpty() && selIdx == 0) {
            m_sdRootCombo->addItem(cfg.sdLibraryRoot, cfg.sdLibraryRoot);
            selIdx = m_sdRootCombo->count() - 1;
        }
        m_sdRootCombo->setCurrentIndex(selIdx);
    }

    const qint64 activeFree = SteamAuthDepotManager::freeBytesForPath(cfg.activeInstallRoot());
    m_storageFreeLabel->setText(QStringLiteral("%1 free").arg(formatSizeBytes(activeFree)));

    {
        const QSignalBlocker b1(m_useSdCheck);
        const QSignalBlocker b2(m_autoSleepCheck);
        const QSignalBlocker b3(m_hapticsCheck);
        const QSignalBlocker b4(m_gamemodeCheck);
        const QSignalBlocker b5(m_autoSnapshotCheck);
        const QSignalBlocker b6(m_prewarmCheck);
        const QSignalBlocker b7(m_autoSleepSecCombo);

        m_useSdCheck->setChecked(cfg.useSdForNewInstalls);
        m_autoSleepCheck->setChecked(cfg.autoSleepDarkTrackpad);
        m_hapticsCheck->setChecked(cfg.hapticsEnabled);
        m_gamemodeCheck->setChecked(cfg.useGamemode);
        m_autoSnapshotCheck->setChecked(cfg.autoSnapshotSaves);
        if (m_autoSyncCloudCheck) {
            const QSignalBlocker bc(m_autoSyncCloudCheck);
            m_autoSyncCloudCheck->setChecked(cfg.autoSyncCloudSaves);
        }
        m_prewarmCheck->setChecked(cfg.prewarmWineserver);

        int secIdx = m_autoSleepSecCombo->findData(cfg.autoSleepSeconds);
        if (secIdx < 0)
            secIdx = 1; // 20s
        m_autoSleepSecCombo->setCurrentIndex(secIdx);
        m_autoSleepSecCombo->setEnabled(cfg.autoSleepDarkTrackpad);

        if (m_globalFaceLayoutCombo) {
            const QSignalBlocker bfl(m_globalFaceLayoutCombo);
            QString sysLayout = cfg.gamepadFaceLayout;
            QFile lf(QStringLiteral("/etc/duo/gamepad-layout"));
            if (lf.open(QIODevice::ReadOnly)) {
                const QString raw = QString::fromUtf8(lf.readAll()).trimmed().toLower();
                if (raw == QLatin1String("xbox") || raw == QLatin1String("positional"))
                    sysLayout = QStringLiteral("xbox");
                else if (!raw.isEmpty())
                    sysLayout = QStringLiteral("labels");
            }
            const int flIdx = m_globalFaceLayoutCombo->findData(sysLayout);
            m_globalFaceLayoutCombo->setCurrentIndex(flIdx >= 0 ? flIdx : 0);
        }

        if (m_telShowGraphCheck) {
            const QSignalBlocker bg(m_telShowGraphCheck);
            m_telShowGraphCheck->setChecked(cfg.telemetryShowFrameTimeGraph);
        }
        if (m_telShowFpsCheck) {
            const QSignalBlocker bf(m_telShowFpsCheck);
            m_telShowFpsCheck->setChecked(cfg.telemetryShowFps);
        }
        if (m_telShowCpuCheck) {
            const QSignalBlocker bc(m_telShowCpuCheck);
            m_telShowCpuCheck->setChecked(cfg.telemetryShowCpu);
        }
        if (m_telShowGpuCheck) {
            const QSignalBlocker bgu(m_telShowGpuCheck);
            m_telShowGpuCheck->setChecked(cfg.telemetryShowGpu);
        }
        if (m_hideUnlikelyCheck) {
            const QSignalBlocker bh(m_hideUnlikelyCheck);
            m_hideUnlikelyCheck->setChecked(cfg.hideUnlikelyPlayable);
        }
        if (m_autoScreenSpecsCheck) {
            const QSignalBlocker bas(m_autoScreenSpecsCheck);
            m_autoScreenSpecsCheck->setChecked(cfg.autoScreenSpecs);
        }
        if (m_telShowMemCheck) {
            const QSignalBlocker bm(m_telShowMemCheck);
            m_telShowMemCheck->setChecked(cfg.telemetryShowMemory);
        }
    }
    updateFeasibilityProgressUi(m_lib->screenedCount(), m_lib->screenableTotalCount(), m_lib->unlikelyCount());
    readTopScreenBrightness();
}

void SteamDeckWindow::updateFeasibilityProgressUi(int screened, int total, int unlikelyCount) {
    if (m_screenSpecsProgressLabel) {
        m_screenSpecsProgressLabel->setText(
            QStringLiteral("Specs: %1/%2 screened · %3 unlikely")
                .arg(screened)
                .arg(total)
                .arg(unlikelyCount));
    }
    if (m_screenSpecsBtn && m_lib) {
        m_screenSpecsBtn->setText(m_lib->isFeasibilityScreeningActive()
                                      ? QStringLiteral("Screening...")
                                      : QStringLiteral("Screen Specs"));
    }
}

// ---------------------------------------------------------------------------
// Validated duosteam-run v2.0.0 Launch Pipeline, 64 KB Ring Buffer & PGID Reaper
// ---------------------------------------------------------------------------

QStringList SteamDeckWindow::buildRunnerArguments(const SteamGameEntry &game,
                                                  const DuoSteamConfig &cfg,
                                                  const QString &telemetryFilePath,
                                                  const SteamAccountState &acc) {
    QStringList args;
    const PeArch arch = game.binaryProfile.valid ? game.binaryProfile.arch : game.launchCfg.detectedArch;
    const QString cpuKey = isWin64Arch(arch) ? QStringLiteral("hangover-fex")
                                             : cpuBackendKey(game.launchCfg.cpuBackend);
    const QString sMode = steamModeKey(game.launchCfg.steamMode);
    const QString prefixDir = resolvePrefixDirForGame(game, cfg);

    const bool effectiveSteamless = (game.launchCfg.steamMode != SteamMode::RealSteam) &&
                                    game.launchCfg.autoUnpackSteamless;
    args << QStringLiteral("--exe") << game.exePath
         << QStringLiteral("--game-id") << (game.id.isEmpty() ? sanitizeKey(game.title) : game.id)
         << QStringLiteral("--cpu") << cpuKey
         << QStringLiteral("--gpu") << graphicsBackendKey(game.launchCfg.graphicsBackend)
         << QStringLiteral("--res") << resolutionKey(game.launchCfg.resolution)
         << QStringLiteral("--window-mode") << windowModeKey(game.launchCfg.windowMode)
         << QStringLiteral("--fps") << QString::number(fpsCapValue(game.launchCfg.fpsCap))
         << QStringLiteral("--drs") << (game.launchCfg.drsMode == DrsMode::Auto ? QStringLiteral("1") : QStringLiteral("0"))
         << QStringLiteral("--steam-mode") << sMode
         << QStringLiteral("--a73-pin") << (game.launchCfg.pinA73BigCores ? QStringLiteral("1") : QStringLiteral("0"))
         << QStringLiteral("--cache") << (game.launchCfg.shaderDynarecCache ? QStringLiteral("1") : QStringLiteral("0"))
         << QStringLiteral("--mangohud") << (game.launchCfg.mangohudEnabled ? QStringLiteral("1") : QStringLiteral("0"))
         << QStringLiteral("--steamless") << (effectiveSteamless ? QStringLiteral("1") : QStringLiteral("0"))
         << QStringLiteral("--prewarm") << (cfg.prewarmWineserver ? QStringLiteral("1") : QStringLiteral("0"))
         << QStringLiteral("--gamemode-owner") << QStringLiteral("caller")
         << QStringLiteral("--prefix") << prefixDir
         << QStringLiteral("--state-file") << telemetryFilePath;

    if (!game.launchCfg.tuDebugFlags.trimmed().isEmpty())
        args << QStringLiteral("--tu-debug") << game.launchCfg.tuDebugFlags.trimmed();
    if (game.appId > 0)
        args << QStringLiteral("--appid") << QString::number(game.appId);
    if (!game.installDir.isEmpty())
        args << QStringLiteral("--workdir") << game.installDir;
    if (!acc.displayName().isEmpty())
        args << QStringLiteral("--account-name") << acc.displayName();
    if (!acc.steamId64.trimmed().isEmpty())
        args << QStringLiteral("--steamid64") << acc.steamId64.trimmed();

    // Safely pass custom KEY=VAL pairs via repeatable --env flags
    if (!game.launchCfg.customEnvVars.trimmed().isEmpty()) {
        const QStringList lines = game.launchCfg.customEnvVars.split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &line : lines) {
            for (const QString &seg : line.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
                const QString pair = seg.trimmed();
                if (pair.contains(QLatin1Char('=')))
                    args << QStringLiteral("--env") << pair;
            }
        }
    }

    // Safe quoted launch argument parsing (fixes Audit 6.5!)
    if (!game.launchCfg.customLaunchArgs.trimmed().isEmpty()) {
        const QStringList parsedArgs = QProcess::splitCommand(game.launchCfg.customLaunchArgs);
        if (!parsedArgs.isEmpty()) {
            args << QStringLiteral("--");
            args << parsedArgs;
        }
    }
    return args;
}

void SteamDeckWindow::appendLogRing(const QByteArray &chunk) {
    if (chunk.isEmpty())
        return;
    m_logRingBuffer.append(chunk);
    if (m_logRingBuffer.size() > kMaxLogRingBytes)
        m_logRingBuffer.remove(0, m_logRingBuffer.size() - kMaxLogRingBytes);
}

void SteamDeckWindow::persistLastLogFile(const QString &gameId) const {
    if (m_logRingBuffer.isEmpty() || gameId.isEmpty())
        return;
    const QString cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/logs");
    QDir().mkpath(cacheDir);
    QSaveFile sf(cacheDir + QLatin1Char('/') + sanitizeKey(gameId) + QStringLiteral("-last.log"));
    if (sf.open(QIODevice::WriteOnly)) {
        sf.write(m_logRingBuffer);
        sf.commit();
    }
}

void SteamDeckWindow::prewarmPrefixIfEnabled(const SteamGameEntry &game) {
    if (!m_lib)
        return;
    if (game.binaryProfile.valid && isNativeArm64Tier1Engine(game.binaryProfile.engine))
        return;
    const DuoSteamConfig cfg = m_lib->config();
    if (!cfg.prewarmWineserver || !QFileInfo::exists(cfg.runnerScriptPath))
        return;
    const QString pfx = resolvePrefixDirForGame(game, cfg);
    QProcess::startDetached(cfg.runnerScriptPath, {QStringLiteral("--prewarm-only"), QStringLiteral("--prefix"), pfx});
}

void SteamDeckWindow::triggerRealSteamWarmPoolIfNeeded() {
    if (m_realSteamWarmTriggered || m_destroying || !m_lib)
        return;
    if (qEnvironmentVariableIntValue("DUOSTEAM_DISABLE_REAL_BRIDGE") == 1)
        return;
    const DuoSteamConfig cfg = m_lib->config();
    if (!cfg.prewarmWineserver)
        return;
    if (!QFileInfo::exists(SteamAuthDepotManager::sessionVaultPath()))
        return;
    const QString ctlPath = QStringLiteral("/usr/local/libexec/duosteam-real-ctl");
    if (!QFileInfo::exists(ctlPath))
        return;

    bool hasRealSteamInstalled = false;
    QString preferredRenderScale;
    qint64 bestLastPlayed = -1;
    const QVector<SteamGameEntry> installed = m_lib->queryGames(QStringLiteral("installed"));
    for (const SteamGameEntry &g : installed) {
        if (!g.installed)
            continue;
        const bool isRealSteam =
            g.launchCfg.steamMode == SteamMode::RealSteam ||
            (g.binaryProfile.valid && g.binaryProfile.requiresRealSteam()) ||
            (g.hardwareTest.source == QLatin1String("bundled") &&
             parseSteamMode(g.hardwareTest.ledgerSteamMode) == SteamMode::RealSteam);
        if (!isRealSteam)
            continue;
        hasRealSteamInstalled = true;
        if (!g.hardwareTest.ledgerRenderScale.isEmpty() && g.lastPlayedEpoch >= bestLastPlayed) {
            bestLastPlayed = g.lastPlayedEpoch;
            preferredRenderScale = g.hardwareTest.ledgerRenderScale;
        }
    }
    if (!hasRealSteamInstalled)
        return;

    m_realSteamWarmTriggered = true;
    QPointer<SteamDeckWindow> self(this);
    QTimer::singleShot(800, this, [self, ctlPath, preferredRenderScale]() {
        if (!self || self->m_destroying)
            return;
        QStringList warmArgs = {
            QStringLiteral("ensure-running"),
            QStringLiteral("--wayland"),
            QStringLiteral("--zero-cef"),
            QStringLiteral("--idle-warm"),
        };
        if (!preferredRenderScale.isEmpty() &&
            preferredRenderScale != QLatin1String("1") &&
            preferredRenderScale != QLatin1String("1.0")) {
            warmArgs << QStringLiteral("--render-scale") << preferredRenderScale;
        }
        QProcess::startDetached(ctlPath, warmArgs);
    });
}

void SteamDeckWindow::launchGame(const SteamGameEntry &game) {
    requestLaunchGame(game);
}

void SteamDeckWindow::requestLaunchGame(const SteamGameEntry &game) {
    if (m_activeConflictDialog) {
        if (m_stage)
            m_stage->showToast(QStringLiteral("Resolve the Steam Cloud conflict before launching"), 2400);
        return;
    }
    if (m_pendingLaunchActive || (m_cloudMgr && m_cloudMgr->isSyncing())) {
        if (m_stage) {
            m_stage->showToast(
                m_pendingLaunchActive
                    ? QStringLiteral("Steam Cloud sync in progress — launching when complete...")
                    : QStringLiteral("Waiting for Steam Cloud sync to finish before launching..."),
                2200);
        }
        return;
    }
    if (isGameRunning()) {
        forceExitGame();
        if (m_cloudMgr && m_cloudMgr->isSyncing()) {
            if (m_stage)
                m_stage->showToast(QStringLiteral("Uploading previous game's saves — tap Play once finished"), 2600);
            return;
        }
    }
    if (!m_lib)
        return;

    const DuoSteamConfig cfg = m_lib->config();
    const QString runner = cfg.runnerScriptPath;
    if (!QFileInfo::exists(runner)) {
        if (m_stage)
            m_stage->showToast(QStringLiteral("Runner script missing: %1").arg(runner), 3000);
        return;
    }

    if (m_cloudMgr && cfg.autoSyncCloudSaves && game.appId > 0 &&
        m_authDepot && m_authDepot->isSignedIn() && !m_authDepot->isOfflineCachedSession()) {
        if (!isLockedBehindLoginGate() && m_tabStack && m_tabStack->currentIndex() != TabLibrary)
            setActiveTab(TabLibrary);
        m_pendingLaunchActive = true;
        m_pendingLaunchGame = game;
        refreshCloudSyncActionGating();
        showCloudSyncBanner(QStringLiteral("☁ Syncing %1 saves...").arg(game.title), 0, 0);
        m_cloudMgr->syncGame(game, SteamCloudManager::SyncMode::PreLaunch);
        return;
    }

    startGameProcess(game);
}

void SteamDeckWindow::startGameProcess(const SteamGameEntry &game) {
    if (m_activeConflictDialog || (m_cloudMgr && m_cloudMgr->isSyncing())) {
        if (m_stage)
            m_stage->showToast(QStringLiteral("Steam Cloud sync in progress — cannot launch yet"), 2400);
        return;
    }
    if (isGameRunning()) {
        forceExitGame();
        if (m_cloudMgr && m_cloudMgr->isSyncing()) {
            if (m_stage)
                m_stage->showToast(QStringLiteral("Uploading previous game's saves — tap Play once finished"), 2600);
            return;
        }
    }
    if (!m_lib)
        return;

    const DuoSteamConfig cfg = m_lib->config();
    const QString runner = cfg.runnerScriptPath;
    if (!QFileInfo::exists(runner)) {
        if (m_stage)
            m_stage->showToast(QStringLiteral("Runner script missing: %1").arg(runner), 3000);
        return;
    }

    // Automatic non-blocking pre-launch save snapshot (P9B)
    if (cfg.autoSnapshotSaves)
        triggerSaveSnapshotAsync(game, QStringLiteral("pre-launch"), false);

    // Lazily initialize uinput bridge right before launching a game (P5A)
    if (m_inputBridge && !m_inputBridge->isUinputActive())
        m_inputBridge->initUinput();

    QFile::remove(m_liveTelemetryFile);
    m_logRingBuffer.clear();
    resetMangoHudReader();
    m_sessionFrameTimesMs.clear();
    if (m_frameTimeGraph)
        m_frameTimeGraph->clearSamples();
    m_forceExitRequested = false;
    m_runningGame = game;
    m_runningPrefixDir = resolvePrefixDirForGame(game, cfg);
    m_sessionTimer.restart();

    if (cfg.useGamemode) {
        QString layoutArg;
        if (!game.launchCfg.customButtonMap.isEmpty() ||
            game.launchCfg.faceButtonLayout == GamepadFaceLayout::Custom ||
            game.launchCfg.faceButtonLayout == GamepadFaceLayout::SwapABOnly) {
            layoutArg = resolveConcreteGamepadProfilePath(game, game.launchCfg);
        } else if (game.launchCfg.faceButtonLayout == GamepadFaceLayout::MatchLabels) {
            layoutArg = QStringLiteral("labels");
        } else if (game.launchCfg.faceButtonLayout == GamepadFaceLayout::XboxPositional) {
            layoutArg = QStringLiteral("xbox");
        }
        toggleGamemodeHelper(true, layoutArg);
        m_gamemodeActiveByUs = true;
    }
    if (m_inhibitor)
        m_inhibitor->setInhibited(true, QStringLiteral("Playing %1").arg(game.title));
    if (m_authDepot)
        m_authDepot->setGameRunning(true); // Dynamic A53 download affinity throttling!

    auto *proc = new QProcess(this);
    m_gameProc = proc;
    proc->setProcessChannelMode(QProcess::MergedChannels);

#if defined(__linux__)
    proc->setChildProcessModifier([]() {
        ::setsid();
        ::prctl(PR_SET_PDEATHSIG, SIGTERM);
    });
#endif

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("DUOSTEAM_APPID"), QString::number(game.appId));
    env.insert(QStringLiteral("DUOSTEAM_TELEMETRY_FILE"), m_liveTelemetryFile);
    proc->setProcessEnvironment(env);

    // Continuously drain stdout/stderr into 64 KB diagnostic ring buffer (eliminates 64 KB pipe deadlock!)
    connect(proc, &QProcess::readyReadStandardOutput, this, [this, proc]() {
        appendLogRing(proc->readAllStandardOutput());
    });

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, proc](int exitCode, QProcess::ExitStatus) {
                appendLogRing(proc->readAllStandardOutput());
                proc->deleteLater();
                const bool wasCurrent = (m_gameProc == proc);
                if (wasCurrent) {
                    m_gameProc = nullptr;
                    m_runningGamePid = 0;
                }

                releaseHeldInputsSafely();
                persistLastLogFile(m_runningGame.id);

                const qint64 secs = m_sessionTimer.isValid() ? (m_sessionTimer.elapsed() / 1000LL) : 0;
                if (m_lib && !m_runningGame.id.isEmpty() && secs >= 5)
                    m_lib->recordPlaySession(m_runningGame.id, secs);
                if (m_lib && m_lib->config().autoSnapshotSaves && !m_runningGame.id.isEmpty())
                    triggerSaveSnapshotAsync(m_runningGame, QStringLiteral("post-exit"), false);

                // Cache measured MangoHud session frame-time stats for Game Config hardware test recording!
                QString postSummarySuffix;
                if (!m_runningGame.id.isEmpty() && !m_sessionFrameTimesMs.isEmpty()) {
                    double sum = 0.0;
                    for (double v : m_sessionFrameTimesMs)
                        sum += v;
                    const double avgMs = sum / static_cast<double>(m_sessionFrameTimesMs.size());
                    QVector<double> sorted = m_sessionFrameTimesMs;
                    std::sort(sorted.begin(), sorted.end());
                    const int p99Idx = std::clamp(static_cast<int>(std::ceil(sorted.size() * 0.99)) - 1,
                                                  0, static_cast<int>(sorted.size()) - 1);
                    const double p99Ms = sorted.at(p99Idx);
                    LastSessionMetrics lm;
                    lm.avgFrameMs = avgMs;
                    lm.p99FrameMs = p99Ms;
                    lm.avgFps = (avgMs > 0.1) ? (1000.0 / avgMs) : 0.0;
                    lm.profile = m_runningGame.launchCfg.summaryString();
                    lm.epochMs = QDateTime::currentMSecsSinceEpoch();
                    m_lastSessionMetrics.insert(m_runningGame.id, lm);
                    postSummarySuffix = QStringLiteral(" · Avg %1 ms (%2 FPS) · p99 %3 ms")
                                            .arg(avgMs, 0, 'f', 1)
                                            .arg(lm.avgFps, 0, 'f', 1)
                                            .arg(p99Ms, 0, 'f', 1);
                }

                if (m_gamemodeActiveByUs) {
                    m_gamemodeActiveByUs = false;
                    toggleGamemodeHelper(false);
                }
                if (m_inhibitor)
                    m_inhibitor->setInhibited(false);
                if (m_authDepot)
                    m_authDepot->setGameRunning(false);
                if (m_idleDarkTimer)
                    m_idleDarkTimer->stop();
                if (m_darkTrackpad && m_darkTrackpad->isActive())
                    m_darkTrackpad->deactivate(true);

                updateHeaderMode();
                if (!isLockedBehindLoginGate()) {
                    setActiveTab(TabLibrary);
                    onSelectedGameChanged();
                }
                updateTelemetryTimerGating();
                if (m_stage && !m_forceExitRequested) {
                    if (exitCode != 0)
                        m_stage->showToast(QStringLiteral("%1 exited (code %2) — tap Logs").arg(m_runningGame.title).arg(exitCode), 3200);
                    else
                        m_stage->showToast(QStringLiteral("Exited %1%2").arg(m_runningGame.title, postSummarySuffix), 2600);
                }
                Q_EMIT gameLaunchStateChanged(false, m_runningGame.id);
                triggerPostExitCloudSync(m_runningGame);
            });

    const QStringList args = buildRunnerArguments(game, cfg, m_liveTelemetryFile, m_lib->account());
    proc->start(runner, args);
    if (!proc->waitForStarted(3000)) {
        proc->deleteLater();
        m_gameProc = nullptr;
        m_runningGamePid = 0;
        // Guaranteed RAII-style rollback on launch failure (fixes Audit 6.4!)
        if (m_gamemodeActiveByUs) {
            m_gamemodeActiveByUs = false;
            toggleGamemodeHelper(false);
        }
        if (m_inhibitor)
            m_inhibitor->setInhibited(false);
        if (m_authDepot)
            m_authDepot->setGameRunning(false);
        if (m_stage)
            m_stage->showToast(QStringLiteral("Failed to launch %1").arg(runner), 3000);
        return;
    }

    m_runningGamePid = proc->processId();
    ensureTabBuilt(TabInGameTelemetry);
    if (m_tabBuilt[TabInGameControls])
        refreshControlsPane();
    applyDynamicFpsCap(game.launchCfg.fpsCap);
    updateHeaderMode();
    setActiveTab(TabInGameTelemetry);
    updateLiveTelemetry();
    updateTelemetryTimerGating();
    resetInGameIdleTimer();
    Q_EMIT gameLaunchStateChanged(true, game.id);
}

void SteamDeckWindow::forceExitGame() {
    releaseHeldInputsSafely();
    if (!m_gameProc)
        return;

    m_forceExitRequested = true;
    QProcess *proc = m_gameProc;
    const qint64 pid = (m_runningGamePid > 0) ? m_runningGamePid : proc->processId();
    m_gameProc = nullptr;
    m_runningGamePid = 0;

    // Disconnect finished slot to avoid double cleanup / double gamemode decrement
    proc->disconnect(this);

#if defined(__linux__)
    if (pid > 0)
        ::kill(-static_cast<pid_t>(pid), SIGTERM);
#endif
    proc->terminate();
    if (!proc->waitForFinished(1500)) {
#if defined(__linux__)
        if (pid > 0)
            ::kill(-static_cast<pid_t>(pid), SIGKILL);
#endif
        proc->kill();
        proc->waitForFinished(600);
    }
    appendLogRing(proc->readAllStandardOutput());
    persistLastLogFile(m_runningGame.id);
    proc->deleteLater();

    // Cleanly reap any lingering wineserver in per-game shim prefixes,
    // while preserving the persistent Zero-CEF warm-pool Steam.exe for RealSteam titles!
    if (m_runningGame.launchCfg.steamMode == SteamMode::RealSteam) {
        const QString ctlPath = QStringLiteral("/usr/local/libexec/duosteam-real-ctl");
        if (!m_runningPrefixDir.isEmpty() && QFileInfo::exists(ctlPath) &&
            qEnvironmentVariableIntValue("DUOSTEAM_DISABLE_REAL_BRIDGE") != 1) {
            QProcess::startDetached(ctlPath, {QStringLiteral("game-exit"), QStringLiteral("--prefix"), m_runningPrefixDir});
        }
    } else if (!m_runningPrefixDir.isEmpty() && QFileInfo::exists(QStringLiteral("/usr/bin/wineserver")) &&
               QDir(m_runningPrefixDir).exists()) {
        QProcess ws;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("WINEPREFIX"), m_runningPrefixDir);
        ws.setProcessEnvironment(env);
        ws.start(QStringLiteral("/usr/bin/wineserver"), {QStringLiteral("-k")});
        ws.waitForFinished(600);
    }

    if (m_gamemodeActiveByUs) {
        m_gamemodeActiveByUs = false;
        toggleGamemodeHelper(false);
    }
    if (m_inhibitor)
        m_inhibitor->setInhibited(false);
    if (m_authDepot)
        m_authDepot->setGameRunning(false);
    if (m_idleDarkTimer)
        m_idleDarkTimer->stop();
    if (m_darkTrackpad && m_darkTrackpad->isActive())
        m_darkTrackpad->deactivate(true);

    updateHeaderMode();
    if (!isLockedBehindLoginGate()) {
        setActiveTab(TabLibrary);
        onSelectedGameChanged();
    }
    updateTelemetryTimerGating();
    Q_EMIT gameLaunchStateChanged(false, m_runningGame.id);
    if (!m_destroying && !isLockedBehindLoginGate())
        triggerPostExitCloudSync(m_runningGame);
}

void SteamDeckWindow::triggerPostExitCloudSync(const SteamGameEntry &exitedGame) {
    if (m_destroying || !m_cloudMgr || !m_lib || !m_authDepot)
        return;
    const DuoSteamConfig cfg = m_lib->config();
    if (!cfg.autoSyncCloudSaves || exitedGame.appId == 0 || !m_authDepot->isSignedIn())
        return;
    if (m_cloudMgr->isSyncing())
        return;
    showCloudSyncBanner(QStringLiteral("☁ Uploading %1 saves...").arg(exitedGame.title), 0, 0);
    m_cloudMgr->syncGame(exitedGame, SteamCloudManager::SyncMode::PostExit);
}

bool SteamDeckWindow::isGameRunning() const {
    return m_gameProc && m_gameProc->state() != QProcess::NotRunning;
}

void SteamDeckWindow::applyDynamicFpsCap(FpsCap cap) {
    const int val = fpsCapValue(cap);
    for (QPushButton *b : m_quickFpsBtns)
        b->setChecked(b->property("fpsCapVal").toInt() == val);

    if (isGameRunning() && m_lib && !m_runningGame.id.isEmpty()) {
        m_runningGame.launchCfg.fpsCap = cap;
        m_lib->updateLaunchConfig(m_runningGame.id, m_runningGame.launchCfg);
        if (m_stage) {
            m_stage->showToast(
                QStringLiteral("FPS Cap saved: %1 (applies on next launch)").arg(fpsCapLabel(cap)), 2400);
        }
    }
}

void SteamDeckWindow::resetMangoHudReader() {
    m_mangohudCsvPath.clear();
    m_mangohudReadOffset = 0;
    m_mangohudFpsCol = 0;
    m_mangohudFtCol = 1;
    m_mangohudHeaderParsed = false;
}

RuntimeTelemetry SteamDeckWindow::sampleSystemTelemetry() {
    RuntimeTelemetry t;
    t.cpuA53Mhz = readSysIntFile(QStringLiteral("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq")) / 1000;
    t.cpuA73Mhz = readSysIntFile(QStringLiteral("/sys/devices/system/cpu/cpu4/cpufreq/scaling_cur_freq")) / 1000;
    t.cpuTempC = readCpuTempC();
    t.gpuMhz = readGpuMhz();
    t.gpuTempC = readGpuTempC();
    readMemAndZramMb(t.ramUsedMb, t.ramTotalMb, t.zramUsedMb, t.zramTotalMb);
    t.zramRatio = readZramCompressionRatio();

    QFile tf(m_liveTelemetryFile);
    if (tf.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(tf.readAll());
        if (doc.isObject()) {
            const QJsonObject o = doc.object();
            QString mhLog = o.value(QStringLiteral("mangohudLog")).toString();
            const qint64 startedAt = o.value(QStringLiteral("startedAt")).toVariant().toLongLong();
            // MangoHud v0.7.1 with output_folder + autostart_log writes timestamped CSVs
            // (<proc>_YYYY-MM-DD_HH-MM-SS.csv) inside output_folder rather than MANGOHUD_LOG_FILE.
            if (!mhLog.isEmpty() && !QFileInfo::exists(mhLog)) {
                const QFileInfo mhFi(mhLog);
                const QDir mhDir = mhFi.isDir() ? QDir(mhLog) : mhFi.dir();
                if (mhDir.exists()) {
                    const QFileInfoList csvs = mhDir.entryInfoList(
                        {QStringLiteral("*.csv")}, QDir::Files, QDir::Time);
                    for (const QFileInfo &ci : csvs) {
                        if (ci.fileName().endsWith(QLatin1String("_summary.csv"), Qt::CaseInsensitive))
                            continue;
                        if (startedAt > 0 && ci.lastModified().toSecsSinceEpoch() + 5 < startedAt)
                            continue;
                        mhLog = ci.absoluteFilePath();
                        break;
                    }
                }
            }
            if (!mhLog.isEmpty() && QFileInfo::exists(mhLog)) {
                if (m_mangohudCsvPath != mhLog) {
                    resetMangoHudReader();
                    m_mangohudCsvPath = mhLog;
                }
                QFile mf(mhLog);
                if (mf.open(QIODevice::ReadOnly)) {
                    const qint64 sz = mf.size();
                    if (sz < m_mangohudReadOffset) {
                        // Log file rotated/truncated
                        m_mangohudReadOffset = 0;
                        m_mangohudHeaderParsed = false;
                    }
                    // On first attach to a huge pre-existing CSV, parse header first, then tail-seek last 8 KB
                    if (!m_mangohudHeaderParsed) {
                        bool sawNumericData = false;
                        for (int h = 0; h < 6 && !mf.atEnd(); ++h) {
                            const QByteArray hLine = mf.readLine().trimmed();
                            if (hLine.isEmpty())
                                continue;
                            const QByteArray low = hLine.toLower();
                            if (low.contains("fps") && (low.contains("frametime") || low.contains("frame_timing") || low.contains(","))) {
                                const QList<QByteArray> cols = low.split(',');
                                int fpsIdx = -1;
                                int ftIdx = -1;
                                for (int ci = 0; ci < cols.size(); ++ci) {
                                    const QByteArray key = cols[ci].trimmed();
                                    if (key == "fps")
                                        fpsIdx = ci;
                                    else if (key == "frametime" || key == "frametime_ms" || key == "frame_timing")
                                        ftIdx = ci;
                                }
                                if (fpsIdx >= 0 || ftIdx >= 0) {
                                    m_mangohudFpsCol = fpsIdx;
                                    m_mangohudFtCol = ftIdx;
                                    m_mangohudHeaderParsed = true;
                                    break;
                                }
                            } else if (h == 0) {
                                bool ok = false;
                                const QList<QByteArray> cols = hLine.split(',');
                                if (!cols.isEmpty() && cols[0].trimmed().toDouble(&ok) > 0.0 && ok) {
                                    sawNumericData = true;
                                    break;
                                }
                            }
                        }
                        if (sawNumericData) {
                            mf.seek(0);
                            m_mangohudHeaderParsed = true;
                        }
                        if (!m_mangohudHeaderParsed) {
                            m_mangohudReadOffset = 0;
                        } else {
                            if (sz > mf.pos() + 8192) {
                                mf.seek(sz - 8192);
                                mf.readLine(); // skip partial line
                            }
                            m_mangohudReadOffset = mf.pos();
                        }
                    } else if (m_mangohudReadOffset > 0 && m_mangohudReadOffset <= sz) {
                        mf.seek(m_mangohudReadOffset);
                    }

                    const QByteArray chunk = m_mangohudHeaderParsed ? mf.read(16384) : QByteArray();
                    if (!chunk.isEmpty()) {
                        const int lastNl = chunk.lastIndexOf('\n');
                        if (lastNl >= 0) {
                            m_mangohudReadOffset += lastNl + 1;
                            const QList<QByteArray> lines = chunk.left(lastNl).split('\n');
                            for (const QByteArray &rawLn : lines) {
                                const QByteArray ln = rawLn.trimmed();
                                if (ln.isEmpty() || ln.startsWith("fps") || ln.startsWith("os,"))
                                    continue;
                                const QList<QByteArray> cols = ln.split(',');
                                double sampleFps = 0.0;
                                double sampleFt = 0.0;
                                if (m_mangohudFpsCol >= 0 && m_mangohudFpsCol < cols.size()) {
                                    bool ok = false;
                                    const double v = cols[m_mangohudFpsCol].trimmed().toDouble(&ok);
                                    if (ok && v > 0.1)
                                        sampleFps = v;
                                }
                                if (m_mangohudFtCol >= 0 && m_mangohudFtCol < cols.size()) {
                                    bool ok = false;
                                    const double v = cols[m_mangohudFtCol].trimmed().toDouble(&ok);
                                    if (ok && v > 0.1)
                                        sampleFt = v;
                                }
                                if (sampleFt <= 0.1 && sampleFps > 0.1)
                                    sampleFt = 1000.0 / sampleFps;
                                if (sampleFps <= 0.1 && sampleFt > 0.1)
                                    sampleFps = 1000.0 / sampleFt;
                                if (sampleFt > 0.1) {
                                    t.recentFrameTimesMs.append(sampleFt);
                                    t.frameTimeMs = sampleFt;
                                    t.fps = sampleFps;
                                    t.liveGameFpsAvailable = true;
                                }
                            }
                        }
                    }
                }
            }

            if (!t.liveGameFpsAvailable) {
                const double fps = o.value(QStringLiteral("fps")).toDouble(0.0);
                const double ft = o.value(QStringLiteral("frametime_ms")).toDouble(0.0);
                if (fps > 0.1 || ft > 0.1) {
                    t.fps = (fps > 0.1) ? fps : (1000.0 / ft);
                    t.frameTimeMs = (ft > 0.1) ? ft : (1000.0 / t.fps);
                    t.recentFrameTimesMs.append(t.frameTimeMs);
                    t.liveGameFpsAvailable = true;
                }
            }
        }
    }
    return t;
}

void SteamDeckWindow::updateLiveTelemetry() {
    if (!m_tabBuilt[TabInGameTelemetry])
        return;

    const RuntimeTelemetry t = sampleSystemTelemetry();

    // Feed real frame-time samples into the horizontal FrameTimeGraphWidget & session buffer
    if (!t.recentFrameTimesMs.isEmpty()) {
        if (m_frameTimeGraph)
            m_frameTimeGraph->pushSamples(t.recentFrameTimesMs);
        if (isGameRunning()) {
            for (double ft : t.recentFrameTimesMs) {
                if (m_sessionFrameTimesMs.size() < 7200)
                    m_sessionFrameTimesMs.append(ft);
            }
        }
    }

    if (t.liveGameFpsAvailable) {
        m_telFpsVal->setText(QStringLiteral("%1 FPS").arg(t.fps, 0, 'f', 1));
        m_telFpsSub->setText(QStringLiteral("%1 ms frametime").arg(t.frameTimeMs, 0, 'f', 1));
    } else if (isGameRunning()) {
        const int cap = fpsCapValue(m_runningGame.launchCfg.fpsCap);
        m_telFpsVal->setText(cap > 0 ? QStringLiteral("≤%1 FPS").arg(cap) : QStringLiteral("RUNNING"));
        m_telFpsSub->setText(QStringLiteral("Session %1").arg(duoshared::formatDuration(static_cast<double>(m_sessionTimer.elapsed() / 1000LL))));
    } else {
        m_telFpsVal->setText(QStringLiteral("IDLE"));
        m_telFpsSub->setText(QStringLiteral("Ready"));
    }

    m_telCpuVal->setText(t.cpuTempC > 0 ? QStringLiteral("%1°C").arg(t.cpuTempC) : QStringLiteral("--"));
    m_telCpuSub->setText(QStringLiteral("%1 / %2 MHz").arg(t.cpuA73Mhz).arg(t.cpuA53Mhz));

    m_telGpuVal->setText(t.gpuMhz > 0
                             ? (t.gpuTempC > 0 ? QStringLiteral("%1 MHz · %2°C").arg(t.gpuMhz).arg(t.gpuTempC)
                                               : QStringLiteral("%1 MHz").arg(t.gpuMhz))
                             : QStringLiteral("--"));
    auto compactGpuLabel = [](GraphicsBackend g) -> QString {
        switch (g) {
        case GraphicsBackend::DxvkMainline: return QStringLiteral("DXVK 2.7.1");
        case GraphicsBackend::DxvkSarek:    return QStringLiteral("DXVK-Sarek");
        case GraphicsBackend::WineD3dGl:    return QStringLiteral("WineD3D GL");
        case GraphicsBackend::Native:       return QStringLiteral("Native");
        }
        return QStringLiteral("DXVK 2.7.1");
    };
    m_telGpuSub->setText(isGameRunning() ? compactGpuLabel(m_runningGame.launchCfg.graphicsBackend)
                                         : QStringLiteral("Ready"));

    const double ramUsedGb = static_cast<double>(t.ramUsedMb) / 1024.0;
    const double ramTotGb = std::max(0.1, static_cast<double>(t.ramTotalMb) / 1024.0);
    m_telRamVal->setText(QStringLiteral("%1 / %2 GB")
                             .arg(ramUsedGb, 0, 'f', 1)
                             .arg(ramTotGb, 0, 'f', 1));
    const int pct = std::clamp(static_cast<int>((100.0 * ramUsedGb) / ramTotGb), 0, 100);
    m_telRamBar->setValue(pct);

    if (isGameRunning()) {
        const qint64 secs = m_sessionTimer.elapsed() / 1000LL;
        const QString drsTag = (m_runningGame.launchCfg.drsMode == DrsMode::Auto)
                                   ? QStringLiteral(" · DRS")
                                   : QString();
        const QString rawBanner = QStringLiteral("▶ %1 · %2 · %3%4 · %5")
                                      .arg(m_runningGame.title,
                                           compactGpuLabel(m_runningGame.launchCfg.graphicsBackend),
                                           fpsCapLabel(m_runningGame.launchCfg.fpsCap),
                                           drsTag,
                                           duoshared::formatDuration(static_cast<double>(secs)));
        const int availPx = std::max(240, m_activeGameBanner->width() - 26);
        m_activeGameBanner->setText(m_activeGameBanner->fontMetrics().elidedText(rawBanner, Qt::ElideRight, availPx));
        m_activeGameBanner->setToolTip(rawBanner);
        if (m_stage)
            m_stage->showRunningOverlay(m_runningGame, t, secs);
    } else {
        m_activeGameBanner->setText(QStringLiteral("No active game"));
        m_activeGameBanner->setToolTip(QString());
    }
}

void SteamDeckWindow::readTopScreenBrightness() {
    int pct = duoshared::DuoStageGestureFilter::readTopScreenBrightnessPercent();
    if (pct <= 0) {
        const QString bPath = topBacklightPath();
        if (bPath.isEmpty())
            return;
        const QString maxPath = QFileInfo(bPath).absolutePath() + QStringLiteral("/max_brightness");
        const int cur = readSysIntFile(bPath);
        const int maxV = std::max(1, readSysIntFile(maxPath));
        pct = std::clamp((cur * 100) / maxV, 5, 100);
    }
    pct = std::clamp(pct, 5, 100);
    m_cachedBrightnessPct = pct;

    if (m_brightSlider) {
        const QSignalBlocker blocker(m_brightSlider);
        m_brightSlider->setValue(pct);
        if (m_brightValLabel)
            m_brightValLabel->setText(QStringLiteral("%1%").arg(pct));
    }
    if (m_settingsBrightSlider) {
        const QSignalBlocker blocker(m_settingsBrightSlider);
        m_settingsBrightSlider->setValue(pct);
        if (m_settingsBrightVal)
            m_settingsBrightVal->setText(QStringLiteral("%1%").arg(pct));
    }
}

void SteamDeckWindow::writeTopScreenBrightness(int percent) {
    const int pct = std::clamp(percent, 5, 100);
    // Primary path: Plasma 6 org.kde.ScreenBrightness D-Bus (keeps DSI-1 hardware + KDE meter 100% in sync!)
    if (duoshared::DuoStageGestureFilter::writeTopScreenBrightnessPercent(pct))
        return;

    // Fallback when running outside Plasma (e.g. Sway / headless)
    const QString bPath = topBacklightPath();
    if (!bPath.isEmpty()) {
        const QString maxPath = QFileInfo(bPath).absolutePath() + QStringLiteral("/max_brightness");
        const int maxV = std::max(1, readSysIntFile(maxPath));
        const int target = std::clamp((pct * maxV) / 100, 1, maxV);
        QFile f(bPath);
        if (f.open(QIODevice::WriteOnly)) {
            f.write(QByteArray::number(target));
            return;
        }
    }
    const QString bctl = QStandardPaths::findExecutable(QStringLiteral("brightnessctl"));
    if (!bctl.isEmpty()) {
        QProcess::startDetached(bctl, {QStringLiteral("-d"), topBacklightDeviceName(),
                                       QStringLiteral("set"), QStringLiteral("%1%").arg(pct)});
    }
}

void SteamDeckWindow::readSystemVolumeAsync() {
    const QString wpctl = QStandardPaths::findExecutable(QStringLiteral("wpctl"));
    if (wpctl.isEmpty() || m_volQueryProc)
        return;

    auto *proc = new QProcess(this);
    m_volQueryProc = proc;
    QPointer<SteamDeckWindow> self(this);
    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [self, proc](int exitCode, QProcess::ExitStatus) {
                const QString out = (exitCode == 0) ? QString::fromUtf8(proc->readAllStandardOutput()) : QString();
                if (self && self->m_volQueryProc == proc)
                    self->m_volQueryProc = nullptr;
                proc->deleteLater();
                if (!self || out.isEmpty())
                    return;
                const QStringList parts = out.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                if (parts.size() >= 2) {
                    const int pct = std::clamp(static_cast<int>(std::round(parts[1].toDouble() * 100.0)), 0, 100);
                    self->m_cachedVolumePct = pct;
                    if (self->m_volSlider) {
                        const QSignalBlocker blocker(self->m_volSlider);
                        self->m_volSlider->setValue(pct);
                        if (self->m_volValLabel)
                            self->m_volValLabel->setText(QStringLiteral("%1%").arg(pct));
                    }
                }
            });
    proc->start(wpctl, {QStringLiteral("get-volume"), QStringLiteral("@DEFAULT_AUDIO_SINK@")});
}

void SteamDeckWindow::writeSystemVolume(int percent) {
    const QString wpctl = QStandardPaths::findExecutable(QStringLiteral("wpctl"));
    if (wpctl.isEmpty())
        return;
    const QString level = QString::number(std::clamp(percent, 0, 100) / 100.0, 'f', 2);
    QProcess::startDetached(wpctl, {QStringLiteral("set-volume"), QStringLiteral("@DEFAULT_AUDIO_SINK@"), level});
}

void SteamDeckWindow::resetInGameIdleTimer() {
    if (!m_idleDarkTimer || !m_lib)
        return;
    if (isGameRunning() && m_lib->config().autoSleepDarkTrackpad) {
        const int secs = std::max(5, m_lib->config().autoSleepSeconds);
        m_idleDarkTimer->start(secs * 1000);
    } else {
        m_idleDarkTimer->stop();
    }
}

void SteamDeckWindow::activateDarkTrackpad() {
    releaseHeldInputsSafely();
    if (!m_darkTrackpad)
        return;
    if (!m_dualScreen) {
        raise();
        activateWindow();
    }
    m_darkScrollAccum = 0.0;
    m_darkTrackpad->activate();
}

void SteamDeckWindow::releaseHeldInputsSafely() {
    if (m_inputBridge && m_inputBridge->heldKeyCount() > 0)
        m_inputBridge->releaseAllInputs();
}

void SteamDeckWindow::onOskVisibilityChanged(bool open) {
    if (!m_stage || !m_dualScreen)
        return;
    if (open && !m_stage->isOskDocked()) {
        m_stage->dockDeckForOsk(m_deckRoot);
        m_outerStack->setCurrentWidget(m_oskPlaceholder);
    } else if (!open && m_stage->isOskDocked()) {
        m_stage->undockDeckFromOsk(m_deckContainerLayout, m_deckContainer);
        m_outerStack->setCurrentWidget(m_deckContainer);
    }
}

void SteamDeckWindow::updateHeaderClock() {
    if (m_header)
        m_header->setUserText(duoshared::readDeviceTelemetry());
}

void SteamDeckWindow::toggleGamemodeHelper(bool on, const QString &layoutOverride) {
    const QString helper = QStringLiteral("/usr/local/sbin/duo-gamemode-ctl");
    if (!QFileInfo::exists(helper))
        return;
    // Run synchronously when enabling so InputPlumber switches to the active pure gamepad
    // profile (gamepad-pure-labels.yaml or gamepad-pure.yaml) BEFORE the game opens
    // /dev/input/js* / SDL controllers! duo-gamemode-ctl switches InputPlumber first and
    // pins IRQs asynchronously (< 300 ms typical).
    if (on) {
        QStringList args = {QStringLiteral("-n"), helper, QStringLiteral("on")};
        if (!layoutOverride.trimmed().isEmpty())
            args << layoutOverride.trimmed();
        QProcess proc;
        proc.start(QStringLiteral("sudo"), args);
        if (!proc.waitForFinished(3000)) {
            qWarning() << "[DuoSteam] duo-gamemode-ctl on exceeded 3000 ms; detaching wait";
            proc.terminate();
            proc.waitForFinished(300);
        } else if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
            qWarning() << "[DuoSteam] duo-gamemode-ctl on exited with code" << proc.exitCode()
                       << proc.readAllStandardError().trimmed();
        }
    } else {
        QProcess::startDetached(QStringLiteral("sudo"),
                                {QStringLiteral("-n"), helper, QStringLiteral("off")});
    }
}

// ---------------------------------------------------------------------------
// On-The-Fly Per-Game Controller Profile & Button Remapping Engine
// ---------------------------------------------------------------------------

QString SteamDeckWindow::resolveEffectiveGlobalGamepadLayout() const {
    QString sysLayout = m_lib ? m_lib->config().gamepadFaceLayout : QStringLiteral("labels");
    QFile lf(QStringLiteral("/etc/duo/gamepad-layout"));
    if (lf.open(QIODevice::ReadOnly)) {
        const QString raw = QString::fromUtf8(lf.readAll()).trimmed().toLower();
        if (raw == QLatin1String("xbox") || raw == QLatin1String("positional"))
            sysLayout = QStringLiteral("xbox");
        else if (!raw.isEmpty())
            sysLayout = QStringLiteral("labels");
    }
    return (sysLayout == QLatin1String("xbox")) ? QStringLiteral("xbox") : QStringLiteral("labels");
}

QString SteamDeckWindow::writeCustomGamepadProfileYaml(const QString &gameKey,
                                                       const QString &profileTitle,
                                                       const QMap<QString, QString> &effectiveMap,
                                                       QString *errOut) const {
    const QString safeKey = sanitizeKey(gameKey.isEmpty() ? QStringLiteral("custom") : gameKey);
    const bool testMode = (qEnvironmentVariableIntValue("DUOSTEAM_DISABLE_REAL_BRIDGE") == 1);

    QString dirPath = QStringLiteral("/run/duo-gamepad-profiles");
    if (!QFileInfo::exists(dirPath) || !QFileInfo(dirPath).isWritable()) {
        if (!testMode) {
            const QString helper = QStringLiteral("/usr/local/sbin/duo-gamemode-ctl");
            if (QFileInfo::exists(helper)) {
                QProcess initProc;
                initProc.start(QStringLiteral("sudo"), {QStringLiteral("-n"), helper, QStringLiteral("init-profile-dir")});
                initProc.waitForFinished(2000);
            }
        }
        if (!QFileInfo::exists(dirPath) || !QFileInfo(dirPath).isWritable()) {
            if (testMode) {
                const QString rt = qEnvironmentVariable("XDG_RUNTIME_DIR", QDir::tempPath());
                dirPath = rt + QStringLiteral("/duo-gamepad-profiles");
                QDir().mkpath(dirPath);
            } else {
                QDir().mkpath(dirPath);
            }
        }
    }

    const QString yamlPath = dirPath + QLatin1Char('/') + safeKey + QStringLiteral(".yaml");
    const QString yamlContent = generateInputPlumberProfileYaml(profileTitle, effectiveMap);

    QSaveFile sf(yamlPath);
    if (!sf.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (errOut)
            *errOut = QStringLiteral("Unable to open %1 for writing").arg(yamlPath);
        return {};
    }
    sf.write(yamlContent.toUtf8());
    if (!sf.commit()) {
        if (errOut)
            *errOut = QStringLiteral("Unable to commit %1").arg(yamlPath);
        return {};
    }
    QFile::setPermissions(yamlPath,
                          QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                          QFileDevice::ReadGroup | QFileDevice::ReadOther);
    return yamlPath;
}

QString SteamDeckWindow::resolveConcreteGamepadProfilePath(const SteamGameEntry &game,
                                                           const GameLaunchConfig &cfg,
                                                           QString *errOut) const {
    const QString globalLayout = resolveEffectiveGlobalGamepadLayout();
    const bool hasCustomMap = !cfg.customButtonMap.isEmpty();

    if (!hasCustomMap && cfg.faceButtonLayout != GamepadFaceLayout::SwapABOnly &&
        cfg.faceButtonLayout != GamepadFaceLayout::Custom) {
        GamepadFaceLayout effective = cfg.faceButtonLayout;
        if (effective == GamepadFaceLayout::GlobalDefault) {
            effective = (globalLayout == QLatin1String("xbox"))
                            ? GamepadFaceLayout::XboxPositional
                            : GamepadFaceLayout::MatchLabels;
        }
        if (effective == GamepadFaceLayout::XboxPositional)
            return QStringLiteral("/etc/inputplumber/profiles/gamepad-pure.yaml");
        return QStringLiteral("/etc/inputplumber/profiles/gamepad-pure-labels.yaml");
    }

    const QMap<QString, QString> effMap =
        effectiveGamepadButtonMap(cfg.faceButtonLayout, cfg.customButtonMap, globalLayout);
    const QString title = !cfg.controllerProfileName.trimmed().isEmpty()
                              ? cfg.controllerProfileName.trimmed()
                              : (!game.title.trimmed().isEmpty() ? game.title.trimmed() : QStringLiteral("DuoSteam Custom"));
    const QString key = !game.id.isEmpty() ? game.id : sanitizeKey(title);
    return writeCustomGamepadProfileYaml(key, title, effMap, errOut);
}

bool SteamDeckWindow::applyInputPlumberProfileLive(const QString &yamlPath, QString *errOut) {
    if (yamlPath.trimmed().isEmpty()) {
        if (errOut)
            *errOut = QStringLiteral("Empty profile YAML path");
        return false;
    }
    if (qEnvironmentVariableIntValue("DUOSTEAM_DISABLE_REAL_BRIDGE") == 1)
        return true;

    const QString helper = QStringLiteral("/usr/local/sbin/duo-gamemode-ctl");
    if (!QFileInfo::exists(helper)) {
        if (errOut)
            *errOut = QStringLiteral("Missing %1").arg(helper);
        return false;
    }

    QProcess proc;
    proc.start(QStringLiteral("sudo"),
               {QStringLiteral("-n"), helper, QStringLiteral("apply-profile"), yamlPath});
    if (!proc.waitForFinished(2500)) {
        proc.terminate();
        proc.waitForFinished(200);
        if (errOut)
            *errOut = QStringLiteral("duo-gamemode-ctl apply-profile timed out");
        return false;
    }
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        if (errOut)
            *errOut = QString::fromUtf8(proc.readAllStandardError()).trimmed();
        return false;
    }
    return true;
}

void SteamDeckWindow::refreshSavedControllerPresetsCombo() {
    if (!m_ctrlSavedProfileCombo || !m_lib)
        return;
    const QSignalBlocker blocker(m_ctrlSavedProfileCombo);
    m_ctrlSavedProfileCombo->clear();
    m_ctrlSavedProfileCombo->addItem(QStringLiteral("Saved Presets..."), QString());
    const auto &presets = m_lib->config().controllerProfiles;
    int matchIdx = 0;
    for (const ControllerProfilePreset &p : presets) {
        if (p.name.trimmed().isEmpty())
            continue;
        m_ctrlSavedProfileCombo->addItem(p.name, p.name);
        if (!m_ctrlDraftProfileName.isEmpty() &&
            p.name.compare(m_ctrlDraftProfileName, Qt::CaseInsensitive) == 0) {
            matchIdx = m_ctrlSavedProfileCombo->count() - 1;
        }
    }
    m_ctrlSavedProfileCombo->setCurrentIndex(matchIdx);
}

void SteamDeckWindow::refreshControlsPane() {
    if (!m_tabBuilt[TabInGameControls])
        return;
    const SteamGameEntry *active = nullptr;
    if (isGameRunning() && !m_runningGame.id.isEmpty()) {
        active = &m_runningGame;
    } else if (m_lib && !m_selectedGameId.isEmpty()) {
        active = m_lib->findById(m_selectedGameId);
    }

    if (active) {
        m_ctrlDraftLayout = active->launchCfg.faceButtonLayout;
        m_ctrlDraftCustomMap = active->launchCfg.customButtonMap;
        m_ctrlDraftProfileName = active->launchCfg.controllerProfileName;
    } else {
        m_ctrlDraftLayout = GamepadFaceLayout::GlobalDefault;
        m_ctrlDraftCustomMap.clear();
        m_ctrlDraftProfileName.clear();
    }
    refreshSavedControllerPresetsCombo();
    syncControlsGridFromDraft();
}

void SteamDeckWindow::applyControlsQuickPreset(GamepadFaceLayout preset, bool applyLiveNow) {
    m_ctrlDraftLayout = preset;
    m_ctrlDraftCustomMap.clear();
    m_ctrlDraftProfileName.clear();
    refreshSavedControllerPresetsCombo();
    syncControlsGridFromDraft();
    if (applyLiveNow)
        applyControlsLive(true);
}

void SteamDeckWindow::syncControlsGridFromDraft() {
    if (!m_tabBuilt[TabInGameControls])
        return;
    m_ctrlSyncingUi = true;

    const QString globalLayout = resolveEffectiveGlobalGamepadLayout();
    const QMap<QString, QString> effMap =
        effectiveGamepadButtonMap(m_ctrlDraftLayout, m_ctrlDraftCustomMap, globalLayout);

    const bool isPurePreset = m_ctrlDraftCustomMap.isEmpty();
    if (m_ctrlPresetGlobalBtn)
        m_ctrlPresetGlobalBtn->setChecked(isPurePreset && m_ctrlDraftLayout == GamepadFaceLayout::GlobalDefault);
    if (m_ctrlPresetLabelsBtn)
        m_ctrlPresetLabelsBtn->setChecked(isPurePreset && m_ctrlDraftLayout == GamepadFaceLayout::MatchLabels);
    if (m_ctrlPresetXboxBtn)
        m_ctrlPresetXboxBtn->setChecked(isPurePreset && m_ctrlDraftLayout == GamepadFaceLayout::XboxPositional);
    if (m_ctrlPresetSwapABBtn)
        m_ctrlPresetSwapABBtn->setChecked(isPurePreset && m_ctrlDraftLayout == GamepadFaceLayout::SwapABOnly);

    for (const auto &sp : remappableGamepadButtons()) {
        const QString target = effMap.value(sp.key, sp.defaultTarget);
        if (QComboBox *cb = m_ctrlButtonCombos.value(sp.key, nullptr)) {
            const QSignalBlocker b(cb);
            const int idx = cb->findData(target);
            cb->setCurrentIndex(idx >= 0 ? idx : 0);
        }
        if (QLabel *lbl = m_ctrlButtonLabels.value(sp.key, nullptr)) {
            const bool remapped = (target != sp.defaultTarget);
            lbl->setStyleSheet(remapped
                                   ? QStringLiteral("color: #66C0F4; font-size: 11px; font-weight: 800;")
                                   : QStringLiteral("color: #E2E8F0; font-size: 11px; font-weight: 700;"));
        }
    }

    if (m_ctrlStatusLabel) {
        QString gameName = QStringLiteral("Controls");
        if (isGameRunning() && !m_runningGame.title.isEmpty())
            gameName = m_runningGame.title;
        else if (m_lib && !m_selectedGameId.isEmpty()) {
            if (const SteamGameEntry *g = m_lib->findById(m_selectedGameId))
                gameName = g->title;
        }
        const QString profLabel = !m_ctrlDraftProfileName.isEmpty()
                                      ? QStringLiteral("Preset: %1").arg(m_ctrlDraftProfileName)
                                      : (!m_ctrlDraftCustomMap.isEmpty()
                                             ? QStringLiteral("Custom (%1 remapped)").arg(m_ctrlDraftCustomMap.size())
                                             : gamepadFaceLayoutLabel(m_ctrlDraftLayout));
        m_ctrlStatusLabel->setText(QStringLiteral("🎮 %1 · %2").arg(gameName, profLabel));
    }

    m_ctrlSyncingUi = false;
}

void SteamDeckWindow::readControlsDraftFromGrid() {
    QMap<QString, QString> overrides;
    for (const auto &sp : remappableGamepadButtons()) {
        QComboBox *cb = m_ctrlButtonCombos.value(sp.key, nullptr);
        if (!cb)
            continue;
        const QString target = cb->currentData().toString();
        if (isValidInputPlumberTarget(target) && target != sp.defaultTarget)
            overrides.insert(sp.key, target);
    }
    m_ctrlDraftLayout = overrides.isEmpty() ? GamepadFaceLayout::XboxPositional : GamepadFaceLayout::Custom;
    m_ctrlDraftCustomMap = overrides;
    m_ctrlDraftProfileName.clear();
    refreshSavedControllerPresetsCombo();
}

void SteamDeckWindow::applyControlsLive(bool showToast) {
    SteamGameEntry targetGame;
    if (isGameRunning() && !m_runningGame.id.isEmpty()) {
        targetGame = m_runningGame;
    } else if (m_lib && !m_selectedGameId.isEmpty()) {
        if (const SteamGameEntry *g = m_lib->findById(m_selectedGameId))
            targetGame = *g;
    }
    GameLaunchConfig liveCfg = targetGame.launchCfg;
    liveCfg.faceButtonLayout = m_ctrlDraftLayout;
    liveCfg.customButtonMap = m_ctrlDraftCustomMap;
    liveCfg.controllerProfileName = m_ctrlDraftProfileName;

    QString err;
    const QString yamlPath = resolveConcreteGamepadProfilePath(targetGame, liveCfg, &err);
    if (yamlPath.isEmpty()) {
        if (showToast && m_stage)
            m_stage->showToast(QStringLiteral("Controls error: %1").arg(err), 2400);
        return;
    }

    if (!applyInputPlumberProfileLive(yamlPath, &err)) {
        if (showToast && m_stage) {
            m_stage->showToast(QStringLiteral("Live apply failed: %1")
                                   .arg(err.isEmpty() ? QStringLiteral("InputPlumber unavailable") : err),
                               2600);
        }
        return;
    }

    if (showToast && m_stage) {
        const QString desc = !m_ctrlDraftProfileName.isEmpty()
                                 ? m_ctrlDraftProfileName
                                 : gamepadFaceLayoutLabel(m_ctrlDraftLayout);
        m_stage->showToast(QStringLiteral("🎮 Applied live: %1").arg(desc), 2000);
    }
}

void SteamDeckWindow::saveControlsForCurrentGame() {
    if (!m_lib)
        return;
    const QString targetId = (isGameRunning() && !m_runningGame.id.isEmpty())
                                 ? m_runningGame.id
                                 : m_selectedGameId;
    if (targetId.isEmpty())
        return;

    const SteamGameEntry *existing = m_lib->findById(targetId);
    GameLaunchConfig cfg = existing ? existing->launchCfg
                                    : (isGameRunning() ? m_runningGame.launchCfg : m_lib->config().globalDefaultLaunch);
    cfg.faceButtonLayout = m_ctrlDraftLayout;
    cfg.customButtonMap = m_ctrlDraftCustomMap;
    cfg.controllerProfileName = m_ctrlDraftProfileName;

    m_lib->updateLaunchConfig(targetId, cfg);
    if (isGameRunning() && m_runningGame.id == targetId)
        m_runningGame.launchCfg = cfg;
    if (m_tabBuilt[TabTuning] && m_selectedGameId == targetId)
        refreshTuningFields();

    applyControlsLive(false);
    if (m_stage) {
        const QString title = existing ? existing->title : m_runningGame.title;
        m_stage->showToast(QStringLiteral("💾 Saved controls for %1").arg(title.isEmpty() ? targetId : title), 2200);
    }
}

void SteamDeckWindow::resetControlsForCurrentGame() {
    const SteamGameEntry *target = nullptr;
    if (isGameRunning() && !m_runningGame.id.isEmpty())
        target = &m_runningGame;
    else if (m_lib && !m_selectedGameId.isEmpty())
        target = m_lib->findById(m_selectedGameId);

    GamepadFaceLayout defLayout = GamepadFaceLayout::GlobalDefault;
    if (target) {
        if (target->hardwareTest.source == QLatin1String("bundled") &&
            !target->hardwareTest.ledgerFaceButtonLayout.isEmpty()) {
            defLayout = parseGamepadFaceLayout(target->hardwareTest.ledgerFaceButtonLayout);
        } else if (target->appId == 1761390u) {
            defLayout = GamepadFaceLayout::XboxPositional;
        }
    }
    m_ctrlDraftLayout = defLayout;
    m_ctrlDraftCustomMap.clear();
    m_ctrlDraftProfileName.clear();
    refreshSavedControllerPresetsCombo();
    syncControlsGridFromDraft();
    applyControlsLive(true);
}

void SteamDeckWindow::openSaveControllerPresetDialog() {
    if (!m_lib)
        return;
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Save Controller Preset"));
    dlg.setModal(true);
    dlg.setFixedSize(std::min(480, width() - 40), 210);

    const duoshared::ThemeMode mode = duoshared::parseThemeMode(m_lib->config().themeMode);
    dlg.setStyleSheet(duoshared::duoAppStyleSheet(mode, QString::fromLatin1(kAccentHex),
                                                  QString::fromLatin1(kPrimaryBgHex),
                                                  QString::fromLatin1(kPrimaryHoverHex)));

    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);

    auto *titleLbl = new QLabel(QStringLiteral("Save Reusable Controller Preset"), &dlg);
    titleLbl->setStyleSheet(QStringLiteral("color: #F8FAFC; font-size: 16px; font-weight: 800;"));
    lay->addWidget(titleLbl);

    auto *subLbl = new QLabel(QStringLiteral("Name this layout to reuse it across any game:"), &dlg);
    subLbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 12px; font-weight: 600;"));
    lay->addWidget(subLbl);

    auto *inputRow = new QHBoxLayout();
    inputRow->setSpacing(6);
    auto *nameEdit = new QLineEdit(&dlg);
    nameEdit->setPlaceholderText(QStringLiteral("e.g. PS Rhythm, Action RPG, Twin-Stick"));
    nameEdit->setMinimumHeight(40);
    nameEdit->setMaximumHeight(42);
    if (!m_ctrlDraftProfileName.isEmpty()) {
        nameEdit->setText(m_ctrlDraftProfileName);
    } else if (isGameRunning() && !m_runningGame.title.isEmpty()) {
        nameEdit->setText(m_runningGame.title.left(32));
    }

    auto *oskBtn = new QPushButton(QStringLiteral("⌨"), &dlg);
    oskBtn->setFixedSize(44, 40);
    connect(oskBtn, &QPushButton::clicked, &dlg, []() {
        duoshared::DuoOskWatcher::toggleOsk();
    });

    inputRow->addWidget(nameEdit, 1);
    inputRow->addWidget(oskBtn);
    lay->addLayout(inputRow);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);
    auto *saveBtn = new QPushButton(QStringLiteral("Save Preset"), &dlg);
    saveBtn->setObjectName(QStringLiteral("PrimaryButton"));
    saveBtn->setMinimumHeight(42);
    connect(saveBtn, &QPushButton::clicked, &dlg, &QDialog::accept);

    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), &dlg);
    cancelBtn->setMinimumHeight(42);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);

    btnRow->addWidget(saveBtn, 2);
    btnRow->addWidget(cancelBtn, 1);
    lay->addLayout(btnRow);

    const QPoint center = mapToGlobal(rect().center());
    dlg.move(center.x() - dlg.width() / 2, center.y() - dlg.height() / 2);

    if (dlg.exec() != QDialog::Accepted)
        return;

    const QString presetName = nameEdit->text().trimmed();
    if (presetName.isEmpty())
        return;

    ControllerProfilePreset preset;
    preset.name = presetName;
    preset.faceButtonLayout = m_ctrlDraftLayout;
    preset.buttonMap = m_ctrlDraftCustomMap;
    preset.updatedEpochMs = QDateTime::currentMSecsSinceEpoch();

    DuoSteamConfig cfg = m_lib->config();
    bool replaced = false;
    for (auto &existing : cfg.controllerProfiles) {
        if (existing.name.compare(presetName, Qt::CaseInsensitive) == 0) {
            existing = preset;
            replaced = true;
            break;
        }
    }
    if (!replaced)
        cfg.controllerProfiles.append(preset);
    m_lib->setConfig(cfg);

    m_ctrlDraftProfileName = presetName;
    refreshSavedControllerPresetsCombo();
    syncControlsGridFromDraft();
    if (m_stage)
        m_stage->showToast(QStringLiteral("Saved preset: %1").arg(presetName), 2000);
}

void SteamDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    m_dualScreen = assignment.dualScreen;
    if (!m_dualScreen && m_stage && m_stage->isOskDocked())
        onOskVisibilityChanged(false);
}

void SteamDeckWindow::closeEvent(QCloseEvent *event) {
    if (m_lib)
        m_lib->stopFeasibilityScreening();
    releaseHeldInputsSafely();
    if (m_darkTrackpad)
        m_darkTrackpad->deactivate(true);
    forceExitGame();
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void SteamDeckWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (m_artViewportTimer && !isLockedBehindLoginGate() && m_tabBuilt[TabLibrary])
        m_artViewportTimer->start();
}

bool SteamDeckWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::ApplicationDeactivate)
        releaseHeldInputsSafely();

    if (isGameRunning() && m_darkTrackpad && !m_darkTrackpad->isActive()) {
        if (event->type() == QEvent::MouseButtonPress ||
            event->type() == QEvent::TouchBegin ||
            event->type() == QEvent::KeyPress) {
            resetInGameIdleTimer();
        }
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace duosteam
