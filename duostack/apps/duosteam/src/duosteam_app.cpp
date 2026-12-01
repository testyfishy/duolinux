#include "duosteam_app.h"
#include "duo_gamepad.h"
#include "duo_haptics.h"
#include "duo_icon.h"
#include "duo_paths.h"
#include "duo_ui.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QRadialGradient>
#include <QResizeEvent>
#include <QSaveFile>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace duosteam {

namespace {

constexpr const char *kAccentHex = "#66C0F4";
constexpr const char *kPrimaryBgHex = "#1B4F72";
constexpr const char *kPrimaryHoverHex = "#2471A3";

QString formatPlaytime(qint64 minutes) {
    if (minutes <= 0)
        return QStringLiteral("Unplayed");
    if (minutes < 60)
        return QStringLiteral("%1m").arg(minutes);
    return QStringLiteral("%1.%2h").arg(minutes / 60).arg((minutes % 60) / 6);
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
    // SM6125 A73 big-core thermal zones 3..6 (take max)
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

} // namespace

// ---------------------------------------------------------------------------
// SteamStageWindow (DSI-1 Top Screen 1200x675 — Hero Showcase + Running Banner)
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
    outer->addWidget(m_rootStack);

    // Page 0: Steam Hero Browse Showcase
    m_browsePage = new QWidget(this);
    m_browsePage->setAttribute(Qt::WA_TranslucentBackground, true);
    auto *bLay = new QVBoxLayout(m_browsePage);
    bLay->setContentsMargins(38, 28, 38, 26);
    bLay->setSpacing(18);

    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(10);
    auto *brandPill = new QLabel(QStringLiteral("DUOSTEAM · SM6125"), m_browsePage);
    brandPill->setStyleSheet(QStringLiteral(
        "background: rgba(27,79,114,0.65); color: #66C0F4; border: 1px solid #66C0F4;"
        "border-radius: 12px; padding: 6px 16px; font-size: 13px; font-weight: 800;"));
    m_compatBadge = new QLabel(QStringLiteral("SM6125 Playable"), m_browsePage);
    m_compatBadge->setStyleSheet(QStringLiteral(
        "background: rgba(34,197,94,0.18); color: #4ADE80; border: 1px solid #22C55E;"
        "border-radius: 12px; padding: 6px 14px; font-size: 13px; font-weight: 700;"));
    m_installBadge = new QLabel(QStringLiteral("Cloud Library"), m_browsePage);
    m_installBadge->setStyleSheet(QStringLiteral(
        "background: rgba(15,23,42,0.72); color: #CBD5E1; border: 1px solid #334155;"
        "border-radius: 12px; padding: 6px 14px; font-size: 13px; font-weight: 700;"));
    m_accountBadge = new QLabel(QStringLiteral("Offline / Local Mode"), m_browsePage);
    m_accountBadge->setStyleSheet(QStringLiteral(
        "background: rgba(15,23,42,0.72); color: #94A3B8; border: 1px solid #263248;"
        "border-radius: 12px; padding: 6px 14px; font-size: 13px; font-weight: 600;"));
    topRow->addWidget(brandPill);
    topRow->addWidget(m_compatBadge);
    topRow->addWidget(m_installBadge);
    topRow->addStretch(1);
    topRow->addWidget(m_accountBadge);
    bLay->addLayout(topRow);

    // Main Hero Glass Card
    auto *heroCard = new QFrame(m_browsePage);
    heroCard->setStyleSheet(QStringLiteral(
        "QFrame { background: rgba(11,16,26,0.84); border: 1px solid rgba(102,192,244,0.28); border-radius: 20px; }"));
    auto *hLay = new QHBoxLayout(heroCard);
    hLay->setContentsMargins(28, 24, 28, 24);
    hLay->setSpacing(30);

    m_coverLabel = new QLabel(heroCard);
    m_coverLabel->setFixedSize(250, 375);
    m_coverLabel->setAlignment(Qt::AlignCenter);
    m_coverLabel->setStyleSheet(QStringLiteral(
        "background: #0A0F1A; border: 2px solid rgba(102,192,244,0.45); border-radius: 14px;"));
    hLay->addWidget(m_coverLabel, 0, Qt::AlignVCenter);

    auto *infoCol = new QVBoxLayout();
    infoCol->setSpacing(14);

    m_titleLabel = new QLabel(QStringLiteral("DuoSteam Library"), heroCard);
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setStyleSheet(QStringLiteral(
        "color: #F8FAFC; font-size: 34px; font-weight: 800; background: transparent; border: none;"));

    m_metaLabel = new QLabel(QStringLiteral("Sign in with Steam or add local Windows .exe games on the DP-1 Deck."), heroCard);
    m_metaLabel->setWordWrap(true);
    m_metaLabel->setStyleSheet(QStringLiteral(
        "color: #CBD5E1; font-size: 16px; background: transparent; border: none;"));

    m_backendSpecLabel = new QLabel(QStringLiteral("Preset: Box64 Tuned · DXVK-Sarek · 540p · 30 FPS · A73 Pin"), heroCard);
    m_backendSpecLabel->setWordWrap(true);
    m_backendSpecLabel->setStyleSheet(QStringLiteral(
        "color: #7DD3FC; background: rgba(27,79,114,0.34); border: 1px solid rgba(102,192,244,0.42);"
        "border-radius: 12px; padding: 12px 16px; font-size: 15px; font-weight: 700;"));

    m_notesLabel = new QLabel(QStringLiteral("Zero-Electron native C++20 launcher (~45 MB RSS) · Headless Depot Downloader · uinput PC Trackpad"), heroCard);
    m_notesLabel->setWordWrap(true);
    m_notesLabel->setStyleSheet(QStringLiteral(
        "color: #94A3B8; background: rgba(15,23,42,0.58); border: 1px solid rgba(148,163,184,0.16);"
        "border-radius: 12px; padding: 12px 16px; font-size: 14px;"));

    m_footerHintLabel = new QLabel(QStringLiteral("A / Tap: Launch or Install  ·  L1 / R1: Switch Deck Tab  ·  Y: Favorite"), heroCard);
    m_footerHintLabel->setStyleSheet(QStringLiteral(
        "color: #64748B; font-size: 13px; font-weight: 600; background: transparent; border: none;"));

    infoCol->addWidget(m_titleLabel);
    infoCol->addWidget(m_metaLabel);
    infoCol->addWidget(m_backendSpecLabel);
    infoCol->addWidget(m_notesLabel);
    infoCol->addStretch(1);
    infoCol->addWidget(m_footerHintLabel);
    hLay->addLayout(infoCol, 1);

    bLay->addWidget(heroCard, 1);
    m_rootStack->addWidget(m_browsePage);

    // Page 1: Active Game Launching / Running Status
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

    m_runTitleLabel = new QLabel(QStringLiteral("Launching Windows Game..."), rCard);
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

    m_runHintLabel = new QLabel(QStringLiteral("DP-1 Deck: Live Telemetry · PC Trackpad & Hotkey Macros · Dark Trackpad 0/255"), rCard);
    m_runHintLabel->setAlignment(Qt::AlignCenter);
    m_runHintLabel->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 14px; border: none;"));

    rcLay->addWidget(m_runTitleLabel);
    rcLay->addWidget(m_runBackendLabel);
    rcLay->addWidget(m_runTelemetryLabel);
    rcLay->addWidget(m_runHintLabel);
    rLay->addWidget(rCard);
    rLay->addStretch(1);
    m_rootStack->addWidget(m_runningPage);

    // Page 2: Interactive OSK Dock Host
    m_oskDock = new duoshared::DuoOskDockHost(duoshared::AppId::DuoRetroid, this);
    connect(m_oskDock, &duoshared::DuoOskDockHost::hideKeyboardRequested,
            this, &SteamStageWindow::hideKeyboardRequested);
    m_rootStack->addWidget(m_oskDock);

