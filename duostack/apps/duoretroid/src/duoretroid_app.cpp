#include "duoretroid_app.h"
#include "duo_gamepad.h"
#include "duo_haptics.h"
#include "duo_icon.h"
#include "duo_osk.h"
#include "duo_power.h"
#include "duo_stage_gestures.h"
#include "duo_ui.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDBusInterface>
#include <QDBusReply>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHostAddress>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QResizeEvent>
#include <QSaveFile>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QUdpSocket>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace duoretroid {

namespace {

QString formatPlayTime(qint64 secs) {
    if (secs < 60)
        return QStringLiteral("New");
    const qint64 mins = secs / 60;
    if (mins < 60)
        return QStringLiteral("%1m played").arg(mins);
    return QStringLiteral("%1h %2m played").arg(mins / 60).arg(mins % 60);
}

QString formatBytes(qint64 bytes) {
    if (bytes >= 1024LL * 1024LL * 1024LL)
        return QStringLiteral("%1 GB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
    if (bytes >= 1024LL * 1024LL)
        return QStringLiteral("%1 MB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
    return QStringLiteral("%1 KB").arg(std::max<qint64>(1, bytes / 1024));
}

int readThermalMilliC(const char *path) {
    QFile f(QString::fromLatin1(path));
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    return QString::fromUtf8(f.readAll()).trimmed().toInt();
}

int readGpuMhz() {
    QFile f(QStringLiteral("/sys/class/devfreq/5900000.gpu/cur_freq"));
    if (!f.open(QIODevice::ReadOnly))
        return 0;
    return static_cast<int>(QString::fromUtf8(f.readAll()).trimmed().toLongLong() / 1000000LL);
}

QColor canvasBgForTheme(const QString &colorTheme) {
    const QString k = colorTheme.trimmed().toLower();
    if (k == QLatin1String("midnight") || k == QLatin1String("amoled") ||
        k == QLatin1String("pure_black") || k == QLatin1String("amoled_black") ||
        k == QLatin1String("black"))
        return QColor(15, 23, 42); // Crisp Midnight Slate IPS
    return QColor(22, 25, 34); // IPS-friendly Soft Dark
}

void toggleGamemodeHelper(bool on) {
    const QString helper = QStringLiteral("/usr/local/sbin/duo-gamemode-ctl");
    if (!QFileInfo::exists(helper))
        return;
    QProcess::startDetached(QStringLiteral("sudo"),
                            {QStringLiteral("-n"), helper, on ? QStringLiteral("on") : QStringLiteral("off")});
}

} // namespace

// ---------------------------------------------------------------------------
// RetroidStageWindow (DSI-1 Top Screen 1200x675 — Hero Showcase + 60Hz GL Game)
// ---------------------------------------------------------------------------

RetroidStageWindow::RetroidStageWindow(RetroidLibrary *lib, QWidget *parent)
    : QWidget(parent), m_lib(lib) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoRetroid Stage"));
    buildUi();
}

void RetroidStageWindow::buildUi() {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_rootStack = new QStackedWidget(this);
    outer->addWidget(m_rootStack);

    // Page 0: Dual-Screen Console Showcase (Cocoon / iiSU / ES-DE)
    m_browsePage = new QWidget(this);
    m_browsePage->setAttribute(Qt::WA_TranslucentBackground, true);
    auto *bLay = new QVBoxLayout(m_browsePage);
    bLay->setContentsMargins(36, 28, 36, 26);
    bLay->setSpacing(18);

    // Top bar: System badge + Theme preset indicator
    auto *topRow = new QHBoxLayout();
    m_sysBadgeLabel = new QLabel(QStringLiteral("DUORETROID"), m_browsePage);
    m_sysBadgeLabel->setStyleSheet(QStringLiteral(
        "background: rgba(34,211,238,0.18); color: #67E8F9; border: 1px solid #22D3EE;"
        "border-radius: 12px; padding: 6px 16px; font-size: 14px; font-weight: 800;"));
    m_themeTagLabel = new QLabel(QStringLiteral("Cocoon Dual"), m_browsePage);
    m_themeTagLabel->setStyleSheet(QStringLiteral(
        "color: #94A3B8; background: rgba(15,23,42,0.55); border: 1px solid #334155;"
        "border-radius: 12px; padding: 6px 14px; font-size: 13px; font-weight: 600;"));
    topRow->addWidget(m_sysBadgeLabel);
    topRow->addStretch(1);
    topRow->addWidget(m_themeTagLabel);
    bLay->addLayout(topRow);

    // Main Hero Card: Box Art on left, Title/Metadata/Save-States on right
    m_heroCard = new QFrame(m_browsePage);
    m_heroCard->setStyleSheet(QStringLiteral(
        "QFrame { background: rgba(15,20,30,0.82); border: 1px solid rgba(148,163,184,0.22); border-radius: 18px; }"));
    auto *hLay = new QHBoxLayout(m_heroCard);
    hLay->setContentsMargins(26, 24, 26, 24);
    hLay->setSpacing(28);

    m_boxArtLabel = new QLabel(m_heroCard);
    m_boxArtLabel->setFixedSize(268, 344);
    m_boxArtLabel->setAlignment(Qt::AlignCenter);
    m_boxArtLabel->setStyleSheet(QStringLiteral(
        "background: #0F172A; border: 2px solid rgba(34,211,238,0.45); border-radius: 14px;"));
    hLay->addWidget(m_boxArtLabel, 0, Qt::AlignVCenter);

    auto *infoCol = new QVBoxLayout();
    infoCol->setSpacing(12);

    m_titleLabel = new QLabel(QStringLiteral("DuoRetroid"), m_heroCard);
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setStyleSheet(QStringLiteral(
        "color: #F8FAFC; font-size: 32px; font-weight: 800; background: transparent; border: none;"));

    m_metaLabel = new QLabel(QStringLiteral("No games found"), m_heroCard);
    m_metaLabel->setWordWrap(true);
    m_metaLabel->setStyleSheet(QStringLiteral(
        "color: #CBD5E1; font-size: 16px; line-height: 1.4; background: transparent; border: none;"));

    m_engineSpecLabel = new QLabel(m_heroCard);
    m_engineSpecLabel->setWordWrap(true);
    m_engineSpecLabel->setStyleSheet(QStringLiteral(
        "color: #67E8F9; background: rgba(14,116,144,0.18); border: 1px solid rgba(34,211,238,0.35);"
        "border-radius: 10px; padding: 8px 14px; font-size: 13px; font-weight: 700;"));
    m_engineSpecLabel->hide();

    // Save-State Thumbnail Filmstrip
    m_slotsStrip = new QFrame(m_heroCard);
    m_slotsStrip->setStyleSheet(QStringLiteral(
        "QFrame { background: rgba(10,14,23,0.68); border: 1px solid rgba(148,163,184,0.16); border-radius: 12px; }"));
    auto *ssLay = new QVBoxLayout(m_slotsStrip);
    ssLay->setContentsMargins(12, 10, 12, 10);
    ssLay->setSpacing(8);
    auto *ssTitle = new QLabel(QStringLiteral("SAVE STATES"), m_slotsStrip);
    ssTitle->setStyleSheet(QStringLiteral(
        "color: #94A3B8; font-size: 11px; font-weight: 800; letter-spacing: 1px; background: transparent; border: none;"));
    ssLay->addWidget(ssTitle);

    auto *thumbsRow = new QHBoxLayout();
    thumbsRow->setSpacing(10);
    for (int i = 0; i < 6; ++i) {
        auto *lbl = new QLabel(QStringLiteral("S%1").arg(i + 1), m_slotsStrip);
        lbl->setFixedSize(112, 74);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setStyleSheet(QStringLiteral(
            "background: #141B29; color: #64748B; border: 1px solid #263248; border-radius: 8px; font-size: 12px; font-weight: 700;"));
        thumbsRow->addWidget(lbl);
        m_slotPreviews.append(lbl);
    }
    thumbsRow->addStretch(1);
    ssLay->addLayout(thumbsRow);

    infoCol->addWidget(m_titleLabel);
    infoCol->addWidget(m_metaLabel);
    infoCol->addWidget(m_engineSpecLabel);
    infoCol->addStretch(1);
    infoCol->addWidget(m_slotsStrip);
    hLay->addLayout(infoCol, 1);

    bLay->addWidget(m_heroCard, 1);
    m_rootStack->addWidget(m_browsePage);

    // Page 1: Full-Bleed 60 Hz OpenGL ES Gameplay Stage
    m_gameCanvas = new RetroGlCanvas(this);
    m_rootStack->addWidget(m_gameCanvas);

    m_toast = new duoshared::DuoToastPill(this);
    m_toast->hide();
}

void RetroidStageWindow::closeEvent(QCloseEvent *event) {
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void RetroidStageWindow::paintEvent(QPaintEvent *event) {
    if (isShowingGame()) {
        QWidget::paintEvent(event);
        return;
    }
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QColor base = canvasBgForTheme(m_colorTheme);
    const QColor accent(m_accentHex);
    QLinearGradient bg(0, 0, width(), height());
    if (m_preset == FrontendThemePreset::IisuNostalgia) {
        bg.setColorAt(0.0, QColor(accent.red() / 5, accent.green() / 5, accent.blue() / 5));
        bg.setColorAt(0.55, base);
        bg.setColorAt(1.0, QColor(10, 14, 24));
    } else if (m_preset == FrontendThemePreset::EsdeCompact) {
        bg.setColorAt(0.0, base);
        bg.setColorAt(1.0, base.darker(115));
    } else {
        // Cocoon Dual: subtle dynamic system glow on top-left melting into IPS Soft Dark
        bg.setColorAt(0.0, QColor(
            std::min(255, base.red() + accent.red() / 6),
            std::min(255, base.green() + accent.green() / 6),
            std::min(255, base.blue() + accent.blue() / 6)));
        bg.setColorAt(0.5, base);
        bg.setColorAt(1.0, base.darker(120));
    }
    p.fillRect(rect(), bg);

    // Subtle darkened hero artwork backdrop in Cocoon Dual & iiSU modes
    if (!m_heroBackdrop.isNull() && m_preset != FrontendThemePreset::EsdeCompact) {
        p.save();
        p.setOpacity(0.16);
        const QPixmap scaled = m_heroBackdrop.scaled(size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        p.drawPixmap((width() - scaled.width()) / 2, (height() - scaled.height()) / 2, scaled);
        p.restore();
    }
    QWidget::paintEvent(event);
}

QPixmap RetroidStageWindow::renderSystemPlaceholder(const SystemSpec *sys, const QString &title, const QSize &sz) const {
    QPixmap pm(sz);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QColor acc(sys ? sys->accentHex : QStringLiteral("#22D3EE"));
    QLinearGradient g(0, 0, sz.width(), sz.height());
    g.setColorAt(0.0, acc.darker(175));
    g.setColorAt(1.0, QColor(15, 23, 42));

    p.setBrush(g);
    p.setPen(QPen(acc, 2.5));
    p.drawRoundedRect(QRectF(2, 2, sz.width() - 4, sz.height() - 4), 14, 14);

    // Cartridge grip grooves at top
    p.setPen(QPen(QColor(255, 255, 255, 45), 2.0));
    for (int i = 0; i < 3; ++i)
        p.drawLine(24, 22 + i * 9, sz.width() - 24, 22 + i * 9);

    // System badge
    QFont sf = p.font();
    sf.setPixelSize(34);
    sf.setBold(true);
    p.setFont(sf);
    p.setPen(QColor(248, 250, 252));
    p.drawText(QRectF(16, 64, sz.width() - 32, 60), Qt::AlignCenter, sys ? sys->shortName : QStringLiteral("RETRO"));

    // Title label on inner cartridge sticker
    p.setBrush(QColor(10, 14, 23, 185));
    p.setPen(QPen(QColor(255, 255, 255, 35), 1.0));
    p.drawRoundedRect(QRectF(18, 138, sz.width() - 36, sz.height() - 162), 10, 10);

    QFont tf = p.font();
    tf.setPixelSize(18);
    tf.setBold(true);
    p.setFont(tf);
    p.setPen(QColor(226, 232, 240));
    p.drawText(QRectF(28, 150, sz.width() - 56, sz.height() - 186),
               Qt::AlignCenter | Qt::TextWordWrap, title);
    return pm;
}

void RetroidStageWindow::applyAppearance(FrontendThemePreset preset, const QString &colorTheme, const QString &accentHex) {
    m_preset = preset;
    m_colorTheme = colorTheme;
    m_accentHex = accentHex.isEmpty() ? QStringLiteral("#22D3EE") : accentHex;
    m_gameCanvas->setBackgroundColor(canvasBgForTheme(colorTheme));

    m_themeTagLabel->setText(frontendThemeLabel(preset));
    const QColor acc(m_accentHex);
    m_sysBadgeLabel->setStyleSheet(QStringLiteral(
        "background: rgba(%1,%2,%3,0.20); color: %4; border: 1px solid %4;"
        "border-radius: 12px; padding: 6px 16px; font-size: 14px; font-weight: 800;")
        .arg(acc.red()).arg(acc.green()).arg(acc.blue()).arg(m_accentHex));

    if (preset == FrontendThemePreset::IisuNostalgia) {
        m_heroCard->setStyleSheet(QStringLiteral(
            "QFrame { background: rgba(18,26,42,0.88); border: 2px solid %1; border-radius: 26px; }").arg(m_accentHex));
    } else if (preset == FrontendThemePreset::EsdeCompact) {
        m_heroCard->setStyleSheet(QStringLiteral(
            "QFrame { background: rgba(15,20,30,0.94); border: 1px solid #334155; border-radius: 10px; }"));
    } else {
        m_heroCard->setStyleSheet(QStringLiteral(
            "QFrame { background: rgba(15,20,30,0.82); border: 1px solid rgba(%1,%2,%3,0.40); border-radius: 18px; }")
            .arg(acc.red()).arg(acc.green()).arg(acc.blue()));
    }
    m_boxArtLabel->setStyleSheet(QStringLiteral(
        "background: #0F172A; border: 2px solid %1; border-radius: %2px;")
        .arg(m_accentHex).arg(preset == FrontendThemePreset::IisuNostalgia ? 20 : 14));
    update();
}

void RetroidStageWindow::showBrowseShowcase(const RomEntry *rom,
                                            const SystemSpec *sys,
                                            const QVector<SaveSlotInfo> &slots) {
    m_rootStack->setCurrentIndex(0);
    if (!rom) {
        showEmptyShowcase(sys, m_lib ? m_lib->allRoms().size() : 0);
        return;
    }

    const QString accent = sys ? sys->accentHex : QStringLiteral("#22D3EE");
    applyAppearance(m_preset, m_colorTheme, accent);

    const QString sysText = sys ? sys->fullName : rom->systemId.toUpper();
    m_sysBadgeLabel->setText(sysText);
    m_titleLabel->setText(rom->favorite ? (QStringLiteral("★ ") + rom->title) : rom->title);

    QString specLine;
    const QString shaderLbl = shaderPresetLabel(parseShaderPreset(rom->shaderOverride.isEmpty() ? (sys ? sys->defaultShader : QStringLiteral("sharp")) : rom->shaderOverride));
    if (m_lib) {
        const QString corePath = m_lib->resolveCorePathForRom(*rom);
        const QString standalone = m_lib->resolveStandaloneBinaryForSystem(rom->systemId);
        if (corePath.isEmpty() && standalone.isEmpty()) {
            specLine = QStringLiteral("Core not installed");
        } else {
            QStringList parts;
            if (sys && sys->dualScreen)
                parts.append(QStringLiteral("Dual Screen"));
            parts.append(QStringLiteral("Shader: %1").arg(shaderLbl));
            specLine = parts.join(QStringLiteral(" · "));
        }
    }
    if (m_engineSpecLabel) {
        m_engineSpecLabel->setText(specLine);
        m_engineSpecLabel->setVisible(!specLine.isEmpty());
    }

    QStringList meta;
    meta.append(formatPlayTime(rom->playTimeSeconds));
    meta.append(formatBytes(rom->fileSizeBytes));
    m_metaLabel->setText(meta.join(QStringLiteral("  ·  ")));

    QPixmap art = m_lib ? m_lib->loadScaledBoxArt(*rom, QSize(260, 336)) : QPixmap{};
    if (!art.isNull()) {
        m_heroBackdrop = art;
        m_boxArtLabel->setPixmap(art);
    } else {
        m_heroBackdrop = QPixmap{};
        m_boxArtLabel->setPixmap(renderSystemPlaceholder(sys, rom->title, QSize(256, 332)));
    }

    for (int i = 0; i < m_slotPreviews.size(); ++i) {
        QLabel *lbl = m_slotPreviews.at(i);
        if (i < slots.size() && slots.at(i).exists) {
            QPixmap th;
            if (!slots.at(i).thumbPath.isEmpty() && th.load(slots.at(i).thumbPath)) {
                lbl->setPixmap(th.scaled(lbl->size() - QSize(4, 4), Qt::KeepAspectRatio, Qt::SmoothTransformation));
            } else {
                lbl->setPixmap(QPixmap{});
                lbl->setText(QStringLiteral("Slot %1\nSaved").arg(i + 1));
            }
            lbl->setStyleSheet(QStringLiteral(
                "background: #0F172A; color: #E2E8F0; border: 2px solid %1; border-radius: 8px; font-size: 11px; font-weight: 700;").arg(accent));
        } else {
            lbl->setPixmap(QPixmap{});
            lbl->setText(QStringLiteral("Slot %1\nEmpty").arg(i + 1));
            lbl->setStyleSheet(QStringLiteral(
                "background: #141B29; color: #475569; border: 1px solid #263248; border-radius: 8px; font-size: 11px; font-weight: 600;"));
        }
    }
    m_slotsStrip->show();
    update();
}

void RetroidStageWindow::showEmptyShowcase(const SystemSpec *sys, int totalRoms) {
    m_rootStack->setCurrentIndex(0);
    m_heroBackdrop = QPixmap{};
    const QString accent = sys ? sys->accentHex : QStringLiteral("#22D3EE");
    applyAppearance(m_preset, m_colorTheme, accent);
    m_sysBadgeLabel->setText(sys ? sys->fullName : QStringLiteral("DUORETROID"));
    m_titleLabel->setText(sys ? QStringLiteral("No %1 Games").arg(sys->shortName)
                              : QStringLiteral("DuoRetroid"));
    m_metaLabel->setText(totalRoms > 0
                             ? QStringLiteral("%1 games in library").arg(totalRoms)
                             : QStringLiteral("No games found"));
    if (m_engineSpecLabel)
        m_engineSpecLabel->hide();
    m_boxArtLabel->setPixmap(renderSystemPlaceholder(sys, sys ? sys->fullName : QStringLiteral("DuoRetroid"), QSize(256, 332)));
    m_slotsStrip->hide();
    update();
}

void RetroidStageWindow::showGameStage(bool dualScreen, bool swapped, ShaderPreset shader) {
    m_gameCanvas->setShaderPreset(shader);
    if (dualScreen)
        m_gameCanvas->setSlice(swapped ? CanvasSlice::BottomHalf : CanvasSlice::TopHalf);
    else
        m_gameCanvas->setSlice(CanvasSlice::Full);
    m_rootStack->setCurrentIndex(1);
}

void RetroidStageWindow::showToast(const QString &text, int durationMs) {
    if (m_toast)
        m_toast->showToast(text, durationMs);
}

bool RetroidStageWindow::isShowingGame() const {
    return m_rootStack && m_rootStack->currentIndex() == 1;
}

// ---------------------------------------------------------------------------
// RetroidDeckWindow (DP-1 Bottom Screen 800x520 — Grid, Cores/BIOS, Pod, DS Touch)
// ---------------------------------------------------------------------------

RetroidDeckWindow::RetroidDeckWindow(RetroidLibrary *lib, RetroidStageWindow *stage, QWidget *parent)
    : QWidget(parent),
      m_lib(lib),
      m_stage(stage),
      m_host(new LibretroHost(this)) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoRetroid Deck"));
    m_cfg = m_lib->config();
    m_activeShader = parseShaderPreset(m_cfg.defaultShader);

    m_gamepad = new duoshared::DuoGamepad(this);
    m_inhibitor = new duoshared::DuoScreenInhibitor(QStringLiteral("DuoRetroid"), this);
    m_raUdp = new QUdpSocket(this);

    m_inGameIdleTimer = new QTimer(this);
    m_inGameIdleTimer->setSingleShot(true);
    connect(m_inGameIdleTimer, &QTimer::timeout, this, [this]() {
        if (m_cfg.autoDimBottomInGame &&
            (m_host->isRunning() || (m_standaloneProc && m_standaloneProc->state() != QProcess::NotRunning)) &&
            !m_host->isDualScreenGame()) {
            setDeckSleep(true);
        }
    });

    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setInterval(1000);
    connect(m_telemetryTimer, &QTimer::timeout, this, &RetroidDeckWindow::updateTelemetryStrip);

    m_headerClockTimer = new QTimer(this);
    m_headerClockTimer->setTimerType(Qt::VeryCoarseTimer);
    m_headerClockTimer->setInterval(30000);
    connect(m_headerClockTimer, &QTimer::timeout, this, &RetroidDeckWindow::updateHeaderTelemetry);
    m_headerClockTimer->start();

    buildUi();
    applyThemeAll();
    qApp->installEventFilter(this);

    // Wire A73 LibretroHost -> Top & Bottom Zero-Copy OpenGL ES Canvases (0 extra memcpy across screens!)
    connect(m_host, &LibretroHost::framePacketReady, this,
            [this](std::shared_ptr<const duoretroid::FramePacket> pkt) {
                if (!pkt)
                    return;
                if (m_stage && m_stage->gameCanvas())
                    m_stage->gameCanvas()->presentFrame(pkt);
                if (pkt->dualScreen && m_dsBottomCanvas) {
                    if (m_rootStack->currentIndex() != 1) {
                        m_dsBottomCanvas->setShaderPreset(m_activeShader);
                        m_dsBottomCanvas->setSlice(m_dsSwapped ? CanvasSlice::TopHalf : CanvasSlice::BottomHalf);
                        m_rootStack->setCurrentIndex(1);
                        if (m_stage) m_stage->showGameStage(true, m_dsSwapped, m_activeShader);
                    }
                    m_dsBottomCanvas->presentFrame(pkt);
                }
            },
            Qt::QueuedConnection);
    connect(m_host, &LibretroHost::statsUpdated, this, [this](double fps, double) {
        m_lastFps = fps;
    });
    connect(m_host, &LibretroHost::stateSaved, this, [this](int slot, const QString &) {
        if (m_stage) m_stage->showToast(QStringLiteral("💾 Saved State Slot %1").arg(slot + 1));
        if (m_cfg.uiHaptics) duoshared::DuoHaptics::instance().playTick();
        refreshCompanionSlots();
    });
    connect(m_host, &LibretroHost::stateLoaded, this, [this](int slot) {
        if (m_stage) m_stage->showToast(QStringLiteral("📂 Loaded State Slot %1").arg(slot + 1));
        if (m_cfg.uiHaptics) duoshared::DuoHaptics::instance().playTick();
    });
    connect(m_host, &LibretroHost::hotkeyTriggered, this, &RetroidDeckWindow::handleHotkey);

    // Wire Library signals
    connect(m_lib, &RetroidLibrary::libraryUpdated, this, [this]() {
        rebuildSystemChips();
        refreshGameGrid();
    });
    connect(m_lib, &RetroidLibrary::boxArtUpdated, this, [this](const QString &, const QString &) {
        refreshGameGrid();
        onSelectedRomChanged();
    });
    connect(m_lib, &RetroidLibrary::scrapeProgress, this, [this](const QString &msg) {
        if (m_libStatusLabel) m_libStatusLabel->setText(msg);
    });
    connect(m_lib, &RetroidLibrary::coreDownloadProgress, this, [this](const QString &, const QString &msg) {
        if (m_mgmtStatusLabel) m_mgmtStatusLabel->setText(msg);
    });
    connect(m_lib, &RetroidLibrary::coreDownloadFinished, this, [this](const QString &, bool ok, const QString &msg) {
        if (m_downloadCoreBtn) m_downloadCoreBtn->setEnabled(true);
        if (m_mgmtStatusLabel) m_mgmtStatusLabel->setText(ok ? (QStringLiteral("✓ ") + msg) : (QStringLiteral("✗ ") + msg));
        refreshCoresAndBios();
        onSelectedRomChanged();
    });

    // Wire DuoGamepad hardware buttons for both Frontend Navigation AND Live libretro Input
    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button btn) {
        using B = duoshared::DuoGamepad::Button;
        if (m_host->isRunning()) {
            switch (btn) {
            case B::South:    m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_B, true); break;
            case B::East:     m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_A, true); break;
            case B::West:     m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_Y, true); break;
            case B::North:    m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_X, true); break;
            case B::L1:       m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_L, true); break;
            case B::R1:       m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_R, true); break;
            case B::L2:       m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_L2, true); break;
            case B::R2:       m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_R2, true); break;
            case B::Select:   m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_SELECT, true); break;
            case B::Start:    m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_START, true); break;
            case B::DpadUp:   m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_UP, true); break;
            case B::DpadDown: m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_DOWN, true); break;
            case B::DpadLeft: m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_LEFT, true); break;
            case B::DpadRight:m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_RIGHT, true); break;
            default: break;
            }
            return;
        }
        // Frontend console browsing
        if (btn == B::L1) cycleSystem(-1);
        else if (btn == B::R1) cycleSystem(+1);
        else if (btn == B::East || btn == B::Start) {
            if (m_playBtn && m_playBtn->isEnabled()) m_playBtn->click();
        } else if (btn == B::West) {
            if (m_favBtn && m_favBtn->isEnabled()) m_favBtn->click();
        } else if (btn == B::DpadDown || btn == B::DpadRight) {
            if (m_gameList && m_gameList->count() > 0)
                m_gameList->setCurrentRow(std::min(m_gameList->count() - 1, m_gameList->currentRow() + 1));
        } else if (btn == B::DpadUp || btn == B::DpadLeft) {
            if (m_gameList && m_gameList->count() > 0)
                m_gameList->setCurrentRow(std::max(0, m_gameList->currentRow() - 1));
        }
    });
    connect(m_gamepad, &duoshared::DuoGamepad::buttonReleased, this, [this](duoshared::DuoGamepad::Button btn) {
        if (!m_host->isRunning())
            return;
        using B = duoshared::DuoGamepad::Button;
        switch (btn) {
        case B::South:    m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_B, false); break;
        case B::East:     m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_A, false); break;
        case B::West:     m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_Y, false); break;
        case B::North:    m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_X, false); break;
        case B::L1:       m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_L, false); break;
        case B::R1:       m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_R, false); break;
        case B::L2:       m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_L2, false); break;
        case B::R2:       m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_R2, false); break;
        case B::Select:   m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_SELECT, false); break;
        case B::Start:    m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_START, false); break;
        case B::DpadUp:   m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_UP, false); break;
        case B::DpadDown: m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_DOWN, false); break;
        case B::DpadLeft: m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_LEFT, false); break;
        case B::DpadRight:m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_RIGHT, false); break;
        default: break;
        }
    });
    connect(m_gamepad, &duoshared::DuoGamepad::axesUpdated, this,
            [this](float lx, float ly, float rx, float ry, float, float) {
                if (!m_host->isRunning())
                    return;
                m_host->setAnalogState(RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, static_cast<int16_t>(lx * 32767.0f));
                m_host->setAnalogState(RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_Y, static_cast<int16_t>(ly * 32767.0f));
                m_host->setAnalogState(RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X, static_cast<int16_t>(rx * 32767.0f));
                m_host->setAnalogState(RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y, static_cast<int16_t>(ry * 32767.0f));
            });

    m_lib->rescanRoms();
    refreshCoresAndBios();
    updateHeaderTelemetry();
}