    m_toast = new duoshared::DuoToastPill(this, QColor(kAccentHex));
    m_toast->hide();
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

QPixmap SteamStageWindow::makeBlurredHeroBackdrop(const QPixmap &src) const {
    if (src.isNull())
        return {};
    // Fast separable-style downscale+upscale blur (zero expensive Gaussian per frame)
    const QImage small = src.toImage().scaled(96, 54, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QImage soft = small.scaled(600, 338, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    QPainter p(&soft);
    p.fillRect(soft.rect(), QColor(6, 10, 18, 165));
    return QPixmap::fromImage(soft);
}

QPixmap SteamStageWindow::renderCoverPlaceholder(const SteamGameEntry *game, const QSize &sz) const {
    QPixmap pm(sz);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    QPainterPath clip;
    clip.addRoundedRect(QRectF(0, 0, sz.width(), sz.height()), 12, 12);
    p.setClipPath(clip);

    const QColor accent(game ? compatTierColorHex(game->compatTier) : QString::fromLatin1(kAccentHex));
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
               game && game->appId > 0 ? QStringLiteral("STEAM · %1").arg(game->appId)
                                       : QStringLiteral("WINDOWS EXE"));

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
               QStringLiteral("RETROID POCKET DUO LITE"));
    return pm;
}

void SteamStageWindow::showBrowseShowcase(const SteamGameEntry *game,
                                          int totalGames,
                                          int installedGames,
                                          const SteamAccountState &acc,
                                          const QString &downloadSummary) {
    if (!isOskDocked())
        m_rootStack->setCurrentWidget(m_browsePage);

    m_accountBadge->setText(acc.authenticated
                                ? QStringLiteral("Steam: %1 · %2/%3 Installed")
                                      .arg(acc.personaName.isEmpty() ? acc.username : acc.personaName)
                                      .arg(installedGames)
                                      .arg(totalGames)
                                : QStringLiteral("Local Mode · %1/%2 Installed")
                                      .arg(installedGames)
                                      .arg(totalGames));

    if (!game) {
        m_currentGameId.clear();
        m_blurredHero = QPixmap();
        m_compatBadge->setText(QStringLiteral("Ready"));
        m_installBadge->setText(QStringLiteral("%1 Games").arg(totalGames));
        m_titleLabel->setText(QStringLiteral("DuoSteam — Native PC & Steam Deck"));
        m_metaLabel->setText(QStringLiteral("Sign into Steam on DP-1 Account tab or tap + EXE to add DRM-free Windows titles."));
        m_backendSpecLabel->setText(QStringLiteral("Zero-Electron Native C++20 · Box64 / FEX-Emu · DXVK-Sarek / WineD3D GL"));
        m_notesLabel->setText(downloadSummary.isEmpty()
                                  ? QStringLiteral("All games launch cleanly on DSI-1 while DP-1 turns into a live Telemetry + PC Trackpad deck.")
                                  : downloadSummary);
        m_coverLabel->setPixmap(renderCoverPlaceholder(nullptr, m_coverLabel->size()));
        update();
        return;
    }

    const bool changedGame = (m_currentGameId != game->id);
    m_currentGameId = game->id;

    const QString tierHex = compatTierColorHex(game->compatTier);
    m_compatBadge->setText(compatTierLabel(game->compatTier));
    m_compatBadge->setStyleSheet(QStringLiteral(
        "background: rgba(15,23,42,0.75); color: %1; border: 1px solid %1;"
        "border-radius: 12px; padding: 6px 14px; font-size: 13px; font-weight: 800;").arg(tierHex));

    m_installBadge->setText(game->installed
                                ? QStringLiteral("Installed · %1").arg(formatSizeBytes(game->installSizeBytes))
                                : QStringLiteral("Not Installed · Depot Ready"));
    m_installBadge->setStyleSheet(game->installed
                                      ? QStringLiteral("background: rgba(34,197,94,0.18); color: #86EFAC; border: 1px solid #22C55E; border-radius: 12px; padding: 6px 14px; font-size: 13px; font-weight: 700;")
                                      : QStringLiteral("background: rgba(102,192,244,0.16); color: #7DD3FC; border: 1px solid #38BDF8; border-radius: 12px; padding: 6px 14px; font-size: 13px; font-weight: 700;"));

    m_titleLabel->setText(game->title);
    const QString idMeta = (game->appId > 0) ? QStringLiteral("AppID %1").arg(game->appId) : QStringLiteral("Local EXE");
    m_metaLabel->setText(QStringLiteral("%1  ·  Playtime: %2  ·  %3")
                             .arg(idMeta, formatPlaytime(game->playtimeMinutes),
                                  game->installed ? QFileInfo(game->exePath).fileName() : QStringLiteral("Tap Install to download depot")));
    m_backendSpecLabel->setText(QStringLiteral("Launch Profile: %1 · %2%3")
                                    .arg(game->launchCfg.summaryString(),
                                         steamModeLabel(game->launchCfg.steamMode),
                                         game->launchCfg.shaderDynarecCache ? QStringLiteral(" · Cache ON") : QString()));
    m_notesLabel->setText(downloadSummary.isEmpty()
                              ? (game->compatNotes.isEmpty() ? QStringLiteral("Tuned for Snapdragon 665 (4×A73 + Adreno 610) dual-screen play.") : game->compatNotes)
                              : downloadSummary);

    if (changedGame) {
        m_blurredHero = QPixmap();
        const QPixmap cachedBox = m_lib ? m_lib->cachedArtwork(game->id, false) : QPixmap();
        if (!cachedBox.isNull())
            m_coverLabel->setPixmap(duoshared::roundedCoverPixmap(cachedBox, m_coverLabel->size(), 12));
        else
            m_coverLabel->setPixmap(renderCoverPlaceholder(game, m_coverLabel->size()));

        const QPixmap cachedHero = m_lib ? m_lib->cachedArtwork(game->id, true) : QPixmap();
        if (!cachedHero.isNull())
            m_blurredHero = makeBlurredHeroBackdrop(cachedHero);

        if (m_lib) {
            m_lib->requestArtwork(*game, false, QSize(260, 390));
            m_lib->requestArtwork(*game, true, QSize(600, 340));
        }
        update();
    }
}

void SteamStageWindow::setArtworkPixmap(const QString &gameId, bool hero, const QPixmap &pm) {
    if (gameId != m_currentGameId || pm.isNull())
        return;
    if (hero) {
        m_blurredHero = makeBlurredHeroBackdrop(pm);
        update();
    } else {
        m_coverLabel->setPixmap(duoshared::roundedCoverPixmap(pm, m_coverLabel->size(), 12));
    }
}

void SteamStageWindow::showRunningOverlay(const SteamGameEntry &game, const RuntimeTelemetry &tel, qint64 elapsedSec) {
    if (!isOskDocked())
        m_rootStack->setCurrentWidget(m_runningPage);
    m_runTitleLabel->setText(QStringLiteral("▶  %1").arg(game.title));
    m_runBackendLabel->setText(QStringLiteral("%1  ·  %2")
                                   .arg(game.launchCfg.summaryString(), steamModeLabel(game.launchCfg.steamMode)));
    const QString fpsStr = tel.liveGameFpsAvailable
                               ? QStringLiteral("%1 FPS (%2 ms)").arg(tel.fps, 0, 'f', 1).arg(tel.frameTimeMs, 0, 'f', 1)
                               : QStringLiteral("Active Session");
    m_runTelemetryLabel->setText(QStringLiteral("%1  ·  A73 %2 MHz  ·  GPU %3 MHz  ·  %4°C  ·  RAM %5/%6 MB  ·  %7")
                                     .arg(fpsStr)
                                     .arg(tel.cpuA73Mhz)
                                     .arg(tel.gpuMhz)
                                     .arg(tel.cpuTempC)
                                     .arg(tel.ramUsedMb)
                                     .arg(tel.ramTotalMb)
                                     .arg(duoshared::formatDuration(static_cast<double>(elapsedSec))));
}

void SteamStageWindow::showToast(const QString &text, int durationMs) {
    if (m_toast)
        m_toast->showToast(text, durationMs);
}

void SteamStageWindow::dockDeckForOsk(QWidget *deckContent) {
    if (!m_oskDock || !deckContent)
        return;
    m_oskDock->dockWidget(deckContent);
    m_rootStack->setCurrentWidget(m_oskDock);
}

void SteamStageWindow::undockDeckFromOsk(QLayout *originalLayout, QWidget *originalParent) {
    if (!m_oskDock || !m_oskDock->isDocked())
        return;
    m_oskDock->undockWidget(originalLayout, originalParent);
    m_rootStack->setCurrentWidget(m_browsePage);
}

bool SteamStageWindow::isOskDocked() const {
    return m_oskDock && m_oskDock->isDocked();
}

void SteamStageWindow::closeEvent(QCloseEvent *event) {
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void SteamStageWindow::paintEvent(QPaintEvent *event) {
    if (m_rootStack && m_rootStack->currentWidget() != m_browsePage) {
        QWidget::paintEvent(event);
        return;
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    if (!m_blurredHero.isNull()) {
        p.drawPixmap(rect(), m_blurredHero);
    } else {
        QLinearGradient bg(0, 0, width(), height());
        if (m_themeMode == duoshared::ThemeMode::Midnight) {
            bg.setColorAt(0.0, QColor(14, 24, 40));
            bg.setColorAt(1.0, QColor(9, 13, 21));
        } else {
            bg.setColorAt(0.0, QColor(8, 16, 28));
            bg.setColorAt(0.55, QColor(2, 5, 10));
            bg.setColorAt(1.0, QColor(0, 0, 0));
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
      m_stage(stage),
      m_inputBridge(new PcInputBridge(this)),
      m_gamepad(new duoshared::DuoGamepad(this)),
      m_inhibitor(new duoshared::DuoScreenInhibitor(QStringLiteral("DuoSteam"), this)),
      m_oskWatcher(new duoshared::DuoOskWatcher(this)) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoSteam Deck"));

    const QString runtimeDir = qEnvironmentVariable("XDG_RUNTIME_DIR", QStringLiteral("/tmp"));
    m_liveTelemetryFile = runtimeDir + QStringLiteral("/duosteam-active.json");

    buildUi();
    applyThemeAll();

    // Shared DuoDarkTrackpadOverlay (0/255 DP-1 backlight off after 20s idle in-game!)
    m_darkTrackpad = new duoshared::DuoDarkTrackpadOverlay(this);
    m_darkTrackpad->setHapticsEnabled(m_lib ? m_lib->config().hapticsEnabled : true);
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpadOverlay::wakeUiRequested, this, [this]() {
        resetInGameIdleTimer();
        if (m_stage)
            m_stage->showToast(QStringLiteral("DP-1 Deck Awake"), 1400);
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpadOverlay::pageStepRequested, this, [this](int delta) {
        if (m_inputBridge && isGameRunning())
            m_inputBridge->clickMouseButton(delta < 0 ? PcInputBridge::MouseButton::Left : PcInputBridge::MouseButton::Right);
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpadOverlay::smoothScrollDelta, this, [this](double dyPx) {
        if (m_inputBridge && isGameRunning() && std::abs(dyPx) >= 10.0)
            m_inputBridge->scrollWheel(dyPx > 0 ? -1 : 1);
    });

    // OSK watcher for interactive DSI-1 docking when duo-kbd pops up
    m_oskWatcher->attachBottomWindow(this);
    connect(m_oskWatcher, &duoshared::DuoOskWatcher::keyboardVisibilityChanged,
            this, &SteamDeckWindow::onOskVisibilityChanged);
    if (m_stage) {
        connect(m_stage, &SteamStageWindow::hideKeyboardRequested, this, []() {
            duoshared::DuoOskWatcher::hideOsk();
        });
    }

    // Wire Library & Auth/Depot signals
    if (m_lib) {
        connect(m_lib, &SteamLibrary::libraryChanged, this, &SteamDeckWindow::refreshLibraryList);
        connect(m_lib, &SteamLibrary::accountChanged, this, &SteamDeckWindow::refreshAccountUi);
        connect(m_lib, &SteamLibrary::configChanged, this, &SteamDeckWindow::applyThemeAll);
        connect(m_lib, &SteamLibrary::artworkReady, this, [this](const QString &gameId, bool hero, const QPixmap &pm) {
            if (m_stage)
                m_stage->setArtworkPixmap(gameId, hero, pm);
            if (!hero) {
                for (int i = 0; i < m_gameList->count(); ++i) {
                    QListWidgetItem *it = m_gameList->item(i);
                    if (it && it->data(Qt::UserRole).toString() == gameId) {
                        it->setIcon(QIcon(duoshared::roundedCoverPixmap(pm, QSize(38, 56), 6)));
                        break;
                    }
                }
            }
        });
    }

    if (m_authDepot) {
        connect(m_authDepot, &SteamAuthDepotManager::queueChanged, this, &SteamDeckWindow::refreshDownloadsList);
        connect(m_authDepot, &SteamAuthDepotManager::keepAwakeStateChanged, this, &SteamDeckWindow::refreshDownloadsList);
        connect(m_authDepot, &SteamAuthDepotManager::authStatusChanged, this, [this](bool ok, const QString &msg) {
            refreshAccountUi();
            m_authPromptLabel->setText(msg);
            if (m_stage)
                m_stage->showToast(msg, ok ? 2200 : 3200);
        });
        connect(m_authDepot, &SteamAuthDepotManager::steamGuardPrompted, this,
                [this](const QString &promptText, bool isQr, const QString &qrPayload) {
                    if (isQr)
                        m_authPromptLabel->setText(QStringLiteral("QR Login: %1").arg(qrPayload));
                    else
                        m_authPromptLabel->setText(QStringLiteral("2FA Required: %1").arg(promptText));
                    m_guardCodeEdit->setFocus();
                    if (m_stage)
                        m_stage->showToast(isQr ? QStringLiteral("Scan QR in Steam App") : QStringLiteral("Enter Steam Guard 2FA code"), 3200);
                });
        connect(m_authDepot, &SteamAuthDepotManager::librarySyncFinished, this,
                [this](bool ok, int count, const QString &msg) {
                    m_authPromptLabel->setText(msg);
                    refreshLibraryList();
                    if (m_stage)
                        m_stage->showToast(ok ? QStringLiteral("Synced %1 Steam games").arg(count) : msg, 2600);
                });
        connect(m_authDepot, &SteamAuthDepotManager::downloadCompleted, this,
                [this](quint32 appId, const QString &, const QString &) {
                    refreshLibraryList();
                    refreshDownloadsList();
                    if (m_stage)
                        m_stage->showToast(QStringLiteral("Installed Steam App %1!").arg(appId), 2600);
                });
    }

    // Wire DuoGamepad for effortless handheld browsing
    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button btn) {
        if (isGameRunning())
            return; // Let the Windows game own the controller while running!
        using B = duoshared::DuoGamepad::Button;
        if (btn == B::DpadDown && m_gameList && m_gameList->count() > 0) {
            const int next = std::min(m_gameList->count() - 1, m_gameList->currentRow() + 1);
            m_gameList->setCurrentRow(next);
        } else if (btn == B::DpadUp && m_gameList && m_gameList->count() > 0) {
            const int prev = std::max(0, m_gameList->currentRow() - 1);
            m_gameList->setCurrentRow(prev);
        } else if (btn == B::South && m_tabStack->currentIndex() == TabLibrary) {
            if (m_primaryActionBtn)
                m_primaryActionBtn->click();
        } else if (btn == B::North && m_tabStack->currentIndex() == TabLibrary) {
            if (m_favBtn)
                m_favBtn->click();
        } else if (btn == B::R1) {
            const int nextTab = (m_tabStack->currentIndex() + 1) % 4;
            setActiveTab(static_cast<DeckTab>(nextTab));
        } else if (btn == B::L1) {
            const int prevTab = (m_tabStack->currentIndex() + 3) % 4;
            setActiveTab(static_cast<DeckTab>(prevTab));
        }
    });

    // Timers: live telemetry (1s), header clock (15s), auto-sleep Dark Trackpad (20s in-game)
    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setInterval(1000);
    connect(m_telemetryTimer, &QTimer::timeout, this, &SteamDeckWindow::updateLiveTelemetry);
    m_telemetryTimer->start();

    m_clockTimer = new QTimer(this);
    m_clockTimer->setInterval(15000);
    connect(m_clockTimer, &QTimer::timeout, this, &SteamDeckWindow::updateHeaderClock);
    m_clockTimer->start();

    m_idleDarkTimer = new QTimer(this);
    m_idleDarkTimer->setSingleShot(true);
    connect(m_idleDarkTimer, &QTimer::timeout, this, [this]() {
        if (isGameRunning() && m_lib && m_lib->config().autoSleepDarkTrackpad &&
            m_darkTrackpad && !m_darkTrackpad->isActive()) {
            activateDarkTrackpad();
        }
    });

    qApp->installEventFilter(this);

    refreshLibraryList();
    refreshDownloadsList();
    refreshAccountUi();
    updateHeaderMode();
    updateHeaderClock();
    readTopScreenBrightness();
    readSystemVolume();
}

SteamDeckWindow::~SteamDeckWindow() {
    if (m_darkTrackpad && m_darkTrackpad->isActive())
        m_darkTrackpad->deactivate(true);
    forceExitGame();
}

void SteamDeckWindow::buildUi() {
    auto *outerLay = new QVBoxLayout(this);
    outerLay->setContentsMargins(0, 0, 0, 0);
    outerLay->setSpacing(0);

    m_outerStack = new QStackedWidget(this);
    outerLay->addWidget(m_outerStack);

    // Outer Page 0: Live Deck Container (dockable onto DSI-1 when OSK opens)
    m_deckContainer = new QWidget(this);
    m_deckContainerLayout = new QVBoxLayout(m_deckContainer);
    m_deckContainerLayout->setContentsMargins(0, 0, 0, 0);
    m_deckContainerLayout->setSpacing(0);

    m_deckRoot = new QWidget(m_deckContainer);
    auto *rootLay = new QVBoxLayout(m_deckRoot);
    rootLay->setContentsMargins(8, 6, 8, 6);
    rootLay->setSpacing(6);

    m_header = new duoshared::DuoHeaderBar(m_deckRoot);
    m_header->addTab(TabLibrary, QStringLiteral("Library"));
    m_header->addTab(TabTuning, QStringLiteral("Tuning"));
    m_header->addTab(TabDownloads, QStringLiteral("Downloads"));
    m_header->addTab(TabAccount, QStringLiteral("Account"));
    m_header->addTab(TabInGameTelemetry, QStringLiteral("Telemetry"));
    m_header->addTab(TabInGameTrackpad, QStringLiteral("Trackpad"));

    connect(m_header, &duoshared::DuoHeaderBar::tabSelected, this, [this](int id) {
        setActiveTab(static_cast<DeckTab>(id));
    });
    connect(m_header, &duoshared::DuoHeaderBar::themeToggleClicked, this, [this]() {
        if (!m_lib)
            return;
        DuoSteamConfig c = m_lib->config();
        c.themeMode = (c.themeMode == QLatin1String("amoled")) ? QStringLiteral("midnight") : QStringLiteral("amoled");
        m_lib->setConfig(c);
    });
    connect(m_header, &duoshared::DuoHeaderBar::quitClicked, this, &SteamDeckWindow::quitRequested);
    rootLay->addWidget(m_header);

    m_tabStack = new QStackedWidget(m_deckRoot);
    m_tabStack->addWidget(createLibraryPane());
    m_tabStack->addWidget(createTuningPane());
    m_tabStack->addWidget(createDownloadsPane());
    m_tabStack->addWidget(createAccountPane());
    m_tabStack->addWidget(createInGameTelemetryPane());
    m_tabStack->addWidget(createInGameTrackpadPane());
    rootLay->addWidget(m_tabStack, 1);

    m_deckContainerLayout->addWidget(m_deckRoot);
    m_outerStack->addWidget(m_deckContainer);

    // Outer Page 1: Clean AMOLED backdrop while Deck is docked on DSI-1 for duo-kbd
    m_oskPlaceholder = new duoshared::DuoOskDeckPlaceholder(QStringLiteral("DuoSteam"), this);
    connect(m_oskPlaceholder, &duoshared::DuoOskDeckPlaceholder::hideKeyboardRequested, this, []() {
        duoshared::DuoOskWatcher::hideOsk();
    });
    m_outerStack->addWidget(m_oskPlaceholder);
}

QWidget *SteamDeckWindow::createLibraryPane() {
    auto *w = new QWidget(this);
    auto *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // Compact filter & search bar (height <= 42px)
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

    m_searchEdit = new QLineEdit(w);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search Steam / EXE games..."));
    m_searchEdit->setMinimumHeight(36);
    m_searchEdit->setMaximumHeight(40);
    m_searchEdit->setClearButtonEnabled(true);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this]() { refreshLibraryList(); });

    m_addExeBtn = new QPushButton(QStringLiteral("+ EXE"), w);
    m_addExeBtn->setMinimumHeight(36);
    m_addExeBtn->setMaximumHeight(40);
    m_addExeBtn->setStyleSheet(QStringLiteral("padding: 4px 10px; font-size: 12px; font-weight: 700;"));
    connect(m_addExeBtn, &QPushButton::clicked, this, [this]() {
        const QString startDir = m_lib ? m_lib->config().libraryInstallRoot : QDir::homePath();
        const QString file = QFileDialog::getOpenFileName(
            this, QStringLiteral("Select Windows Game Executable"), startDir,
            QStringLiteral("Windows Executables (*.exe *.EXE);;All Files (*)"));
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

    // Tactile game list
    m_gameList = new QListWidget(w);
    m_gameList->setIconSize(QSize(38, 56));
    m_gameList->setSpacing(2);
    m_gameList->setUniformItemSizes(false);
    m_gameList->setStyleSheet(QStringLiteral(
        "QListWidget::item { padding: 5px 10px; min-height: 58px; }"));
    m_gameList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    duoshared::enableTouchScroll(m_gameList);
    connect(m_gameList, &QListWidget::currentRowChanged, this, [this](int) { onSelectedGameChanged(); });
    connect(m_gameList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) {
        if (m_primaryActionBtn)
            m_primaryActionBtn->click();
    });
    lay->addWidget(m_gameList, 1);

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
        } else if (m_authDepot && g->appId > 0) {
            m_authDepot->enqueueDownload(g->appId, g->title);
            setActiveTab(TabDownloads);
            if (m_stage)
                m_stage->showToast(QStringLiteral("Queued Depot Download: %1").arg(g->title), 2200);
        }
    });