RetroidDeckWindow::~RetroidDeckWindow() {
    if (m_deckAsleep)
        setDeckSleep(false);
    stopActiveGame();
}

void RetroidDeckWindow::buildUi() {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_rootStack = new QStackedWidget(this);
    outer->addWidget(m_rootStack);

    // Mode 0: Standard 800x520 Tabbed Deck
    auto *mainPage = new QWidget(this);
    mainPage->setObjectName(QStringLiteral("PageContainer"));
    auto *mLay = new QVBoxLayout(mainPage);
    mLay->setContentsMargins(8, 4, 8, 6);
    mLay->setSpacing(4);

    m_header = new duoshared::DuoHeaderBar(mainPage);
    m_header->addTab(TabLibrary, QStringLiteral("Library"));
    m_header->addTab(TabCores, QStringLiteral("Cores && BIOS"));
    m_header->addTab(TabSettings, QStringLiteral("Settings"));
    m_header->addTab(TabPlaying, QStringLiteral("Playing"));
    m_header->setTabVisible(TabPlaying, false);
    m_header->setQuitButtonVisible(false);
    m_header->setActiveTab(TabLibrary);
    connect(m_header, &duoshared::DuoHeaderBar::tabSelected, this, [this](int id) {
        m_tabStack->setCurrentIndex(id);
        if (id == TabCores)
            refreshCoresAndBios();
    });
    mLay->addWidget(m_header);

    m_tabStack = new QStackedWidget(mainPage);
    m_tabStack->addWidget(createLibraryPane());
    m_tabStack->addWidget(createCoresBiosPane());
    m_tabStack->addWidget(createSettingsPane());
    m_tabStack->addWidget(createCompanionPodPane());
    mLay->addWidget(m_tabStack, 1);

    m_rootStack->addWidget(mainPage);

    // Mode 1: Full-Bleed Nintendo DS Bottom Screen + Slide-Over Quick Menu
    m_rootStack->addWidget(createDsTouchPane());

    // Solid-Black Backlight-Off Wake Shield
    m_sleepShield = new QWidget(this);
    m_sleepShield->setStyleSheet(QStringLiteral("background-color: #000000;"));
    auto *shLay = new QVBoxLayout(m_sleepShield);
    auto *shLbl = new QLabel(QStringLiteral("Tap to wake"), m_sleepShield);
    shLbl->setAlignment(Qt::AlignCenter);
    shLbl->setStyleSheet(QStringLiteral("color: #334155; font-size: 14px; font-weight: 600; background: transparent;"));
    shLay->addWidget(shLbl);
    m_sleepShield->hide();
}

QWidget *RetroidDeckWindow::createLibraryPane() {
    auto *pane = new QWidget(this);
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // Row 1: Scrollable System Carousel Strip (Cocoon / iiSU pills)
    auto *chipScroll = new QScrollArea(pane);
    chipScroll->setWidgetResizable(true);
    chipScroll->setFrameShape(QFrame::NoFrame);
    chipScroll->setFixedHeight(44);
    chipScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    chipScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    chipScroll->setStyleSheet(QStringLiteral("QScrollArea { background: transparent; border: none; }"));
    auto *chipHost = new QWidget(chipScroll);
    chipHost->setObjectName(QStringLiteral("PageContainer"));
    m_sysChipLayout = new QHBoxLayout(chipHost);
    m_sysChipLayout->setContentsMargins(0, 2, 0, 2);
    m_sysChipLayout->setSpacing(6);
    chipScroll->setWidget(chipHost);
    lay->addWidget(chipScroll);

    // Row 2: Compact Filter + Search
    auto *searchRow = new QHBoxLayout();
    searchRow->setSpacing(6);
    m_searchEdit = new QLineEdit(pane);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search games..."));
    m_searchEdit->setFixedHeight(36);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this]() { refreshGameGrid(); });

    auto *oskBtn = new QPushButton(QStringLiteral("⌨"), pane);
    oskBtn->setFixedSize(44, 36);
    connect(oskBtn, &QPushButton::clicked, this, [this]() {
        m_searchEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    auto *scanBtn = new QPushButton(QStringLiteral("↻ Scan"), pane);
    scanBtn->setFixedHeight(36);
    connect(scanBtn, &QPushButton::clicked, this, [this]() {
        const int n = m_lib->rescanRoms();
        m_libStatusLabel->setText(QStringLiteral("%1 games").arg(n));
    });
    auto *scrapeBtn = new QPushButton(QStringLiteral("🎨 Art"), pane);
    scrapeBtn->setFixedHeight(36);
    connect(scrapeBtn, &QPushButton::clicked, this, [this]() {
        m_lib->scrapeMissingForSystem(m_activeSystemId);
    });

    searchRow->addWidget(m_searchEdit, 1);
    searchRow->addWidget(oskBtn);
    searchRow->addWidget(scrapeBtn);
    searchRow->addWidget(scanBtn);
    lay->addLayout(searchRow);

    // Row 3: Cartridge Grid / List (Adapts to Cocoon Dual / iiSU / ES-DE)
    m_gameList = new QListWidget(pane);
    m_gameList->setMinimumHeight(140);
    m_gameList->setUniformItemSizes(true);
    m_gameList->setResizeMode(QListView::Adjust);
    m_gameList->setWordWrap(true);
    duoshared::enableTouchScroll(m_gameList);
    connect(m_gameList, &QListWidget::currentRowChanged, this, [this](int) {
        if (m_cfg.uiHaptics)
            duoshared::DuoHaptics::instance().playTick();
        onSelectedRomChanged();
    });
    connect(m_gameList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        const int r = m_gameList->row(item);
        if (r >= 0 && r < m_visibleRoms.size())
            launchRom(m_visibleRoms.at(r));
    });
    lay->addWidget(m_gameList, 1);

    // Row 4: Slim Bottom Action Bar (strictly inside 800x520)
    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(6);
    m_libStatusLabel = new QLabel(QStringLiteral("Ready"), pane);
    m_libStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_favBtn = new QPushButton(QStringLiteral("☆ Fav"), pane);
    m_favBtn->setFixedHeight(34);
    m_favBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 3px 12px; }"));
    m_favBtn->setEnabled(false);
    connect(m_favBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_gameList->currentRow();
        if (r >= 0 && r < m_visibleRoms.size())
            m_lib->toggleFavorite(m_visibleRoms.at(r).id);
    });
    m_playBtn = new QPushButton(QStringLiteral("▶ Play"), pane);
    m_playBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_playBtn->setFixedHeight(34);
    m_playBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 3px 16px; }"));
    m_playBtn->setMinimumWidth(130);
    m_playBtn->setEnabled(false);
    connect(m_playBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_gameList->currentRow();
        if (r >= 0 && r < m_visibleRoms.size())
            launchRom(m_visibleRoms.at(r));
    });
    actRow->addWidget(m_libStatusLabel, 1);
    actRow->addWidget(m_favBtn);
    actRow->addWidget(m_playBtn);
    lay->addLayout(actRow);

    return pane;
}