    m_tuneJumpBtn = new QPushButton(QStringLiteral("⚙ Tune"), w);
    m_tuneJumpBtn->setMinimumHeight(42);
    m_tuneJumpBtn->setMaximumHeight(44);
    connect(m_tuneJumpBtn, &QPushButton::clicked, this, [this]() {
        refreshTuningFields();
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
    m_libraryStatusLabel->setStyleSheet(QStringLiteral("color: #8B95A7; font-size: 12px; font-weight: 600;"));
    m_libraryStatusLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

    actRow->addWidget(m_primaryActionBtn, 2);
    actRow->addWidget(m_tuneJumpBtn, 1);
    actRow->addWidget(m_favBtn, 1);
    actRow->addWidget(m_libraryStatusLabel, 2);
    lay->addLayout(actRow);
    return w;
}

QWidget *SteamDeckWindow::createTuningPane() {
    auto *w = new QWidget(this);
    auto *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(8);

    m_tuningHeaderLabel = new QLabel(QStringLiteral("Per-Game Tuning (Select a game in Library)"), w);
    m_tuningHeaderLabel->setStyleSheet(QStringLiteral(
        "color: #66C0F4; background: #0B1220; border: 1px solid #1E3A5F; border-radius: 10px;"
        "padding: 7px 12px; font-size: 13px; font-weight: 800;"));
    lay->addWidget(m_tuningHeaderLabel);

    auto *gridCard = new QFrame(w);
    gridCard->setObjectName(QStringLiteral("CardFrame"));
    auto *grid = new QGridLayout(gridCard);
    grid->setContentsMargins(12, 10, 12, 10);
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(8);

    auto addComboField = [&](int row, int col, const QString &labelText, const QStringList &items) -> QComboBox * {
        auto *box = new QVBoxLayout();
        box->setSpacing(3);
        auto *lbl = new QLabel(labelText, gridCard);
        lbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px; font-weight: 700;"));
        auto *cb = new QComboBox(gridCard);
        cb->addItems(items);
        cb->setMinimumHeight(36);
        cb->setMaximumHeight(38);
        duoshared::enableTouchCombo(cb);
        box->addWidget(lbl);
        box->addWidget(cb);
        grid->addLayout(box, row, col);
        return cb;
    };

    m_cpuCombo = addComboField(0, 0, QStringLiteral("CPU TRANSLATOR"),
                               {cpuBackendLabel(CpuBackend::Box64Tuned),
                                cpuBackendLabel(CpuBackend::Box64Safe),
                                cpuBackendLabel(CpuBackend::FexEmu)});
    m_gpuCombo = addComboField(0, 1, QStringLiteral("GRAPHICS BACKEND (ADRENO 610)"),
                               {graphicsBackendLabel(GraphicsBackend::DxvkSarek),
                                graphicsBackendLabel(GraphicsBackend::DxvkMainline),
                                graphicsBackendLabel(GraphicsBackend::WineD3dGl),
                                graphicsBackendLabel(GraphicsBackend::Native)});
    m_resCombo = addComboField(1, 0, QStringLiteral("RENDER RESOLUTION"),
                               {resolutionLabel(ResolutionPreset::Res540p),
                                resolutionLabel(ResolutionPreset::Res576p),
                                resolutionLabel(ResolutionPreset::Res675p),
                                resolutionLabel(ResolutionPreset::Res720p)});
    m_fpsCombo = addComboField(1, 1, QStringLiteral("FPS CAP"),
                               {fpsCapLabel(FpsCap::Fps30),
                                fpsCapLabel(FpsCap::Fps40),
                                fpsCapLabel(FpsCap::Fps60),
                                fpsCapLabel(FpsCap::FpsOff)});
    m_steamModeCombo = addComboField(2, 0, QStringLiteral("STEAM RUNTIME MODE"),
                                     {steamModeLabel(SteamMode::LowRamShim),
                                      steamModeLabel(SteamMode::RealSteam)});

    auto *argsCol = new QVBoxLayout();
    argsCol->setSpacing(3);
    auto *argsLbl = new QLabel(QStringLiteral("LAUNCH ARGUMENTS"), gridCard);
    argsLbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px; font-weight: 700;"));
    m_launchArgsEdit = new QLineEdit(gridCard);
    m_launchArgsEdit->setPlaceholderText(QStringLiteral("e.g. -windowed -novid"));
    m_launchArgsEdit->setMinimumHeight(36);
    m_launchArgsEdit->setMaximumHeight(38);
    argsCol->addWidget(argsLbl);
    argsCol->addWidget(m_launchArgsEdit);
    grid->addLayout(argsCol, 2, 1);

    lay->addWidget(gridCard);

    // Hardware optimization toggles
    auto *optRow = new QHBoxLayout();
    optRow->setSpacing(14);
    m_a73PinCheck = new QCheckBox(QStringLiteral("A73 Big-Core Pin (Cores 4–7 + uclamp)"), w);
    m_a73PinCheck->setChecked(true);
    m_shaderCacheCheck = new QCheckBox(QStringLiteral("Persistent Shader + Dynarec Cache"), w);
    m_shaderCacheCheck->setChecked(true);
    optRow->addWidget(m_a73PinCheck, 1);
    optRow->addWidget(m_shaderCacheCheck, 1);
    lay->addLayout(optRow);

    m_prefixInfoLabel = new QLabel(QStringLiteral("Prefix: ~/DuoLibrary/Games/Steam/prefixes/"), w);
    m_prefixInfoLabel->setStyleSheet(QStringLiteral("color: #64748B; font-size: 11px;"));
    lay->addWidget(m_prefixInfoLabel);

    lay->addStretch(1);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);
    m_saveTuningBtn = new QPushButton(QStringLiteral("💾 Save Profile"), w);
    m_saveTuningBtn->setMinimumHeight(42);
    m_saveTuningBtn->setMaximumHeight(44);
    connect(m_saveTuningBtn, &QPushButton::clicked, this, [this]() { saveCurrentTuningFromUi(false); });

    m_saveLaunchBtn = new QPushButton(QStringLiteral("▶ Save && Play"), w);
    m_saveLaunchBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_saveLaunchBtn->setMinimumHeight(42);
    m_saveLaunchBtn->setMaximumHeight(44);
    connect(m_saveLaunchBtn, &QPushButton::clicked, this, [this]() { saveCurrentTuningFromUi(true); });

    m_resetTuningBtn = new QPushButton(QStringLiteral("↺ SM6125 Defaults"), w);
    m_resetTuningBtn->setMinimumHeight(42);
    m_resetTuningBtn->setMaximumHeight(44);
    connect(m_resetTuningBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib || m_selectedGameId.isEmpty())
            return;
        m_lib->updateLaunchConfig(m_selectedGameId, m_lib->config().globalDefaultLaunch);
        refreshTuningFields();
        onSelectedGameChanged();
    });

    btnRow->addWidget(m_saveTuningBtn, 1);
    btnRow->addWidget(m_saveLaunchBtn, 2);
    btnRow->addWidget(m_resetTuningBtn, 1);
    lay->addLayout(btnRow);
    return w;
}

QWidget *SteamDeckWindow::createDownloadsPane() {
    auto *w = new QWidget(this);
    auto *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(8);
    m_keepAwakePill = new QLabel(QStringLiteral("Lid-Closed Wi-Fi KeepAwake: Standby"), w);
    m_keepAwakePill->setStyleSheet(QStringLiteral(
        "color: #94A3B8; background: #0B111C; border: 1px solid #263248; border-radius: 9px;"
        "padding: 5px 10px; font-size: 12px; font-weight: 700;"));
    m_downloaderBinPill = new QLabel(QStringLiteral("DepotDownloader"), w);
    m_downloaderBinPill->setStyleSheet(QStringLiteral(
        "color: #7DD3FC; background: #0B1626; border: 1px solid #1E3A5F; border-radius: 9px;"
        "padding: 5px 10px; font-size: 12px; font-weight: 700;"));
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
    m_activeDlProgress->setFixedHeight(24);
    m_activeDlProgress->setStyleSheet(QStringLiteral(
        "QProgressBar { font-size: 11px; font-weight: 700; text-align: center; border-radius: 6px; }"));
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

QWidget *SteamDeckWindow::createAccountPane() {
    auto *w = new QWidget(this);
    auto *cols = new QHBoxLayout(w);
    cols->setContentsMargins(0, 0, 0, 0);
    cols->setSpacing(10);

    // Left Card: Steam Account Sign-In + 2FA / QR / WebAPI Sync
    auto *authCard = new QFrame(w);
    authCard->setObjectName(QStringLiteral("CardFrame"));
    auto *aLay = new QVBoxLayout(authCard);
    aLay->setContentsMargins(10, 8, 10, 8);
    aLay->setSpacing(6);

    m_authStatePill = new QLabel(QStringLiteral("Steam Account: Not Signed In"), authCard);
    m_authStatePill->setStyleSheet(QStringLiteral(
        "color: #7DD3FC; background: #0D192B; border: 1px solid #1E3A5F; border-radius: 8px;"
        "padding: 5px 10px; font-size: 12px; font-weight: 800;"));
    aLay->addWidget(m_authStatePill);

    auto *credRow1 = new QHBoxLayout();
    credRow1->setSpacing(6);
    m_userEdit = new QLineEdit(authCard);
    m_userEdit->setPlaceholderText(QStringLiteral("Steam Username"));
    m_userEdit->setMinimumHeight(34);
    m_userEdit->setMaximumHeight(36);
    m_passEdit = new QLineEdit(authCard);
    m_passEdit->setPlaceholderText(QStringLiteral("Password (RAM only)"));
    m_passEdit->setEchoMode(QLineEdit::Password);
    m_passEdit->setMinimumHeight(34);
    m_passEdit->setMaximumHeight(36);
    credRow1->addWidget(m_userEdit, 1);
    credRow1->addWidget(m_passEdit, 1);
    aLay->addLayout(credRow1);

    auto *credRow2 = new QHBoxLayout();
    credRow2->setSpacing(6);
    m_steamIdEdit = new QLineEdit(authCard);
    m_steamIdEdit->setPlaceholderText(QStringLiteral("SteamID64 (7656119...)"));
    m_steamIdEdit->setMinimumHeight(34);
    m_steamIdEdit->setMaximumHeight(36);
    m_apiKeyEdit = new QLineEdit(authCard);
    m_apiKeyEdit->setPlaceholderText(QStringLiteral("Steam WebAPI Key (opt)"));
    m_apiKeyEdit->setEchoMode(QLineEdit::Password);
    m_apiKeyEdit->setMinimumHeight(34);
    m_apiKeyEdit->setMaximumHeight(36);
    credRow2->addWidget(m_steamIdEdit, 1);
    credRow2->addWidget(m_apiKeyEdit, 1);
    aLay->addLayout(credRow2);

    auto *guardRow = new QHBoxLayout();
    guardRow->setSpacing(6);
    m_guardCodeEdit = new QLineEdit(authCard);
    m_guardCodeEdit->setPlaceholderText(QStringLiteral("Steam Guard 2FA Code (5-char)"));
    m_guardCodeEdit->setMinimumHeight(34);
    m_guardCodeEdit->setMaximumHeight(36);
    m_submitGuardBtn = new QPushButton(QStringLiteral("Send 2FA"), authCard);
    m_submitGuardBtn->setMinimumHeight(34);
    m_submitGuardBtn->setMaximumHeight(36);
    connect(m_submitGuardBtn, &QPushButton::clicked, this, [this]() {
        if (m_authDepot)
            m_authDepot->submitSteamGuardCode(m_guardCodeEdit->text());
    });
    guardRow->addWidget(m_guardCodeEdit, 2);
    guardRow->addWidget(m_submitGuardBtn, 1);
    aLay->addLayout(guardRow);

    auto *authBtns1 = new QHBoxLayout();
    authBtns1->setSpacing(6);
    m_signInBtn = new QPushButton(QStringLiteral("Sign In"), authCard);
    m_signInBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_signInBtn->setMinimumHeight(38);
    m_signInBtn->setMaximumHeight(40);
    connect(m_signInBtn, &QPushButton::clicked, this, [this]() {
        if (m_authDepot) {
            m_authDepot->signInWithCredentials(m_userEdit->text(), m_passEdit->text(),
                                               m_guardCodeEdit->text(), m_steamIdEdit->text(),
                                               m_apiKeyEdit->text());
        }
    });

    m_qrAuthBtn = new QPushButton(QStringLiteral("QR Login"), authCard);
    m_qrAuthBtn->setMinimumHeight(38);
    m_qrAuthBtn->setMaximumHeight(40);
    connect(m_qrAuthBtn, &QPushButton::clicked, this, [this]() {
        if (m_authDepot)
            m_authDepot->signInWithQr(m_userEdit->text());
    });
    authBtns1->addWidget(m_signInBtn, 1);
    authBtns1->addWidget(m_qrAuthBtn, 1);
    aLay->addLayout(authBtns1);

    auto *authBtns2 = new QHBoxLayout();
    authBtns2->setSpacing(6);
    m_syncLibBtn = new QPushButton(QStringLiteral("↻ Sync Library"), authCard);
    m_syncLibBtn->setMinimumHeight(38);
    m_syncLibBtn->setMaximumHeight(40);
    connect(m_syncLibBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib || !m_authDepot)
            return;
        SteamAccountState acc = m_lib->account();
        if (!m_steamIdEdit->text().trimmed().isEmpty())
            acc.steamId64 = m_steamIdEdit->text().trimmed();
        if (!m_apiKeyEdit->text().trimmed().isEmpty())
            acc.webApiKey = m_apiKeyEdit->text().trimmed();
        m_lib->setAccount(acc);
        m_authDepot->syncOwnedLibrary();
    });

    m_signOutBtn = new QPushButton(QStringLiteral("Sign Out"), authCard);
    m_signOutBtn->setMinimumHeight(38);
    m_signOutBtn->setMaximumHeight(40);
    connect(m_signOutBtn, &QPushButton::clicked, this, [this]() {
        if (m_authDepot)
            m_authDepot->signOut();
    });
    authBtns2->addWidget(m_syncLibBtn, 2);
    authBtns2->addWidget(m_signOutBtn, 1);
    aLay->addLayout(authBtns2);

    m_authPromptLabel = new QLabel(QStringLiteral("Headless auth — zero 1.5 GB Electron Steam overhead."), authCard);
    m_authPromptLabel->setWordWrap(true);
    m_authPromptLabel->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px;"));
    aLay->addWidget(m_authPromptLabel);
    aLay->addStretch(1);

    // Right Card: Companion Deck Preferences & Utilities
    auto *cfgCard = new QFrame(w);
    cfgCard->setObjectName(QStringLiteral("CardFrame"));
    auto *cLay = new QVBoxLayout(cfgCard);
    cLay->setContentsMargins(10, 8, 10, 8);
    cLay->setSpacing(8);

    auto *cfgTitle = new QLabel(QStringLiteral("DECK & HARDWARE SETTINGS"), cfgCard);
    cfgTitle->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px; font-weight: 800;"));
    cLay->addWidget(cfgTitle);

    m_autoSleepCheck = new QCheckBox(QStringLiteral("Auto-Sleep Dark Trackpad (20s idle)"), cfgCard);
    m_hapticsCheck = new QCheckBox(QStringLiteral("LRA Haptics (aw86927)"), cfgCard);
    m_gamemodeCheck = new QCheckBox(QStringLiteral("Duo Gamemode A73 Boost"), cfgCard);

    auto bindConfigCheck = [this](QCheckBox *cb, auto setter) {
        connect(cb, &QCheckBox::toggled, this, [this, setter](bool checked) {
            if (!m_lib)
                return;
            DuoSteamConfig c = m_lib->config();
            setter(c, checked);
            m_lib->setConfig(c);
        });
    };
    bindConfigCheck(m_autoSleepCheck, [](DuoSteamConfig &c, bool v) { c.autoSleepDarkTrackpad = v; });
    bindConfigCheck(m_hapticsCheck, [](DuoSteamConfig &c, bool v) { c.hapticsEnabled = v; });
    bindConfigCheck(m_gamemodeCheck, [](DuoSteamConfig &c, bool v) { c.useGamemode = v; });

    cLay->addWidget(m_autoSleepCheck);
    cLay->addWidget(m_hapticsCheck);
    cLay->addWidget(m_gamemodeCheck);

    m_scanFolderBtn = new QPushButton(QStringLiteral("🔍 Scan ~/DuoLibrary/Games/Steam"), cfgCard);
    m_scanFolderBtn->setMinimumHeight(38);
    m_scanFolderBtn->setMaximumHeight(40);
    connect(m_scanFolderBtn, &QPushButton::clicked, this, [this]() {
        if (!m_lib)
            return;
        const int n = m_lib->scanInstalledFolders();
        refreshLibraryList();
        if (m_stage)
            m_stage->showToast(QStringLiteral("Found %1 new local game(s)").arg(n), 2000);
    });
    cLay->addWidget(m_scanFolderBtn);

    m_accountOskBtn = new QPushButton(QStringLiteral("⌨ Toggle On-Screen Keyboard"), cfgCard);
    m_accountOskBtn->setMinimumHeight(38);
    m_accountOskBtn->setMaximumHeight(40);
    connect(m_accountOskBtn, &QPushButton::clicked, this, []() {
        duoshared::DuoOskWatcher::toggleOsk();
    });
    cLay->addWidget(m_accountOskBtn);

    auto *infoNote = new QLabel(QStringLiteral("SQLite WAL DB + Off-Thread DCT Art\nDP-1 strict 800×520 handheld layout"), cfgCard);
    infoNote->setStyleSheet(QStringLiteral("color: #64748B; font-size: 11px;"));
    cLay->addStretch(1);
    cLay->addWidget(infoNote);

    cols->addWidget(authCard, 11);
    cols->addWidget(cfgCard, 9);
    return w;
}