QWidget *RetroidDeckWindow::createCoresBiosPane() {
    auto *pane = new QWidget(this);
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    auto *subRow = new QHBoxLayout();
    subRow->setSpacing(6);
    m_coresTabBtn = new QPushButton(QStringLiteral("Cores"), pane);
    m_coresTabBtn->setCheckable(true);
    m_coresTabBtn->setChecked(true);
    m_coresTabBtn->setFixedHeight(36);

    m_biosTabBtn = new QPushButton(QStringLiteral("BIOS"), pane);
    m_biosTabBtn->setCheckable(true);
    m_biosTabBtn->setFixedHeight(36);

    connect(m_coresTabBtn, &QPushButton::clicked, this, [this]() {
        m_coresTabBtn->setChecked(true);
        m_biosTabBtn->setChecked(false);
        m_mgmtStack->setCurrentIndex(0);
    });
    connect(m_biosTabBtn, &QPushButton::clicked, this, [this]() {
        m_coresTabBtn->setChecked(false);
        m_biosTabBtn->setChecked(true);
        m_mgmtStack->setCurrentIndex(1);
    });
    subRow->addWidget(m_coresTabBtn, 1);
    subRow->addWidget(m_biosTabBtn, 1);
    lay->addLayout(subRow);

    m_mgmtStack = new QStackedWidget(pane);

    // Sub-page 0: Cores
    auto *coresPage = new QWidget(pane);
    auto *cLay = new QVBoxLayout(coresPage);
    cLay->setContentsMargins(0, 0, 0, 0);
    cLay->setSpacing(6);
    m_coreList = new QListWidget(coresPage);
    duoshared::enableTouchScroll(m_coreList);
    cLay->addWidget(m_coreList, 1);

    auto *cBtnRow = new QHBoxLayout();
    m_mgmtStatusLabel = new QLabel(QStringLiteral("Select a core"), coresPage);
    m_mgmtStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_downloadCoreBtn = new QPushButton(QStringLiteral("Download Core"), coresPage);
    m_downloadCoreBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_downloadCoreBtn->setFixedHeight(34);
    m_downloadCoreBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 3px 14px; }"));
    connect(m_downloadCoreBtn, &QPushButton::clicked, this, [this]() {
        const auto cores = m_lib->listKnownCores();
        const int r = m_coreList->currentRow();
        if (r >= 0 && r < cores.size()) {
            m_downloadCoreBtn->setEnabled(false);
            m_lib->downloadCoreFromBuildbot(cores.at(r).coreName);
        }
    });
    cBtnRow->addWidget(m_mgmtStatusLabel, 1);
    cBtnRow->addWidget(m_downloadCoreBtn);
    cLay->addLayout(cBtnRow);
    m_mgmtStack->addWidget(coresPage);

    // Sub-page 1: BIOS
    auto *biosPage = new QWidget(pane);
    auto *bLay = new QVBoxLayout(biosPage);
    bLay->setContentsMargins(0, 0, 0, 0);
    bLay->setSpacing(6);
    m_biosList = new QListWidget(biosPage);
    duoshared::enableTouchScroll(m_biosList);
    auto *biosHint = new QLabel(QStringLiteral("BIOS Files"), biosPage);
    biosHint->setObjectName(QStringLiteral("SecondaryText"));
    auto *recheckBtn = new QPushButton(QStringLiteral("Verify"), biosPage);
    recheckBtn->setFixedHeight(38);
    connect(recheckBtn, &QPushButton::clicked, this, &RetroidDeckWindow::refreshCoresAndBios);
    auto *bRow = new QHBoxLayout();
    bRow->addWidget(biosHint, 1);
    bRow->addWidget(recheckBtn);
    bLay->addWidget(m_biosList, 1);
    bLay->addLayout(bRow);
    m_mgmtStack->addWidget(biosPage);

    lay->addWidget(m_mgmtStack, 1);
    return pane;
}

QWidget *RetroidDeckWindow::createSettingsPane() {
    auto *pane = new QWidget(this);
    auto *grid = new QGridLayout(pane);
    grid->setContentsMargins(4, 4, 4, 4);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(6);

    auto makeLbl = [pane](const QString &t) {
        auto *l = new QLabel(t, pane);
        l->setObjectName(QStringLiteral("SecondaryText"));
        return l;
    };

    m_themePresetCombo = new QComboBox(pane);
    m_themePresetCombo->addItems({QStringLiteral("Cocoon Dual"), QStringLiteral("iiSU Nostalgia"), QStringLiteral("ES-DE Compact")});
    m_themePresetCombo->setCurrentIndex(static_cast<int>(parseFrontendTheme(m_cfg.frontendTheme)));
    duoshared::enableTouchCombo(m_themePresetCombo);
    connect(m_themePresetCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        m_cfg.frontendTheme = frontendThemeKey(static_cast<FrontendThemePreset>(idx));
        m_lib->setConfig(m_cfg);
        applyThemeAll();
        refreshGameGrid();
        onSelectedRomChanged();
    });

    m_colorThemeCombo = new QComboBox(pane);
    m_colorThemeCombo->addItems({QStringLiteral("Soft Dark"), QStringLiteral("Midnight")});
    m_colorThemeCombo->setCurrentIndex(m_cfg.colorTheme == QLatin1String("midnight") ? 1 : 0);
    duoshared::enableTouchCombo(m_colorThemeCombo);
    connect(m_colorThemeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        m_cfg.colorTheme = (idx == 1) ? QStringLiteral("midnight") : QStringLiteral("softdark");
        m_lib->setConfig(m_cfg);
        applyThemeAll();
        onSelectedRomChanged();
    });

    m_shaderCombo = new QComboBox(pane);
    m_shaderCombo->addItems({QStringLiteral("Sharp"), QStringLiteral("Integer"), QStringLiteral("LCD Grid"), QStringLiteral("CRT")});
    m_shaderCombo->setCurrentIndex(static_cast<int>(parseShaderPreset(m_cfg.defaultShader)));
    duoshared::enableTouchCombo(m_shaderCombo);
    connect(m_shaderCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        m_activeShader = static_cast<ShaderPreset>(idx);
        m_cfg.defaultShader = shaderPresetKey(m_activeShader);
        m_lib->setConfig(m_cfg);
    });

    m_autoDimCheck = new QCheckBox(QStringLiteral("Auto-Sleep Screen"), pane);
    m_autoDimCheck->setChecked(m_cfg.autoDimBottomInGame);
    connect(m_autoDimCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.autoDimBottomInGame = on;
        m_lib->setConfig(m_cfg);
    });

    m_gamemodeCheck = new QCheckBox(QStringLiteral("Performance Mode"), pane);
    m_gamemodeCheck->setChecked(m_cfg.useDuoGamemode);
    connect(m_gamemodeCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.useDuoGamemode = on;
        m_lib->setConfig(m_cfg);
    });

    m_rewindCheck = new QCheckBox(QStringLiteral("Rewind"), pane);
    m_rewindCheck->setChecked(m_cfg.rewindEnabled);
    connect(m_rewindCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.rewindEnabled = on;
        m_host->setRewindEnabled(on);
        m_lib->setConfig(m_cfg);
    });

    m_hapticsCheck = new QCheckBox(QStringLiteral("Haptics"), pane);
    m_hapticsCheck->setChecked(m_cfg.uiHaptics);
    connect(m_hapticsCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.uiHaptics = on;
        m_lib->setConfig(m_cfg);
    });

    m_extraRootEdit = new QLineEdit(pane);
    m_extraRootEdit->setPlaceholderText(QStringLiteral("Extra ROM folder"));
    m_extraRootEdit->setText(m_cfg.extraRomRoots.join(QStringLiteral(", ")));
    m_extraRootEdit->setFixedHeight(36);

    m_raUserEdit = new QLineEdit(pane);
    m_raUserEdit->setPlaceholderText(QStringLiteral("RetroAchievements user"));
    m_raUserEdit->setText(m_cfg.raUsername);
    m_raUserEdit->setFixedHeight(36);

    auto *savePathsBtn = new QPushButton(QStringLiteral("Save && Rescan"), pane);
    savePathsBtn->setFixedHeight(36);
    connect(savePathsBtn, &QPushButton::clicked, this, [this]() {
        m_cfg.extraRomRoots.clear();
        for (const QString &tok : m_extraRootEdit->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            if (!tok.trimmed().isEmpty())
                m_cfg.extraRomRoots.append(tok.trimmed());
        }
        m_cfg.raUsername = m_raUserEdit->text().trimmed();
        m_cfg.retroAchievementsEnabled = !m_cfg.raUsername.isEmpty();
        m_lib->setConfig(m_cfg);
        const int n = m_lib->rescanRoms();
        m_settingsStatusLabel->setText(QStringLiteral("Saved · %1 games").arg(n));
        m_settingsStatusLabel->show();
    });

    auto *syncSavesBtn = new QPushButton(QStringLiteral("Backup Saves"), pane);
    syncSavesBtn->setObjectName(QStringLiteral("PrimaryButton"));
    syncSavesBtn->setFixedHeight(36);
    connect(syncSavesBtn, &QPushButton::clicked, this, [this]() {
        if (QFileInfo::exists(QStringLiteral("/usr/local/bin/duo-backup"))) {
            QProcess::startDetached(QStringLiteral("/usr/local/bin/duo-backup"), {QStringLiteral("backup")});
            m_settingsStatusLabel->setText(QStringLiteral("Backup started"));
        } else {
            m_settingsStatusLabel->setText(QStringLiteral("Backup not configured"));
        }
        m_settingsStatusLabel->show();
    });

    m_aboutBtn = new QPushButton(QStringLiteral("About DuoRetroid"), pane);
    m_aboutBtn->setFixedHeight(36);
    connect(m_aboutBtn, &QPushButton::clicked, this, &RetroidDeckWindow::showAboutDialog);

    m_settingsStatusLabel = new QLabel(pane);
    m_settingsStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_settingsStatusLabel->hide();

    grid->addWidget(makeLbl(QStringLiteral("Layout")), 0, 0);
    grid->addWidget(m_themePresetCombo, 0, 1);
    grid->addWidget(makeLbl(QStringLiteral("Palette")), 0, 2);
    grid->addWidget(m_colorThemeCombo, 0, 3);

    grid->addWidget(makeLbl(QStringLiteral("Shader")), 1, 0);
    grid->addWidget(m_shaderCombo, 1, 1);
    grid->addWidget(m_autoDimCheck, 1, 2, 1, 2);

    grid->addWidget(m_gamemodeCheck, 2, 0, 1, 2);
    grid->addWidget(m_rewindCheck, 2, 2, 1, 2);

    grid->addWidget(m_hapticsCheck, 3, 0, 1, 2);
    grid->addWidget(m_raUserEdit, 3, 2, 1, 2);

    grid->addWidget(makeLbl(QStringLiteral("ROM Folder")), 4, 0);
    grid->addWidget(m_extraRootEdit, 4, 1, 1, 3);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);
    btnRow->addWidget(savePathsBtn, 1);
    btnRow->addWidget(syncSavesBtn, 1);
    btnRow->addWidget(m_aboutBtn, 1);
    grid->addLayout(btnRow, 5, 0, 1, 4);
    grid->addWidget(m_settingsStatusLabel, 6, 0, 1, 4);
    grid->setRowStretch(7, 1);

    return pane;
}