QWidget *SteamDeckWindow::createInGameTelemetryPane() {
    auto *w = new QWidget(this);
    auto *lay = new QVBoxLayout(w);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(8);

    // Row 1: 4 live hardware telemetry tiles
    auto *tilesRow = new QHBoxLayout();
    tilesRow->setSpacing(8);

    auto makeTile = [&](const QString &title, QLabel *&valOut, QLabel *&subOut, const QString &accentHex) {
        auto *card = new QFrame(w);
        card->setObjectName(QStringLiteral("CardFrame"));
        card->setFixedHeight(86);
        auto *v = new QVBoxLayout(card);
        v->setContentsMargins(10, 7, 10, 7);
        v->setSpacing(2);
        auto *t = new QLabel(title, card);
        t->setStyleSheet(QStringLiteral("color: #8B95A7; font-size: 10px; font-weight: 800;"));
        valOut = new QLabel(QStringLiteral("--"), card);
        valOut->setStyleSheet(QStringLiteral("color: %1; font-size: 20px; font-weight: 800;").arg(accentHex));
        subOut = new QLabel(QStringLiteral("--"), card);
        subOut->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 11px; font-weight: 600;"));
        v->addWidget(t);
        v->addWidget(valOut);
        v->addWidget(subOut);
        tilesRow->addWidget(card, 1);
    };

    makeTile(QStringLiteral("LIVE FPS / FRAME"), m_telFpsVal, m_telFpsSub, QStringLiteral("#4ADE80"));
    makeTile(QStringLiteral("SM6125 CPU"), m_telCpuVal, m_telCpuSub, QStringLiteral("#66C0F4"));
    makeTile(QStringLiteral("ADRENO 610 GPU"), m_telGpuVal, m_telGpuSub, QStringLiteral("#F59E0B"));

    // Tile 4: RAM + ZRAM Pressure Bar
    auto *ramCard = new QFrame(w);
    ramCard->setObjectName(QStringLiteral("CardFrame"));
    ramCard->setFixedHeight(86);
    auto *ramLay = new QVBoxLayout(ramCard);
    ramLay->setContentsMargins(10, 7, 10, 7);
    ramLay->setSpacing(4);
    auto *ramTitle = new QLabel(QStringLiteral("RAM + ZRAM"), ramCard);
    ramTitle->setStyleSheet(QStringLiteral("color: #8B95A7; font-size: 10px; font-weight: 800;"));
    m_telRamVal = new QLabel(QStringLiteral("-- / -- GB"), ramCard);
    m_telRamVal->setStyleSheet(QStringLiteral("color: #E2E8F0; font-size: 14px; font-weight: 800;"));
    m_telRamBar = new QProgressBar(ramCard);
    m_telRamBar->setRange(0, 100);
    m_telRamBar->setValue(0);
    m_telRamBar->setFixedHeight(14);
    m_telRamBar->setTextVisible(false);
    ramLay->addWidget(ramTitle);
    ramLay->addWidget(m_telRamVal);
    ramLay->addWidget(m_telRamBar);
    tilesRow->addWidget(ramCard, 1);
    lay->addLayout(tilesRow);

    // Row 2: 1-Tap FPS Cap Strip
    auto *fpsCard = new QFrame(w);
    fpsCard->setObjectName(QStringLiteral("CardFrame"));
    auto *fpsRow = new QHBoxLayout(fpsCard);
    fpsRow->setContentsMargins(10, 6, 10, 6);
    fpsRow->setSpacing(8);
    auto *fpsLbl = new QLabel(QStringLiteral("1-TAP FPS CAP"), fpsCard);
    fpsLbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px; font-weight: 800;"));
    fpsRow->addWidget(fpsLbl);

    const QVector<FpsCap> caps = {FpsCap::Fps30, FpsCap::Fps40, FpsCap::Fps60, FpsCap::FpsOff};
    for (FpsCap cap : caps) {
        auto *btn = new QPushButton(fpsCapLabel(cap), fpsCard);
        btn->setCheckable(true);
        btn->setMinimumHeight(36);
        btn->setMaximumHeight(38);
        btn->setProperty("fpsCapVal", fpsCapValue(cap));
        connect(btn, &QPushButton::clicked, this, [this, cap]() {
            applyDynamicFpsCap(cap);
            if (m_lib && m_lib->config().hapticsEnabled)
                duoshared::DuoHaptics::instance().playTick();
        });
        m_quickFpsBtns.append(btn);
        fpsRow->addWidget(btn, 1);
    }
    lay->addWidget(fpsCard);

    // Row 3: Top Brightness + Volume TouchSliders
    auto *sliderCard = new QFrame(w);
    sliderCard->setObjectName(QStringLiteral("CardFrame"));
    auto *sLay = new QVBoxLayout(sliderCard);
    sLay->setContentsMargins(12, 8, 12, 8);
    sLay->setSpacing(6);

    auto *brRow = new QHBoxLayout();
    auto *brLbl = new QLabel(QStringLiteral("☀ Top Bright"), sliderCard);
    brLbl->setFixedWidth(96);
    brLbl->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 12px; font-weight: 700;"));
    m_brightSlider = new duoshared::TouchSlider(Qt::Horizontal, sliderCard);
    m_brightSlider->setRange(5, 100);
    m_brightSlider->setValue(75);
    m_brightValLabel = new QLabel(QStringLiteral("75%"), sliderCard);
    m_brightValLabel->setFixedWidth(44);
    m_brightValLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_brightSlider, &QSlider::valueChanged, this, [this](int v) {
        m_brightValLabel->setText(QStringLiteral("%1%").arg(v));
        writeTopScreenBrightness(v);
    });
    brRow->addWidget(brLbl);
    brRow->addWidget(m_brightSlider, 1);
    brRow->addWidget(m_brightValLabel);
    sLay->addLayout(brRow);

    auto *volRow = new QHBoxLayout();
    auto *volLbl = new QLabel(QStringLiteral("🔊 Volume"), sliderCard);
    volLbl->setFixedWidth(96);
    volLbl->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 12px; font-weight: 700;"));
    m_volSlider = new duoshared::TouchSlider(Qt::Horizontal, sliderCard);
    m_volSlider->setRange(0, 100);
    m_volSlider->setValue(70);
    m_volValLabel = new QLabel(QStringLiteral("70%"), sliderCard);
    m_volValLabel->setFixedWidth(44);
    m_volValLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_volSlider, &QSlider::valueChanged, this, [this](int v) {
        m_volValLabel->setText(QStringLiteral("%1%").arg(v));
        writeSystemVolume(v);
    });
    volRow->addWidget(volLbl);
    volRow->addWidget(m_volSlider, 1);
    volRow->addWidget(m_volValLabel);
    sLay->addLayout(volRow);
    lay->addWidget(sliderCard);

    // Row 4: Active Game Status Banner
    m_activeGameBanner = new QLabel(QStringLiteral("No active game — launch from Library to monitor live session."), w);
    m_activeGameBanner->setStyleSheet(QStringLiteral(
        "color: #94A3B8; background: #0A101B; border: 1px solid #1E293B; border-radius: 9px;"
        "padding: 6px 12px; font-size: 12px; font-weight: 600;"));
    lay->addWidget(m_activeGameBanner);

    lay->addStretch(1);

    // Row 5: Bottom Action Strip (Dark Trackpad, Trackpad Jump, Force-Exit Game)
    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(8);

    m_darkTrackpadBtn = new QPushButton(QStringLiteral("🌙 Dark Trackpad"), w);
    m_darkTrackpadBtn->setMinimumHeight(44);
    m_darkTrackpadBtn->setMaximumHeight(46);
    connect(m_darkTrackpadBtn, &QPushButton::clicked, this, &SteamDeckWindow::activateDarkTrackpad);

    m_jumpTrackpadBtn = new QPushButton(QStringLiteral("🖱 Trackpad && Macros"), w);
    m_jumpTrackpadBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_jumpTrackpadBtn->setMinimumHeight(44);
    m_jumpTrackpadBtn->setMaximumHeight(46);
    connect(m_jumpTrackpadBtn, &QPushButton::clicked, this, [this]() {
        setActiveTab(TabInGameTrackpad);
    });

    m_forceExitBtn = new QPushButton(QStringLiteral("■ Force-Exit Game"), w);
    m_forceExitBtn->setObjectName(QStringLiteral("DangerButton"));
    m_forceExitBtn->setMinimumHeight(44);
    m_forceExitBtn->setMaximumHeight(46);
    connect(m_forceExitBtn, &QPushButton::clicked, this, &SteamDeckWindow::forceExitGame);

    actRow->addWidget(m_darkTrackpadBtn, 1);
    actRow->addWidget(m_jumpTrackpadBtn, 1);
    actRow->addWidget(m_forceExitBtn, 1);
    lay->addLayout(actRow);
    return w;
}