std::unique_ptr<QDialog> RetroidDeckWindow::createAboutDialog() {
    auto dlg = std::make_unique<QDialog>(this);
    dlg->setWindowTitle(QStringLiteral("About DuoRetroid"));
    const int dlgW = std::min(680, std::max(460, width() - 40));
    const int dlgH = std::min(440, std::max(340, height() - 36));
    dlg->resize(dlgW, dlgH);

    const auto mode = (m_cfg.colorTheme == QLatin1String("softdark"))
                          ? duoshared::ThemeMode::SoftDark
                          : duoshared::ThemeMode::Midnight;
    dlg->setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoRetroid));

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

    auto *titleLbl = new QLabel(QStringLiteral("DuoRetroid %1").arg(QStringLiteral(DUORETROID_VERSION)), content);
    titleLbl->setStyleSheet(QStringLiteral("color: #F8FAFC; font-size: 20px; font-weight: 800;"));
    cLay->addWidget(titleLbl);

    auto *summaryLbl = new QLabel(
        QStringLiteral("Dual-screen retro gaming frontend and emulator launcher."),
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
    techHeading->setStyleSheet(QStringLiteral("color: #22D3EE; font-size: 13px; font-weight: 800;"));
    tLay->addWidget(techHeading);

    auto *techBody = new QLabel(
        QStringLiteral(
            "• Native Qt6 / C++20 dual-screen frontend with embedded Cortex-A73 libretro emulation host\n"
            "• Zero-copy OpenGL ES 3.2 rendering with Sharp, Integer, LCD Grid, and CRT shaders\n"
            "• Native dual-screen split and touch stylus routing for Nintendo DS and 3DS (melonDS, melonDS DS, Azahar)\n"
            "• Hardware-accelerated 3D routing via RetroArch (Turnip Vulkan 1.3) with live UDP companion controls, plus standalone PPSSPP, Dolphin, and Azahar launchers\n"
            "• ARM64 Buildbot core installer, automatic MD5 BIOS verification, 15s rewind buffer, and save-state PNG thumbnails\n"
            "• Bottom IPS backlight sleep (0/255), aw86927 LRA haptics, duo-gamemode boost, and Nextcloud duo-backup integration"),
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

void RetroidDeckWindow::showAboutDialog() {
    auto dlg = createAboutDialog();
    dlg->exec();
}

QWidget *RetroidDeckWindow::createCompanionPodPane() {
    auto *pane = new QWidget(this);
    pane->setStyleSheet(QStringLiteral("QPushButton { min-height: 32px; padding: 3px 8px; } QSlider { min-height: 26px; }"));
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // Compact Header: Game title + Live Telemetry + Dim Deck + Exit
    auto *hdrCard = new QFrame(pane);
    hdrCard->setObjectName(QStringLiteral("CardFrame"));
    hdrCard->setFixedHeight(68);
    hdrCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *hLay = new QHBoxLayout(hdrCard);
    hLay->setContentsMargins(12, 8, 12, 8);
    hLay->setSpacing(8);

    auto *titleCol = new QVBoxLayout();
    titleCol->setSpacing(1);
    m_podTitleLabel = new QLabel(QStringLiteral("No Game"), hdrCard);
    m_podTitleLabel->setObjectName(QStringLiteral("PlayTitle"));
    m_podTelemetryLabel = new QLabel(QStringLiteral("--"), hdrCard);
    m_podTelemetryLabel->setObjectName(QStringLiteral("PlayStats"));
    titleCol->addWidget(m_podTitleLabel);
    titleCol->addWidget(m_podTelemetryLabel);

    auto *dimBtn = new QPushButton(QStringLiteral("🌙 Dim"), hdrCard);
    dimBtn->setFixedHeight(36);
    connect(dimBtn, &QPushButton::clicked, this, [this]() { setDeckSleep(true); });

    auto *exitBtn = new QPushButton(QStringLiteral("Exit"), hdrCard);
    exitBtn->setObjectName(QStringLiteral("DangerButton"));
    exitBtn->setFixedHeight(36);
    connect(exitBtn, &QPushButton::clicked, this, &RetroidDeckWindow::stopActiveGame);

    hLay->addLayout(titleCol, 1);
    hLay->addWidget(dimBtn);
    hLay->addWidget(exitBtn);
    lay->addWidget(hdrCard);

    // Save-State Mode Strip + 6-Slot Visual Save-State Grid (3x2)
    auto *modeRow = new QHBoxLayout();
    modeRow->setSpacing(6);
    auto *slotsLbl = new QLabel(QStringLiteral("SAVE STATES"), pane);
    slotsLbl->setObjectName(QStringLiteral("SectionHeading"));
    m_podSaveModeBtn = new QPushButton(QStringLiteral("Save"), pane);
    m_podSaveModeBtn->setCheckable(true);
    m_podSaveModeBtn->setChecked(true);
    m_podSaveModeBtn->setFixedHeight(32);
    m_podLoadModeBtn = new QPushButton(QStringLiteral("Load"), pane);
    m_podLoadModeBtn->setCheckable(true);
    m_podLoadModeBtn->setFixedHeight(32);
    connect(m_podSaveModeBtn, &QPushButton::clicked, this, [this]() {
        m_podSaveMode = true;
        m_podSaveModeBtn->setChecked(true);
        m_podLoadModeBtn->setChecked(false);
    });
    connect(m_podLoadModeBtn, &QPushButton::clicked, this, [this]() {
        m_podSaveMode = false;
        m_podSaveModeBtn->setChecked(false);
        m_podLoadModeBtn->setChecked(true);
    });
    modeRow->addWidget(slotsLbl, 1);
    modeRow->addWidget(m_podSaveModeBtn);
    modeRow->addWidget(m_podLoadModeBtn);
    lay->addLayout(modeRow);

    auto *slotsGrid = new QGridLayout();
    slotsGrid->setHorizontalSpacing(8);
    slotsGrid->setVerticalSpacing(8);
    for (int i = 0; i < 6; ++i) {
        auto *btn = new QPushButton(QStringLiteral("Slot %1\nEmpty").arg(i + 1), pane);
        btn->setFixedHeight(86);
        btn->setIconSize(QSize(104, 68));
        connect(btn, &QPushButton::clicked, this, [this, i]() {
            m_selectedSlot = i;
            if (m_retroArchIpcActive) {
                selectRetroArchSlot(i);
                sendRetroArchCmd(m_podSaveMode ? QByteArrayLiteral("SAVE_STATE") : QByteArrayLiteral("LOAD_STATE"));
                if (m_cfg.uiHaptics) duoshared::DuoHaptics::instance().playTick();
                if (m_stage) m_stage->showToast(m_podSaveMode ? QStringLiteral("Saved Slot %1").arg(i + 1)
                                                              : QStringLiteral("Loaded Slot %1").arg(i + 1));
                return;
            }
            if (!m_host->isRunning())
                return;
            if (m_podSaveMode) {
                const QImage th = (m_stage && m_stage->gameCanvas()) ? m_stage->gameCanvas()->captureThumbnail() : QImage{};
                m_host->saveState(i, th);
            } else {
                m_host->loadState(i);
            }
        });
        slotsGrid->addWidget(btn, i / 3, i % 3);
        m_slotBtns.append(btn);
    }
    lay->addLayout(slotsGrid, 1);

    // Tactical Controls Row
    auto *ctrlRow = new QHBoxLayout();
    ctrlRow->setSpacing(6);
    m_podPauseBtn = new QPushButton(QStringLiteral("⏸ Pause"), pane);
    m_podPauseBtn->setCheckable(true);
    connect(m_podPauseBtn, &QPushButton::toggled, this, [this](bool p) {
        if (m_retroArchIpcActive)
            sendRetroArchCmd(QByteArrayLiteral("PAUSE_TOGGLE"));
        else
            m_host->setPaused(p);
        m_podPauseBtn->setText(p ? QStringLiteral("▶ Resume") : QStringLiteral("⏸ Pause"));
    });

    m_podFfBtn = new QPushButton(QStringLiteral("⏩ FF %1×").arg(m_cfg.fastForwardRate), pane);
    m_podFfBtn->setCheckable(true);
    connect(m_podFfBtn, &QPushButton::toggled, this, [this](bool on) {
        if (m_retroArchIpcActive)
            sendRetroArchCmd(QByteArrayLiteral("FAST_FORWARD"));
        else
            m_host->setFastForward(on, m_cfg.fastForwardRate);
        if (m_stage) m_stage->showToast(on ? QStringLiteral("⏩ Fast-Forward %1×").arg(m_cfg.fastForwardRate) : QStringLiteral("▶ Normal Speed"));
    });

    m_podRewindBtn = new QPushButton(QStringLiteral("⏪ Rewind"), pane);
    connect(m_podRewindBtn, &QPushButton::pressed, this, [this]() {
        if (m_retroArchIpcActive) sendRetroArchCmd(QByteArrayLiteral("REWIND"));
        else m_host->setRewinding(true);
    });
    connect(m_podRewindBtn, &QPushButton::released, this, [this]() {
        if (!m_retroArchIpcActive) m_host->setRewinding(false);
    });

    m_podShaderBtn = new QPushButton(QStringLiteral("🎨 %1").arg(shaderPresetLabel(m_activeShader)), pane);
    connect(m_podShaderBtn, &QPushButton::clicked, this, [this]() {
        if (m_retroArchIpcActive)
            sendRetroArchCmd(QByteArrayLiteral("SHADER_NEXT"));
        else
            cycleActiveShader();
    });

    auto *resetBtn = new QPushButton(QStringLiteral("↻ Reset"), pane);
    connect(resetBtn, &QPushButton::clicked, this, [this]() {
        if (m_retroArchIpcActive)
            sendRetroArchCmd(QByteArrayLiteral("RESET"));
        else
            m_host->resetGame();
        if (m_stage) m_stage->showToast(QStringLiteral("↻ Console Reset"));
    });

    ctrlRow->addWidget(m_podPauseBtn, 1);
    ctrlRow->addWidget(m_podFfBtn, 1);
    ctrlRow->addWidget(m_podRewindBtn, 1);
    ctrlRow->addWidget(m_podShaderBtn, 1);
    ctrlRow->addWidget(resetBtn);
    lay->addLayout(ctrlRow);

    // Compact Brightness & Volume Row
    auto *slRow = new QHBoxLayout();
    slRow->setSpacing(8);
    auto *bLbl = new QLabel(QStringLiteral("☀ Top"), pane);
    m_podBrightSlider = new duoshared::TouchSlider(Qt::Horizontal, pane);
    m_podBrightSlider->setRange(5, 100);
    m_podBrightSlider->setValue(50);
    connect(m_podBrightSlider, &QSlider::valueChanged, this, &RetroidDeckWindow::writeTopScreenBrightness);

    auto *vLbl = new QLabel(QStringLiteral("🔊 Vol"), pane);
    m_podVolSlider = new duoshared::TouchSlider(Qt::Horizontal, pane);
    m_podVolSlider->setRange(0, 100);
    m_podVolSlider->setValue(m_cfg.audioVolume);
    connect(m_podVolSlider, &QSlider::valueChanged, this, [this](int v) {
        m_cfg.audioVolume = v;
        m_host->setAudioVolume(v);
    });

    slRow->addWidget(bLbl);
    slRow->addWidget(m_podBrightSlider, 1);
    slRow->addWidget(vLbl);
    slRow->addWidget(m_podVolSlider, 1);
    lay->addLayout(slRow);

    return pane;
}

QWidget *RetroidDeckWindow::createDsTouchPane() {
    m_dsContainer = new QWidget(this);
    auto *lay = new QVBoxLayout(m_dsContainer);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(0);

    m_dsBottomCanvas = new RetroGlCanvas(m_dsContainer);
    m_dsBottomCanvas->setSlice(CanvasSlice::BottomHalf);
    m_dsBottomCanvas->setEnableTouchPointer(true);
    connect(m_dsBottomCanvas, &RetroGlCanvas::pointerChanged, m_host, &LibretroHost::setPointerState);
    connect(m_dsBottomCanvas, &RetroGlCanvas::cornerQuickMenuRequested, this, &RetroidDeckWindow::toggleDsQuickOverlay);
    lay->addWidget(m_dsBottomCanvas, 1);

    // Floating Quick Menu Overlay (triggered via Select+Start or top-right corner double-tap)
    m_dsQuickOverlay = new QFrame(m_dsContainer);
    m_dsQuickOverlay->setObjectName(QStringLiteral("DsQuickOverlay"));
    m_dsQuickOverlay->setStyleSheet(QStringLiteral(
        "QFrame#DsQuickOverlay { background: rgba(10,14,23,0.94); border: 2px solid #06B6D4; border-radius: 16px; }"));
    auto *oLay = new QVBoxLayout(m_dsQuickOverlay);
    oLay->setContentsMargins(18, 16, 18, 16);
    oLay->setSpacing(12);

    auto *oTitle = new QLabel(QStringLiteral("QUICK MENU"), m_dsQuickOverlay);
    oTitle->setObjectName(QStringLiteral("AccentText"));
    oTitle->setAlignment(Qt::AlignCenter);
    oTitle->setFixedHeight(28);
    oLay->addWidget(oTitle);
    oLay->addSpacing(6);

    auto *r1 = new QHBoxLayout();
    for (int i = 0; i < 3; ++i) {
        auto *sb = new QPushButton(QStringLiteral("Save S%1").arg(i + 1), m_dsQuickOverlay);
        connect(sb, &QPushButton::clicked, this, [this, i]() {
            m_host->saveState(i);
            m_dsQuickOverlay->hide();
            m_host->setPaused(false);
        });
        r1->addWidget(sb);
    }
    oLay->addLayout(r1);

    auto *r2 = new QHBoxLayout();
    for (int i = 0; i < 3; ++i) {
        auto *lb = new QPushButton(QStringLiteral("Load S%1").arg(i + 1), m_dsQuickOverlay);
        connect(lb, &QPushButton::clicked, this, [this, i]() {
            m_host->loadState(i);
            m_dsQuickOverlay->hide();
            m_host->setPaused(false);
        });
        r2->addWidget(lb);
    }
    oLay->addLayout(r2);

    auto *r3 = new QHBoxLayout();
    auto *swapBtn = new QPushButton(QStringLiteral("Swap Screens"), m_dsQuickOverlay);
    connect(swapBtn, &QPushButton::clicked, this, [this]() {
        m_dsSwapped = !m_dsSwapped;
        if (m_stage) m_stage->showGameStage(true, m_dsSwapped, m_activeShader);
        m_dsBottomCanvas->setSlice(m_dsSwapped ? CanvasSlice::TopHalf : CanvasSlice::BottomHalf);
        if (m_stage) m_stage->showToast(QStringLiteral("Screens Swapped"));
        m_dsQuickOverlay->hide();
        m_host->setPaused(false);
    });
    auto *shaderBtn = new QPushButton(QStringLiteral("Shader"), m_dsQuickOverlay);
    connect(shaderBtn, &QPushButton::clicked, this, [this]() {
        cycleActiveShader();
        m_dsQuickOverlay->hide();
        m_host->setPaused(false);
    });
    auto *resumeBtn = new QPushButton(QStringLiteral("▶ Resume"), m_dsQuickOverlay);
    resumeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    connect(resumeBtn, &QPushButton::clicked, this, [this]() {
        m_dsQuickOverlay->hide();
        m_host->setPaused(false);
    });
    auto *exitBtn = new QPushButton(QStringLiteral("✕ Exit Game"), m_dsQuickOverlay);
    exitBtn->setObjectName(QStringLiteral("DangerButton"));
    connect(exitBtn, &QPushButton::clicked, this, [this]() {
        m_dsQuickOverlay->hide();
        stopActiveGame();
    });
    r3->addWidget(swapBtn);
    r3->addWidget(shaderBtn);
    r3->addWidget(resumeBtn);
    r3->addWidget(exitBtn);
    oLay->addLayout(r3);
    m_dsQuickOverlay->hide();

    return m_dsContainer;
}

void RetroidDeckWindow::applyThemeAll() {
    const auto mode = (m_cfg.colorTheme == QLatin1String("softdark")) ? duoshared::ThemeMode::SoftDark : duoshared::ThemeMode::Midnight;
    const QString qss = duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoRetroid);
    setStyleSheet(qss);
    if (m_stage) {
        m_stage->setStyleSheet(qss);
        const SystemSpec *sys = m_lib->findSystem(m_activeSystemId);
        m_stage->applyAppearance(parseFrontendTheme(m_cfg.frontendTheme), m_cfg.colorTheme,
                                 sys ? sys->accentHex : QStringLiteral("#22D3EE"));
    }
    if (m_dsBottomCanvas)
        m_dsBottomCanvas->setBackgroundColor(canvasBgForTheme(m_cfg.colorTheme));
}

void RetroidDeckWindow::rebuildSystemChips() {
    for (QPushButton *b : m_sysChipBtns) {
        m_sysChipLayout->removeWidget(b);
        b->deleteLater();
    }
    m_sysChipBtns.clear();
    while (QLayoutItem *it = m_sysChipLayout->takeAt(0))
        delete it;

    auto addChip = [this](const QString &id, const QString &label, bool favMode, const QString &accentHex) {
        auto *btn = new QPushButton(label, this);
        btn->setCheckable(true);
        btn->setFixedHeight(36);
        const bool active = (!favMode && !m_favsOnly && m_activeSystemId == id) || (favMode && m_favsOnly);
        btn->setChecked(active);
        if (!accentHex.isEmpty()) {
            btn->setStyleSheet(QStringLiteral(
                "QPushButton { min-height: 32px; padding: 4px 12px; font-size: 13px; }"
                "QPushButton:checked { border: 2px solid %1; color: %1; }").arg(accentHex));
        } else {
            btn->setStyleSheet(QStringLiteral("QPushButton { min-height: 32px; padding: 4px 12px; font-size: 13px; }"));
        }
        connect(btn, &QPushButton::clicked, this, [this, id, favMode]() {
            selectSystem(id, favMode);
        });
        m_sysChipLayout->addWidget(btn);
        m_sysChipBtns.append(btn);
    };

    const int total = m_lib->allRoms().size();
    addChip(QStringLiteral("all"), QStringLiteral("All (%1)").arg(total), false, QStringLiteral("#22D3EE"));
    addChip(QStringLiteral("recent"), QStringLiteral("Recent"), false, QStringLiteral("#38BDF8"));
    addChip(QStringLiteral("all"), QStringLiteral("★ Favs"), true, QStringLiteral("#F59E0B"));

    for (const SystemSpec &sys : m_lib->systems()) {
        const int cnt = m_lib->romsForSystem(sys.id).size();
        const QString lbl = (cnt > 0) ? QStringLiteral("%1 (%2)").arg(sys.shortName).arg(cnt) : sys.shortName;
        addChip(sys.id, lbl, false, sys.accentHex);
    }
    m_sysChipLayout->addStretch(1);
}

void RetroidDeckWindow::selectSystem(const QString &systemId, bool favsOnly) {
    m_activeSystemId = systemId;
    m_favsOnly = favsOnly;
    rebuildSystemChips();
    refreshGameGrid();
}

void RetroidDeckWindow::cycleSystem(int delta) {
    QStringList ids = {QStringLiteral("all"), QStringLiteral("recent")};
    for (const SystemSpec &sys : m_lib->systems())
        ids.append(sys.id);
    int cur = ids.indexOf(m_activeSystemId);
    if (cur < 0) cur = 0;
    const int next = (cur + delta + ids.size()) % ids.size();
    selectSystem(ids.at(next), false);
}

void RetroidDeckWindow::refreshGameGrid() {
    const QString prevId = (m_gameList->currentRow() >= 0 && m_gameList->currentRow() < m_visibleRoms.size())
                               ? m_visibleRoms.at(m_gameList->currentRow()).id
                               : QString{};

    m_visibleRoms = m_lib->romsForSystem(m_activeSystemId, m_searchEdit ? m_searchEdit->text() : QString{}, m_favsOnly);
    const auto preset = parseFrontendTheme(m_cfg.frontendTheme);

    QSignalBlocker blk(m_gameList);
    m_gameList->clear();

    if (preset == FrontendThemePreset::EsdeCompact) {
        m_gameList->setViewMode(QListView::ListMode);
        m_gameList->setFlow(QListView::TopToBottom);
        m_gameList->setWrapping(false);
        m_gameList->setIconSize(QSize(40, 40));
        m_gameList->setGridSize(QSize());
        m_gameList->setSpacing(2);
    } else if (preset == FrontendThemePreset::IisuNostalgia) {
        m_gameList->setViewMode(QListView::IconMode);
        m_gameList->setFlow(QListView::LeftToRight);
        m_gameList->setWrapping(true);
        m_gameList->setIconSize(QSize(112, 76));
        m_gameList->setGridSize(QSize(148, 134));
        m_gameList->setSpacing(6);
    } else {
        // Cocoon Dual: tactile 4x2 cartridge tiles with clean 2-line title + [SYS] room
        m_gameList->setViewMode(QListView::IconMode);
        m_gameList->setFlow(QListView::LeftToRight);
        m_gameList->setWrapping(true);
        m_gameList->setIconSize(QSize(132, 76));
        m_gameList->setGridSize(QSize(182, 134));
        m_gameList->setSpacing(6);
    }

    int restoreRow = 0;
    for (int i = 0; i < m_visibleRoms.size(); ++i) {
        const RomEntry &r = m_visibleRoms.at(i);
        if (r.id == prevId)
            restoreRow = i;
        const SystemSpec *sys = m_lib->findSystem(r.systemId);
        const QString sysTag = sys ? sys->shortName : r.systemId.toUpper();

        QString label;
        if (preset == FrontendThemePreset::EsdeCompact) {
            label = QStringLiteral("%1%2  ·  %3  ·  %4")
                        .arg(r.favorite ? QStringLiteral("★ ") : QString{}, r.title, sysTag, formatPlayTime(r.playTimeSeconds));
        } else {
            label = QStringLiteral("%1%2\n[%3]").arg(r.favorite ? QStringLiteral("★ ") : QString{}, r.title, sysTag);
        }

        auto *item = new QListWidgetItem(label, m_gameList);
        const QSize iconSz = m_gameList->iconSize();
        QPixmap px = m_lib->loadScaledBoxArt(r, iconSz);
        if (!px.isNull()) {
            item->setIcon(QIcon(px));
        } else {
            item->setIcon(duoshared::placeholderCoverIcon(iconSz, 8));
        }
    }

    if (!m_visibleRoms.isEmpty()) {
        m_gameList->setCurrentRow(restoreRow);
        m_libStatusLabel->setText(QStringLiteral("%1 games").arg(m_visibleRoms.size()));
    } else {
        m_libStatusLabel->setText(QStringLiteral("0 games"));
    }
    onSelectedRomChanged();
}

void RetroidDeckWindow::onSelectedRomChanged() {
    const int row = m_gameList ? m_gameList->currentRow() : -1;
    const bool valid = (row >= 0 && row < m_visibleRoms.size());
    if (m_playBtn) m_playBtn->setEnabled(valid);
    if (m_favBtn) m_favBtn->setEnabled(valid);

    if (!valid) {
        if (m_stage && !m_stage->isShowingGame())
            m_stage->showEmptyShowcase(m_lib->findSystem(m_activeSystemId), m_lib->allRoms().size());
        return;
    }

    const RomEntry &rom = m_visibleRoms.at(row);
    const SystemSpec *sys = m_lib->findSystem(rom.systemId);
    if (m_favBtn)
        m_favBtn->setText(rom.favorite ? QStringLiteral("★ Fav") : QStringLiteral("☆ Fav"));

    if (m_stage && !m_stage->isShowingGame())
        m_stage->showBrowseShowcase(&rom, sys, RetroidLibrary::saveSlotsForRom(rom));
}

void RetroidDeckWindow::refreshCoresAndBios() {
    if (m_coreList) {
        const int prev = m_coreList->currentRow();
        m_coreList->clear();
        for (const CoreInfo &ci : m_lib->listKnownCores()) {
            const QString badge = (ci.sourceKind == QLatin1String("missing"))
                                      ? QStringLiteral("Not Installed")
                                      : QStringLiteral("✓ Installed");
            new QListWidgetItem(QStringLiteral("%1  [%2]  —  %3")
                                    .arg(ci.displayName, ci.systemIds, badge),
                                m_coreList);
        }
        if (m_coreList->count() > 0)
            m_coreList->setCurrentRow(std::clamp(prev, 0, m_coreList->count() - 1));
    }

    if (m_biosList) {
        m_biosList->clear();
        for (const BiosStatus &st : m_lib->verifyBiosFiles()) {
            QString mark;
            if (!st.found)
                mark = st.req.required ? QStringLiteral("✗ Missing") : QStringLiteral("○ Optional");
            else if (st.md5Match)
                mark = QStringLiteral("✓ Valid");
            else
                mark = QStringLiteral("⚠ Mismatch");
            new QListWidgetItem(QStringLiteral("[%1] %2  —  %3  (%4)")
                                    .arg(st.req.systemId.toUpper(), st.req.fileName, mark, st.req.description),
                                m_biosList);
        }
    }
}

void RetroidDeckWindow::refreshCompanionSlots() {
    const RomEntry *rom = m_lib->findRomById(m_activeRomId);
    if (!rom)
        return;
    const auto slots = RetroidLibrary::saveSlotsForRom(*rom);
    for (int i = 0; i < m_slotBtns.size() && i < slots.size(); ++i) {
        QPushButton *btn = m_slotBtns.at(i);
        const SaveSlotInfo &info = slots.at(i);
        if (info.exists) {
            QPixmap th;
            if (!info.thumbPath.isEmpty() && th.load(info.thumbPath))
                btn->setIcon(QIcon(th));
            else
                btn->setIcon(QIcon{});
            const QString ts = QDateTime::fromMSecsSinceEpoch(info.modifiedEpochMs).toString(QStringLiteral("HH:mm"));
            btn->setText(QStringLiteral("S%1\n%2").arg(i + 1).arg(ts));
        } else {
            btn->setIcon(QIcon{});
            btn->setText(QStringLiteral("Slot %1\nEmpty").arg(i + 1));
        }
    }
}

void RetroidDeckWindow::launchRom(const RomEntry &rom, const QString &explicitCoreOverride) {
    stopActiveGame();

    const SystemSpec *sysPtr = m_lib->findSystem(rom.systemId);
    const SystemSpec fallbackSys = sysPtr ? *sysPtr : m_lib->systems().first();

    QString corePath = explicitCoreOverride.isEmpty() ? m_lib->resolveCorePathForRom(rom) : explicitCoreOverride;
    const QString standalone = m_lib->resolveStandaloneBinaryForSystem(rom.systemId);
    const QString raBin = QStandardPaths::findExecutable(QStringLiteral("retroarch"));

    // 1. Dedicated native standalones (Dolphin, PPSSPP, Azahar) when installed & preferred
    if (fallbackSys.preferStandalone && !standalone.isEmpty() &&
        !standalone.endsWith(QLatin1String("retroarch")) && explicitCoreOverride.isEmpty()) {
        launchStandaloneEmulator(standalone, rom, fallbackSys);
        return;
    }
    // 2. 3D HW-Render libretro cores (N64, Dreamcast, PSP) -> RetroArch Turnip Vulkan 1.3 + Live UDP Companion Pod
    if (fallbackSys.prefersVulkanHw && !corePath.isEmpty() && !raBin.isEmpty() && explicitCoreOverride.isEmpty()) {
        launchRetroArchVulkan(corePath, rom, fallbackSys);
        return;
    }
    // 3. Native C++20 Embedded A73 LibretroHost (2D, GBA, SNES, NES, Genesis, PS1, Native Dual-Screen NDS!)
    if (!corePath.isEmpty()) {
        launchEmbeddedCore(corePath, rom, fallbackSys);
        return;
    }
    if (!standalone.isEmpty()) {
        launchStandaloneEmulator(standalone, rom, fallbackSys);
        return;
    }

    const QString msg = QStringLiteral("No core installed for %1").arg(fallbackSys.shortName);
    m_libStatusLabel->setText(msg);
    if (m_stage) m_stage->showToast(msg, 3200);
}

void RetroidDeckWindow::launchEmbeddedCore(const QString &corePath, const RomEntry &rom, const SystemSpec &sys) {
    m_activeRomId = rom.id;
    m_activeShader = parseShaderPreset(rom.shaderOverride.isEmpty() ? sys.defaultShader : rom.shaderOverride);
    m_dsSwapped = false;
    m_retroArchIpcActive = false;

    if (m_cfg.useDuoGamemode)
        toggleGamemodeHelper(true);

    m_host->setRewindEnabled(m_cfg.rewindEnabled);
    m_host->setAudioVolume(m_cfg.audioVolume);

    QString err;
    if (!m_host->loadGame(corePath, rom, sys, RetroidLibrary::biosDir(), RetroidLibrary::savesDir(), err)) {
        // Automatic fallback: if core required 3D HW render (OpenGL/Vulkan), hand off to RetroArch Turnip Vulkan 1.3!
        const bool needsHw = m_host->requestedHwRender();
        if (m_cfg.useDuoGamemode)
            toggleGamemodeHelper(false);
        if (needsHw && !QStandardPaths::findExecutable(QStringLiteral("retroarch")).isEmpty()) {
            launchRetroArchVulkan(corePath, rom, sys);
            return;
        }
        m_libStatusLabel->setText(err);
        if (m_stage) m_stage->showToast(err, 3200);
        return;
    }

    m_sessionTimer.start();
    if (m_inhibitor) m_inhibitor->setInhibited(true, QStringLiteral("DuoRetroid gameplay active"));
    m_telemetryTimer->start();

    m_header->setTabVisible(TabPlaying, true);
    m_header->setActiveTab(TabPlaying);
    m_tabStack->setCurrentIndex(TabPlaying);
    m_podTitleLabel->setText(rom.title);
    m_podShaderBtn->setText(QStringLiteral("🎨 %1").arg(shaderPresetLabel(m_activeShader)));
    {
        QSignalBlocker b1(m_podPauseBtn);
        m_podPauseBtn->setChecked(false);
        m_podPauseBtn->setText(QStringLiteral("⏸ Pause"));
        QSignalBlocker b2(m_podFfBtn);
        m_podFfBtn->setChecked(false);
    }
    refreshCompanionSlots();
    readTopScreenBrightness();

    if (m_stage) {
        m_stage->showGameStage(m_host->isDualScreenGame(), m_dsSwapped, m_activeShader);
        m_stage->showToast(QStringLiteral("▶ %1 (%2)").arg(rom.title, m_host->coreName()), 2000);
    }
    if (m_host->isDualScreenGame()) {
        m_dsBottomCanvas->setShaderPreset(m_activeShader);
        m_dsBottomCanvas->setSlice(CanvasSlice::BottomHalf);
        m_rootStack->setCurrentIndex(1);
    } else {
        m_rootStack->setCurrentIndex(0);
        resetInGameIdleTimer();
    }
}

void RetroidDeckWindow::sendRetroArchCmd(const QByteArray &cmd) {
    if (m_raUdp && m_retroArchIpcActive && !cmd.isEmpty())
        m_raUdp->writeDatagram(cmd, QHostAddress::LocalHost, 55355);
}

void RetroidDeckWindow::selectRetroArchSlot(int slot) {
    const int target = std::clamp(slot, 0, 5);
    while (m_raCurrentSlot < target) {
        sendRetroArchCmd(QByteArrayLiteral("STATE_SLOT_PLUS"));
        ++m_raCurrentSlot;
    }
    while (m_raCurrentSlot > target) {
        sendRetroArchCmd(QByteArrayLiteral("STATE_SLOT_MINUS"));
        --m_raCurrentSlot;
    }
}

void RetroidDeckWindow::launchRetroArchVulkan(const QString &corePath, const RomEntry &rom, const SystemSpec &sys) {
    const QString raBin = QStandardPaths::findExecutable(QStringLiteral("retroarch"));
    if (raBin.isEmpty()) {
        launchEmbeddedCore(corePath, rom, sys);
        return;
    }

    // Generate clean Turnip Vulkan 1.3 + UDP Companion Pod config under ~/.config/duostack/duoretroid/
    const QString raCfgPath = RetroidLibrary::configDir() + QStringLiteral("/retroarch_vulkan.cfg");
    const QString saveDir = RetroidLibrary::savesDir() + QLatin1Char('/') + sys.id;
    const QString stateDir = RetroidLibrary::statesDir() + QLatin1Char('/') + sys.id;
    QDir().mkpath(RetroidLibrary::configDir());
    QDir().mkpath(saveDir);
    QDir().mkpath(stateDir);

    const QString videoDriver = QFileInfo(corePath).baseName().contains(QLatin1String("citra"), Qt::CaseInsensitive)
                                    ? QStringLiteral("glcore")
                                    : QStringLiteral("vulkan");
    const QString raCoreOptDir = QDir::homePath() + QStringLiteral("/.config/retroarch/config");

    QSaveFile cf(raCfgPath);
    if (cf.open(QIODevice::WriteOnly | QIODevice::Text)) {
        const QString cfgText = QStringLiteral(
            "video_driver = \"%1\"\n"
            "audio_driver = \"pulse\"\n"
            "menu_driver = \"ozone\"\n"
            "video_fullscreen = \"true\"\n"
            "video_vsync = \"true\"\n"
            "network_cmd_enable = \"true\"\n"
            "network_cmd_port = \"55355\"\n"
            "savestate_auto_index = \"false\"\n"
            "state_slot = \"0\"\n"
            "rewind_enable = \"%2\"\n"
            "system_directory = \"%3\"\n"
            "rgui_config_directory = \"%4\"\n"
            "savefile_directory = \"%5\"\n"
            "savestate_directory = \"%6\"\n")
            .arg(videoDriver,
                 m_cfg.rewindEnabled ? QStringLiteral("true") : QStringLiteral("false"),
                 RetroidLibrary::biosDir(), raCoreOptDir, saveDir, stateDir);
        cf.write(cfgText.toUtf8());
        cf.commit();
    }

    m_activeRomId = rom.id;
    m_retroArchIpcActive = true;
    m_raCurrentSlot = 0;
    m_sessionTimer.start();
    if (m_inhibitor) m_inhibitor->setInhibited(true, QStringLiteral("DuoRetroid gameplay active"));
    m_telemetryTimer->start();

    auto *proc = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("TU_DEBUG"), QStringLiteral("noconform"));
    env.insert(QStringLiteral("MESA_SHADER_CACHE_MAX_SIZE"), QStringLiteral("2G"));
    if (QFileInfo::exists(QStringLiteral("/usr/share/vulkan/icd.d/10_freedreno_a610.json")))
        env.insert(QStringLiteral("VK_ICD_FILENAMES"), QStringLiteral("/usr/share/vulkan/icd.d/10_freedreno_a610.json"));
    proc->setProcessEnvironment(env);
    m_standaloneProc = proc;
    connect(proc, &QProcess::finished, this, [this, proc](int, QProcess::ExitStatus) {
        if (m_standaloneProc == proc)
            m_standaloneProc = nullptr;
        m_retroArchIpcActive = false;
        proc->deleteLater();
        stopActiveGame();
    });

    const QString gm = QStandardPaths::findExecutable(QStringLiteral("duo-gamemode"));
    QString program = raBin;
    QStringList args = {QStringLiteral("--config"), raCfgPath, QStringLiteral("-L"), corePath, rom.filePath};
    if (m_cfg.useDuoGamemode && !gm.isEmpty()) {
        args.prepend(program);
        program = gm;
    }

    m_header->setTabVisible(TabPlaying, true);
    m_header->setActiveTab(TabPlaying);
    m_tabStack->setCurrentIndex(TabPlaying);
    m_rootStack->setCurrentIndex(0);
    m_podTitleLabel->setText(rom.title);
    m_podShaderBtn->setText(QStringLiteral("🎨 Shader"));
    {
        QSignalBlocker b1(m_podPauseBtn);
        m_podPauseBtn->setChecked(false);
        m_podPauseBtn->setText(QStringLiteral("⏸ Pause"));
        QSignalBlocker b2(m_podFfBtn);
        m_podFfBtn->setChecked(false);
    }
    refreshCompanionSlots();
    readTopScreenBrightness();
    if (!sys.dualScreen)
        resetInGameIdleTimer();

    proc->start(program, args);
}