QWidget *SteamDeckWindow::createInGameTrackpadPane() {
    auto *w = new QWidget(this);
    auto *split = new QHBoxLayout(w);
    split->setContentsMargins(0, 0, 0, 0);
    split->setSpacing(10);

    // Left: Capacitive PC Mouse Trackpad + L-Click / R-Click buttons
    auto *leftCol = new QVBoxLayout();
    leftCol->setSpacing(6);

    m_trackpadWidget = new PcTrackpadWidget(m_inputBridge, w);
    connect(m_trackpadWidget, &PcTrackpadWidget::userActivity, this, &SteamDeckWindow::resetInGameIdleTimer);
    leftCol->addWidget(m_trackpadWidget, 1);

    auto *clickRow = new QHBoxLayout();
    clickRow->setSpacing(8);
    m_lClickBtn = new QPushButton(QStringLiteral("L-Click"), w);
    m_lClickBtn->setMinimumHeight(42);
    m_lClickBtn->setMaximumHeight(44);
    connect(m_lClickBtn, &QPushButton::pressed, this, [this]() {
        resetInGameIdleTimer();
        if (m_inputBridge)
            m_inputBridge->setMouseButton(PcInputBridge::MouseButton::Left, true);
        if (m_lib && m_lib->config().hapticsEnabled)
            duoshared::DuoHaptics::instance().playTick();
    });
    connect(m_lClickBtn, &QPushButton::released, this, [this]() {
        if (m_inputBridge)
            m_inputBridge->setMouseButton(PcInputBridge::MouseButton::Left, false);
    });

    m_rClickBtn = new QPushButton(QStringLiteral("R-Click"), w);
    m_rClickBtn->setMinimumHeight(42);
    m_rClickBtn->setMaximumHeight(44);
    connect(m_rClickBtn, &QPushButton::pressed, this, [this]() {
        resetInGameIdleTimer();
        if (m_inputBridge)
            m_inputBridge->setMouseButton(PcInputBridge::MouseButton::Right, true);
        if (m_lib && m_lib->config().hapticsEnabled)
            duoshared::DuoHaptics::instance().playTick();
    });
    connect(m_rClickBtn, &QPushButton::released, this, [this]() {
        if (m_inputBridge)
            m_inputBridge->setMouseButton(PcInputBridge::MouseButton::Right, false);
    });

    clickRow->addWidget(m_lClickBtn, 1);
    clickRow->addWidget(m_rClickBtn, 1);
    leftCol->addLayout(clickRow);

    m_uinputStatusLabel = new QLabel(m_inputBridge ? m_inputBridge->backendStatusText() : QString(), w);
    m_uinputStatusLabel->setStyleSheet(QStringLiteral("color: #64748B; font-size: 11px; font-weight: 600;"));
    leftCol->addWidget(m_uinputStatusLabel);

    // Right: 3x3 PC Hotkey Macro Pad
    auto *rightCard = new QFrame(w);
    rightCard->setObjectName(QStringLiteral("CardFrame"));
    auto *rightCol = new QVBoxLayout(rightCard);
    rightCol->setContentsMargins(10, 8, 10, 8);
    rightCol->setSpacing(6);

    auto *mhRow = new QHBoxLayout();
    auto *mTitle = new QLabel(QStringLiteral("HOTKEY MACRO PAD"), rightCard);
    mTitle->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px; font-weight: 800;"));
    m_trackpadDarkBtn = new QPushButton(QStringLiteral("🌙 Dark"), rightCard);
    m_trackpadDarkBtn->setMinimumHeight(30);
    m_trackpadDarkBtn->setMaximumHeight(32);
    m_trackpadDarkBtn->setStyleSheet(QStringLiteral("padding: 2px 10px; font-size: 11px; font-weight: 700;"));
    connect(m_trackpadDarkBtn, &QPushButton::clicked, this, &SteamDeckWindow::activateDarkTrackpad);
    mhRow->addWidget(mTitle);
    mhRow->addStretch(1);
    mhRow->addWidget(m_trackpadDarkBtn);
    rightCol->addLayout(mhRow);

    struct MacroSpec {
        const char *label;
        const char *code;
        bool isOsk;
    };
    static const MacroSpec kMacros[9] = {
        {"Esc", "esc", false},
        {"Tab", "tab", false},
        {"Enter", "enter", false},
        {"F5 Save", "f5", false},
        {"F9 Load", "f9", false},
        {"Space", "space", false},
        {"Shift+Tab", "shift+tab", false},
        {"Alt+F4", "alt+f4", false},
        {"⌨ OSK", "osk", true},
    };

    auto *mGrid = new QGridLayout();
    mGrid->setSpacing(6);
    for (int i = 0; i < 9; ++i) {
        auto *btn = new QPushButton(QString::fromUtf8(kMacros[i].label), rightCard);
        btn->setMinimumHeight(62);
        btn->setMaximumHeight(78);
        if (QString::fromLatin1(kMacros[i].code) == QLatin1String("alt+f4"))
            btn->setObjectName(QStringLiteral("DangerButton"));
        const QString code = QString::fromLatin1(kMacros[i].code);
        const bool isOsk = kMacros[i].isOsk;
        connect(btn, &QPushButton::clicked, this, [this, code, isOsk]() {
            resetInGameIdleTimer();
            if (m_lib && m_lib->config().hapticsEnabled)
                duoshared::DuoHaptics::instance().playTick();
            if (isOsk) {
                duoshared::DuoOskWatcher::toggleOsk();
                m_macroFeedbackLabel->setText(QStringLiteral("Toggled On-Screen Keyboard"));
            } else if (m_inputBridge) {
                m_inputBridge->sendMacro(code);
                m_macroFeedbackLabel->setText(QStringLiteral("Sent macro: %1").arg(code.toUpper()));
            }
        });
        m_macroButtons.append(btn);
        mGrid->addWidget(btn, i / 3, i % 3);
    }
    rightCol->addLayout(mGrid, 1);

    m_macroFeedbackLabel = new QLabel(QStringLiteral("Tap any macro to send directly to DSI-1 game."), rightCard);
    m_macroFeedbackLabel->setStyleSheet(QStringLiteral("color: #66C0F4; font-size: 11px; font-weight: 600;"));
    rightCol->addWidget(m_macroFeedbackLabel);

    split->addLayout(leftCol, 11);
    split->addWidget(rightCard, 9);
    return w;
}

void SteamDeckWindow::applyThemeAll() {
    const duoshared::ThemeMode mode = duoshared::parseThemeMode(
        m_lib ? m_lib->config().themeMode : QStringLiteral("amoled"));
    setStyleSheet(duoshared::duoAppStyleSheet(mode, QString::fromLatin1(kAccentHex),
                                              QString::fromLatin1(kPrimaryBgHex),
                                              QString::fromLatin1(kPrimaryHoverHex)));
    if (m_header)
        m_header->setThemeMode(mode);
    if (m_stage)
        m_stage->applyTheme(mode);
    const bool haptics = m_lib ? m_lib->config().hapticsEnabled : true;
    if (m_darkTrackpad)
        m_darkTrackpad->setHapticsEnabled(haptics);
    if (m_trackpadWidget)
        m_trackpadWidget->setHapticsEnabled(haptics);
}

void SteamDeckWindow::updateHeaderMode() {
    if (!m_header)
        return;
    const bool running = isGameRunning();
    m_header->setTabVisible(TabLibrary, true);
    m_header->setTabVisible(TabTuning, !running);
    m_header->setTabVisible(TabDownloads, !running);
    m_header->setTabVisible(TabAccount, !running);
    m_header->setTabVisible(TabInGameTelemetry, running);
    m_header->setTabVisible(TabInGameTrackpad, running);
}

void SteamDeckWindow::setActiveTab(DeckTab tab) {
    if (!m_tabStack || !m_header)
        return;
    m_tabStack->setCurrentIndex(static_cast<int>(tab));
    m_header->setActiveTab(static_cast<int>(tab));
    if (tab == TabTuning)
        refreshTuningFields();
    else if (tab == TabDownloads)
        refreshDownloadsList();
    else if (tab == TabAccount)
        refreshAccountUi();
    else if (tab == TabInGameTelemetry)
        updateLiveTelemetry();
}

void SteamDeckWindow::refreshLibraryList() {
    if (!m_lib || !m_gameList)
        return;
    m_visibleGames = m_lib->filterGames(m_activeFilter, m_searchEdit ? m_searchEdit->text() : QString());

    const QSignalBlocker blocker(m_gameList);
    m_gameList->clear();

    int restoreRow = 0;
    for (int i = 0; i < m_visibleGames.size(); ++i) {
        const SteamGameEntry &g = m_visibleGames[i];
        const QString statusTag = g.installed ? QStringLiteral("INSTALLED") : QStringLiteral("CLOUD");
        const QString favStar = g.favorite ? QStringLiteral("★ ") : QString();
        const QString label = QStringLiteral("%1%2\n%3 · %4 · %5")
                                  .arg(favStar, g.title, statusTag,
                                       compatTierLabel(g.compatTier),
                                       formatPlaytime(g.playtimeMinutes));
        auto *item = new QListWidgetItem(label, m_gameList);
        item->setData(Qt::UserRole, g.id);
        item->setSizeHint(QSize(0, 68));

        const QPixmap cached = m_lib->cachedArtwork(g.id, false);
        if (!cached.isNull()) {
            item->setIcon(QIcon(duoshared::roundedCoverPixmap(cached, QSize(38, 56), 6)));
        } else {
            item->setIcon(duoshared::placeholderCoverIcon(QSize(38, 56), 6));
            m_lib->requestArtwork(g, false, QSize(120, 180));
        }

        if (g.id == m_selectedGameId)
            restoreRow = i;
    }

    int installedCount = 0;
    const auto all = m_lib->allGames();
    for (const auto &g : all) {
        if (g.installed)
            ++installedCount;
    }
    m_libraryStatusLabel->setText(QStringLiteral("%1 shown · %2 installed").arg(m_visibleGames.size()).arg(installedCount));

    if (!m_visibleGames.isEmpty()) {
        m_gameList->setCurrentRow(restoreRow);
        m_selectedGameId = m_visibleGames[restoreRow].id;
    } else {
        m_selectedGameId.clear();
    }
    onSelectedGameChanged();
}

void SteamDeckWindow::onSelectedGameChanged() {
    if (!m_lib)
        return;
    const int row = m_gameList ? m_gameList->currentRow() : -1;
    const SteamGameEntry *g = nullptr;
    if (row >= 0 && row < m_visibleGames.size()) {
        m_selectedGameId = m_visibleGames[row].id;
        g = m_lib->findById(m_selectedGameId);
    }

    if (m_primaryActionBtn) {
        if (!g) {
            m_primaryActionBtn->setText(QStringLiteral("▶ Play"));
            m_primaryActionBtn->setEnabled(false);
        } else if (g->installed) {
            m_primaryActionBtn->setText(QStringLiteral("▶ Play"));
            m_primaryActionBtn->setEnabled(true);
        } else {
            m_primaryActionBtn->setText(QStringLiteral("⬇ Install Depot"));
            m_primaryActionBtn->setEnabled(g->appId > 0);
        }
    }
    if (m_favBtn)
        m_favBtn->setText((g && g->favorite) ? QStringLiteral("★ Unfav") : QStringLiteral("☆ Fav"));

    QString dlSummary;
    if (m_authDepot) {
        for (const auto &job : m_authDepot->queue()) {
            if (job.status == QLatin1String("downloading")) {
                dlSummary = QStringLiteral("Downloading %1: %2% (%3 MB/s)")
                                .arg(job.title)
                                .arg(job.progressPct, 0, 'f', 1)
                                .arg(job.speedMBps, 0, 'f', 1);
                break;
            }
        }
    }

    int installedCount = 0;
    const auto all = m_lib->allGames();
    for (const auto &item : all) {
        if (item.installed)
            ++installedCount;
    }

    if (m_stage && !isGameRunning())
        m_stage->showBrowseShowcase(g, static_cast<int>(all.size()), installedCount, m_lib->account(), dlSummary);
}