void RetroidDeckWindow::launchStandaloneEmulator(const QString &emuBin, const RomEntry &rom, const SystemSpec &sys) {
    m_activeRomId = rom.id;
    m_retroArchIpcActive = false;
    m_sessionTimer.start();
    if (m_inhibitor) m_inhibitor->setInhibited(true, QStringLiteral("DuoRetroid gameplay active"));
    m_telemetryTimer->start();

    auto *proc = new QProcess(this);
    m_standaloneProc = proc;
    connect(proc, &QProcess::finished, this, [this, proc](int, QProcess::ExitStatus) {
        if (m_standaloneProc == proc)
            m_standaloneProc = nullptr;
        proc->deleteLater();
        stopActiveGame();
    });

    const QString gm = QStandardPaths::findExecutable(QStringLiteral("duo-gamemode"));
    QString program = emuBin;
    QStringList args;
    const QString base = QFileInfo(emuBin).fileName().toLower();
    if (base.contains(QLatin1String("dolphin")))
        args = {QStringLiteral("-e"), rom.filePath};
    else
        args = {rom.filePath};

    if (m_cfg.useDuoGamemode && !gm.isEmpty()) {
        args.prepend(program);
        program = gm;
    }

    m_header->setTabVisible(TabPlaying, true);
    m_header->setActiveTab(TabPlaying);
    m_tabStack->setCurrentIndex(TabPlaying);
    m_rootStack->setCurrentIndex(0);
    m_podTitleLabel->setText(rom.title);
    if (!sys.dualScreen)
        resetInGameIdleTimer();

    proc->start(program, args);
}

void RetroidDeckWindow::stopActiveGame() {
    m_inGameIdleTimer->stop();
    m_telemetryTimer->stop();
    setDeckSleep(false);

    const bool hadHost = m_host && m_host->isRunning();
    const bool hadStandalone = m_standaloneProc && m_standaloneProc->state() != QProcess::NotRunning;

    if (hadHost)
        m_host->unloadGame();
    if (hadStandalone) {
        if (m_retroArchIpcActive) {
            sendRetroArchCmd(QByteArrayLiteral("QUIT"));
            m_standaloneProc->waitForFinished(800);
        }
        if (m_standaloneProc && m_standaloneProc->state() != QProcess::NotRunning) {
            m_standaloneProc->terminate();
            if (!m_standaloneProc->waitForFinished(1200))
                m_standaloneProc->kill();
        }
        m_standaloneProc = nullptr;
    }
    m_retroArchIpcActive = false;
    if ((hadHost || hadStandalone) && m_cfg.useDuoGamemode)
        toggleGamemodeHelper(false);

    if (!m_activeRomId.isEmpty() && m_sessionTimer.isValid()) {
        m_lib->recordPlaySession(m_activeRomId, std::max<qint64>(1, m_sessionTimer.elapsed() / 1000));
        m_sessionTimer.invalidate();
    }
    m_activeRomId.clear();

    if (m_inhibitor) m_inhibitor->setInhibited(false);
    if (m_dsQuickOverlay) m_dsQuickOverlay->hide();
    if (m_stage && m_stage->gameCanvas()) m_stage->gameCanvas()->clearFrame();
    if (m_dsBottomCanvas) m_dsBottomCanvas->clearFrame();

    m_rootStack->setCurrentIndex(0);
    m_header->setTabVisible(TabPlaying, false);
    m_header->setActiveTab(TabLibrary);
    m_tabStack->setCurrentIndex(TabLibrary);
    onSelectedRomChanged();
}