void SteamDeckWindow::refreshTuningFields() {
    if (!m_lib)
        return;
    const SteamGameEntry *g = m_selectedGameId.isEmpty() ? nullptr : m_lib->findById(m_selectedGameId);
    const GameLaunchConfig cfg = g ? g->launchCfg : m_lib->config().globalDefaultLaunch;

    m_tuningHeaderLabel->setText(g ? QStringLiteral("Per-Game Tuning: %1").arg(g->title)
                                   : QStringLiteral("Global Default SM6125 Launch Profile"));
    m_cpuCombo->setCurrentIndex(static_cast<int>(cfg.cpuBackend));
    m_gpuCombo->setCurrentIndex(static_cast<int>(cfg.graphicsBackend));
    m_resCombo->setCurrentIndex(static_cast<int>(cfg.resolution));
    m_fpsCombo->setCurrentIndex(static_cast<int>(cfg.fpsCap));
    m_steamModeCombo->setCurrentIndex(static_cast<int>(cfg.steamMode));
    m_launchArgsEdit->setText(cfg.customLaunchArgs);
    m_a73PinCheck->setChecked(cfg.pinA73BigCores);
    m_shaderCacheCheck->setChecked(cfg.shaderDynarecCache);
    m_prefixInfoLabel->setText(QStringLiteral("Prefix: %1").arg(cfg.prefixDir.isEmpty() ? m_lib->config().prefixesRoot : cfg.prefixDir));
}

void SteamDeckWindow::saveCurrentTuningFromUi(bool launchAfter) {
    if (!m_lib)
        return;
    GameLaunchConfig cfg;
    cfg.cpuBackend = static_cast<CpuBackend>(std::max(0, m_cpuCombo->currentIndex()));
    cfg.graphicsBackend = static_cast<GraphicsBackend>(std::max(0, m_gpuCombo->currentIndex()));
    cfg.resolution = static_cast<ResolutionPreset>(std::max(0, m_resCombo->currentIndex()));
    cfg.fpsCap = static_cast<FpsCap>(std::max(0, m_fpsCombo->currentIndex()));
    cfg.steamMode = static_cast<SteamMode>(std::max(0, m_steamModeCombo->currentIndex()));
    cfg.customLaunchArgs = m_launchArgsEdit->text().trimmed();
    cfg.pinA73BigCores = m_a73PinCheck->isChecked();
    cfg.shaderDynarecCache = m_shaderCacheCheck->isChecked();

    if (!m_selectedGameId.isEmpty()) {
        if (const SteamGameEntry *existing = m_lib->findById(m_selectedGameId))
            cfg.prefixDir = existing->launchCfg.prefixDir;
        m_lib->updateLaunchConfig(m_selectedGameId, cfg);
        onSelectedGameChanged();
        if (m_stage)
            m_stage->showToast(QStringLiteral("Saved profile: %1").arg(cfg.summaryString()), 2000);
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
            m_stage->showToast(QStringLiteral("Saved global SM6125 default profile"), 2000);
    }
}

void SteamDeckWindow::refreshDownloadsList() {
    if (!m_authDepot || !m_downloadList)
        return;
    const bool ka = m_authDepot->keepAwakeActive();
    m_keepAwakePill->setText(ka ? QStringLiteral("🔒 Lid-Closed Wi-Fi KeepAwake: ACTIVE")
                                : QStringLiteral("Lid-Closed Wi-Fi KeepAwake: Standby"));
    m_keepAwakePill->setStyleSheet(ka ? QStringLiteral("color: #86EFAC; background: rgba(34,197,94,0.18); border: 1px solid #22C55E; border-radius: 9px; padding: 5px 10px; font-size: 12px; font-weight: 800;")
                                      : QStringLiteral("color: #94A3B8; background: #0B111C; border: 1px solid #263248; border-radius: 9px; padding: 5px 10px; font-size: 12px; font-weight: 700;"));

    const QString bin = m_authDepot->resolveDepotDownloaderBinary();
    m_downloaderBinPill->setText(bin.isEmpty() ? QStringLiteral("Downloader: Not Installed")
                                               : QStringLiteral("Engine: %1").arg(QFileInfo(bin).fileName()));

    const QString prevId = m_downloadList->currentItem() ? m_downloadList->currentItem()->data(Qt::UserRole).toString() : QString();
    m_downloadList->clear();

    const auto q = m_authDepot->queue();
    bool hasActive = false;
    int restoreRow = 0;
    for (int i = 0; i < q.size(); ++i) {
        const auto &job = q[i];
        QString line = QStringLiteral("[%1] %2  (AppID %3) — %4%")
                           .arg(job.status.toUpper(), job.title)
                           .arg(job.appId)
                           .arg(job.progressPct, 0, 'f', 1);
        if (job.speedMBps > 0.05)
            line += QStringLiteral(" · %1 MB/s").arg(job.speedMBps, 0, 'f', 1);
        if (!job.errorMsg.isEmpty())
            line += QStringLiteral(" · %1").arg(job.errorMsg);

        auto *it = new QListWidgetItem(line, m_downloadList);
        it->setData(Qt::UserRole, job.jobId);
        if (job.jobId == prevId)
            restoreRow = i;
        if (job.status == QLatin1String("downloading")) {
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
        m_activeDlProgress->setFormat(q.isEmpty() ? QStringLiteral("Download queue empty")
                                                  : QStringLiteral("Idle (%1 job(s) in list)").arg(q.size()));
    }
}

void SteamDeckWindow::refreshAccountUi() {
    if (!m_lib)
        return;
    const SteamAccountState acc = m_lib->account();
    const DuoSteamConfig cfg = m_lib->config();

    m_authStatePill->setText(acc.authenticated
                                 ? QStringLiteral("✓ Signed in: %1 (%2)")
                                       .arg(acc.personaName.isEmpty() ? acc.username : acc.personaName,
                                            acc.authMethod.isEmpty() ? QStringLiteral("steam") : acc.authMethod)
                                 : QStringLiteral("Steam Account: Not Signed In"));
    if (!m_userEdit->hasFocus() && !acc.username.isEmpty())
        m_userEdit->setText(acc.username);
    if (!m_steamIdEdit->hasFocus() && !acc.steamId64.isEmpty())
        m_steamIdEdit->setText(acc.steamId64);
    if (!m_apiKeyEdit->hasFocus() && !acc.webApiKey.isEmpty())
        m_apiKeyEdit->setText(acc.webApiKey);

    const QSignalBlocker b1(m_autoSleepCheck);
    const QSignalBlocker b2(m_hapticsCheck);
    const QSignalBlocker b3(m_gamemodeCheck);
    m_autoSleepCheck->setChecked(cfg.autoSleepDarkTrackpad);
    m_hapticsCheck->setChecked(cfg.hapticsEnabled);
    m_gamemodeCheck->setChecked(cfg.useGamemode);
}

QStringList SteamDeckWindow::buildRunnerArguments(const SteamGameEntry &game,
                                                  const DuoSteamConfig &cfg,
                                                  const QString &telemetryFilePath) {
    QStringList args;
    const QString sMode = game.isLocalExe ? QStringLiteral("none") : steamModeKey(game.launchCfg.steamMode);
    args << QStringLiteral("--exe") << game.exePath
         << QStringLiteral("--cpu") << cpuBackendKey(game.launchCfg.cpuBackend)
         << QStringLiteral("--gpu") << graphicsBackendKey(game.launchCfg.graphicsBackend)
         << QStringLiteral("--res") << resolutionKey(game.launchCfg.resolution)
         << QStringLiteral("--fps") << QString::number(fpsCapValue(game.launchCfg.fpsCap))
         << QStringLiteral("--steam-mode") << sMode
         << QStringLiteral("--a73-pin") << (game.launchCfg.pinA73BigCores ? QStringLiteral("1") : QStringLiteral("0"))
         << QStringLiteral("--cache") << (game.launchCfg.shaderDynarecCache ? QStringLiteral("1") : QStringLiteral("0"))
         << QStringLiteral("--prefix") << (game.launchCfg.prefixDir.isEmpty() ? cfg.prefixesRoot : game.launchCfg.prefixDir)
         << QStringLiteral("--state-file") << telemetryFilePath;

    if (game.appId > 0)
        args << QStringLiteral("--appid") << QString::number(game.appId);
    if (!game.installDir.isEmpty())
        args << QStringLiteral("--workdir") << game.installDir;

    if (!game.launchCfg.customLaunchArgs.trimmed().isEmpty()) {
        args << QStringLiteral("--");
        args << game.launchCfg.customLaunchArgs.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    }
    return args;
}

void SteamDeckWindow::launchGame(const SteamGameEntry &game) {
    if (isGameRunning())
        forceExitGame();

    if (!m_lib)
        return;
    const DuoSteamConfig cfg = m_lib->config();
    const QString runner = cfg.runnerScriptPath;
    if (!QFileInfo::exists(runner)) {
        if (m_stage)
            m_stage->showToast(QStringLiteral("Runner script missing: %1").arg(runner), 3000);
        return;
    }

    QFile::remove(m_liveTelemetryFile);
    m_runningGame = game;
    m_sessionTimer.restart();

    if (cfg.useGamemode)
        toggleGamemodeHelper(true);
    if (m_inhibitor)
        m_inhibitor->setInhibited(true, QStringLiteral("Playing %1").arg(game.title));

    auto *proc = new QProcess(this);
    m_gameProc = proc;
    proc->setProcessChannelMode(QProcess::MergedChannels);

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("DUOSTEAM_APPID"), QString::number(game.appId));
    env.insert(QStringLiteral("DUOSTEAM_TELEMETRY_FILE"), m_liveTelemetryFile);
    proc->setProcessEnvironment(env);

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [this, proc](int exitCode, QProcess::ExitStatus) {
                proc->deleteLater();
                if (m_gameProc == proc)
                    m_gameProc = nullptr;
                const qint64 secs = m_sessionTimer.isValid() ? (m_sessionTimer.elapsed() / 1000LL) : 0;
                if (m_lib && !m_runningGame.id.isEmpty() && secs >= 5)
                    m_lib->recordPlaySession(m_runningGame.id, secs);
                if (m_lib && m_lib->config().useGamemode)
                    toggleGamemodeHelper(false);
                if (m_inhibitor)
                    m_inhibitor->setInhibited(false);
                if (m_idleDarkTimer)
                    m_idleDarkTimer->stop();
                if (m_darkTrackpad && m_darkTrackpad->isActive())
                    m_darkTrackpad->deactivate(true);

                updateHeaderMode();
                setActiveTab(TabLibrary);
                onSelectedGameChanged();
                if (m_stage)
                    m_stage->showToast(QStringLiteral("Exited %1 (code %2)").arg(m_runningGame.title).arg(exitCode), 2200);
                Q_EMIT gameLaunchStateChanged(false, m_runningGame.id);
            });

    const QStringList args = buildRunnerArguments(game, cfg, m_liveTelemetryFile);
    proc->start(runner, args);
    if (!proc->waitForStarted(3000)) {
        proc->deleteLater();
        m_gameProc = nullptr;
        if (m_stage)
            m_stage->showToast(QStringLiteral("Failed to launch %1").arg(runner), 3000);
        return;
    }

    // Highlight active FPS cap pill
    applyDynamicFpsCap(game.launchCfg.fpsCap);
    updateHeaderMode();
    setActiveTab(TabInGameTelemetry);
    updateLiveTelemetry();
    resetInGameIdleTimer();
    Q_EMIT gameLaunchStateChanged(true, game.id);
}