void RetroidDeckWindow::setDeckSleep(bool asleep) {
    if (m_deckAsleep == asleep)
        return;
    m_deckAsleep = asleep;
    if (asleep) {
        const int cur = duoshared::readBottomBacklight();
        if (cur > 30)
            m_savedBottomBacklight = cur;
        else if (m_savedBottomBacklight <= 30)
            m_savedBottomBacklight = 255;
        duoshared::acquireBottomBacklightDim(0);
        if (m_sleepShield) {
            m_sleepShield->setGeometry(rect());
            m_sleepShield->raise();
            m_sleepShield->show();
        }
    } else {
        if (m_sleepShield)
            m_sleepShield->hide();
        duoshared::releaseBottomBacklightDim(m_savedBottomBacklight > 30 ? m_savedBottomBacklight : 255);
    }
}

void RetroidDeckWindow::resetInGameIdleTimer() {
    if (m_cfg.autoDimBottomInGame &&
        (m_host->isRunning() || (m_standaloneProc && m_standaloneProc->state() != QProcess::NotRunning)) &&
        !m_host->isDualScreenGame()) {
        m_inGameIdleTimer->start(std::max(5, m_cfg.autoDimSeconds) * 1000);
    } else {
        m_inGameIdleTimer->stop();
    }
}

void RetroidDeckWindow::toggleDsQuickOverlay() {
    if (!m_dsQuickOverlay)
        return;
    const bool show = !m_dsQuickOverlay->isVisible();
    m_host->setPaused(show);
    if (show) {
        const int ow = std::max(360, width() - 96);
        const int oh = std::min(276, std::max(220, height() - 96));
        m_dsQuickOverlay->setGeometry(QRect((width() - ow) / 2, (height() - oh) / 2, ow, oh));
        m_dsQuickOverlay->raise();
        m_dsQuickOverlay->show();
    } else {
        m_dsQuickOverlay->hide();
    }
}

void RetroidDeckWindow::cycleActiveShader() {
    const int next = (static_cast<int>(m_activeShader) + 1) % 4;
    m_activeShader = static_cast<ShaderPreset>(next);
    if (m_stage && m_stage->gameCanvas())
        m_stage->gameCanvas()->setShaderPreset(m_activeShader);
    if (m_dsBottomCanvas)
        m_dsBottomCanvas->setShaderPreset(m_activeShader);
    if (m_podShaderBtn)
        m_podShaderBtn->setText(QStringLiteral("🎨 %1").arg(shaderPresetLabel(m_activeShader)));
    if (m_stage)
        m_stage->showToast(QStringLiteral("🎨 Shader: %1").arg(shaderPresetLabel(m_activeShader)));
}

void RetroidDeckWindow::handleHotkey(const QString &action) {
    if (action == QLatin1String("quick_menu")) {
        if (m_host->isDualScreenGame()) {
            toggleDsQuickOverlay();
        } else {
            setDeckSleep(false);
            resetInGameIdleTimer();
            m_host->setPaused(!m_host->isPaused());
            if (m_podPauseBtn) {
                QSignalBlocker b(m_podPauseBtn);
                m_podPauseBtn->setChecked(m_host->isPaused());
                m_podPauseBtn->setText(m_host->isPaused() ? QStringLiteral("▶ Resume") : QStringLiteral("⏸ Pause"));
            }
        }
    } else if (action == QLatin1String("save")) {
        m_host->saveState(m_selectedSlot);
    } else if (action == QLatin1String("load")) {
        m_host->loadState(m_selectedSlot);
    } else if (action == QLatin1String("ff")) {
        if (m_podFfBtn) m_podFfBtn->click();
    }
}

void RetroidDeckWindow::readTopScreenBrightness() {
    const int pct = duoshared::DuoStageGestureFilter::readTopScreenBrightnessPercent();
    if (pct > 0 && m_podBrightSlider) {
        QSignalBlocker b(m_podBrightSlider);
        m_podBrightSlider->setValue(std::clamp(pct, 5, 100));
        return;
    }
    QDBusInterface iface(QStringLiteral("org.kde.Solid.PowerManagement"),
                         QStringLiteral("/org/kde/Solid/PowerManagement/Actions/BrightnessControl"),
                         QStringLiteral("org.kde.Solid.PowerManagement.Actions.BrightnessControl"),
                         QDBusConnection::sessionBus());
    if (!iface.isValid())
        return;
    const QDBusReply<int> cur = iface.call(QStringLiteral("brightness"));
    const QDBusReply<int> mx = iface.call(QStringLiteral("brightnessMax"));
    if (cur.isValid() && mx.isValid() && mx.value() > 0 && m_podBrightSlider) {
        QSignalBlocker b(m_podBrightSlider);
        m_podBrightSlider->setValue(std::clamp(cur.value() * 100 / mx.value(), 5, 100));
    }
}

void RetroidDeckWindow::writeTopScreenBrightness(int percent) {
    if (duoshared::DuoStageGestureFilter::writeTopScreenBrightnessPercent(percent))
        return;
    QDBusInterface iface(QStringLiteral("org.kde.Solid.PowerManagement"),
                         QStringLiteral("/org/kde/Solid/PowerManagement/Actions/BrightnessControl"),
                         QStringLiteral("org.kde.Solid.PowerManagement.Actions.BrightnessControl"),
                         QDBusConnection::sessionBus());
    if (!iface.isValid())
        return;
    const QDBusReply<int> mx = iface.call(QStringLiteral("brightnessMax"));
    if (mx.isValid() && mx.value() > 0)
        iface.asyncCall(QStringLiteral("setBrightness"), std::max(1, (mx.value() * percent) / 100));
}

void RetroidDeckWindow::updateTelemetryStrip() {
    if (!m_podTelemetryLabel)
        return;
    const int tCpu = readThermalMilliC("/sys/class/thermal/thermal_zone3/temp") / 1000;
    const int gpuMhz = readGpuMhz();
    if (m_retroArchIpcActive) {
        m_podTelemetryLabel->setText(QStringLiteral("Active · CPU %1°C · GPU %2 MHz")
                                         .arg(tCpu)
                                         .arg(gpuMhz));
        return;
    }
    const HostFrameStats st = m_host ? m_host->latestStats() : HostFrameStats{};
    const double fps = (st.fps > 0.1) ? st.fps : m_lastFps;
    m_podTelemetryLabel->setText(QStringLiteral("%1 fps · CPU %2°C · GPU %3 MHz")
                                     .arg(fps, 0, 'f', 1)
                                     .arg(tCpu)
                                     .arg(gpuMhz));
}

void RetroidDeckWindow::updateHeaderTelemetry() {
    if (!m_header)
        return;
    m_header->setUserText(duoshared::readDeviceTelemetry());
}

void RetroidDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    Q_UNUSED(assignment);
    updateHeaderTelemetry();
}

void RetroidDeckWindow::closeEvent(QCloseEvent *event) {
    if (m_deckAsleep)
        setDeckSleep(false);
    stopActiveGame();
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void RetroidDeckWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (m_sleepShield && m_sleepShield->isVisible())
        m_sleepShield->setGeometry(rect());
    if (m_dsQuickOverlay && m_dsQuickOverlay->isVisible()) {
        const int ow = std::max(360, width() - 96);
        const int oh = std::min(276, std::max(220, height() - 96));
        m_dsQuickOverlay->setGeometry(QRect((width() - ow) / 2, (height() - oh) / 2, ow, oh));
    }
}

void RetroidDeckWindow::handleKeyInput(int qtKey, bool pressed) {
    if (!m_host->isRunning())
        return;
    switch (qtKey) {
    case Qt::Key_Up:        m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_UP, pressed); break;
    case Qt::Key_Down:      m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_DOWN, pressed); break;
    case Qt::Key_Left:      m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_LEFT, pressed); break;
    case Qt::Key_Right:     m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_RIGHT, pressed); break;
    case Qt::Key_Z:         m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_B, pressed); break;
    case Qt::Key_X:         m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_A, pressed); break;
    case Qt::Key_A:         m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_Y, pressed); break;
    case Qt::Key_S:         m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_X, pressed); break;
    case Qt::Key_Q:         m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_L, pressed); break;
    case Qt::Key_W:         m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_R, pressed); break;
    case Qt::Key_Return:    m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_START, pressed); break;
    case Qt::Key_Shift:     m_host->setButtonState(RETRO_DEVICE_ID_JOYPAD_SELECT, pressed); break;
    default: break;
    }
}

bool RetroidDeckWindow::eventFilter(QObject *watched, QEvent *event) {
    // First-tap wake on IPS sleep shield: wake deck cleanly AND swallow click so no Pod button fires accidentally!
    if (m_deckAsleep && (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::TouchBegin)) {
        if (watched == m_sleepShield || (qobject_cast<QWidget *>(watched) && isAncestorOf(qobject_cast<QWidget *>(watched)))) {
            setDeckSleep(false);
            resetInGameIdleTimer();
            return true;
        }
    }

    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::TouchBegin) {
        if (qobject_cast<QWidget *>(watched) && isAncestorOf(qobject_cast<QWidget *>(watched)))
            resetInGameIdleTimer();
    }

    if (m_host->isRunning() && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        auto *ke = static_cast<QKeyEvent *>(event);
        if (!ke->isAutoRepeat()) {
            if (event->type() == QEvent::KeyPress && ke->key() == Qt::Key_Escape) {
                handleHotkey(QStringLiteral("quick_menu"));
                return true;
            }
            handleKeyInput(ke->key(), event->type() == QEvent::KeyPress);
        }
    }
    return QWidget::eventFilter(watched, event);
}

} // namespace duoretroid