void SteamDeckWindow::forceExitGame() {
    if (!m_gameProc)
        return;
    QProcess *proc = m_gameProc;
    m_gameProc = nullptr;
    proc->terminate();
    if (!proc->waitForFinished(1800)) {
        proc->kill();
        proc->waitForFinished(800);
    }
    if (m_lib && m_lib->config().useGamemode)
        toggleGamemodeHelper(false);
    if (m_inhibitor)
        m_inhibitor->setInhibited(false);
    if (m_idleDarkTimer)
        m_idleDarkTimer->stop();
    if (m_darkTrackpad && m_darkTrackpad->isActive())
        m_darkTrackpad->deactivate(true);
    updateHeaderMode();
    setActiveTab(TabLibrary);
    onSelectedGameChanged();
    Q_EMIT gameLaunchStateChanged(false, m_runningGame.id);
}

bool SteamDeckWindow::isGameRunning() const {
    return m_gameProc && m_gameProc->state() != QProcess::NotRunning;
}

void SteamDeckWindow::applyDynamicFpsCap(FpsCap cap) {
    const int val = fpsCapValue(cap);
    for (QPushButton *b : m_quickFpsBtns)
        b->setChecked(b->property("fpsCapVal").toInt() == val);

    // Write live FPS cap control file read by duosteam-run / DXVK / MangoHud wrapper
    const QString capPath = qEnvironmentVariable("XDG_RUNTIME_DIR", QStringLiteral("/tmp")) +
                            QStringLiteral("/duosteam-fps-cap");
    QSaveFile sf(capPath);
    if (sf.open(QIODevice::WriteOnly)) {
        sf.write(QByteArray::number(val));
        sf.commit();
    }

    if (isGameRunning() && m_lib && !m_runningGame.id.isEmpty()) {
        m_runningGame.launchCfg.fpsCap = cap;
        m_lib->updateLaunchConfig(m_runningGame.id, m_runningGame.launchCfg);
    }
}

RuntimeTelemetry SteamDeckWindow::sampleSystemTelemetry() const {
    RuntimeTelemetry t;
    // SM6125: cpu0-3 = Cortex-A53 little, cpu4-7 = Cortex-A73 big
    t.cpuA53Mhz = readSysIntFile(QStringLiteral("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq")) / 1000;
    t.cpuA73Mhz = readSysIntFile(QStringLiteral("/sys/devices/system/cpu/cpu4/cpufreq/scaling_cur_freq")) / 1000;
    t.cpuTempC = readCpuTempC();
    t.gpuMhz = readGpuMhz();
    t.gpuTempC = readGpuTempC();
    readMemAndZramMb(t.ramUsedMb, t.ramTotalMb, t.zramUsedMb, t.zramTotalMb);
    t.zramRatio = readZramCompressionRatio();

    // Optional live FPS JSON or MangoHud CSV log referenced by duosteam-run --state-file
    QFile tf(m_liveTelemetryFile);
    if (tf.open(QIODevice::ReadOnly)) {
        const QJsonDocument doc = QJsonDocument::fromJson(tf.readAll());
        if (doc.isObject()) {
            const QJsonObject o = doc.object();
            const double fps = o.value(QStringLiteral("fps")).toDouble(0.0);
            if (fps > 0.1) {
                t.fps = fps;
                t.frameTimeMs = o.value(QStringLiteral("frametime_ms")).toDouble(1000.0 / fps);
                t.liveGameFpsAvailable = true;
            } else {
                const QString mhLog = o.value(QStringLiteral("mangohudLog")).toString();
                if (!mhLog.isEmpty() && QFileInfo::exists(mhLog)) {
                    QFile mf(mhLog);
                    if (mf.open(QIODevice::ReadOnly)) {
                        const QList<QByteArray> lines = mf.readAll().split('\n');
                        for (int i = lines.size() - 1; i >= 0; --i) {
                            const QByteArray ln = lines[i].trimmed();
                            if (ln.isEmpty() || ln.startsWith("fps") || ln.startsWith("os,"))
                                continue;
                            const QList<QByteArray> cols = ln.split(',');
                            if (!cols.isEmpty()) {
                                bool okFps = false;
                                const double mFps = cols[0].toDouble(&okFps);
                                if (okFps && mFps > 0.1) {
                                    t.fps = mFps;
                                    t.frameTimeMs = (cols.size() > 1 && cols[1].toDouble() > 0.0)
                                                        ? cols[1].toDouble()
                                                        : (1000.0 / mFps);
                                    t.liveGameFpsAvailable = true;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    return t;
}

void SteamDeckWindow::updateLiveTelemetry() {
    const RuntimeTelemetry t = sampleSystemTelemetry();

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

    m_telCpuVal->setText(t.cpuTempC > 0 ? QStringLiteral("%1°C").arg(t.cpuTempC) : QStringLiteral("SM6125"));
    m_telCpuSub->setText(QStringLiteral("A73 %1 · A53 %2 MHz").arg(t.cpuA73Mhz).arg(t.cpuA53Mhz));

    m_telGpuVal->setText(t.gpuMhz > 0
                             ? (t.gpuTempC > 0 ? QStringLiteral("%1 MHz · %2°C").arg(t.gpuMhz).arg(t.gpuTempC)
                                               : QStringLiteral("%1 MHz").arg(t.gpuMhz))
                             : QStringLiteral("Adreno 610"));
    m_telGpuSub->setText(isGameRunning() ? graphicsBackendKey(m_runningGame.launchCfg.graphicsBackend)
                                         : QStringLiteral("Turnip / GL 4.6"));

    const double ramUsedGb = static_cast<double>(t.ramUsedMb) / 1024.0;
    const double ramTotGb = std::max(0.1, static_cast<double>(t.ramTotalMb) / 1024.0);
    const double zramGb = static_cast<double>(t.zramUsedMb) / 1024.0;
    m_telRamVal->setText(QStringLiteral("%1/%2G · Z:%3G")
                             .arg(ramUsedGb, 0, 'f', 1)
                             .arg(ramTotGb, 0, 'f', 1)
                             .arg(zramGb, 0, 'f', 1));
    const int pct = std::clamp(static_cast<int>((100.0 * ramUsedGb) / ramTotGb), 0, 100);
    m_telRamBar->setValue(pct);

    if (isGameRunning()) {
        const qint64 secs = m_sessionTimer.elapsed() / 1000LL;
        m_activeGameBanner->setText(QStringLiteral("▶ %1  ·  %2  ·  %3")
                                        .arg(m_runningGame.title,
                                             m_runningGame.launchCfg.summaryString(),
                                             duoshared::formatDuration(static_cast<double>(secs))));
        if (m_stage)
            m_stage->showRunningOverlay(m_runningGame, t, secs);
    } else {
        m_activeGameBanner->setText(QStringLiteral("No active game — launch a title from Library."));
    }
}

void SteamDeckWindow::readTopScreenBrightness() {
    const QString bPath = topBacklightPath();
    if (bPath.isEmpty())
        return;
    const QString maxPath = QFileInfo(bPath).absolutePath() + QStringLiteral("/max_brightness");
    const int cur = readSysIntFile(bPath);
    const int maxV = std::max(1, readSysIntFile(maxPath));
    const int pct = std::clamp((cur * 100) / maxV, 5, 100);
    const QSignalBlocker blocker(m_brightSlider);
    m_brightSlider->setValue(pct);
    m_brightValLabel->setText(QStringLiteral("%1%").arg(pct));
}

void SteamDeckWindow::writeTopScreenBrightness(int percent) {
    const QString bPath = topBacklightPath();
    if (bPath.isEmpty())
        return;
    const QString maxPath = QFileInfo(bPath).absolutePath() + QStringLiteral("/max_brightness");
    const int maxV = std::max(1, readSysIntFile(maxPath));
    const int target = std::clamp((percent * maxV) / 100, 1, maxV);
    QFile f(bPath);
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QByteArray::number(target));
        return;
    }
    const QString helper = QStringLiteral("/usr/local/bin/duo-top-backlight");
    if (QFileInfo::exists(helper))
        QProcess::startDetached(QStringLiteral("sudo"), {QStringLiteral("-n"), helper, QStringLiteral("set"), QString::number(target)});
}

void SteamDeckWindow::readSystemVolume() {
    if (QStandardPaths::findExecutable(QStringLiteral("wpctl")).isEmpty())
        return;
    QProcess p;
    p.start(QStringLiteral("wpctl"), {QStringLiteral("get-volume"), QStringLiteral("@DEFAULT_AUDIO_SINK@")});
    if (p.waitForFinished(400) && p.exitCode() == 0) {
        const QString out = QString::fromUtf8(p.readAllStandardOutput());
        const QStringList parts = out.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (parts.size() >= 2) {
            const int pct = std::clamp(static_cast<int>(std::round(parts[1].toDouble() * 100.0)), 0, 100);
            const QSignalBlocker blocker(m_volSlider);
            m_volSlider->setValue(pct);
            m_volValLabel->setText(QStringLiteral("%1%").arg(pct));
        }
    }
}

void SteamDeckWindow::writeSystemVolume(int percent) {
    if (QStandardPaths::findExecutable(QStringLiteral("wpctl")).isEmpty())
        return;
    const QString level = QString::number(std::clamp(percent, 0, 100) / 100.0, 'f', 2);
    QProcess::startDetached(QStringLiteral("wpctl"), {QStringLiteral("set-volume"), QStringLiteral("@DEFAULT_AUDIO_SINK@"), level});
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
    if (!m_darkTrackpad)
        return;
    m_darkTrackpad->activate();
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

void SteamDeckWindow::toggleGamemodeHelper(bool on) {
    const QString helper = QStringLiteral("/usr/local/sbin/duo-gamemode-ctl");
    if (!QFileInfo::exists(helper))
        return;
    QProcess::startDetached(QStringLiteral("sudo"),
                            {QStringLiteral("-n"), helper, on ? QStringLiteral("on") : QStringLiteral("off")});
}

void SteamDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    m_dualScreen = assignment.dualScreen;
    if (!m_dualScreen && m_stage && m_stage->isOskDocked())
        onOskVisibilityChanged(false);
}

void SteamDeckWindow::closeEvent(QCloseEvent *event) {
    if (m_darkTrackpad && m_darkTrackpad->isActive())
        m_darkTrackpad->deactivate(true);
    forceExitGame();
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void SteamDeckWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
}

bool SteamDeckWindow::eventFilter(QObject *watched, QEvent *event) {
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
