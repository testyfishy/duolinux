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
#include <QProgressBar>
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
#include <QWindow>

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

int readCpuA73Mhz() {
    const int khz = readSysIntFile(QStringLiteral("/sys/devices/system/cpu/cpu4/cpufreq/scaling_cur_freq"));
    if (khz > 0)
        return khz / 1000;
    return readSysIntFile(QStringLiteral("/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq")) / 1000;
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

void readRamUsedTotalMb(int &usedMb, int &totalMb) {
    usedMb = 0;
    totalMb = 0;
    QFile f(QStringLiteral("/proc/meminfo"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    qint64 memTotalKb = 0;
    qint64 memAvailKb = 0;
    const QByteArray raw = f.readAll();
    for (const QByteArray &line : raw.split('\n')) {
        if (line.startsWith("MemTotal:"))
            memTotalKb = line.mid(9).trimmed().split(' ').first().toLongLong();
        else if (line.startsWith("MemAvailable:"))
            memAvailKb = line.mid(13).trimmed().split(' ').first().toLongLong();
    }
    totalMb = static_cast<int>(memTotalKb / 1024LL);
    usedMb = static_cast<int>(std::max<qint64>(0, memTotalKb - memAvailKb) / 1024LL);
}

QColor canvasBgForTheme(const QString &colorTheme) {
    const QString k = colorTheme.trimmed().toLower();
    if (k == QLatin1String("midnight") || k == QLatin1String("dark"))
        return QColor(15, 23, 42); // Crisp Midnight Slate IPS
    return QColor(22, 25, 34); // IPS-friendly Soft Dark
}

void invokeGamemodeCtl(bool on) {
    const QString helper = QStringLiteral("/usr/local/sbin/duo-gamemode-ctl");
    if (!QFileInfo::exists(helper))
        return;
    QProcess::startDetached(QStringLiteral("sudo"),
                            {QStringLiteral("-n"), helper, on ? QStringLiteral("on") : QStringLiteral("off")});
}

} // namespace

// ---------------------------------------------------------------------------
// FrameTimeGraphWidget (Horizontal Live Anti-Aliased Frame-Time Graph in ms)
// ---------------------------------------------------------------------------

FrameTimeGraphWidget::FrameTimeGraphWidget(QWidget *parent)
    : QWidget(parent) {
    setMinimumHeight(96);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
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
    if (changed && isVisible()) {
        if (!m_repaintClock.isValid() || m_repaintClock.elapsed() >= 500) {
            m_repaintClock.restart();
            update();
        }
    }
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
    return QSize(760, 102);
}

QSize FrameTimeGraphWidget::minimumSizeHint() const {
    return QSize(320, 96);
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
    p.drawRoundedRect(outer, 10.0, 10.0);

    // Header strip: title on left, crisp inline Now / Avg / p99 stats on right
    const QRectF hdrRect(outer.left() + 10.0, outer.top() + 4.0, outer.width() - 20.0, 18.0);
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

    // Plot region with crisp right-side axis margin for 16.7ms / 33.3ms target guides
    const QRectF plot(outer.left() + 10.0, hdrRect.bottom() + 3.0,
                      std::max(40.0, outer.width() - 76.0),
                      std::max(32.0, outer.height() - 31.0));
    const double maxMs = scaleMaxMs();

    auto yForMs = [&](double ms) -> double {
        const double clamped = std::clamp(ms, 0.0, maxMs);
        return plot.bottom() - (clamped / maxMs) * plot.height();
    };

    p.setBrush(softDark ? QColor(14, 18, 28, 175) : QColor(7, 11, 20, 185));
    p.setPen(QPen(QColor(30, 41, 59, 140), 1.0));
    p.drawRoundedRect(plot, 6.0, 6.0);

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
        p.drawText(QRectF(plot.right() + 5.0, y - 7.0, 60.0, 14.0), Qt::AlignLeft | Qt::AlignVCenter, label);
    };

    drawGuide(16.7, QStringLiteral("16.7·60"), QColor(34, 197, 94, 95), QColor(QStringLiteral("#4ADE80")));
    drawGuide(33.3, QStringLiteral("33.3·30"), QColor(245, 158, 11, 95), QColor(QStringLiteral("#FBBF24")));
    p.setPen(QColor(QStringLiteral("#64748B")));
    p.drawText(QRectF(plot.right() + 5.0, plot.top() - 2.0, 60.0, 13.0), Qt::AlignLeft | Qt::AlignTop,
               maxMs > 55.0 ? QStringLiteral("66.7ms") : QStringLiteral("50.0ms"));
    p.drawText(QRectF(plot.right() + 5.0, plot.bottom() - 12.0, 60.0, 13.0), Qt::AlignLeft | Qt::AlignBottom,
               QStringLiteral("0ms"));

    if (m_samples.empty())
        return;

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

        for (int i = 1; i < pts.size(); ++i) {
            const double v0 = m_samples[static_cast<std::size_t>(i - 1)];
            const double v1 = m_samples[static_cast<std::size_t>(i)];
            const QColor segCol = colorForMs(std::max(v0, v1));
            QPen segPen(segCol, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
            p.setPen(segPen);
            p.drawLine(pts[i - 1], pts[i]);
        }
    }

    const QPointF &lastPt = pts.last();
    const QColor dotCol = colorForMs(curMs);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(dotCol.red(), dotCol.green(), dotCol.blue(), 75));
    p.drawEllipse(lastPt, 5.5, 5.5);
    p.setBrush(dotCol);
    p.drawEllipse(lastPt, 2.8, 2.8);
    p.restore();
}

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

    m_summaryLabel = new QLabel(m_heroCard);
    m_summaryLabel->setWordWrap(true);
    m_summaryLabel->setMaximumHeight(68);
    m_summaryLabel->setStyleSheet(QStringLiteral(
        "color: #94A3B8; font-size: 13px; line-height: 1.35; background: transparent; border: none;"));
    m_summaryLabel->hide();

    m_engineSpecLabel = new QLabel(m_heroCard);
    m_engineSpecLabel->setWordWrap(true);
    m_engineSpecLabel->setStyleSheet(QStringLiteral(
        "color: #67E8F9; background: rgba(14,116,144,0.18); border: 1px solid rgba(34,211,238,0.35);"
        "border-radius: 10px; padding: 8px 14px; font-size: 13px; font-weight: 700;"));
    m_engineSpecLabel->hide();

    m_dlProgressBar = new QProgressBar(m_heroCard);
    m_dlProgressBar->setRange(0, 100);
    m_dlProgressBar->setFixedHeight(24);
    m_dlProgressBar->setTextVisible(true);
    m_dlProgressBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background: rgba(15,23,42,0.85); color: #F8FAFC; border: 1px solid #22D3EE; border-radius: 8px; text-align: center; font-size: 12px; font-weight: 700; }"
        "QProgressBar::chunk { background: qlineargradient(x1:0, y1:0, x2:1, y2:0, stop:0 #06B6D4, stop:1 #22D3EE); border-radius: 6px; }"));
    m_dlProgressBar->hide();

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
    infoCol->addWidget(m_summaryLabel);
    infoCol->addWidget(m_engineSpecLabel);
    infoCol->addWidget(m_dlProgressBar);
    infoCol->addStretch(1);
    infoCol->addWidget(m_slotsStrip);
    hLay->addLayout(infoCol, 1);

    bLay->addWidget(m_heroCard, 1);
    m_rootStack->addWidget(m_browsePage);

    // Page 1: Full-Bleed 60 Hz OpenGL ES Gameplay Stage (DSI-1: swapInterval=1 for 1:1 hardware Wayland VBlank!)
    m_gameCanvas = new RetroGlCanvas(this, 1);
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
                                            const QVector<SaveSlotInfo> &slots,
                                            const RommDownloadJob *activeJob) {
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
    QStringList parts;
    if (rom->systemId == QLatin1String("ports")) {
        const PortSpec spec = PortManager::findPortSpecForRom(*rom);
        const PortSettings ps = m_lib ? m_lib->config().portSettings.value(spec.slug) : PortSettings{};
        if (!spec.runtimeTag.isEmpty())
            parts.append(QStringLiteral("Runtime: r36s %1").arg(spec.runtimeTag));
        if (!rom->installedLocally) {
            parts.append(QStringLiteral("☁ RomM Cloud"));
            if (rom->hasMultipleFiles)
                parts.append(QStringLiteral("Multi-File"));
        } else {
            const PortExeMatchResult m = PortManager::resolvePortExecutable(PortManager::resolvePortRootDir(*rom), spec);
            if (m.ok)
                parts.append(QStringLiteral("✓ %1 Verified").arg(m.edition));
            else
                parts.append(QStringLiteral("⚠ %1").arg(m.errorMessage.left(42)));
        }
        const QString beLbl = (ps.graphicsBackend == QLatin1String("gles20")) ? QStringLiteral("GLES 2.0")
                              : (ps.graphicsBackend == QLatin1String("vulkan") ? QStringLiteral("Vulkan/GLES 3.2")
                                                                               : QStringLiteral("GLES 3.2"));
        parts.append(QStringLiteral("%1 · %2% · %3 FPS").arg(beLbl).arg(ps.renderScalePercent).arg(ps.fpsCap));
    } else if (!rom->playableOnDevice) {
        parts.append(QStringLiteral("Browse / Download Only on SM6125"));
    } else if (!rom->installedLocally) {
        parts.append(QStringLiteral("☁ RomM Cloud"));
        if (rom->hasMultipleFiles)
            parts.append(QStringLiteral("Multi-File"));
    } else {
        if (rom->rommId > 0)
            parts.append(QStringLiteral("☁ RomM Synced"));
        if (m_lib) {
            const QString corePath = m_lib->resolveCorePathForRom(*rom);
            const QString standalone = m_lib->resolveStandaloneBinaryForSystem(rom->systemId);
            if (corePath.isEmpty() && standalone.isEmpty()) {
                parts.append(QStringLiteral("Core not installed"));
            } else {
                if (sys && sys->dualScreen)
                    parts.append(QStringLiteral("Dual Screen"));
                parts.append(QStringLiteral("Shader: %1").arg(shaderLbl));
            }
        }
    }
    specLine = parts.join(QStringLiteral(" · "));
    if (m_engineSpecLabel) {
        m_engineSpecLabel->setText(specLine);
        m_engineSpecLabel->setVisible(!specLine.isEmpty());
    }

    QStringList meta;
    if (rom->installedLocally)
        meta.append(formatPlayTime(rom->playTimeSeconds));
    else
        meta.append(QStringLiteral("Cloud Catalog"));
    if (rom->fileSizeBytes > 0)
        meta.append(formatBytes(rom->fileSizeBytes));
    if (!rom->regions.isEmpty())
        meta.append(rom->regions.join(QStringLiteral(", ")));
    if (!rom->genres.isEmpty())
        meta.append(rom->genres.mid(0, 2).join(QStringLiteral(" / ")));
    m_metaLabel->setText(meta.join(QStringLiteral("  ·  ")));

    if (m_summaryLabel) {
        QString sum = rom->summary.simplified();
        if (sum.size() > 210)
            sum = sum.left(207) + QStringLiteral("...");
        m_summaryLabel->setText(sum);
        m_summaryLabel->setVisible(!sum.isEmpty());
    }

    if (m_dlProgressBar) {
        if (activeJob && (activeJob->state == RommDownloadState::Downloading ||
                          activeJob->state == RommDownloadState::Queued ||
                          activeJob->state == RommDownloadState::Paused ||
                          activeJob->state == RommDownloadState::Verifying)) {
            m_dlProgressBar->setValue(activeJob->progressPercent());
            const QString spd = (activeJob->speedBps > 1024.0)
                                    ? QStringLiteral(" · %1/s").arg(formatBytes(static_cast<qint64>(activeJob->speedBps)))
                                    : QString{};
            const QString fileTag = (activeJob->totalFileCount > 1)
                                        ? QStringLiteral(" (file %1/%2)").arg(std::min(activeJob->currentFileIndex + 1, activeJob->totalFileCount)).arg(activeJob->totalFileCount)
                                        : QString{};
            m_dlProgressBar->setFormat(QStringLiteral("%1 %p%%2%3")
                                           .arg(rommDownloadStateLabel(activeJob->state), fileTag, spd));
            m_dlProgressBar->show();
        } else {
            m_dlProgressBar->hide();
        }
    }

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
    if (rom->systemId == QLatin1String("ports"))
        m_slotsStrip->hide();
    else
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
    if (m_summaryLabel)
        m_summaryLabel->hide();
    if (m_engineSpecLabel)
        m_engineSpecLabel->hide();
    if (m_dlProgressBar)
        m_dlProgressBar->hide();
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
    m_rommStore.open(RetroidLibrary::rommStateDbPath());
    m_rommClient = new RommClient(this);
    m_rommDownloads = new RommDownloadManager(m_rommClient, &m_rommStore, this);
    m_rommSync = new RommSyncManager(m_rommClient, &m_rommStore, this);
    m_raUdp = new QUdpSocket(this);

    m_inGameIdleTimer = new QTimer(this);
    m_inGameIdleTimer->setSingleShot(true);
    connect(m_inGameIdleTimer, &QTimer::timeout, this, [this]() {
        if (m_cfg.autoDimBottomInGame &&
            (m_host->isRunning() || (m_standaloneProc && m_standaloneProc->state() != QProcess::NotRunning)) &&
            !isActiveGameDualScreen()) {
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
    // Ensure DP-1 secondary window uses swapInterval=0 so Companion Pod & dirty DS bottom updates
    // NEVER block Qt's GUI thread waiting on DP-1's out-of-phase Wayland VBlank (keeps DSI-1 locked 1:1 at 60 Hz!)
    setAttribute(Qt::WA_NativeWindow, true);
    (void)winId();
    if (QWindow *wh = windowHandle()) {
        QSurfaceFormat deckFmt = QSurfaceFormat::defaultFormat();
        deckFmt.setSwapInterval(0);
        wh->setFormat(deckFmt);
    }
    applyThemeAll();
    applyTelemetryVisibility();
    qApp->installEventFilter(this);

    // Wire DSI-1 hardware Wayland VBlank (QOpenGLWidget::frameSwapped) directly to LibretroHost pacing!
    if (m_stage && m_stage->gameCanvas()) {
        connect(m_stage->gameCanvas(), &RetroGlCanvas::vblankSwapped, this,
                [this](qint64 monoNs, quint64 paintedSeq) {
                    if (m_host)
                        m_host->notifyVBlank(static_cast<int64_t>(monoNs), static_cast<uint64_t>(paintedSeq));
                },
                Qt::DirectConnection);
    }

    // Wire LibretroHost -> Top & Bottom Zero-Copy OpenGL ES Canvases (0 extra memcpy across screens!)
    connect(m_host, &LibretroHost::framePacketReady, this,
            [this](std::shared_ptr<const duoretroid::FramePacket> pkt) {
                if (!pkt)
                    return;
                if (m_stage && m_stage->gameCanvas()) {
                    if (m_stage->gameCanvas()->vblankPumpEnabled())
                        m_stage->gameCanvas()->stageFramePacket(pkt);
                    else
                        m_stage->gameCanvas()->presentFrame(pkt);
                }
                if (pkt->dualScreen) {
                    RetroGlCanvas *bcv = ensureDsBottomCanvas();
                    if (bcv) {
                        if (m_rootStack->currentIndex() != 1) {
                            bcv->setShaderPreset(m_activeShader);
                            bcv->setSlice(m_dsSwapped ? CanvasSlice::TopHalf : CanvasSlice::BottomHalf);
                            bcv->forceNextUpload(2);
                            m_rootStack->setCurrentIndex(1);
                            if (m_stage) m_stage->showGameStage(true, m_dsSwapped, m_activeShader);
                        }
                        bcv->presentFrame(pkt);
                        m_host->updateDp1Counters(bcv->presentedFrames(), bcv->skippedFrames());
                    }
                }
            },
            Qt::QueuedConnection);
    connect(m_host, &LibretroHost::frameTimesReady, this,
            &RetroidDeckWindow::pushFrameTimeSamples,
            Qt::QueuedConnection);
    connect(m_host, &LibretroHost::statsUpdated, this, [this](double fps, double frameMs) {
        m_lastFps = fps;
        m_lastFrameMs = frameMs;
    });
    connect(m_host, &LibretroHost::stateSaved, this, [this](int slot, const QString &) {
        if (m_stage) m_stage->showToast(QStringLiteral("💾 Saved State Slot %1").arg(slot + 1));
        if (m_cfg.uiHaptics) duoshared::DuoHaptics::instance().playTick();
        refreshCompanionSlots();
    });
    connect(m_host, &LibretroHost::stateLoaded, this, [this](int slot) {
        if (m_dsBottomCanvas) m_dsBottomCanvas->forceNextUpload(2);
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
        // Never hijack gamepad buttons while a standalone emulator or recompiled port is running!
        if ((m_standaloneProc && m_standaloneProc->state() != QProcess::NotRunning) || m_portPlayingActive)
            return;
        if (m_tabStack && m_tabStack->currentIndex() != TabLibrary)
            return;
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

    // Wire RomM Download & Sync signals
    connect(m_rommDownloads, &RommDownloadManager::jobsChanged, this, [this]() {
        refreshDownloadsList();
        refreshGameGrid();
        onSelectedRomChanged();
    });
    connect(m_rommDownloads, &RommDownloadManager::jobProgress, this, [this](const QString &, int romId, int, double) {
        refreshDownloadsList();
        const int row = m_gameList ? m_gameList->currentRow() : -1;
        if (row >= 0 && row < m_visibleRoms.size() && m_visibleRoms.at(row).rommId == romId)
            onSelectedRomChanged();
    });
    connect(m_rommDownloads, &RommDownloadManager::jobCompleted, this, [this](const QString &, int romId, const QString &destPath) {
        m_lib->rescanRoms();
        // Ensure downloaded local ROM is linked to rommId even if filename differed
        for (const RomEntry &r : m_lib->allRoms()) {
            if (r.installedLocally && r.filePath == destPath && r.rommId <= 0) {
                m_lib->linkLocalRomToRommId(r.id, romId);
                break;
            }
        }
        if (m_stage) m_stage->showToast(QStringLiteral("✓ Download installed"), 2500);
        refreshDownloadsList();
    });
    connect(m_rommDownloads, &RommDownloadManager::jobFailed, this, [this](const QString &, int, const QString &err) {
        if (m_dlStatusLabel) m_dlStatusLabel->setText(QStringLiteral("✗ ") + err);
        if (m_libStatusLabel) m_libStatusLabel->setText(QStringLiteral("Download: ") + err);
    });
    connect(m_rommDownloads, &RommDownloadManager::romEvicted, this, [this](int) {
        m_lib->rescanRoms();
        refreshDownloadsList();
        if (m_stage) m_stage->showToast(QStringLiteral("🗑 Evicted local ROM (cloud & saves kept)"), 2400);
    });
    connect(m_rommSync, &RommSyncManager::offlineModeChanged, this, [this](bool, int) {
        updateOfflineBanner();
    });
    connect(m_rommSync, &RommSyncManager::pendingQueueChanged, this, [this](int) {
        updateOfflineBanner();
    });
    connect(m_rommSync, &RommSyncManager::syncStatusMessage, this, [this](const QString &msg) {
        if (m_libStatusLabel) m_libStatusLabel->setText(msg);
        if (m_stage) m_stage->showToast(msg, 2400);
    });
    connect(m_rommSync, &RommSyncManager::deviceIdAssigned, this, [this](const QString &devId) {
        m_cfg.romm.deviceId = devId;
        m_lib->setConfig(m_cfg);
    });
    m_rommSync->setEmulatorResolver([this](const RomEntry &rom) -> QString {
        const QString corePath = m_lib->resolveCorePathForRom(rom);
        if (!corePath.isEmpty())
            return QFileInfo(corePath).baseName();
        const QString standalone = m_lib->resolveStandaloneBinaryForSystem(rom.systemId);
        if (!standalone.isEmpty())
            return QFileInfo(standalone).baseName();
        return QStringLiteral("libretro");
    });
    m_rommSync->setConflictResolver([this](const RommSyncOperation &op,
                                           const QString &localPath,
                                           qint64 localBytes,
                                           const QString &localUpdatedIso) -> SyncConflictChoice {
        QDialog dlg(this);
        dlg.setWindowTitle(QStringLiteral("Save Conflict"));
        dlg.resize(std::min(560, std::max(400, width() - 80)), 230);
        const auto mode = (m_cfg.colorTheme == QLatin1String("softdark"))
                              ? duoshared::ThemeMode::SoftDark : duoshared::ThemeMode::Midnight;
        dlg.setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoRetroid));
        auto *l = new QVBoxLayout(&dlg);
        l->setContentsMargins(16, 14, 16, 14);
        l->setSpacing(10);
        auto *hdr = new QLabel(QStringLiteral("Save Conflict: %1").arg(op.fileName), &dlg);
        hdr->setStyleSheet(QStringLiteral("color: #F8FAFC; font-size: 16px; font-weight: 800;"));
        auto *body = new QLabel(
            QStringLiteral("Local: %1 (%2, %3)\nServer: %4\n\nExisting local save is always backed up before overwrite.")
                .arg(QFileInfo(localPath).fileName(), formatBytes(localBytes), localUpdatedIso, op.serverUpdatedAt),
            &dlg);
        body->setWordWrap(true);
        body->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 12px;"));
        l->addWidget(hdr);
        l->addWidget(body, 1);
        SyncConflictChoice choice = SyncConflictChoice::Skip;
        auto *row = new QHBoxLayout();
        auto *srvBtn = new QPushButton(QStringLiteral("Use Server Save"), &dlg);
        srvBtn->setObjectName(QStringLiteral("PrimaryButton"));
        srvBtn->setMinimumHeight(40);
        auto *locBtn = new QPushButton(QStringLiteral("Keep Local Save"), &dlg);
        locBtn->setMinimumHeight(40);
        auto *skipBtn = new QPushButton(QStringLiteral("Skip"), &dlg);
        skipBtn->setMinimumHeight(40);
        connect(srvBtn, &QPushButton::clicked, &dlg, [&]() { choice = SyncConflictChoice::UseServer; dlg.accept(); });
        connect(locBtn, &QPushButton::clicked, &dlg, [&]() { choice = SyncConflictChoice::KeepLocal; dlg.accept(); });
        connect(skipBtn, &QPushButton::clicked, &dlg, [&]() { choice = SyncConflictChoice::Skip; dlg.reject(); });
        row->addWidget(srvBtn, 1);
        row->addWidget(locBtn, 1);
        row->addWidget(skipBtn);
        l->addLayout(row);
        dlg.exec();
        return choice;
    });

    reconfigureRomm();
    m_lib->rescanRoms();
    refreshCoresAndBios();
    refreshDownloadsList();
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
        if (id == TabCores) {
            refreshCoresAndBios();
            refreshDownloadsList();
        }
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

    // Dark IPS Backlight-Off Wake Shield (backlight driven to 0/255 when active)
    m_sleepShield = new QWidget(this);
    m_sleepShield->setStyleSheet(QStringLiteral("background-color: #0B1120;"));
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

    // Row 2: Compact Filter (All | Local | RomM | Ports) + Search + Sync/Scan
    auto *searchRow = new QHBoxLayout();
    searchRow->setSpacing(6);
    m_sourceFilterBtn = new QPushButton(QStringLiteral("All"), pane);
    m_sourceFilterBtn->setFixedSize(64, 36);
    m_sourceFilterBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 2px 6px; font-size: 12px; font-weight: 700; }"));
    connect(m_sourceFilterBtn, &QPushButton::clicked, this, [this]() {
        const int next = (static_cast<int>(m_sourceFilter) + 1) % 4;
        m_sourceFilter = static_cast<LibrarySourceFilter>(next);
        static const char *kLabels[] = {"All", "Local", "RomM", "Ports"};
        m_sourceFilterBtn->setText(QString::fromLatin1(kLabels[next]));
        if (m_sourceFilter == LibrarySourceFilter::Ports &&
            m_activeSystemId != QLatin1String("all") && m_activeSystemId != QLatin1String("ports")) {
            m_activeSystemId = QStringLiteral("ports");
            rebuildSystemChips();
        }
        refreshGameGrid();
    });

    m_searchEdit = new QLineEdit(pane);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search games..."));
    m_searchEdit->setFixedHeight(36);
    connect(m_searchEdit, &QLineEdit::textChanged, this, [this]() { refreshGameGrid(); });

    auto *oskBtn = new QPushButton(QStringLiteral("⌨"), pane);
    oskBtn->setFixedSize(40, 36);
    connect(oskBtn, &QPushButton::clicked, this, [this]() {
        m_searchEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    m_rommSyncBtn = new QPushButton(QStringLiteral("☁ Sync"), pane);
    m_rommSyncBtn->setFixedHeight(36);
    m_rommSyncBtn->setVisible(m_cfg.romm.enabled);
    connect(m_rommSyncBtn, &QPushButton::clicked, this, [this]() {
        syncRommCatalog(false);
        if (m_rommSync && m_rommSync->pendingQueueCount() > 0)
            m_rommSync->flushPendingQueue();
    });
    auto *scanBtn = new QPushButton(QStringLiteral("↻ Scan"), pane);
    scanBtn->setFixedHeight(36);
    connect(scanBtn, &QPushButton::clicked, this, [this]() {
        const int n = m_lib->rescanRoms();
        m_libStatusLabel->setText(QStringLiteral("%1 games").arg(n));
    });
    auto *scrapeBtn = new QPushButton(QStringLiteral("🎨"), pane);
    scrapeBtn->setFixedSize(40, 36);
    scrapeBtn->setToolTip(QStringLiteral("Fetch Missing Box Art"));
    connect(scrapeBtn, &QPushButton::clicked, this, [this]() {
        m_lib->scrapeMissingForSystem(m_activeSystemId);
    });

    searchRow->addWidget(m_sourceFilterBtn);
    searchRow->addWidget(m_searchEdit, 1);
    searchRow->addWidget(oskBtn);
    searchRow->addWidget(m_rommSyncBtn);
    searchRow->addWidget(scrapeBtn);
    searchRow->addWidget(scanBtn);
    lay->addLayout(searchRow);

    // Non-intrusive Offline Mode status pill (hidden when online & queue empty)
    m_offlineBanner = new QFrame(pane);
    m_offlineBanner->setFixedHeight(26);
    m_offlineBanner->setStyleSheet(QStringLiteral(
        "QFrame { background: rgba(245,158,11,0.16); border: 1px solid rgba(245,158,11,0.55); border-radius: 7px; }"));
    auto *obLay = new QHBoxLayout(m_offlineBanner);
    obLay->setContentsMargins(8, 1, 6, 1);
    obLay->setSpacing(6);
    m_offlineBannerLabel = new QLabel(QStringLiteral("Offline Mode"), m_offlineBanner);
    m_offlineBannerLabel->setStyleSheet(QStringLiteral("color: #FBBF24; font-size: 11px; font-weight: 700; border: none; background: transparent;"));
    m_offlineRetryBtn = new QPushButton(QStringLiteral("Retry"), m_offlineBanner);
    m_offlineRetryBtn->setFixedHeight(20);
    m_offlineRetryBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 18px; padding: 0px 8px; font-size: 11px; }"));
    connect(m_offlineRetryBtn, &QPushButton::clicked, this, [this]() {
        if (m_rommSync) m_rommSync->checkReconnectNow();
    });
    obLay->addWidget(m_offlineBannerLabel, 1);
    obLay->addWidget(m_offlineRetryBtn);
    m_offlineBanner->hide();
    lay->addWidget(m_offlineBanner);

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
    connect(m_gameList, &QListWidget::itemActivated, this, [this](QListWidgetItem *) {
        triggerPrimaryActionForSelectedRom();
    });
    lay->addWidget(m_gameList, 1);

    // Row 4: Slim Bottom Action Bar (strictly inside 800x520)
    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(6);
    m_libStatusLabel = new QLabel(QStringLiteral("Ready"), pane);
    m_libStatusLabel->setObjectName(QStringLiteral("SecondaryText"));

    m_evictBtn = new QPushButton(QStringLiteral("🗑 Evict"), pane);
    m_evictBtn->setFixedHeight(34);
    m_evictBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 3px 10px; }"));
    m_evictBtn->hide();
    connect(m_evictBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_gameList->currentRow();
        if (r >= 0 && r < m_visibleRoms.size()) {
            const RomEntry &rom = m_visibleRoms.at(r);
            QString err;
            if (rom.rommId > 0 && m_rommDownloads && !m_rommDownloads->evictRom(rom.rommId, &err))
                m_libStatusLabel->setText(err);
        }
    });

    m_portCfgBtn = new QPushButton(QStringLiteral("⚙ Port"), pane);
    m_portCfgBtn->setFixedHeight(34);
    m_portCfgBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 3px 10px; }"));
    m_portCfgBtn->hide();
    connect(m_portCfgBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_gameList->currentRow();
        if (r >= 0 && r < m_visibleRoms.size())
            showPortSettingsDialog(m_visibleRoms.at(r));
    });

    m_syncRomSaveBtn = new QPushButton(QStringLiteral("☁ Saves"), pane);
    m_syncRomSaveBtn->setFixedHeight(34);
    m_syncRomSaveBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 3px 10px; }"));
    m_syncRomSaveBtn->hide();
    connect(m_syncRomSaveBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_gameList->currentRow();
        if (r >= 0 && r < m_visibleRoms.size() && m_rommSync) {
            const RomEntry rom = m_visibleRoms.at(r);
            m_libStatusLabel->setText(QStringLiteral("Syncing saves..."));
            m_rommSync->syncSavesNegotiated({rom}, [this](bool, int, int, const QString &sum) {
                if (m_libStatusLabel) m_libStatusLabel->setText(sum);
            });
        }
    });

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
    connect(m_playBtn, &QPushButton::clicked, this, &RetroidDeckWindow::triggerPrimaryActionForSelectedRom);
    actRow->addWidget(m_libStatusLabel, 1);
    actRow->addWidget(m_evictBtn);
    actRow->addWidget(m_portCfgBtn);
    actRow->addWidget(m_syncRomSaveBtn);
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

    m_downloadsTabBtn = new QPushButton(QStringLiteral("Downloads"), pane);
    m_downloadsTabBtn->setCheckable(true);
    m_downloadsTabBtn->setFixedHeight(36);

    auto selectMgmtTab = [this](int idx) {
        m_coresTabBtn->setChecked(idx == 0);
        m_biosTabBtn->setChecked(idx == 1);
        m_downloadsTabBtn->setChecked(idx == 2);
        m_mgmtStack->setCurrentIndex(idx);
        if (idx == 2)
            refreshDownloadsList();
    };
    connect(m_coresTabBtn, &QPushButton::clicked, this, [selectMgmtTab]() { selectMgmtTab(0); });
    connect(m_biosTabBtn, &QPushButton::clicked, this, [selectMgmtTab]() { selectMgmtTab(1); });
    connect(m_downloadsTabBtn, &QPushButton::clicked, this, [selectMgmtTab]() { selectMgmtTab(2); });
    subRow->addWidget(m_coresTabBtn, 1);
    subRow->addWidget(m_biosTabBtn, 1);
    subRow->addWidget(m_downloadsTabBtn, 1);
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
    m_rommBiosBtn = new QPushButton(QStringLiteral("☁ RomM BIOS"), biosPage);
    m_rommBiosBtn->setFixedHeight(34);
    m_rommBiosBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 3px 12px; }"));
    connect(m_rommBiosBtn, &QPushButton::clicked, this, &RetroidDeckWindow::fetchMissingBiosFromRomm);
    auto *recheckBtn = new QPushButton(QStringLiteral("Verify"), biosPage);
    recheckBtn->setFixedHeight(34);
    recheckBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 3px 12px; }"));
    connect(recheckBtn, &QPushButton::clicked, this, &RetroidDeckWindow::refreshCoresAndBios);
    auto *bRow = new QHBoxLayout();
    bRow->setSpacing(6);
    bRow->addWidget(biosHint, 1);
    bRow->addWidget(m_rommBiosBtn);
    bRow->addWidget(recheckBtn);
    bLay->addWidget(m_biosList, 1);
    bLay->addLayout(bRow);
    m_mgmtStack->addWidget(biosPage);

    // Sub-page 2: RomM Downloads Queue & Local Installed Eviction
    auto *dlPage = new QWidget(pane);
    auto *dLay = new QVBoxLayout(dlPage);
    dLay->setContentsMargins(0, 0, 0, 0);
    dLay->setSpacing(6);
    m_downloadsList = new QListWidget(dlPage);
    duoshared::enableTouchScroll(m_downloadsList);
    dLay->addWidget(m_downloadsList, 1);

    auto *dBtnRow = new QHBoxLayout();
    dBtnRow->setSpacing(6);
    m_dlStatusLabel = new QLabel(QStringLiteral("No downloads"), dlPage);
    m_dlStatusLabel->setObjectName(QStringLiteral("SecondaryText"));

    m_dlPauseResumeBtn = new QPushButton(QStringLiteral("⏸ Pause / Resume"), dlPage);
    m_dlPauseResumeBtn->setFixedHeight(34);
    m_dlPauseResumeBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 3px 10px; }"));
    connect(m_dlPauseResumeBtn, &QPushButton::clicked, this, [this]() {
        if (!m_downloadsList || !m_rommDownloads)
            return;
        QListWidgetItem *it = m_downloadsList->currentItem();
        if (!it) return;
        const QString jid = it->data(Qt::UserRole).toString();
        if (const RommDownloadJob *job = m_rommDownloads->findJobById(jid)) {
            if (job->state == RommDownloadState::Downloading || job->state == RommDownloadState::Queued)
                m_rommDownloads->pauseJob(jid);
            else if (job->state == RommDownloadState::Paused || job->state == RommDownloadState::Failed)
                m_rommDownloads->resumeJob(jid);
        }
    });

    m_dlCancelBtn = new QPushButton(QStringLiteral("✕ Cancel"), dlPage);
    m_dlCancelBtn->setFixedHeight(34);
    m_dlCancelBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 3px 10px; }"));
    connect(m_dlCancelBtn, &QPushButton::clicked, this, [this]() {
        if (!m_downloadsList || !m_rommDownloads)
            return;
        QListWidgetItem *it = m_downloadsList->currentItem();
        if (!it) return;
        const QString jid = it->data(Qt::UserRole).toString();
        if (!jid.isEmpty())
            m_rommDownloads->cancelJob(jid);
    });

    m_dlEvictBtn = new QPushButton(QStringLiteral("🗑 Evict"), dlPage);
    m_dlEvictBtn->setFixedHeight(34);
    m_dlEvictBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 3px 10px; }"));
    connect(m_dlEvictBtn, &QPushButton::clicked, this, [this]() {
        if (!m_downloadsList || !m_rommDownloads)
            return;
        QListWidgetItem *it = m_downloadsList->currentItem();
        if (!it) return;
        const int rid = it->data(Qt::UserRole + 1).toInt();
        QString err;
        if (rid > 0 && !m_rommDownloads->evictRom(rid, &err))
            m_dlStatusLabel->setText(err);
    });

    dBtnRow->addWidget(m_dlStatusLabel, 1);
    dBtnRow->addWidget(m_dlPauseResumeBtn);
    dBtnRow->addWidget(m_dlCancelBtn);
    dBtnRow->addWidget(m_dlEvictBtn);
    dLay->addLayout(dBtnRow);
    m_mgmtStack->addWidget(dlPage);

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

    m_perfModeCombo = new QComboBox(pane);
    m_perfModeCombo->addItems({
        performanceModeLabel(PerformanceMode::Auto),
        performanceModeLabel(PerformanceMode::Always),
        performanceModeLabel(PerformanceMode::Balanced),
    });
    m_perfModeCombo->setCurrentIndex(static_cast<int>(parsePerformanceMode(m_cfg.performanceMode)));
    duoshared::enableTouchCombo(m_perfModeCombo);
    connect(m_perfModeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        const auto mode = static_cast<PerformanceMode>(std::clamp(idx, 0, 2));
        m_cfg.performanceMode = performanceModeKey(mode);
        m_cfg.useDuoGamemode = (mode != PerformanceMode::Balanced);
        m_lib->setConfig(m_cfg);
    });

    m_showGraphCheck = new QCheckBox(QStringLiteral("Show Frame-Time Graph"), pane);
    m_showGraphCheck->setChecked(m_cfg.showFrameTimeGraph);
    connect(m_showGraphCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.showFrameTimeGraph = on;
        m_lib->setConfig(m_cfg);
        applyTelemetryVisibility();
    });

    m_showMetricsCheck = new QCheckBox(QStringLiteral("Show Hardware Metrics"), pane);
    m_showMetricsCheck->setChecked(m_cfg.showHardwareMetrics);
    connect(m_showMetricsCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.showHardwareMetrics = on;
        m_lib->setConfig(m_cfg);
        applyTelemetryVisibility();
    });

    m_runAheadCheck = new QCheckBox(QStringLiteral("Run-Ahead (1 Frame, 2D)"), pane);
    m_runAheadCheck->setChecked(m_cfg.runAhead2D);
    connect(m_runAheadCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.runAhead2D = on;
        if (m_host) m_host->setRunAheadEnabled(on);
        m_lib->setConfig(m_cfg);
    });

    m_autoDimCheck = new QCheckBox(QStringLiteral("Auto-Sleep Screen"), pane);
    m_autoDimCheck->setChecked(m_cfg.autoDimBottomInGame);
    connect(m_autoDimCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.autoDimBottomInGame = on;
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
    m_extraRootEdit->setFixedHeight(34);

    m_raUserEdit = new QLineEdit(pane);
    m_raUserEdit->setPlaceholderText(QStringLiteral("RetroAchievements user"));
    m_raUserEdit->setText(m_cfg.raUsername);
    m_raUserEdit->setFixedHeight(34);

    auto *savePathsBtn = new QPushButton(QStringLiteral("Save && Rescan"), pane);
    savePathsBtn->setFixedHeight(34);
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
    syncSavesBtn->setFixedHeight(34);
    connect(syncSavesBtn, &QPushButton::clicked, this, [this]() {
        if (QFileInfo::exists(QStringLiteral("/usr/local/bin/duo-backup"))) {
            QProcess::startDetached(QStringLiteral("/usr/local/bin/duo-backup"), {QStringLiteral("backup")});
            m_settingsStatusLabel->setText(QStringLiteral("Backup started"));
        } else {
            m_settingsStatusLabel->setText(QStringLiteral("Backup not configured"));
        }
        m_settingsStatusLabel->show();
    });

    m_rommSettingsBtn = new QPushButton(QStringLiteral("☁ RomM..."), pane);
    m_rommSettingsBtn->setFixedHeight(34);
    connect(m_rommSettingsBtn, &QPushButton::clicked, this, &RetroidDeckWindow::showRommSettingsDialog);

    m_aboutBtn = new QPushButton(QStringLiteral("About DuoRetroid"), pane);
    m_aboutBtn->setFixedHeight(34);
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
    grid->addWidget(makeLbl(QStringLiteral("Performance")), 1, 2);
    grid->addWidget(m_perfModeCombo, 1, 3);

    grid->addWidget(m_showGraphCheck, 2, 0, 1, 2);
    grid->addWidget(m_showMetricsCheck, 2, 2, 1, 2);

    auto *miscChecksRow = new QHBoxLayout();
    miscChecksRow->setSpacing(10);
    miscChecksRow->addWidget(m_runAheadCheck);
    miscChecksRow->addWidget(m_autoDimCheck);
    miscChecksRow->addWidget(m_rewindCheck);
    miscChecksRow->addWidget(m_hapticsCheck);
    miscChecksRow->addStretch(1);
    grid->addLayout(miscChecksRow, 3, 0, 1, 4);

    grid->addWidget(makeLbl(QStringLiteral("ROM Folder")), 4, 0);
    grid->addWidget(m_extraRootEdit, 4, 1);
    grid->addWidget(makeLbl(QStringLiteral("RetroAchv")), 4, 2);
    grid->addWidget(m_raUserEdit, 4, 3);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(6);
    btnRow->addWidget(savePathsBtn, 1);
    btnRow->addWidget(m_rommSettingsBtn, 1);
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

std::unique_ptr<QDialog> RetroidDeckWindow::createRommSettingsDialog() {
    auto dlg = std::make_unique<QDialog>(this);
    dlg->setWindowTitle(QStringLiteral("RomM Server Settings"));
    const int dlgW = std::min(680, std::max(460, width() - 40));
    const int dlgH = std::min(440, std::max(340, height() - 36));
    dlg->resize(dlgW, dlgH);

    const auto mode = (m_cfg.colorTheme == QLatin1String("softdark"))
                          ? duoshared::ThemeMode::SoftDark
                          : duoshared::ThemeMode::Midnight;
    dlg->setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoRetroid));

    auto *lay = new QVBoxLayout(dlg.get());
    lay->setContentsMargins(14, 10, 14, 10);
    lay->setSpacing(8);

    auto *scroll = new QScrollArea(dlg.get());
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    duoshared::enableTouchScroll(scroll);

    auto *content = new QWidget(scroll);
    content->setObjectName(QStringLiteral("ScrollContent"));
    auto *grid = new QGridLayout(content);
    grid->setContentsMargins(2, 2, 6, 2);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(6);

    auto mkLbl = [content](const QString &t) {
        auto *l = new QLabel(t, content);
        l->setObjectName(QStringLiteral("SecondaryText"));
        return l;
    };

    auto *enableChk = new QCheckBox(QStringLiteral("Enable RomM 5.4.1 Integration"), content);
    enableChk->setChecked(m_cfg.romm.enabled);
    auto *sslChk = new QCheckBox(QStringLiteral("Allow Self-Signed SSL"), content);
    sslChk->setChecked(m_cfg.romm.allowSelfSignedSsl);
    grid->addWidget(enableChk, 0, 0, 1, 2);
    grid->addWidget(sslChk, 0, 2, 1, 2);

    auto *urlEdit = new QLineEdit(m_cfg.romm.serverUrl, content);
    urlEdit->setPlaceholderText(QStringLiteral("https://romm.example:8081"));
    urlEdit->setFixedHeight(32);
    auto *fallbackEdit = new QLineEdit(m_cfg.romm.fallbackUrl, content);
    fallbackEdit->setPlaceholderText(QStringLiteral("Optional fallback URL"));
    fallbackEdit->setFixedHeight(32);
    grid->addWidget(mkLbl(QStringLiteral("Server URL")), 1, 0);
    grid->addWidget(urlEdit, 1, 1, 1, 3);
    grid->addWidget(mkLbl(QStringLiteral("Fallback URL")), 2, 0);
    grid->addWidget(fallbackEdit, 2, 1, 1, 3);

    auto *tokenEdit = new QLineEdit(RetroidLibrary::loadRommToken(), content);
    tokenEdit->setEchoMode(QLineEdit::PasswordEchoOnEdit);
    tokenEdit->setPlaceholderText(QStringLiteral("Client API Bearer token (stored 0600)"));
    tokenEdit->setFixedHeight(32);
    auto *pairBtn = new QPushButton(QStringLiteral("Pair Device"), content);
    pairBtn->setFixedHeight(32);
    grid->addWidget(mkLbl(QStringLiteral("API Token")), 3, 0);
    grid->addWidget(tokenEdit, 3, 1, 1, 2);
    grid->addWidget(pairBtn, 3, 3);

    auto *userEdit = new QLineEdit(m_cfg.romm.username, content);
    userEdit->setPlaceholderText(QStringLiteral("Auto-filled via /api/users/me"));
    userEdit->setFixedHeight(32);
    auto *testBtn = new QPushButton(QStringLiteral("Test Connection"), content);
    testBtn->setFixedHeight(32);
    grid->addWidget(mkLbl(QStringLiteral("Player")), 4, 0);
    grid->addWidget(userEdit, 4, 1, 1, 2);
    grid->addWidget(testBtn, 4, 3);

    auto *syncModeCombo = new QComboBox(content);
    syncModeCombo->addItems({
        rommSaveSyncModeLabel(RommSaveSyncMode::Off),
        rommSaveSyncModeLabel(RommSaveSyncMode::Manual),
        rommSaveSyncModeLabel(RommSaveSyncMode::Auto),
    });
    syncModeCombo->setCurrentIndex(static_cast<int>(parseRommSaveSyncMode(m_cfg.romm.saveSyncMode)));
    duoshared::enableTouchCombo(syncModeCombo);

    auto *periodicCombo = new QComboBox(content);
    periodicCombo->addItems({QStringLiteral("Off"), QStringLiteral("5 min"), QStringLiteral("10 min"), QStringLiteral("15 min")});
    int perIdx = 1;
    if (m_cfg.romm.periodicSyncMinutes <= 0) perIdx = 0;
    else if (m_cfg.romm.periodicSyncMinutes >= 15) perIdx = 3;
    else if (m_cfg.romm.periodicSyncMinutes >= 10) perIdx = 2;
    periodicCombo->setCurrentIndex(perIdx);
    duoshared::enableTouchCombo(periodicCombo);

    grid->addWidget(mkLbl(QStringLiteral("Save Sync")), 5, 0);
    grid->addWidget(syncModeCombo, 5, 1);
    grid->addWidget(mkLbl(QStringLiteral("Periodic")), 5, 2);
    grid->addWidget(periodicCombo, 5, 3);

    // Per-platform local ROM directory override editor
    auto *platCombo = new QComboBox(content);
    for (const SystemSpec &sys : m_lib->systems())
        platCombo->addItem(sys.shortName + QStringLiteral(" (") + sys.id + QStringLiteral(")"), sys.id);
    duoshared::enableTouchCombo(platCombo);

    auto *platDirEdit = new QLineEdit(content);
    platDirEdit->setPlaceholderText(QStringLiteral("Default ~/DuoLibrary/Games/ROMs/<sys>"));
    platDirEdit->setFixedHeight(32);
    auto *platSetBtn = new QPushButton(QStringLiteral("Set Path"), content);
    platSetBtn->setFixedHeight(32);

    auto localOverrides = std::make_shared<QHash<QString, QString>>(m_cfg.romm.platformLocalDirOverrides);
    auto refreshPlatPath = [platCombo, platDirEdit, localOverrides]() {
        const QString sid = platCombo->currentData().toString();
        platDirEdit->setText(localOverrides->value(sid));
    };
    refreshPlatPath();
    connect(platCombo, qOverload<int>(&QComboBox::currentIndexChanged), content, [refreshPlatPath](int) { refreshPlatPath(); });
    connect(platSetBtn, &QPushButton::clicked, content, [platCombo, platDirEdit, localOverrides]() {
        const QString sid = platCombo->currentData().toString();
        const QString p = platDirEdit->text().trimmed();
        if (p.isEmpty()) localOverrides->remove(sid);
        else localOverrides->insert(sid, p);
    });

    grid->addWidget(mkLbl(QStringLiteral("Platform Dir")), 6, 0);
    grid->addWidget(platCombo, 6, 1);
    grid->addWidget(platDirEdit, 6, 2);
    grid->addWidget(platSetBtn, 6, 3);

    auto *statusLbl = new QLabel(QStringLiteral("Ready"), content);
    statusLbl->setWordWrap(true);
    statusLbl->setStyleSheet(QStringLiteral("color: #67E8F9; font-size: 12px; font-weight: 600;"));
    grid->addWidget(statusLbl, 7, 0, 1, 4);
    grid->setRowStretch(8, 1);

    scroll->setWidget(content);
    lay->addWidget(scroll, 1);

    auto applyDraftToClient = [this, enableChk, sslChk, urlEdit, fallbackEdit, tokenEdit, userEdit,
                               syncModeCombo, periodicCombo, localOverrides]() {
        m_cfg.romm.enabled = enableChk->isChecked();
        m_cfg.romm.allowSelfSignedSsl = sslChk->isChecked();
        m_cfg.romm.serverUrl = RommClient::normalizeBaseUrl(urlEdit->text());
        m_cfg.romm.fallbackUrl = RommClient::normalizeBaseUrl(fallbackEdit->text());
        m_cfg.romm.username = userEdit->text().trimmed();
        m_cfg.romm.saveSyncMode = rommSaveSyncModeKey(static_cast<RommSaveSyncMode>(syncModeCombo->currentIndex()));
        static const int kMins[] = {0, 5, 10, 15};
        m_cfg.romm.periodicSyncMinutes = kMins[std::clamp(periodicCombo->currentIndex(), 0, 3)];
        m_cfg.romm.platformLocalDirOverrides = *localOverrides;
        RetroidLibrary::saveRommToken(tokenEdit->text().trimmed());
        m_lib->setConfig(m_cfg);
        reconfigureRomm();
    };

    connect(testBtn, &QPushButton::clicked, dlg.get(), [this, applyDraftToClient, statusLbl, userEdit]() {
        applyDraftToClient();
        statusLbl->setText(QStringLiteral("Testing connection..."));
        m_rommClient->checkHeartbeat([this, statusLbl, userEdit](const RommHeartbeatInfo &hb) {
            if (!hb.ok) {
                statusLbl->setText(QStringLiteral("✗ Unreachable: %1").arg(hb.errorMessage));
                return;
            }
            statusLbl->setText(QStringLiteral("✓ RomM %1 reachable (%2) — checking user...").arg(hb.version, hb.activeBaseUrl));
            m_rommClient->verifyCurrentUser([this, statusLbl, userEdit, hb](bool ok, const RommUserInfo &u, const QString &err) {
                if (ok) {
                    userEdit->setText(u.username);
                    m_cfg.romm.username = u.username;
                    if (!u.currentDeviceId.isEmpty())
                        m_cfg.romm.deviceId = u.currentDeviceId;
                    m_lib->setConfig(m_cfg);
                    statusLbl->setText(QStringLiteral("✓ Connected to RomM %1 as %2 (%3)").arg(hb.version, u.username, hb.activeBaseUrl));
                } else {
                    statusLbl->setText(QStringLiteral("✓ Server online (RomM %1), auth error: %2").arg(hb.version, err));
                }
            });
        });
    });

    auto *pairPollTimer = new QTimer(dlg.get());
    auto pairDeviceCode = std::make_shared<QString>();
    connect(pairPollTimer, &QTimer::timeout, dlg.get(), [this, pairPollTimer, pairDeviceCode, tokenEdit, statusLbl]() {
        if (pairDeviceCode->isEmpty()) {
            pairPollTimer->stop();
            return;
        }
        m_rommClient->pollDevicePairing(*pairDeviceCode, [this, pairPollTimer, tokenEdit, statusLbl](const RommDevicePairingToken &tok) {
            if (tok.ok && !tok.accessToken.isEmpty()) {
                pairPollTimer->stop();
                tokenEdit->setText(tok.accessToken);
                if (!tok.deviceId.isEmpty())
                    m_cfg.romm.deviceId = tok.deviceId;
                RetroidLibrary::saveRommToken(tok.accessToken);
                m_lib->setConfig(m_cfg);
                reconfigureRomm();
                statusLbl->setText(QStringLiteral("✓ Paired! Token saved (0600)."));
            } else if (!tok.pending) {
                pairPollTimer->stop();
                statusLbl->setText(QStringLiteral("✗ Pairing failed: %1").arg(tok.errorMessage));
            }
        });
    });

    connect(pairBtn, &QPushButton::clicked, dlg.get(), [this, applyDraftToClient, pairPollTimer, pairDeviceCode, statusLbl]() {
        applyDraftToClient();
        statusLbl->setText(QStringLiteral("Starting RFC-8628 device pairing..."));
        const QString devIdent = QStringLiteral("duoretroid-") + QString::number(QDateTime::currentSecsSinceEpoch());
        m_rommClient->beginDevicePairing(devIdent, QStringLiteral("Retroid Pocket Duo Lite"),
            [this, pairPollTimer, pairDeviceCode, statusLbl](bool ok, const RommDevicePairingInit &init, const QString &err) {
                if (!ok) {
                    statusLbl->setText(QStringLiteral("✗ Pairing init failed: %1").arg(err));
                    return;
                }
                *pairDeviceCode = init.deviceCode;
                const QString fullVerifyUrl = m_rommClient->activeBaseUrl() + init.verificationPathComplete;
                statusLbl->setText(QStringLiteral("Enter code %1 at %2").arg(init.userCode, fullVerifyUrl));
                pairPollTimer->start(std::max(2, init.interval) * 1000);
            });
    });

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(6);
    auto *syncCatBtn = new QPushButton(QStringLiteral("Sync Catalog"), dlg.get());
    syncCatBtn->setMinimumHeight(40);
    auto *syncSavBtn = new QPushButton(QStringLiteral("Sync Saves"), dlg.get());
    syncSavBtn->setMinimumHeight(40);
    auto *saveBtn = new QPushButton(QStringLiteral("Save && Close"), dlg.get());
    saveBtn->setObjectName(QStringLiteral("PrimaryButton"));
    saveBtn->setMinimumHeight(40);
    auto *cancelBtn = new QPushButton(QStringLiteral("Close"), dlg.get());
    cancelBtn->setMinimumHeight(40);

    connect(syncCatBtn, &QPushButton::clicked, dlg.get(), [this, applyDraftToClient, statusLbl]() {
        applyDraftToClient();
        statusLbl->setText(QStringLiteral("Syncing RomM catalog..."));
        syncRommCatalog(true, [statusLbl](bool ok, const QString &msg) {
            statusLbl->setText(ok ? (QStringLiteral("✓ ") + msg) : (QStringLiteral("✗ ") + msg));
        });
    });
    connect(syncSavBtn, &QPushButton::clicked, dlg.get(), [this, applyDraftToClient, statusLbl]() {
        applyDraftToClient();
        statusLbl->setText(QStringLiteral("Syncing saves with RomM..."));
        m_rommSync->syncSavesNegotiated(m_lib->allRoms(), [statusLbl](bool ok, int, int, const QString &sum) {
            statusLbl->setText(ok ? (QStringLiteral("✓ ") + sum) : (QStringLiteral("✗ ") + sum));
        });
    });
    connect(saveBtn, &QPushButton::clicked, dlg.get(), [dlgPtr = dlg.get(), applyDraftToClient]() {
        applyDraftToClient();
        dlgPtr->accept();
    });
    connect(cancelBtn, &QPushButton::clicked, dlg.get(), &QDialog::reject);

    btnRow->addWidget(syncCatBtn);
    btnRow->addWidget(syncSavBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(cancelBtn);
    btnRow->addWidget(saveBtn);
    lay->addLayout(btnRow);

    return dlg;
}

void RetroidDeckWindow::showRommSettingsDialog() {
    auto dlg = createRommSettingsDialog();
    dlg->exec();
}

PortSettings RetroidDeckWindow::portSettingsForSlug(const QString &slug) const {
    const QString k = slug.trimmed().toLower();
    if (!k.isEmpty() && m_cfg.portSettings.contains(k))
        return m_cfg.portSettings.value(k);
    return PortSettings{};
}

void RetroidDeckWindow::savePortSettingsForSlug(const QString &slug, const PortSettings &ps) {
    const QString k = slug.trimmed().toLower();
    if (k.isEmpty())
        return;
    m_cfg.portSettings.insert(k, ps);
    if (m_lib)
        m_lib->setConfig(m_cfg);
}

std::unique_ptr<QDialog> RetroidDeckWindow::createPortSettingsDialog(const RomEntry &rom) {
    auto dlg = std::make_unique<QDialog>(this);
    const PortSpec spec = PortManager::findPortSpecForRom(rom);
    const QString slug = spec.isValid() ? spec.slug : PortManager::resolvePortSlug(rom);
    PortSettings ps = portSettingsForSlug(slug);

    dlg->setWindowTitle(QStringLiteral("Port Settings — %1").arg(rom.title));
    dlg->setFixedSize(640, 420);
    dlg->setStyleSheet(QStringLiteral(
        "QDialog { background: #141B29; color: #F1F5F9; }"
        "QLabel { color: #CBD5E1; font-size: 12px; }"
        "QComboBox, QCheckBox { font-size: 12px; min-height: 26px; }"
        "QPushButton { min-height: 30px; padding: 4px 12px; font-size: 12px; }"));

    auto *lay = new QVBoxLayout(dlg.get());
    lay->setContentsMargins(14, 10, 14, 10);
    lay->setSpacing(6);

    auto *hdrLbl = new QLabel(QStringLiteral("%1  ·  RomM #%2")
                                  .arg(spec.title.isEmpty() ? rom.title : spec.title)
                                  .arg(rom.rommId > 0 ? rom.rommId : spec.rommId),
                              dlg.get());
    hdrLbl->setStyleSheet(QStringLiteral("color: #F97316; font-size: 14px; font-weight: 800;"));
    lay->addWidget(hdrLbl);

    // Runtime pin + SPEED2.EXE SHA-256 live verification status
    QString verifyTxt;
    if (rom.installedLocally) {
        const PortExeMatchResult m = PortManager::resolvePortExecutable(PortManager::resolvePortRootDir(rom), spec);
        if (m.ok) {
            verifyTxt = QStringLiteral("✓ SPEED2.EXE %1 (%2...)  ·  Runtime: %3")
                            .arg(m.edition, m.exeSha256.left(10), spec.runtimePin);
        } else {
            verifyTxt = QStringLiteral("⚠ %1  ·  Pin: %2").arg(m.errorMessage, spec.runtimePin);
        }
    } else {
        verifyTxt = QStringLiteral("☁ Not installed locally  ·  Pin: %1").arg(spec.runtimePin);
    }
    auto *statusLbl = new QLabel(verifyTxt, dlg.get());
    statusLbl->setWordWrap(true);
    statusLbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px;"));
    lay->addWidget(statusLbl);

    auto *grid = new QGridLayout();
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(6);

    auto *scopeCombo = new QComboBox(dlg.get());
    scopeCombo->addItem(QStringLiteral("All (Linux: Game + Runtime, ~1.8 GB)"), QStringLiteral("all"));
    scopeCombo->addItem(QStringLiteral("Game Data Only (~1.7 GB)"), QStringLiteral("gamedata"));
    scopeCombo->addItem(QStringLiteral("Runtime Only (r36s v1.1.0, ~93 MB)"), QStringLiteral("runtime"));
    scopeCombo->setCurrentIndex(std::max(0, scopeCombo->findData(rommDownloadScopeKey(parseRommDownloadScope(ps.downloadScope)))));

    auto *scaleCombo = new QComboBox(dlg.get());
    const int scales[] = {25, 50, 60, 75, 85, 100};
    int scaleIdx = 3;
    for (int i = 0; i < 6; ++i) {
        const QString lbl = (scales[i] == 75) ? QStringLiteral("75% (Recommended)") : QStringLiteral("%1%").arg(scales[i]);
        scaleCombo->addItem(lbl, scales[i]);
        if (scales[i] == ps.renderScalePercent)
            scaleIdx = i;
    }
    scaleCombo->setCurrentIndex(scaleIdx);

    auto *capCombo = new QComboBox(dlg.get());
    capCombo->addItem(QStringLiteral("60 FPS (--cap60)"), 60);
    capCombo->addItem(QStringLiteral("30 FPS (--cap30)"), 30);
    capCombo->setCurrentIndex(ps.fpsCap <= 30 ? 1 : 0);

    auto *backendCombo = new QComboBox(dlg.get());
    backendCombo->addItem(QStringLiteral("GLES 3.2 (Adreno 610 Native)"), QStringLiteral("gles32"));
    backendCombo->addItem(QStringLiteral("Vulkan / DXVK-Native (Auto GLES 3.2)"), QStringLiteral("vulkan"));
    backendCombo->addItem(QStringLiteral("GLES 2.0 (Compatibility)"), QStringLiteral("gles20"));
    backendCombo->setCurrentIndex(std::max(0, backendCombo->findData(ps.graphicsBackend)));

    auto *qualCombo = new QComboBox(dlg.get());
    qualCombo->addItem(QStringLiteral("Performance"), QStringLiteral("performance"));
    qualCombo->addItem(QStringLiteral("Balanced (Recommended)"), QStringLiteral("balanced"));
    qualCombo->addItem(QStringLiteral("Quality"), QStringLiteral("quality"));
    qualCombo->setCurrentIndex(std::max(0, qualCombo->findData(ps.graphicsQuality)));

    auto *langCombo = new QComboBox(dlg.get());
    for (const QString &l : {QStringLiteral("English"), QStringLiteral("Spanish"), QStringLiteral("French"), QStringLiteral("German"), QStringLiteral("Italian")})
        langCombo->addItem(l, l);
    langCombo->setCurrentIndex(std::max(0, langCombo->findData(ps.language)));

    grid->addWidget(new QLabel(QStringLiteral("Download Scope"), dlg.get()), 0, 0);
    grid->addWidget(scopeCombo, 0, 1);
    grid->addWidget(new QLabel(QStringLiteral("Render Scale"), dlg.get()), 1, 0);
    grid->addWidget(scaleCombo, 1, 1);
    grid->addWidget(new QLabel(QStringLiteral("Frame Rate Cap"), dlg.get()), 2, 0);
    grid->addWidget(capCombo, 2, 1);
    grid->addWidget(new QLabel(QStringLiteral("Graphics Backend"), dlg.get()), 3, 0);
    grid->addWidget(backendCombo, 3, 1);
    grid->addWidget(new QLabel(QStringLiteral("Graphics Quality"), dlg.get()), 4, 0);
    grid->addWidget(qualCombo, 4, 1);
    grid->addWidget(new QLabel(QStringLiteral("Language"), dlg.get()), 5, 0);
    grid->addWidget(langCombo, 5, 1);
    lay->addLayout(grid);

    auto *chkRow = new QHBoxLayout();
    auto *wideChk = new QCheckBox(QStringLiteral("16:9 Widescreen"), dlg.get());
    wideChk->setChecked(ps.widescreen);
    auto *fpsChk = new QCheckBox(QStringLiteral("On-Screen FPS"), dlg.get());
    fpsChk->setChecked(ps.showOnScreenFps);
    auto *ninChk = new QCheckBox(QStringLiteral("Nintendo A/B Swap"), dlg.get());
    ninChk->setChecked(ps.nintendoFaceLayout);
    chkRow->addWidget(wideChk);
    chkRow->addWidget(fpsChk);
    chkRow->addWidget(ninChk);
    lay->addLayout(chkRow);

    lay->addStretch(1);

    auto readUiToSettings = [=]() {
        PortSettings out = ps;
        out.downloadScope = scopeCombo->currentData().toString();
        out.renderScalePercent = scaleCombo->currentData().toInt();
        out.fpsCap = capCombo->currentData().toInt();
        out.graphicsBackend = backendCombo->currentData().toString();
        out.graphicsQuality = qualCombo->currentData().toString();
        out.language = langCombo->currentData().toString();
        out.widescreen = wideChk->isChecked();
        out.showOnScreenFps = fpsChk->isChecked();
        out.nintendoFaceLayout = ninChk->isChecked();
        return out;
    };

    auto *btnRow = new QHBoxLayout();
    auto *dlScopeBtn = new QPushButton(QStringLiteral("⬇ Download Selected Scope"), dlg.get());
    dlScopeBtn->setEnabled(rom.rommId > 0 && m_cfg.romm.enabled && m_rommDownloads != nullptr);
    connect(dlScopeBtn, &QPushButton::clicked, dlg.get(), [this, dlgPtr = dlg.get(), slug, rom, readUiToSettings]() {
        const PortSettings updated = readUiToSettings();
        savePortSettingsForSlug(slug, updated);
        if (const RommRomItem *cat = m_lib->findRommCatalogItem(rom.rommId)) {
            const RommDownloadScope sc = parseRommDownloadScope(updated.downloadScope);
            m_rommDownloads->enqueueDownload(*cat, sc, true);
            if (m_stage)
                m_stage->showToast(QStringLiteral("⬇ Queued %1 (%2)").arg(rom.title, rommDownloadScopeLabel(sc)), 2400);
        }
        dlgPtr->accept();
    });

    auto *saveBtn = new QPushButton(QStringLiteral("Save Settings"), dlg.get());
    saveBtn->setObjectName(QStringLiteral("PrimaryButton"));
    connect(saveBtn, &QPushButton::clicked, dlg.get(), [this, dlgPtr = dlg.get(), slug, readUiToSettings]() {
        savePortSettingsForSlug(slug, readUiToSettings());
        onSelectedRomChanged();
        dlgPtr->accept();
    });

    auto *closeBtn = new QPushButton(QStringLiteral("Close"), dlg.get());
    connect(closeBtn, &QPushButton::clicked, dlg.get(), &QDialog::reject);

    btnRow->addWidget(dlScopeBtn);
    btnRow->addStretch(1);
    btnRow->addWidget(saveBtn);
    btnRow->addWidget(closeBtn);
    lay->addLayout(btnRow);

    return dlg;
}

void RetroidDeckWindow::showPortSettingsDialog(const RomEntry &rom) {
    auto dlg = createPortSettingsDialog(rom);
    dlg->exec();
}

void RetroidDeckWindow::reconfigureRomm() {
    m_cfg = m_lib->config();
    const QString token = RetroidLibrary::loadRommToken();
    if (m_rommClient)
        m_rommClient->configure(m_cfg.romm, token);
    if (m_rommDownloads) {
        m_rommDownloads->setBaseRomsDir(RetroidLibrary::romsRootDir());
        m_rommDownloads->setLocalPlatformDirOverrides(m_cfg.romm.platformLocalDirOverrides);
        m_rommDownloads->loadPersistedState();
    }
    if (m_rommSync) {
        m_rommSync->setConfig(m_cfg.romm);
        m_rommSync->loadPersistedQueue();
    }
    if (m_rommSyncBtn)
        m_rommSyncBtn->setVisible(m_cfg.romm.enabled);
    if (m_rommBiosBtn)
        m_rommBiosBtn->setVisible(m_cfg.romm.enabled);
    updateOfflineBanner();
    if (m_cfg.romm.enabled && m_rommClient && m_rommClient->isConfigured()) {
        m_rommClient->checkHeartbeat([this](const RommHeartbeatInfo &hb) {
            updateOfflineBanner();
            if (hb.ok && m_rommSync && m_rommSync->pendingQueueCount() > 0)
                m_rommSync->flushPendingQueue();
        }, 4000);
    }
}

void RetroidDeckWindow::syncRommCatalog(bool forceFull, std::function<void(bool, const QString &)> cb) {
    if (!m_rommClient || !m_rommClient->isConfigured()) {
        if (cb) cb(false, QStringLiteral("RomM not configured"));
        return;
    }
    if (m_libStatusLabel) m_libStatusLabel->setText(QStringLiteral("☁ Syncing RomM catalog..."));
    const bool delta = !forceFull && !m_cfg.romm.lastCatalogSyncIso.isEmpty() && !m_lib->rommCatalog().isEmpty();
    const QString updatedAfter = delta ? m_cfg.romm.lastCatalogSyncIso : QString{};

    m_rommClient->fetchAllRoms({}, updatedAfter,
        [this](int fetched, int total) {
            if (m_libStatusLabel)
                m_libStatusLabel->setText(QStringLiteral("☁ Syncing RomM (%1/%2)...").arg(fetched).arg(total));
        },
        [this, delta, cb](bool ok, const QVector<RommRomItem> &items, const QString &err) {
            if (!ok) {
                updateOfflineBanner();
                const QString msg = QStringLiteral("Offline — showing cached RomM catalog (%1)").arg(err);
                if (m_libStatusLabel) m_libStatusLabel->setText(msg);
                if (cb) cb(false, msg);
                return;
            }
            m_lib->mergeRommCatalog(items, delta);
            m_cfg.romm.lastCatalogSyncIso = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
            m_lib->setConfig(m_cfg);
            const QString msg = QStringLiteral("Synced %1 RomM games").arg(m_lib->rommCatalog().size());
            if (m_libStatusLabel) m_libStatusLabel->setText(QStringLiteral("☁ ") + msg);
            updateOfflineBanner();
            if (cb) cb(true, msg);
        });
}

void RetroidDeckWindow::updateOfflineBanner() {
    if (!m_offlineBanner || !m_offlineBannerLabel)
        return;
    const int queued = m_rommSync ? m_rommSync->pendingQueueCount() : 0;
    const bool offline = m_cfg.romm.enabled && m_rommSync && m_rommSync->isOffline();
    if (!m_cfg.romm.enabled || (!offline && queued == 0)) {
        m_offlineBanner->hide();
        return;
    }
    if (offline && queued > 0)
        m_offlineBannerLabel->setText(QStringLiteral("⚠ Offline Mode (%1 queued)").arg(queued));
    else if (offline)
        m_offlineBannerLabel->setText(QStringLiteral("⚠ Offline Mode — Cached Catalog"));
    else
        m_offlineBannerLabel->setText(QStringLiteral("☁ %1 queued save upload(s) pending").arg(queued));
    m_offlineBanner->show();
}

void RetroidDeckWindow::refreshDownloadsList() {
    if (!m_downloadsList || !m_rommDownloads)
        return;
    const int activeCnt = m_rommDownloads->activeOrQueuedCount();
    if (m_downloadsTabBtn) {
        m_downloadsTabBtn->setText(activeCnt > 0
                                       ? QStringLiteral("Downloads (%1)").arg(activeCnt)
                                       : QStringLiteral("Downloads"));
    }

    const int prevRow = m_downloadsList->currentRow();
    m_downloadsList->clear();
    const auto jobs = m_rommDownloads->jobs();
    for (const RommDownloadJob &j : jobs) {
        const QString spd = (j.state == RommDownloadState::Downloading && j.speedBps > 1024.0)
                                ? QStringLiteral(" · %1/s").arg(formatBytes(static_cast<qint64>(j.speedBps)))
                                : QString{};
        const QString fileTag = (j.totalFileCount > 1)
                                    ? QStringLiteral(" [%1/%2]").arg(std::min(j.currentFileIndex + 1, j.totalFileCount)).arg(j.totalFileCount)
                                    : QString{};
        const QString errTag = !j.errorMessage.isEmpty() ? (QStringLiteral(" — ") + j.errorMessage) : QString{};
        const QString txt = QStringLiteral("[%1] %2%3  —  %4 %5%%6%7")
                                .arg(j.systemId.toUpper(), j.title, fileTag,
                                     rommDownloadStateLabel(j.state))
                                .arg(j.progressPercent())
                                .arg(spd, errTag);
        auto *item = new QListWidgetItem(txt, m_downloadsList);
        item->setData(Qt::UserRole, j.jobId);
        item->setData(Qt::UserRole + 1, j.romId);
    }

    // Also list installed RomM games not already in active job list so user can evict from Downloads tab!
    QSet<int> shownRomIds;
    for (const RommDownloadJob &j : jobs)
        shownRomIds.insert(j.romId);
    for (const RommInstalledRecord &rec : m_rommDownloads->allInstalledRecords()) {
        if (shownRomIds.contains(rec.romId))
            continue;
        auto *item = new QListWidgetItem(
            QStringLiteral("[%1] %2  —  ✓ Installed (%3)")
                .arg(rec.systemId.toUpper(), rec.title, formatBytes(rec.totalBytes)),
            m_downloadsList);
        item->setData(Qt::UserRole + 1, rec.romId);
    }

    if (m_downloadsList->count() > 0)
        m_downloadsList->setCurrentRow(std::clamp(prevRow, 0, m_downloadsList->count() - 1));
    if (m_dlStatusLabel) {
        m_dlStatusLabel->setText(QStringLiteral("%1 active · %2 installed")
                                     .arg(activeCnt)
                                     .arg(m_rommDownloads->allInstalledRecords().size()));
    }
}

void RetroidDeckWindow::fetchMissingBiosFromRomm() {
    if (!m_rommClient || !m_rommClient->isConfigured()) {
        if (m_mgmtStatusLabel) m_mgmtStatusLabel->setText(QStringLiteral("Configure RomM in Settings first"));
        return;
    }
    if (m_mgmtStatusLabel) m_mgmtStatusLabel->setText(QStringLiteral("☁ Checking RomM firmware..."));
    m_rommClient->fetchFirmware(0, [this](bool ok, const QVector<RommFirmware> &fws, const QString &err) {
        if (!ok) {
            if (m_mgmtStatusLabel) m_mgmtStatusLabel->setText(QStringLiteral("✗ Firmware error: %1").arg(err));
            return;
        }
        const auto missing = m_lib->verifyBiosFiles();
        QHash<QString, QString> neededSys;
        bool needPs2 = false;
        for (const BiosStatus &bs : missing) {
            if (!bs.found || !bs.md5Match) {
                neededSys.insert(bs.req.fileName.toLower(), bs.req.systemId);
                if (bs.req.systemId == QLatin1String("ps2"))
                    needPs2 = true;
            }
        }
        int started = 0;
        QSet<int> queuedIds;
        for (const RommFirmware &fw : fws) {
            const QString low = fw.fileName.toLower();
            if (!neededSys.contains(low))
                continue;
            ++started;
            queuedIds.insert(fw.id);
            const QString sys = neededSys.value(low);
            const QString subDir = (sys == QLatin1String("ps2"))
                                       ? (RetroidLibrary::biosDir() + QStringLiteral("/ps2"))
                                       : RetroidLibrary::biosDir();
            QDir().mkpath(subDir);
            const QString dst = subDir + QLatin1Char('/') + fw.fileName;
            m_rommClient->downloadFirmware(fw.id, fw.fileName, dst, [this, fw](bool dlOk, const QString &, const QString &) {
                if (dlOk)
                    refreshCoresAndBios();
            });
        }
        // Also match standard Redump PS2 BIOS packs on RomM (ps2-0230a/e/j-*.bin, scph*.bin >= 4 MiB) -> BIOS/ps2/
        if (needPs2) {
            auto pickBestRegion = [&](const QStringList &preferredPrefixes) -> const RommFirmware * {
                for (const QString &pfx : preferredPrefixes) {
                    for (const RommFirmware &fw : fws) {
                        if (queuedIds.contains(fw.id) || fw.fileSizeBytes < 4000000)
                            continue;
                        if (fw.fileName.toLower().startsWith(pfx) && fw.fileName.toLower().endsWith(QLatin1String(".bin")))
                            return &fw;
                    }
                }
                return nullptr;
            };
            const QVector<QStringList> regions = {
                {QStringLiteral("ps2-0230a-"), QStringLiteral("ps2-0220a-"), QStringLiteral("ps2-0160a-"), QStringLiteral("scph39001"), QStringLiteral("scph70012"), QStringLiteral("scph90001")},
                {QStringLiteral("ps2-0230e-"), QStringLiteral("ps2-0220e-")},
                {QStringLiteral("ps2-0230j-"), QStringLiteral("ps2-0220j-")},
            };
            const QString ps2Dir = RetroidLibrary::biosDir() + QStringLiteral("/ps2");
            QDir().mkpath(ps2Dir);
            for (const QStringList &prefs : regions) {
                if (const RommFirmware *cand = pickBestRegion(prefs)) {
                    ++started;
                    queuedIds.insert(cand->id);
                    const QString dst = ps2Dir + QLatin1Char('/') + cand->fileName;
                    m_rommClient->downloadFirmware(cand->id, cand->fileName, dst, [this](bool dlOk, const QString &, const QString &) {
                        if (dlOk)
                            refreshCoresAndBios();
                    });
                }
            }
        }
        if (m_mgmtStatusLabel) {
            m_mgmtStatusLabel->setText(started > 0
                                           ? QStringLiteral("☁ Downloading %1 BIOS file(s) from RomM...").arg(started)
                                           : QStringLiteral("No missing BIOS files available on RomM"));
        }
    });
}

void RetroidDeckWindow::triggerPrimaryActionForSelectedRom() {
    const int r = m_gameList ? m_gameList->currentRow() : -1;
    if (r < 0 || r >= m_visibleRoms.size())
        return;
    const RomEntry rom = m_visibleRoms.at(r);
    if (rom.rommId > 0 && m_rommDownloads) {
        if (const RommDownloadJob *job = m_rommDownloads->findActiveOrQueuedJobForRom(rom.rommId)) {
            if (job->state == RommDownloadState::Downloading || job->state == RommDownloadState::Queued)
                m_rommDownloads->pauseJob(job->jobId);
            else if (job->state == RommDownloadState::Paused || job->state == RommDownloadState::Failed)
                m_rommDownloads->resumeJob(job->jobId);
            return;
        }
    }
    if (!rom.installedLocally && rom.rommId > 0 && m_rommDownloads) {
        if (const RommRomItem *cat = m_lib->findRommCatalogItem(rom.rommId)) {
            RommDownloadScope sc = RommDownloadScope::All;
            if (rom.systemId == QLatin1String("ports")) {
                const PortSettings ps = portSettingsForSlug(PortManager::resolvePortSlug(rom));
                sc = parseRommDownloadScope(ps.downloadScope);
            }
            m_rommDownloads->enqueueDownload(*cat, sc, true);
            if (m_stage) m_stage->showToast(QStringLiteral("⬇ Queued %1").arg(rom.title), 2200);
        }
        return;
    }
    launchRom(rom);
}

QWidget *RetroidDeckWindow::createCompanionPodPane() {
    auto *pane = new QWidget(this);
    pane->setStyleSheet(QStringLiteral("QPushButton { min-height: 28px; padding: 2px 8px; } QSlider { min-height: 24px; }"));
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(4);

    // Compact Header: Game title + Status subtitle + Dim Deck + Exit (52px)
    auto *hdrCard = new QFrame(pane);
    hdrCard->setObjectName(QStringLiteral("CardFrame"));
    hdrCard->setFixedHeight(52);
    hdrCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto *hLay = new QHBoxLayout(hdrCard);
    hLay->setContentsMargins(10, 5, 10, 5);
    hLay->setSpacing(8);

    auto *titleCol = new QVBoxLayout();
    titleCol->setSpacing(0);
    m_podTitleLabel = new QLabel(QStringLiteral("No Game"), hdrCard);
    m_podTitleLabel->setObjectName(QStringLiteral("PlayTitle"));
    m_podTelemetryLabel = new QLabel(QStringLiteral("--"), hdrCard);
    m_podTelemetryLabel->setObjectName(QStringLiteral("PlayStats"));
    titleCol->addWidget(m_podTitleLabel);
    titleCol->addWidget(m_podTelemetryLabel);

    auto *dimBtn = new QPushButton(QStringLiteral("🌙 Dim"), hdrCard);
    dimBtn->setFixedHeight(34);
    connect(dimBtn, &QPushButton::clicked, this, [this]() { setDeckSleep(true); });

    auto *exitBtn = new QPushButton(QStringLiteral("Exit"), hdrCard);
    exitBtn->setObjectName(QStringLiteral("DangerButton"));
    exitBtn->setFixedHeight(34);
    connect(exitBtn, &QPushButton::clicked, this, &RetroidDeckWindow::stopActiveGame);

    hLay->addLayout(titleCol, 1);
    hLay->addWidget(dimBtn);
    hLay->addWidget(exitBtn);
    lay->addWidget(hdrCard);

    // Live Horizontal Frame-Time Graph (ms) — 96px, toggleable in Settings
    m_podFrameTimeGraph = new FrameTimeGraphWidget(pane);
    m_podFrameTimeGraph->setFixedHeight(96);
    lay->addWidget(m_podFrameTimeGraph);

    // Compact Live Hardware Telemetry Badges (FPS, CPU, GPU, RAM) — 26px, toggleable in Settings
    m_podMetricsRow = new QWidget(pane);
    m_podMetricsRow->setFixedHeight(26);
    auto *metLay = new QHBoxLayout(m_podMetricsRow);
    metLay->setContentsMargins(0, 0, 0, 0);
    metLay->setSpacing(6);
    auto makeMetricPill = [this](const QString &initial, const QString &accentHex) {
        auto *lbl = new QLabel(initial, m_podMetricsRow);
        lbl->setAlignment(Qt::AlignCenter);
        lbl->setStyleSheet(QStringLiteral(
            "background: rgba(15,23,42,0.75); color: %1; border: 1px solid rgba(148,163,184,0.22);"
            "border-radius: 7px; padding: 2px 8px; font-size: 11px; font-weight: 700;").arg(accentHex));
        return lbl;
    };
    m_metricFpsLbl = makeMetricPill(QStringLiteral("FPS --"), QStringLiteral("#4ADE80"));
    m_metricCpuLbl = makeMetricPill(QStringLiteral("CPU --°C · -- MHz"), QStringLiteral("#67E8F9"));
    m_metricGpuLbl = makeMetricPill(QStringLiteral("GPU -- MHz · --°C"), QStringLiteral("#C084FC"));
    m_metricRamLbl = makeMetricPill(QStringLiteral("RAM --/-- GB"), QStringLiteral("#FBBF24"));
    metLay->addWidget(m_metricFpsLbl, 1);
    metLay->addWidget(m_metricCpuLbl, 2);
    metLay->addWidget(m_metricGpuLbl, 2);
    metLay->addWidget(m_metricRamLbl, 2);
    lay->addWidget(m_podMetricsRow);

    // Body Stack: Page 0 = Retro Save States + Tactical Controls; Page 1 = Recompiled Port Companion Pod
    m_podBodyStack = new QStackedWidget(pane);
    auto *retroBody = new QWidget(m_podBodyStack);
    auto *retroLay = new QVBoxLayout(retroBody);
    retroLay->setContentsMargins(0, 0, 0, 0);
    retroLay->setSpacing(4);

    // Save-State Mode Strip + 6-Slot Visual Save-State Grid (3x2)
    auto *modeRow = new QHBoxLayout();
    modeRow->setSpacing(6);
    auto *slotsLbl = new QLabel(QStringLiteral("SAVE STATES"), retroBody);
    slotsLbl->setObjectName(QStringLiteral("SectionHeading"));
    m_podSaveModeBtn = new QPushButton(QStringLiteral("Save"), retroBody);
    m_podSaveModeBtn->setCheckable(true);
    m_podSaveModeBtn->setChecked(true);
    m_podSaveModeBtn->setFixedHeight(28);
    m_podLoadModeBtn = new QPushButton(QStringLiteral("Load"), retroBody);
    m_podLoadModeBtn->setCheckable(true);
    m_podLoadModeBtn->setFixedHeight(28);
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
    retroLay->addLayout(modeRow);

    auto *slotsGrid = new QGridLayout();
    slotsGrid->setHorizontalSpacing(6);
    slotsGrid->setVerticalSpacing(6);
    for (int i = 0; i < 6; ++i) {
        auto *btn = new QPushButton(QStringLiteral("Slot %1\nEmpty").arg(i + 1), retroBody);
        btn->setFixedHeight(62);
        btn->setIconSize(QSize(78, 48));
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
    retroLay->addLayout(slotsGrid, 1);

    // Tactical Controls Row (32px)
    auto *ctrlRow = new QHBoxLayout();
    ctrlRow->setSpacing(6);
    m_podPauseBtn = new QPushButton(QStringLiteral("⏸ Pause"), retroBody);
    m_podPauseBtn->setCheckable(true);
    m_podPauseBtn->setFixedHeight(32);
    connect(m_podPauseBtn, &QPushButton::toggled, this, [this](bool p) {
        if (m_retroArchIpcActive)
            sendRetroArchCmd(QByteArrayLiteral("PAUSE_TOGGLE"));
        else
            m_host->setPaused(p);
        m_podPauseBtn->setText(p ? QStringLiteral("▶ Resume") : QStringLiteral("⏸ Pause"));
    });

    m_podFfBtn = new QPushButton(QStringLiteral("⏩ FF %1×").arg(m_cfg.fastForwardRate), retroBody);
    m_podFfBtn->setCheckable(true);
    m_podFfBtn->setFixedHeight(32);
    connect(m_podFfBtn, &QPushButton::toggled, this, [this](bool on) {
        if (m_retroArchIpcActive)
            sendRetroArchCmd(QByteArrayLiteral("FAST_FORWARD"));
        else
            m_host->setFastForward(on, m_cfg.fastForwardRate);
        if (m_stage) m_stage->showToast(on ? QStringLiteral("⏩ Fast-Forward %1×").arg(m_cfg.fastForwardRate) : QStringLiteral("▶ Normal Speed"));
    });

    m_podRewindBtn = new QPushButton(QStringLiteral("⏪ Rewind"), retroBody);
    m_podRewindBtn->setFixedHeight(32);
    connect(m_podRewindBtn, &QPushButton::pressed, this, [this]() {
        if (m_retroArchIpcActive) sendRetroArchCmd(QByteArrayLiteral("REWIND"));
        else m_host->setRewinding(true);
    });
    connect(m_podRewindBtn, &QPushButton::released, this, [this]() {
        if (!m_retroArchIpcActive) m_host->setRewinding(false);
    });

    m_podShaderBtn = new QPushButton(QStringLiteral("🎨 %1").arg(shaderPresetLabel(m_activeShader)), retroBody);
    m_podShaderBtn->setFixedHeight(32);
    connect(m_podShaderBtn, &QPushButton::clicked, this, [this]() {
        if (m_retroArchIpcActive)
            sendRetroArchCmd(QByteArrayLiteral("SHADER_NEXT"));
        else
            cycleActiveShader();
    });

    auto *resetBtn = new QPushButton(QStringLiteral("↻ Reset"), retroBody);
    resetBtn->setFixedHeight(32);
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
    retroLay->addLayout(ctrlRow);
    m_podBodyStack->addWidget(retroBody);

    // Page 1: Recompiled Port Companion Pod (strictly fits <= 800x520 DP-1 bounds!)
    auto *portBody = new QWidget(m_podBodyStack);
    auto *portLay = new QVBoxLayout(portBody);
    portLay->setContentsMargins(0, 0, 0, 0);
    portLay->setSpacing(4);

    // Quick Port Settings Strip (32px)
    auto *tuneRow = new QHBoxLayout();
    tuneRow->setSpacing(6);
    m_portScaleBtn = new QPushButton(QStringLiteral("Res: 75%"), portBody);
    m_portScaleBtn->setFixedHeight(32);
    connect(m_portScaleBtn, &QPushButton::clicked, this, [this]() {
        if (m_activePortSlug.isEmpty()) return;
        PortSettings ps = portSettingsForSlug(m_activePortSlug);
        static const int kSteps[] = {25, 50, 75, 100};
        int next = 75;
        for (int i = 0; i < 4; ++i) {
            if (ps.renderScalePercent <= kSteps[i]) {
                next = kSteps[(i + 1) % 4];
                break;
            }
        }
        ps.renderScalePercent = next;
        savePortSettingsForSlug(m_activePortSlug, ps);
        m_portScaleBtn->setText(QStringLiteral("Res: %1%").arg(next));
    });

    m_portCapBtn = new QPushButton(QStringLiteral("Cap: 60"), portBody);
    m_portCapBtn->setFixedHeight(32);
    connect(m_portCapBtn, &QPushButton::clicked, this, [this]() {
        if (m_activePortSlug.isEmpty()) return;
        PortSettings ps = portSettingsForSlug(m_activePortSlug);
        ps.fpsCap = (ps.fpsCap <= 30) ? 60 : 30;
        savePortSettingsForSlug(m_activePortSlug, ps);
        m_portCapBtn->setText(QStringLiteral("Cap: %1").arg(ps.fpsCap));
    });

    m_portApplyBtn = new QPushButton(QStringLiteral("↻ Apply"), portBody);
    m_portApplyBtn->setFixedHeight(32);
    connect(m_portApplyBtn, &QPushButton::clicked, this, [this]() {
        if (!m_activeRomCopy.id.isEmpty() && m_activeRomCopy.systemId == QLatin1String("ports")) {
            const RomEntry restartRom = m_activeRomCopy;
            launchRom(restartRom);
        }
    });

    m_portSyncSaveBtn = new QPushButton(QStringLiteral("☁ Save Now"), portBody);
    m_portSyncSaveBtn->setFixedHeight(32);
    connect(m_portSyncSaveBtn, &QPushButton::clicked, this, [this]() {
        if (m_activeRomCopy.id.isEmpty()) return;
        QString zipPath, err;
        const bool packed = PortManager::packPortSaveBundle(m_activeRomCopy, &zipPath, &err);
        if (m_portSaveStatusLbl)
            m_portSaveStatusLbl->setText(packed ? QStringLiteral("☁ Syncing memcard to RomM...") : QStringLiteral("☁ %1").arg(err));
        if (packed && m_rommSync && m_activeRomCopy.rommId > 0 && m_cfg.romm.enabled) {
            m_rommSync->pushAfterSession(m_activeRomCopy, m_activeEmulatorName, m_activeSessionStartIso,
                                         m_sessionTimer.isValid() ? m_sessionTimer.elapsed() : 1000,
                                         [this](bool, const QString &msg) {
                                             if (m_portSaveStatusLbl && !msg.isEmpty())
                                                 m_portSaveStatusLbl->setText(msg);
                                         });
        }
    });

    m_portCardToggleBtn = new QPushButton(QStringLiteral("🎴 RomM Card"), portBody);
    m_portCardToggleBtn->setFixedHeight(32);
    connect(m_portCardToggleBtn, &QPushButton::clicked, this, [this]() {
        if (!m_portInfoStack) return;
        const int next = (m_portInfoStack->currentIndex() == 0) ? 1 : 0;
        m_portInfoStack->setCurrentIndex(next);
        m_portCardToggleBtn->setText(next == 0 ? QStringLiteral("🎴 RomM Card") : QStringLiteral("🎮 Controls"));
    });

    tuneRow->addWidget(m_portScaleBtn, 1);
    tuneRow->addWidget(m_portCapBtn, 1);
    tuneRow->addWidget(m_portApplyBtn, 1);
    tuneRow->addWidget(m_portSyncSaveBtn, 1);
    tuneRow->addWidget(m_portCardToggleBtn, 1);
    portLay->addLayout(tuneRow);

    // Compact Info Stack: Sub-Page 0 = Controls Reference Card; Sub-Page 1 = RomM Game Card
    m_portInfoStack = new QStackedWidget(portBody);

    auto *ctrlCard = new QFrame(m_portInfoStack);
    ctrlCard->setObjectName(QStringLiteral("CardFrame"));
    auto *ccLay = new QVBoxLayout(ctrlCard);
    ccLay->setContentsMargins(10, 6, 10, 6);
    ccLay->setSpacing(4);
    auto *ccHdrRow = new QHBoxLayout();
    auto *ccTitle = new QLabel(QStringLiteral("DRIVING & TUNE-SHOP CONTROLS (GPTK / X360)"), ctrlCard);
    ccTitle->setStyleSheet(QStringLiteral("color: #F97316; font-size: 11px; font-weight: 800;"));
    m_portSaveStatusLbl = new QLabel(QStringLiteral("☁ RomM Save Sync Ready"), ctrlCard);
    m_portSaveStatusLbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px; font-weight: 600;"));
    ccHdrRow->addWidget(ccTitle, 1);
    ccHdrRow->addWidget(m_portSaveStatusLbl);
    ccLay->addLayout(ccHdrRow);

    m_portControlsGrid = new QGridLayout();
    m_portControlsGrid->setHorizontalSpacing(10);
    m_portControlsGrid->setVerticalSpacing(3);
    ccLay->addLayout(m_portControlsGrid, 1);
    m_portInfoStack->addWidget(ctrlCard);

    auto *rommCard = new QFrame(m_portInfoStack);
    rommCard->setObjectName(QStringLiteral("CardFrame"));
    auto *rcLay = new QHBoxLayout(rommCard);
    rcLay->setContentsMargins(10, 6, 10, 6);
    rcLay->setSpacing(10);
    m_portCardArtLbl = new QLabel(rommCard);
    m_portCardArtLbl->setFixedSize(90, 122);
    m_portCardArtLbl->setAlignment(Qt::AlignCenter);
    m_portCardArtLbl->setStyleSheet(QStringLiteral("background: #0F172A; border: 1px solid #334155; border-radius: 6px;"));
    auto *rcTextCol = new QVBoxLayout();
    rcTextCol->setSpacing(4);
    m_portCardMetaLbl = new QLabel(QStringLiteral("Recompiled Native Port"), rommCard);
    m_portCardMetaLbl->setStyleSheet(QStringLiteral("color: #F97316; font-size: 12px; font-weight: 700;"));
    m_portCardMetaLbl->setWordWrap(true);
    m_portCardSummaryLbl = new QLabel(QStringLiteral("Running natively on Adreno 610 OpenGL ES 3.2."), rommCard);
    m_portCardSummaryLbl->setStyleSheet(QStringLiteral("color: #CBD5E1; font-size: 11px;"));
    m_portCardSummaryLbl->setWordWrap(true);
    rcTextCol->addWidget(m_portCardMetaLbl);
    rcTextCol->addWidget(m_portCardSummaryLbl, 1);
    rcLay->addWidget(m_portCardArtLbl);
    rcLay->addLayout(rcTextCol, 1);
    m_portInfoStack->addWidget(rommCard);

    portLay->addWidget(m_portInfoStack, 1);
    m_podBodyStack->addWidget(portBody);
    lay->addWidget(m_podBodyStack, 1);

    // Compact Brightness & Volume Row (28px)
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
    m_dsLayout = new QVBoxLayout(m_dsContainer);
    m_dsLayout->setContentsMargins(0, 0, 0, 0);
    m_dsLayout->setSpacing(0);

    // Narrow non-intrusive NDS toolbar strip (28px): keeps 1:1 capacitive stylus bottom screen 100% unobstructed!
    m_dsToolbar = new QWidget(m_dsContainer);
    m_dsToolbar->setFixedHeight(28);
    m_dsToolbar->setStyleSheet(QStringLiteral(
        "QWidget { background: #101624; border-bottom: 1px solid #1E293B; }"
        "QPushButton { min-height: 22px; padding: 1px 10px; font-size: 11px; font-weight: 700; border-radius: 6px; }"));
    auto *tbLay = new QHBoxLayout(m_dsToolbar);
    tbLay->setContentsMargins(8, 2, 8, 2);
    tbLay->setSpacing(6);

    m_dsToolbarStatsLbl = new QLabel(QStringLiteral("NDS Touch"), m_dsToolbar);
    m_dsToolbarStatsLbl->setStyleSheet(QStringLiteral("color: #94A3B8; font-size: 11px; font-weight: 700; border: none; background: transparent;"));

    m_dsPerfToggleBtn = new QPushButton(QStringLiteral("📊 Perf"), m_dsToolbar);
    m_dsPerfToggleBtn->setCheckable(true);
    m_dsPerfToggleBtn->setFixedHeight(22);
    connect(m_dsPerfToggleBtn, &QPushButton::clicked, this, &RetroidDeckWindow::toggleDsPerfDrawer);

    m_dsMenuBtn = new QPushButton(QStringLiteral("☰ Menu"), m_dsToolbar);
    m_dsMenuBtn->setFixedHeight(22);
    connect(m_dsMenuBtn, &QPushButton::clicked, this, &RetroidDeckWindow::toggleDsQuickOverlay);

    tbLay->addWidget(m_dsToolbarStatsLbl, 1);
    tbLay->addWidget(m_dsPerfToggleBtn);
    tbLay->addWidget(m_dsMenuBtn);
    m_dsLayout->addWidget(m_dsToolbar);
    // NOTE: m_dsBottomCanvas (QOpenGLWidget) is lazily created via ensureDsBottomCanvas() ONLY on NDS/dual-screen!
    // That keeps DP-1 a pure zero-EGL wl_shm surface during 2D games (SNES/GBA/GBC) -> zero GPU context contention!

    // Lightweight 1-tap Performance Drawer (live Frame-Time Graph + HW metrics, does NOT pause gameplay!)
    m_dsPerfDrawer = new QFrame(m_dsContainer);
    m_dsPerfDrawer->setObjectName(QStringLiteral("DsPerfDrawer"));
    m_dsPerfDrawer->setStyleSheet(QStringLiteral(
        "QFrame#DsPerfDrawer { background: rgba(11,17,32,0.95); border: 1px solid #22D3EE; border-radius: 12px; }"));
    auto *pLay = new QVBoxLayout(m_dsPerfDrawer);
    pLay->setContentsMargins(10, 8, 10, 8);
    pLay->setSpacing(6);

    auto *pHdr = new QHBoxLayout();
    m_dsDrawerMetricsLbl = new QLabel(QStringLiteral("FPS -- · CPU --°C · GPU -- MHz · RAM --/-- GB"), m_dsPerfDrawer);
    m_dsDrawerMetricsLbl->setStyleSheet(QStringLiteral("color: #E2E8F0; font-size: 11px; font-weight: 700; border: none; background: transparent;"));
    auto *hidePerfBtn = new QPushButton(QStringLiteral("✕ Hide"), m_dsPerfDrawer);
    hidePerfBtn->setFixedHeight(24);
    hidePerfBtn->setStyleSheet(QStringLiteral("QPushButton { min-height: 22px; padding: 1px 10px; font-size: 11px; }"));
    connect(hidePerfBtn, &QPushButton::clicked, this, [this]() {
        if (m_dsPerfDrawer) m_dsPerfDrawer->hide();
        if (m_dsPerfToggleBtn) m_dsPerfToggleBtn->setChecked(false);
    });
    pHdr->addWidget(m_dsDrawerMetricsLbl, 1);
    pHdr->addWidget(hidePerfBtn);
    pLay->addLayout(pHdr);

    m_dsFrameTimeGraph = new FrameTimeGraphWidget(m_dsPerfDrawer);
    m_dsFrameTimeGraph->setFixedHeight(112);
    pLay->addWidget(m_dsFrameTimeGraph);
    m_dsPerfDrawer->hide();

    // Floating Quick Menu Overlay (triggered via Select+Start, Menu button, or top-right corner double-tap)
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
        m_dsBottomCanvas->forceNextUpload(2);
        if (m_stage) m_stage->showToast(QStringLiteral("Screens Swapped"));
        m_dsQuickOverlay->hide();
        m_host->setPaused(false);
    });
    auto *shaderBtn = new QPushButton(QStringLiteral("Shader"), m_dsQuickOverlay);
    connect(shaderBtn, &QPushButton::clicked, this, [this]() {
        cycleActiveShader();
        if (m_dsBottomCanvas) m_dsBottomCanvas->forceNextUpload(2);
        m_dsQuickOverlay->hide();
        m_host->setPaused(false);
    });
    auto *resumeBtn = new QPushButton(QStringLiteral("▶ Resume"), m_dsQuickOverlay);
    resumeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    connect(resumeBtn, &QPushButton::clicked, this, [this]() {
        m_dsQuickOverlay->hide();
        if (m_dsBottomCanvas) m_dsBottomCanvas->forceNextUpload(2);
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

RetroGlCanvas *RetroidDeckWindow::ensureDsBottomCanvas() {
    if (!m_dsBottomCanvas && m_dsContainer && m_dsLayout) {
        // DP-1 bottom NDS canvas uses swapInterval=0 + ARMv8 CRC32 Dirty-Screen Zero-Upload Gating!
        m_dsBottomCanvas = new RetroGlCanvas(m_dsContainer, 0);
        m_dsBottomCanvas->setSlice(CanvasSlice::BottomHalf);
        m_dsBottomCanvas->setDirtyScreenGatingEnabled(true);
        m_dsBottomCanvas->setEnableTouchPointer(true);
        m_dsBottomCanvas->setBackgroundColor(canvasBgForTheme(m_cfg.colorTheme));
        connect(m_dsBottomCanvas, &RetroGlCanvas::pointerChanged, m_host, &LibretroHost::setPointerState);
        connect(m_dsBottomCanvas, &RetroGlCanvas::cornerQuickMenuRequested, this, &RetroidDeckWindow::toggleDsQuickOverlay);
        m_dsLayout->addWidget(m_dsBottomCanvas, 1);
        if (m_dsPerfDrawer) m_dsPerfDrawer->raise();
        if (m_dsQuickOverlay) m_dsQuickOverlay->raise();
    }
    return m_dsBottomCanvas;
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
    if (m_podFrameTimeGraph)
        m_podFrameTimeGraph->setThemeMode(mode);
    if (m_dsFrameTimeGraph)
        m_dsFrameTimeGraph->setThemeMode(mode);
}

void RetroidDeckWindow::applyTelemetryVisibility() {
    if (m_podFrameTimeGraph)
        m_podFrameTimeGraph->setVisible(m_cfg.showFrameTimeGraph);
    if (m_podMetricsRow)
        m_podMetricsRow->setVisible(m_cfg.showHardwareMetrics);
    if (m_dsFrameTimeGraph)
        m_dsFrameTimeGraph->setVisible(m_cfg.showFrameTimeGraph);
    if (m_dsDrawerMetricsLbl)
        m_dsDrawerMetricsLbl->setVisible(m_cfg.showHardwareMetrics);
    if (m_dsPerfToggleBtn)
        m_dsPerfToggleBtn->setVisible(m_cfg.showFrameTimeGraph || m_cfg.showHardwareMetrics);
    if (!m_cfg.showFrameTimeGraph && !m_cfg.showHardwareMetrics && m_dsPerfDrawer && m_dsPerfDrawer->isVisible()) {
        m_dsPerfDrawer->hide();
        if (m_dsPerfToggleBtn)
            m_dsPerfToggleBtn->setChecked(false);
    }
}

void RetroidDeckWindow::pushFrameTimeSamples(const QVector<double> &samplesMs) {
    if (samplesMs.isEmpty())
        return;
    if (m_podFrameTimeGraph)
        m_podFrameTimeGraph->pushSamples(samplesMs);
    if (m_dsFrameTimeGraph)
        m_dsFrameTimeGraph->pushSamples(samplesMs);
    m_lastFrameMs = samplesMs.last();
    if (m_lastFrameMs > 0.1)
        m_lastFps = 1000.0 / m_lastFrameMs;
}

bool RetroidDeckWindow::acquireGamemodeForSystem(const QString &systemId) {
    const PerformanceMode mode = parsePerformanceMode(m_cfg.performanceMode);
    if (!shouldActivateGamemode(mode, systemId))
        return false;
    if (!m_gamemodeActive) {
        m_gamemodeActive = true;
        if (m_gamemodeHook)
            m_gamemodeHook(true);
        else
            invokeGamemodeCtl(true);
    }
    return true;
}

void RetroidDeckWindow::releaseGamemode() {
    if (!m_gamemodeActive)
        return;
    m_gamemodeActive = false;
    if (m_gamemodeHook)
        m_gamemodeHook(false);
    else
        invokeGamemodeCtl(false);
}

void RetroidDeckWindow::resetMangoHudReader() {
    m_mangohudCsvPath.clear();
    m_mangohudReadOffset = 0;
    m_mangohudFpsCol = 0;
    m_mangohudFtCol = 1;
    m_mangohudHeaderParsed = false;
}

QVector<double> RetroidDeckWindow::ingestMangoHudCsv(const QString &dirOrFilePath, qint64 minEpochSec) {
    QVector<double> out;
    if (dirOrFilePath.isEmpty())
        return out;

    QString csvPath;
    const QFileInfo fi(dirOrFilePath);
    if (fi.exists() && fi.isFile()) {
        csvPath = fi.absoluteFilePath();
    } else {
        const QDir dir = fi.isDir() ? QDir(dirOrFilePath) : fi.dir();
        if (!dir.exists())
            return out;
        const QFileInfoList csvs = dir.entryInfoList({QStringLiteral("*.csv")}, QDir::Files, QDir::Time);
        for (const QFileInfo &ci : csvs) {
            if (ci.fileName().endsWith(QLatin1String("_summary.csv"), Qt::CaseInsensitive))
                continue;
            if (minEpochSec > 0 && ci.lastModified().toSecsSinceEpoch() + 5 < minEpochSec)
                continue;
            csvPath = ci.absoluteFilePath();
            break;
        }
    }

    if (csvPath.isEmpty() || !QFileInfo::exists(csvPath))
        return out;

    if (m_mangohudCsvPath != csvPath) {
        resetMangoHudReader();
        m_mangohudCsvPath = csvPath;
    }

    QFile mf(csvPath);
    if (!mf.open(QIODevice::ReadOnly))
        return out;

    const qint64 sz = mf.size();
    if (sz < m_mangohudReadOffset) {
        m_mangohudReadOffset = 0;
        m_mangohudHeaderParsed = false;
    }

    if (!m_mangohudHeaderParsed) {
        bool sawNumericData = false;
        for (int h = 0; h < 8 && !mf.atEnd(); ++h) {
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
                mf.readLine();
            }
            m_mangohudReadOffset = mf.pos();
        }
    } else if (m_mangohudReadOffset > 0 && m_mangohudReadOffset <= sz) {
        mf.seek(m_mangohudReadOffset);
    }

    const QByteArray chunk = m_mangohudHeaderParsed ? mf.read(16384) : QByteArray();
    if (!chunk.isEmpty()) {
        const int lastNl = chunk.lastIndexOf('\n');
        const QByteArray complete = (lastNl >= 0) ? chunk.left(lastNl) : chunk;
        if (lastNl >= 0)
            m_mangohudReadOffset += lastNl + 1;
        else
            m_mangohudReadOffset += chunk.size();

        const QList<QByteArray> lines = complete.split('\n');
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
                out.append(sampleFt);
                m_lastFrameMs = sampleFt;
                m_lastFps = sampleFps;
            }
        }
    }

    if (!out.isEmpty())
        pushFrameTimeSamples(out);
    return out;
}

StandaloneLaunchPlan RetroidDeckWindow::buildStandaloneLaunchPlan(const QString &emuBin,
                                                                  const QStringList &emuArgs,
                                                                  const RomEntry &rom,
                                                                  const SystemSpec &sys,
                                                                  const RetroidConfig &cfg,
                                                                  bool gamemodeOwned,
                                                                  const QString &mangohudDir,
                                                                  const QString &tasksetBin,
                                                                  const QString &uclampsetBin,
                                                                  const QString &mangohudBin,
                                                                  const QProcessEnvironment &baseEnv) {
    Q_UNUSED(rom);
    StandaloneLaunchPlan plan;
    plan.env = baseEnv;
    plan.mangohudDir = mangohudDir;

    auto setIfMissing = [&](const QString &key, const QString &val) {
        if (!plan.env.contains(key) || plan.env.value(key).trimmed().isEmpty())
            plan.env.insert(key, val);
    };

    const QString emuBaseLower = QFileInfo(emuBin).fileName().toLower();
    const bool isAzahar = (emuBaseLower == QLatin1String("azahar"));
    const bool isDolphin = (emuBaseLower == QLatin1String("dolphin-duo") ||
                            emuBaseLower.startsWith(QLatin1String("dolphin-emu")));
    const bool isRetroArch = (emuBaseLower == QLatin1String("retroarch"));

    // Proven SM6125 Turnip Vulkan 1.3 + Freedreno GLES tuning (matches OS-wide 60-duo-gpu.conf;
    // Azahar PICA200 and Dolphin GC/Wii EFB-copy multi-pass splits thrash Adreno 610's 256 KB GMEM;
    // sysmem yields +99-117% 3DS 2x FPS, +123% GC 2x FPS, and +28% Wii 1x FPS!
    // RetroArch Turnip Vulkan keeps GMEM+LRZ enabled and enforces deterministic FIFO + VBlank-phase PLL pacing.)
    setIfMissing(QStringLiteral("MESA_VK_ENABLE_SUBMIT_THREAD"), QStringLiteral("false"));
    setIfMissing(QStringLiteral("TU_DEBUG"),
                 (isAzahar || isDolphin) ? QStringLiteral("noconform,sysmem") : QStringLiteral("noconform"));
    if (isRetroArch) {
        setIfMissing(QStringLiteral("MESA_VK_WSI_PRESENT_MODE"), QStringLiteral("fifo"));
        setIfMissing(QStringLiteral("DUO_RA_VSYNC_PACE"), QStringLiteral("1"));
        // Phase C verified RetroArch rule: wire universal libduo_sched.so v2 (A53 offload for
        // threaded-ml/disk$/traceq0 -> -99.5% PS1 4x SD to 0.017 ms, +26.3% NDS 1% low, 0.00% KWin),
        // and explicitly DO NOT set PIPEWIRE_LATENCY=1024/48000 (21.3 ms quantum exceeds 16.67 ms
        // frame period under audio_sync=true and regresses RetroArch SD by +22.9..35.7%!).
        const QString schedSo = QStringLiteral("/usr/local/lib/libduo_sched.so");
        if (plan.env.value(QStringLiteral("DUO_RA_SCHED")) != QLatin1String("0") && QFileInfo::exists(schedSo)) {
            const QString curPreload = plan.env.value(QStringLiteral("LD_PRELOAD")).trimmed();
            const QStringList parts = curPreload.split(QLatin1Char(':'), Qt::SkipEmptyParts);
            if (!parts.contains(schedSo))
                plan.env.insert(QStringLiteral("LD_PRELOAD"),
                                curPreload.isEmpty() ? schedSo : (schedSo + QLatin1Char(':') + curPreload));
        }
    }
    setIfMissing(QStringLiteral("mesa_glthread"), QStringLiteral("true"));
    setIfMissing(QStringLiteral("MESA_GLTHREAD"), QStringLiteral("true"));
    setIfMissing(QStringLiteral("MESA_SHADER_CACHE_MAX_SIZE"), QStringLiteral("2G"));
    setIfMissing(QStringLiteral("MESA_DISK_CACHE_SINGLE_FILE"), QStringLiteral("1"));
    setIfMissing(QStringLiteral("MALLOC_ARENA_MAX"), QStringLiteral("2"));

    const QString cacheBase = !plan.env.value(QStringLiteral("XDG_CACHE_HOME")).trimmed().isEmpty()
                                  ? plan.env.value(QStringLiteral("XDG_CACHE_HOME")).trimmed()
                                  : (QDir::homePath() + QStringLiteral("/.cache"));
    const QString shaderDir = cacheBase + QStringLiteral("/duostack/duoretroid/mesa_shaders/") +
                              (sys.id.isEmpty() ? QStringLiteral("common") : sys.id);
    QDir().mkpath(shaderDir);
    setIfMissing(QStringLiteral("MESA_SHADER_CACHE_DIR"), shaderDir);

    const QString turnipIcd = QStringLiteral("/usr/share/vulkan/icd.d/10_freedreno_a610.json");
    if (QFileInfo::exists(turnipIcd))
        setIfMissing(QStringLiteral("VK_ICD_FILENAMES"), turnipIcd);

    // Coordinate RAII gamemode ownership with standalone wrappers (PPSSPPSDL / azahar / retroarch)
    if (gamemodeOwned)
        plan.env.insert(QStringLiteral("DUORETROID_GAMEMODE_OWNED"), QStringLiteral("1"));
    else
        plan.env.remove(QStringLiteral("DUORETROID_GAMEMODE_OWNED"));

    // MangoHud v0.7.x invisible CSV logging (NEVER use no_display which disables autostart_log!)
    // Skip MangoHud on dual-swapchain Azahar (3DS): hooking both DSI-1 & DP-1 Vulkan swapchains
    // costs -13% to -20% FPS on Adreno 610, and DP-1 hosts Azahar's own bottom touchscreen anyway.
    const bool enableMango = !isAzahar && !mangohudDir.isEmpty() && (cfg.showFrameTimeGraph || cfg.showHardwareMetrics);
    if (enableMango) {
        QDir().mkpath(mangohudDir);
        setIfMissing(QStringLiteral("MANGOHUD"), QStringLiteral("1"));
        setIfMissing(QStringLiteral("MANGOHUD_DLSYM"), QStringLiteral("1"));
        const QString mhCfg = QStringLiteral(
            "alpha=0,background_alpha=0,fps_only,log_interval=250,autostart_log=2,output_folder=%1")
            .arg(mangohudDir);
        setIfMissing(QStringLiteral("MANGOHUD_CONFIG"), mhCfg);
    }

    QStringList chain;
    chain.append(emuBin);
    chain.append(emuArgs);

    if (enableMango && !mangohudBin.isEmpty())
        chain.prepend(mangohudBin);

    if (!uclampsetBin.isEmpty()) {
        chain.prepend(QStringLiteral("--"));
        chain.prepend(QStringLiteral("640"));
        chain.prepend(QStringLiteral("-m"));
        chain.prepend(uclampsetBin);
    }

    // Azahar & Dolphin use internal big.LITTLE thread pinning (Core0/CPU->4, Core1/Video->5,
    // Vulkan/Shader->6-7, Qt/Audio/Hotkey->0-3); do not trap Audio/Qt onto BIG 4-7 with an outer taskset.
    const bool skipOuterTaskset =
        (isAzahar && (plan.env.value(QStringLiteral("DUO_AZAHAR_THREAD_PIN")) != QLatin1String("0"))) ||
        (isDolphin && (plan.env.value(QStringLiteral("DUO_DOLPHIN_THREAD_PIN")) != QLatin1String("0")));

    if (!tasksetBin.isEmpty() && !skipOuterTaskset) {
        chain.prepend(QStringLiteral("4-7"));
        chain.prepend(QStringLiteral("-c"));
        chain.prepend(tasksetBin);
    }

    if (!chain.isEmpty()) {
        plan.program = chain.takeFirst();
        plan.args = chain;
    }
    return plan;
}

void RetroidDeckWindow::rebuildSystemChips() {
    for (QPushButton *b : m_sysChipBtns) {
        m_sysChipLayout->removeWidget(b);
        b->hide();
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
        if (sys.browseOnly && cnt == 0)
            continue;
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

    m_visibleRoms = m_lib->romsForSystem(m_activeSystemId,
                                         m_searchEdit ? m_searchEdit->text() : QString{},
                                         m_favsOnly,
                                         m_sourceFilter);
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
        // Cocoon Dual: tactile 4x2 cartridge tiles with clean 2-line title + [SYS · badge] room
        m_gameList->setViewMode(QListView::IconMode);
        m_gameList->setFlow(QListView::LeftToRight);
        m_gameList->setWrapping(true);
        m_gameList->setIconSize(QSize(124, 66));
        m_gameList->setGridSize(QSize(182, 138));
        m_gameList->setSpacing(6);
    }

    int restoreRow = 0;
    for (int i = 0; i < m_visibleRoms.size(); ++i) {
        const RomEntry &r = m_visibleRoms.at(i);
        if (r.id == prevId)
            restoreRow = i;
        const SystemSpec *sys = m_lib->findSystem(r.systemId);
        const QString sysTag = sys ? sys->shortName : r.systemId.toUpper();

        QString badgeTag = sysTag;
        if (r.rommId > 0 && m_rommDownloads) {
            if (const RommDownloadJob *job = m_rommDownloads->findActiveOrQueuedJobForRom(r.rommId)) {
                badgeTag = QStringLiteral("%1 · ⬇%2%").arg(sysTag).arg(job->progressPercent());
            } else if (!r.playableOnDevice) {
                badgeTag = QStringLiteral("%1 · ☁ Browse").arg(sysTag);
            } else if (!r.installedLocally) {
                badgeTag = QStringLiteral("%1 · ☁").arg(sysTag);
            } else {
                badgeTag = QStringLiteral("%1 · ✓").arg(sysTag);
            }
        }

        QString label;
        if (preset == FrontendThemePreset::EsdeCompact) {
            label = QStringLiteral("%1%2  ·  %3  ·  %4")
                        .arg(r.favorite ? QStringLiteral("★ ") : QString{}, r.title, badgeTag,
                             r.installedLocally ? formatPlayTime(r.playTimeSeconds) : formatBytes(r.fileSizeBytes));
        } else {
            label = QStringLiteral("%1%2\n[%3]").arg(r.favorite ? QStringLiteral("★ ") : QString{}, r.title, badgeTag);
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
    if (m_evictBtn) m_evictBtn->hide();
    if (m_portCfgBtn) m_portCfgBtn->hide();
    if (m_syncRomSaveBtn) m_syncRomSaveBtn->hide();

    if (!valid) {
        if (m_stage && !m_stage->isShowingGame())
            m_stage->showEmptyShowcase(m_lib->findSystem(m_activeSystemId), m_lib->allRoms().size());
        return;
    }

    const RomEntry &rom = m_visibleRoms.at(row);
    const SystemSpec *sys = m_lib->findSystem(rom.systemId);
    if (m_favBtn)
        m_favBtn->setText(rom.favorite ? QStringLiteral("★ Fav") : QStringLiteral("☆ Fav"));

    const RommDownloadJob *activeJob = (rom.rommId > 0 && m_rommDownloads)
                                           ? m_rommDownloads->findActiveOrQueuedJobForRom(rom.rommId)
                                           : nullptr;

    if (m_playBtn) {
        if (activeJob) {
            if (activeJob->state == RommDownloadState::Downloading || activeJob->state == RommDownloadState::Queued) {
                m_playBtn->setText(QStringLiteral("⏸ Pause %1%").arg(activeJob->progressPercent()));
                m_playBtn->setEnabled(true);
            } else {
                m_playBtn->setText(QStringLiteral("▶ Resume %1%").arg(activeJob->progressPercent()));
                m_playBtn->setEnabled(true);
            }
        } else if (!rom.installedLocally) {
            m_playBtn->setText(QStringLiteral("⬇ Download"));
            m_playBtn->setEnabled(rom.rommId > 0 && m_cfg.romm.enabled);
        } else if (!rom.playableOnDevice) {
            m_playBtn->setText(QStringLiteral("☁ Browse Only"));
            m_playBtn->setEnabled(false);
        } else {
            m_playBtn->setText(QStringLiteral("▶ Play"));
            m_playBtn->setEnabled(true);
        }
    }

    if (m_evictBtn && rom.rommId > 0 && m_rommDownloads && m_rommDownloads->isRomInstalledLocally(rom.rommId))
        m_evictBtn->show();
    if (m_portCfgBtn && rom.systemId == QLatin1String("ports"))
        m_portCfgBtn->show();
    if (m_syncRomSaveBtn && rom.installedLocally && rom.rommId > 0 && m_cfg.romm.enabled)
        m_syncRomSaveBtn->show();

    // Auto-fetch RomM cover art on demand (same-origin safe, cached locally)
    if (rom.rommId > 0 && (rom.boxArtPath.isEmpty() || !QFileInfo::exists(rom.boxArtPath)) &&
        m_rommClient && m_rommClient->isConfigured()) {
        const QString cov = !rom.coverUrlLarge.isEmpty() ? rom.coverUrlLarge : rom.coverUrlSmall;
        if (!cov.isEmpty()) {
            const int rid = rom.rommId;
            m_rommClient->downloadCover(rid, cov, !rom.coverUrlLarge.isEmpty(), [this, rid](bool ok, const QString &p) {
                if (ok && !p.isEmpty())
                    m_lib->setBoxArtForRommId(rid, p);
            });
        }
    }

    if (m_stage && !m_stage->isShowingGame())
        m_stage->showBrowseShowcase(&rom, sys, RetroidLibrary::saveSlotsForRom(rom), activeJob);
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
    if (!rom.installedLocally) {
        if (rom.rommId > 0 && m_rommDownloads) {
            if (const RommRomItem *cat = m_lib->findRommCatalogItem(rom.rommId))
                m_rommDownloads->enqueueDownload(*cat);
        }
        return;
    }
    if (!rom.playableOnDevice) {
        const QString msg = QStringLiteral("Browse / Download Only on SM6125 (%1)").arg(rom.systemId.toUpper());
        if (m_libStatusLabel) m_libStatusLabel->setText(msg);
        if (m_stage) m_stage->showToast(msg, 2800);
        return;
    }

    stopActiveGame();

    // Auto Pre-Launch Save Pull (never blocks gameplay when offline!)
    if (m_cfg.romm.enabled && rom.rommId > 0 && m_rommSync &&
        parseRommSaveSyncMode(m_cfg.romm.saveSyncMode) == RommSaveSyncMode::Auto) {
        QString emuName;
        if (rom.systemId == QLatin1String("ports")) {
            emuName = PortManager::resolvePortSlug(rom) + QStringLiteral("-recompiled");
        } else {
            const QString coreHint = explicitCoreOverride.isEmpty() ? m_lib->resolveCorePathForRom(rom) : explicitCoreOverride;
            emuName = coreHint.isEmpty() ? QStringLiteral("libretro") : QFileInfo(coreHint).baseName();
        }
        m_rommSync->pullBeforeLaunch(rom, emuName, [this, rom, explicitCoreOverride](bool, const QString &msg) {
            if (!msg.isEmpty() && m_stage)
                m_stage->showToast(msg, 1800);
            launchRomResolved(rom, explicitCoreOverride);
        });
        return;
    }
    launchRomResolved(rom, explicitCoreOverride);
}

void RetroidDeckWindow::launchRomResolved(const RomEntry &rom, const QString &explicitCoreOverride) {
    const SystemSpec *sysPtr = m_lib->findSystem(rom.systemId);
    const SystemSpec fallbackSys = sysPtr ? *sysPtr : m_lib->systems().first();

    if (rom.systemId == QLatin1String("ports")) {
        m_activeRomCopy = rom;
        m_activeSessionStartIso = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
        m_activeEmulatorName = PortManager::resolvePortSlug(rom) + QStringLiteral("-recompiled");
        if (m_rommSync && rom.rommId > 0)
            m_rommSync->startPeriodicSessionSync(rom, m_activeEmulatorName);
        launchPortGame(rom, fallbackSys);
        return;
    }

    QString corePath = explicitCoreOverride.isEmpty() ? m_lib->resolveCorePathForRom(rom) : explicitCoreOverride;
    const QString standalone = m_lib->resolveStandaloneBinaryForSystem(rom.systemId);
    const QString raBin = QStandardPaths::findExecutable(QStringLiteral("retroarch"));

    m_activeRomCopy = rom;
    m_activeSessionStartIso = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    m_activeEmulatorName = !corePath.isEmpty() ? QFileInfo(corePath).baseName()
                                               : (!standalone.isEmpty() ? QFileInfo(standalone).baseName() : QStringLiteral("libretro"));
    if (m_rommSync && rom.rommId > 0)
        m_rommSync->startPeriodicSessionSync(rom, m_activeEmulatorName);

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

void RetroidDeckWindow::setRunAheadOverride(bool enabled) {
    m_cfg.runAhead2D = enabled;
    if (m_runAheadCheck) {
        QSignalBlocker blk(m_runAheadCheck);
        m_runAheadCheck->setChecked(enabled);
    }
    if (m_host)
        m_host->setRunAheadEnabled(enabled);
}

bool RetroidDeckWindow::loadBenchStateFile(const QString &statePath) {
    if (!m_host || !m_host->isRunning() || statePath.isEmpty())
        return false;
    const bool ok = m_host->loadStateFromFile(statePath);
    if (ok && m_dsBottomCanvas)
        m_dsBottomCanvas->forceNextUpload(2);
    return ok;
}

void RetroidDeckWindow::launchEmbeddedCore(const QString &corePath, const RomEntry &rom, const SystemSpec &sys) {
    m_activeRomId = rom.id;
    m_activeSystemIdPlaying = sys.id;
    m_portPlayingActive = false;
    if (m_podBodyStack) m_podBodyStack->setCurrentIndex(0);
    m_activeShader = parseShaderPreset(rom.shaderOverride.isEmpty() ? sys.defaultShader : rom.shaderOverride);
    m_dsSwapped = false;
    m_retroArchIpcActive = false;
    m_mangohudDir.clear();
    resetMangoHudReader();
    if (m_podFrameTimeGraph) m_podFrameTimeGraph->clearSamples();
    if (m_dsFrameTimeGraph) m_dsFrameTimeGraph->clearSamples();
    if (m_dsBottomCanvas) {
        m_dsBottomCanvas->resetDirtyStats();
        m_dsBottomCanvas->forceNextUpload(2);
    }
    m_lastFps = 0.0;
    m_lastFrameMs = 0.0;

    acquireGamemodeForSystem(sys.id);

    m_host->setPerformanceMode(parsePerformanceMode(m_cfg.performanceMode));
    m_host->setRewindEnabled(m_cfg.rewindEnabled);
    m_host->setRunAheadEnabled(m_cfg.runAhead2D);
    m_host->setAudioVolume(m_cfg.audioVolume);

    QString err;
    if (!m_host->loadGame(corePath, rom, sys, RetroidLibrary::biosDir(), RetroidLibrary::savesDir(), err)) {
        // Automatic fallback: if core required 3D HW render (OpenGL/Vulkan), hand off to RetroArch Turnip Vulkan 1.3!
        const bool needsHw = m_host->requestedHwRender();
        releaseGamemode();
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
    applyTelemetryVisibility();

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
    updateTelemetryStrip();

    if (m_stage) {
        m_stage->showGameStage(m_host->isDualScreenGame(), m_dsSwapped, m_activeShader);
        if (m_stage->gameCanvas())
            m_stage->gameCanvas()->setVBlankPumpEnabled(true);
        m_stage->showToast(QStringLiteral("▶ %1 (%2)").arg(rom.title, m_host->coreName()), 2000);
    }
    if (m_host->isDualScreenGame()) {
        if (RetroGlCanvas *bcv = ensureDsBottomCanvas()) {
            bcv->resetDirtyStats();
            bcv->setShaderPreset(m_activeShader);
            bcv->setSlice(CanvasSlice::BottomHalf);
            bcv->forceNextUpload(2);
        }
        if (m_dsPerfDrawer) m_dsPerfDrawer->hide();
        if (m_dsPerfToggleBtn) m_dsPerfToggleBtn->setChecked(false);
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

QString RetroidDeckWindow::buildRetroArchAppendConfig(const QString &videoDriver,
                                                      bool rewindEnabled,
                                                      const QString &biosDir,
                                                      const QString &coreOptDir,
                                                      const QString &saveDir,
                                                      const QString &stateDir) {
    return QStringLiteral(
        "config_save_on_exit = \"false\"\n"
        "libretro_info_path = \"/usr/share/libretro/info\"\n"
        "core_info_savestate_bypass = \"true\"\n"
        "video_driver = \"%1\"\n"
        "audio_driver = \"pulse\"\n"
        "audio_sync = \"true\"\n"
        "audio_rate_control = \"true\"\n"
        "audio_max_timing_skew = \"0.050000\"\n"
        "audio_latency = \"64\"\n"
        "menu_driver = \"ozone\"\n"
        "video_fullscreen = \"true\"\n"
        "video_windowed_fullscreen = \"true\"\n"
        "video_fullscreen_x = \"1200\"\n"
        "video_fullscreen_y = \"675\"\n"
        "video_refresh_rate = \"59.812000\"\n"
        "video_max_swapchain_images = \"2\"\n"
        "vulkan_gpu_index = \"0\"\n"
        "video_vsync = \"true\"\n"
        "vrr_runloop_enable = \"false\"\n"
        "network_cmd_enable = \"true\"\n"
        "network_cmd_port = \"55355\"\n"
        "savestate_auto_index = \"false\"\n"
        "state_slot = \"0\"\n"
        "sort_savefiles_enable = \"false\"\n"
        "sort_savestates_enable = \"false\"\n"
        "rewind_enable = \"%2\"\n"
        "system_directory = \"%3\"\n"
        "rgui_config_directory = \"%4\"\n"
        "savefile_directory = \"%5\"\n"
        "savestate_directory = \"%6\"\n")
        .arg(videoDriver,
             rewindEnabled ? QStringLiteral("true") : QStringLiteral("false"),
             biosDir, coreOptDir, saveDir, stateDir);
}

void RetroidDeckWindow::launchRetroArchVulkan(const QString &corePath, const RomEntry &rom, const SystemSpec &sys) {
    const QString raBin = QStandardPaths::findExecutable(QStringLiteral("retroarch"));
    if (raBin.isEmpty()) {
        launchEmbeddedCore(corePath, rom, sys);
        return;
    }

    // Generate clean Turnip Vulkan 1.3 + DSI-1 native 1200x675 swapchain + UDP Companion Pod --appendconfig
    const QString raCfgPath = RetroidLibrary::configDir() + QStringLiteral("/retroarch_vulkan.cfg");
    const QString saveDir = RetroidLibrary::savesDir() + QLatin1Char('/') + sys.id;
    const QString stateDir = RetroidLibrary::statesDir() + QLatin1Char('/') + sys.id;
    QDir().mkpath(RetroidLibrary::configDir());
    QDir().mkpath(saveDir);
    QDir().mkpath(stateDir);

    const QString coreBase = QFileInfo(corePath).baseName().toLower();
    const QString videoDriver = (coreBase.contains(QLatin1String("citra")) ||
                                 coreBase.contains(QLatin1String("yabasanshiro")) ||
                                 coreBase.contains(QLatin1String("kronos")))
                                    ? QStringLiteral("glcore")
                                    : QStringLiteral("vulkan");
    const QString raCoreOptDir = QDir::homePath() + QStringLiteral("/.config/retroarch/config");

    QSaveFile cf(raCfgPath);
    if (cf.open(QIODevice::WriteOnly | QIODevice::Text)) {
        // Never enable per-frame RetroArch rewind on heavy 3D systems (12+ MB PS1/DC states cost +15% GPU & +40% CPU!)
        const bool raRewind = m_cfg.rewindEnabled && !isDemandingSystem(sys.id);
        const QString cfgText = buildRetroArchAppendConfig(
            videoDriver, raRewind, RetroidLibrary::biosDir(), raCoreOptDir, saveDir, stateDir);
        cf.write(cfgText.toUtf8());
        cf.commit();
    }

    m_activeRomId = rom.id;
    m_activeSystemIdPlaying = sys.id;
    m_retroArchIpcActive = true;
    m_raCurrentSlot = 0;
    m_sessionTimer.start();
    m_standaloneLaunchEpochSec = QDateTime::currentSecsSinceEpoch();
    if (m_podFrameTimeGraph) m_podFrameTimeGraph->clearSamples();
    if (m_dsFrameTimeGraph) m_dsFrameTimeGraph->clearSamples();
    resetMangoHudReader();
    m_lastFps = 0.0;
    m_lastFrameMs = 0.0;

    const bool gmOwned = acquireGamemodeForSystem(sys.id);

    const QString runtimeDir = !qEnvironmentVariableIsEmpty("XDG_RUNTIME_DIR")
                                   ? qEnvironmentVariable("XDG_RUNTIME_DIR")
                                   : QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    m_mangohudDir = runtimeDir + QStringLiteral("/duoretroid-mangohud");

    const QStringList raArgs = {QStringLiteral("--appendconfig"), raCfgPath, QStringLiteral("-L"), corePath, rom.filePath};
    const StandaloneLaunchPlan plan = buildStandaloneLaunchPlan(
        raBin, raArgs, rom, sys, m_cfg, gmOwned, m_mangohudDir,
        QStandardPaths::findExecutable(QStringLiteral("taskset")),
        QStandardPaths::findExecutable(QStringLiteral("uclampset")),
        QStandardPaths::findExecutable(QStringLiteral("mangohud")));

    if (m_inhibitor) m_inhibitor->setInhibited(true, QStringLiteral("DuoRetroid gameplay active"));
    m_telemetryTimer->start();
    applyTelemetryVisibility();

    auto *proc = new QProcess(this);
    proc->setProcessEnvironment(plan.env);
    m_standaloneProc = proc;
    connect(proc, &QProcess::finished, this, [this, proc](int, QProcess::ExitStatus) {
        if (m_standaloneProc == proc)
            m_standaloneProc = nullptr;
        m_retroArchIpcActive = false;
        proc->deleteLater();
        stopActiveGame();
    });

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
    m_portPlayingActive = false;
    if (m_podBodyStack) m_podBodyStack->setCurrentIndex(0);
    refreshCompanionSlots();
    readTopScreenBrightness();
    updateTelemetryStrip();
    if (!sys.dualScreen)
        resetInGameIdleTimer();

    proc->start(plan.program, plan.args);
}

QStringList RetroidDeckWindow::buildStandaloneArgs(const QString &emuBin, const RomEntry &rom) {
    const QString base = QFileInfo(emuBin).fileName().toLower();
    // DuoLinux SM6125 wrappers (dolphin-duo, ps2-duo, vita3k-duo) accept <rom> directly
    if (base == QLatin1String("dolphin-duo") ||
        base == QLatin1String("ps2-duo") ||
        base == QLatin1String("vita3k-duo")) {
        return {rom.filePath};
    }
    if (base == QLatin1String("ppssppsdl") || base == QLatin1String("ppsspp")) {
        return {QStringLiteral("--fullscreen"), QStringLiteral("--pause-menu-exit"), rom.filePath};
    }
    if (base == QLatin1String("azahar")) {
        return {QStringLiteral("--fullscreen"), rom.filePath};
    }
    if (base.contains(QLatin1String("dolphin")))
        return {QStringLiteral("-e"), rom.filePath};
    if (base.contains(QLatin1String("armsx2"))) {
        if (rom.filePath.endsWith(QLatin1String(".elf"), Qt::CaseInsensitive))
            return {QStringLiteral("-batch"), QStringLiteral("-fullscreen"), QStringLiteral("-elf"), rom.filePath};
        return {QStringLiteral("-batch"), QStringLiteral("-fullscreen"), QStringLiteral("-fastboot"), QStringLiteral("--"), rom.filePath};
    }
    if (base == QLatin1String("play")) {
        const bool isElf = rom.filePath.endsWith(QLatin1String(".elf"), Qt::CaseInsensitive);
        return {QStringLiteral("--fullscreen"), isElf ? QStringLiteral("--elf") : QStringLiteral("--disc"), rom.filePath};
    }
    if (base.contains(QLatin1String("vita3k")))
        return {QStringLiteral("--fullscreen"), rom.filePath};
    return {rom.filePath};
}

void RetroidDeckWindow::launchStandaloneEmulator(const QString &emuBin, const RomEntry &rom, const SystemSpec &sys) {
    m_activeRomId = rom.id;
    m_activeSystemIdPlaying = sys.id;
    m_portPlayingActive = false;
    if (m_podBodyStack) m_podBodyStack->setCurrentIndex(0);
    m_retroArchIpcActive = false;
    m_sessionTimer.start();
    m_standaloneLaunchEpochSec = QDateTime::currentSecsSinceEpoch();
    if (m_podFrameTimeGraph) m_podFrameTimeGraph->clearSamples();
    if (m_dsFrameTimeGraph) m_dsFrameTimeGraph->clearSamples();
    resetMangoHudReader();
    m_lastFps = 0.0;
    m_lastFrameMs = 0.0;

    const bool gmOwned = acquireGamemodeForSystem(sys.id);

    const QString runtimeDir = !qEnvironmentVariableIsEmpty("XDG_RUNTIME_DIR")
                                   ? qEnvironmentVariable("XDG_RUNTIME_DIR")
                                   : QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    m_mangohudDir = runtimeDir + QStringLiteral("/duoretroid-mangohud");

    const QStringList emuArgs = buildStandaloneArgs(emuBin, rom);

    const StandaloneLaunchPlan plan = buildStandaloneLaunchPlan(
        emuBin, emuArgs, rom, sys, m_cfg, gmOwned, m_mangohudDir,
        QStandardPaths::findExecutable(QStringLiteral("taskset")),
        QStandardPaths::findExecutable(QStringLiteral("uclampset")),
        QStandardPaths::findExecutable(QStringLiteral("mangohud")));

    if (m_inhibitor) m_inhibitor->setInhibited(true, QStringLiteral("DuoRetroid gameplay active"));
    m_telemetryTimer->start();
    applyTelemetryVisibility();

    auto *proc = new QProcess(this);
    proc->setProcessEnvironment(plan.env);
    m_standaloneProc = proc;
    connect(proc, &QProcess::finished, this, [this, proc](int, QProcess::ExitStatus) {
        if (m_standaloneProc == proc)
            m_standaloneProc = nullptr;
        proc->deleteLater();
        stopActiveGame();
    });

    m_header->setTabVisible(TabPlaying, true);
    m_header->setActiveTab(TabPlaying);
    m_tabStack->setCurrentIndex(TabPlaying);
    m_rootStack->setCurrentIndex(0);
    m_podTitleLabel->setText(rom.title);
    updateTelemetryStrip();
    if (!sys.dualScreen)
        resetInGameIdleTimer();

    proc->start(plan.program, plan.args);
}

void RetroidDeckWindow::populatePortCompanion(const RomEntry &rom,
                                              const PortSpec &spec,
                                              const PortSettings &ps,
                                              const QString &gptkPath) {
    if (m_portScaleBtn)
        m_portScaleBtn->setText(QStringLiteral("Res: %1%").arg(std::clamp(ps.renderScalePercent, 25, 100)));
    if (m_portCapBtn)
        m_portCapBtn->setText(QStringLiteral("Cap: %1").arg(ps.fpsCap <= 30 ? 30 : 60));
    if (m_portSaveStatusLbl) {
        m_portSaveStatusLbl->setText((rom.rommId > 0 && m_cfg.romm.enabled)
                                         ? QStringLiteral("☁ RomM #%1 Sync Ready").arg(rom.rommId)
                                         : QStringLiteral("💾 Local Memcard"));
    }

    if (m_portControlsGrid) {
        while (QLayoutItem *it = m_portControlsGrid->takeAt(0)) {
            if (it->widget())
                it->widget()->deleteLater();
            delete it;
        }
        const QVector<PortGptkBinding> bindings = (!gptkPath.isEmpty() && QFileInfo::exists(gptkPath))
                                                      ? PortManager::parseGptkFile(gptkPath)
                                                      : PortManager::defaultNfsu2Controls();
        const int maxItems = std::min<int>(bindings.size(), 12);
        for (int i = 0; i < maxItems; ++i) {
            const PortGptkBinding &b = bindings.at(i);
            auto *rowLbl = new QLabel(
                QStringLiteral("<b style='color:#F8FAFC;'>%1</b>  <span style='color:#94A3B8;'>%2</span>")
                    .arg(b.button.toHtmlEscaped(), b.action.toHtmlEscaped()));
            rowLbl->setStyleSheet(QStringLiteral("font-size: 11px; background: rgba(15,23,42,0.55); border-radius: 5px; padding: 2px 6px;"));
            m_portControlsGrid->addWidget(rowLbl, i / 2, i % 2);
        }
    }

    if (m_portCardArtLbl) {
        QPixmap px = m_lib ? m_lib->loadScaledBoxArt(rom, QSize(86, 118)) : QPixmap{};
        if (!px.isNull()) {
            m_portCardArtLbl->setPixmap(px);
        } else {
            m_portCardArtLbl->setPixmap(QPixmap{});
            m_portCardArtLbl->setText(QStringLiteral("NFSU2\nARM64"));
        }
    }
    if (m_portCardMetaLbl) {
        m_portCardMetaLbl->setText(QStringLiteral("%1\nPin: %2 · %3")
                                       .arg(rom.title,
                                            spec.runtimePin.isEmpty() ? QStringLiteral("r36s v1.1.0") : spec.runtimePin,
                                            spec.status.isEmpty() ? QStringLiteral("Native Port") : spec.status));
    }
    if (m_portCardSummaryLbl) {
        QString sum = rom.summary.simplified();
        if (sum.isEmpty())
            sum = QStringLiteral("Native AArch64 static recompilation running directly on Adreno 610 OpenGL ES 3.2 under KWin Wayland with built-in SDL2 GameController & RomM memcard sync.");
        if (sum.size() > 220)
            sum = sum.left(217) + QStringLiteral("...");
        m_portCardSummaryLbl->setText(sum);
    }
    if (m_portInfoStack)
        m_portInfoStack->setCurrentIndex(0);
    if (m_portCardToggleBtn)
        m_portCardToggleBtn->setText(QStringLiteral("🎴 RomM Card"));
}

void RetroidDeckWindow::enterPortCompanionViewForTest(const RomEntry &rom, const PortSpec &spec, const PortSettings &ps) {
    m_activeRomId = rom.id;
    m_activeSystemIdPlaying = QStringLiteral("ports");
    m_activeRomCopy = rom;
    m_activePortSlug = spec.isValid() ? spec.slug : PortManager::resolvePortSlug(rom);
    m_activePortBackendLabel = (ps.graphicsBackend == QLatin1String("gles20")) ? QStringLiteral("GLES 2.0") : QStringLiteral("GLES 3.2");
    m_portPlayingActive = true;
    m_portLastDraws = 418;
    m_portLastGpuLoadPct = 62;
    m_lastFps = 59.6;
    m_lastFrameMs = 16.78;
    if (m_podBodyStack) m_podBodyStack->setCurrentIndex(1);
    if (m_podFrameTimeGraph) {
        m_podFrameTimeGraph->clearSamples();
        for (int i = 0; i < 40; ++i)
            m_podFrameTimeGraph->pushSample(16.4 + (i % 5) * 0.25);
    }
    populatePortCompanion(rom, spec, ps);
    m_header->setTabVisible(TabPlaying, true);
    m_header->setActiveTab(TabPlaying);
    m_tabStack->setCurrentIndex(TabPlaying);
    m_rootStack->setCurrentIndex(0);
    if (m_podTitleLabel) m_podTitleLabel->setText(rom.title);
    resetInGameIdleTimer();
    updateTelemetryStrip();
}

void RetroidDeckWindow::ingestPortTelemetryBytes(const QByteArray &chunk) {
    if (chunk.isEmpty())
        return;
    if (m_portLogFile.isOpen()) {
        m_portLogFile.write(chunk);
        m_portLogFile.flush();
    }
    m_portStdoutBuf.append(chunk);
    int nl = m_portStdoutBuf.indexOf('\n');
    while (nl >= 0) {
        const QString line = QString::fromUtf8(m_portStdoutBuf.left(nl));
        m_portStdoutBuf.remove(0, nl + 1);
        const Nfsu2TelemetrySample s = PortManager::parseNfsu2TelemetryLine(line);
        if (s.valid) {
            if (s.hasPerf || s.hasHitch) {
                if (s.wallMs > 0.1) {
                    m_lastFrameMs = s.wallMs;
                    pushFrameTimeSamples({s.wallMs});
                }
                if (s.fps > 0.1)
                    m_lastFps = s.fps;
                if (s.draws > 0)
                    m_portLastDraws = s.draws;
            }
            if (s.hasGpu && s.gpuLoadPct >= 0)
                m_portLastGpuLoadPct = s.gpuLoadPct;
        }
        nl = m_portStdoutBuf.indexOf('\n');
    }
    if (m_portStdoutBuf.size() > 8192)
        m_portStdoutBuf.clear();
}

void RetroidDeckWindow::launchPortGame(const RomEntry &rom, const SystemSpec &sys) {
    const PortSpec spec = PortManager::findPortSpecForRom(rom);
    const QString slug = spec.isValid() ? spec.slug : PortManager::resolvePortSlug(rom);
    const PortSettings ps = portSettingsForSlug(slug);
    const QString portRoot = PortManager::resolvePortRootDir(rom);

    const bool gmOwned = acquireGamemodeForSystem(sys.id);
    const PortLaunchPlan plan = PortManager::buildPortLaunchPlan(
        portRoot, spec, ps, gmOwned,
        QStandardPaths::findExecutable(QStringLiteral("taskset")),
        QStandardPaths::findExecutable(QStringLiteral("uclampset")));

    if (!plan.ok) {
        releaseGamemode();
        if (m_libStatusLabel) m_libStatusLabel->setText(plan.errorMessage);
        if (m_stage) m_stage->showToast(plan.errorMessage, 4200);
        return;
    }

    // Sync memcard <-> AppData before launching
    PortManager::syncMemcardBridge(PortManager::resolvePortGameDataDir(portRoot), true);

    m_activeRomId = rom.id;
    m_activeSystemIdPlaying = sys.id;
    m_activePortSlug = slug;
    m_activePortBackendLabel = plan.resolvedBackendLabel;
    m_portPlayingActive = true;
    m_retroArchIpcActive = false;
    m_portLastDraws = 0;
    m_portLastGpuLoadPct = -1;
    m_portStdoutBuf.clear();
    m_lastFps = 0.0;
    m_lastFrameMs = 0.0;
    m_sessionTimer.start();
    if (m_podFrameTimeGraph) m_podFrameTimeGraph->clearSamples();
    if (m_dsFrameTimeGraph) m_dsFrameTimeGraph->clearSamples();
    resetMangoHudReader();

    // Rotate log.txt -> log.prev.txt and open fresh log stream
    if (m_portLogFile.isOpen())
        m_portLogFile.close();
    if (!plan.logPath.isEmpty()) {
        const QString prevLog = portRoot + QStringLiteral("/log.prev.txt");
        if (QFileInfo::exists(plan.logPath)) {
            QFile::remove(prevLog);
            QFile::rename(plan.logPath, prevLog);
        }
        m_portLogFile.setFileName(plan.logPath);
        m_portLogFile.open(QIODevice::WriteOnly | QIODevice::Truncate);
    }

    if (m_inhibitor) m_inhibitor->setInhibited(true, QStringLiteral("DuoRetroid recompiled port active"));
    m_telemetryTimer->start();
    applyTelemetryVisibility();

    auto *proc = new QProcess(this);
    proc->setWorkingDirectory(plan.workingDir);
    proc->setProcessEnvironment(plan.env);
    proc->setProcessChannelMode(QProcess::MergedChannels);
    m_standaloneProc = proc;
    connect(proc, &QProcess::readyReadStandardOutput, this, [this, proc]() {
        if (m_standaloneProc == proc)
            ingestPortTelemetryBytes(proc->readAllStandardOutput());
    });
    connect(proc, &QProcess::finished, this, [this, proc](int, QProcess::ExitStatus) {
        if (m_standaloneProc == proc) {
            ingestPortTelemetryBytes(proc->readAllStandardOutput());
            m_standaloneProc = nullptr;
        }
        proc->deleteLater();
        stopActiveGame();
    });

    const PortExeMatchResult matchInfo = PortManager::resolvePortExecutable(portRoot, spec);
    if (m_podBodyStack) m_podBodyStack->setCurrentIndex(1);
    populatePortCompanion(rom, spec, ps, matchInfo.gptkPath);
    if (!plan.statusNote.isEmpty() && m_portSaveStatusLbl)
        m_portSaveStatusLbl->setText(plan.statusNote);

    m_header->setTabVisible(TabPlaying, true);
    m_header->setActiveTab(TabPlaying);
    m_tabStack->setCurrentIndex(TabPlaying);
    m_rootStack->setCurrentIndex(0);
    if (m_podTitleLabel) m_podTitleLabel->setText(rom.title);
    readTopScreenBrightness();
    updateTelemetryStrip();
    // Never auto-dim DP-1 while Port Companion Pod is active!
    resetInGameIdleTimer();

    proc->start(plan.program, plan.args);
}

void RetroidDeckWindow::stopActiveGame() {
    m_inGameIdleTimer->stop();
    m_telemetryTimer->stop();
    setDeckSleep(false);

    const bool hadHost = m_host && m_host->isRunning();
    const bool hadStandalone = m_standaloneProc && m_standaloneProc->state() != QProcess::NotRunning;
    const bool hadActiveSession = hadHost || hadStandalone || !m_activeRomId.isEmpty() || m_portPlayingActive;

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
    m_portPlayingActive = false;
    m_activePortSlug.clear();
    m_activePortBackendLabel.clear();
    m_portLastDraws = 0;
    m_portLastGpuLoadPct = -1;
    m_portStdoutBuf.clear();
    if (m_portLogFile.isOpen()) {
        m_portLogFile.flush();
        m_portLogFile.close();
    }
    if (m_podBodyStack)
        m_podBodyStack->setCurrentIndex(0);
    releaseGamemode();
    m_mangohudDir.clear();
    resetMangoHudReader();

    qint64 sessionDurationMs = 0;
    if (!m_activeRomId.isEmpty() && m_sessionTimer.isValid()) {
        sessionDurationMs = std::max<qint64>(1000, m_sessionTimer.elapsed());
        m_lib->recordPlaySession(m_activeRomId, std::max<qint64>(1, sessionDurationMs / 1000));
        m_sessionTimer.invalidate();
    }
    if (m_rommSync)
        m_rommSync->stopPeriodicSessionSync();
    if (m_cfg.romm.enabled && m_activeRomCopy.rommId > 0 && m_rommSync &&
        parseRommSaveSyncMode(m_cfg.romm.saveSyncMode) == RommSaveSyncMode::Auto &&
        hadActiveSession) {
        m_rommSync->pushAfterSession(m_activeRomCopy, m_activeEmulatorName, m_activeSessionStartIso, sessionDurationMs);
    }
    m_activeRomId.clear();
    m_activeSystemIdPlaying.clear();
    m_activeRomCopy = RomEntry{};
    m_activeSessionStartIso.clear();
    m_activeEmulatorName.clear();

    if (m_inhibitor) m_inhibitor->setInhibited(false);
    if (m_dsQuickOverlay) m_dsQuickOverlay->hide();
    if (m_dsPerfDrawer) m_dsPerfDrawer->hide();
    if (m_dsPerfToggleBtn) m_dsPerfToggleBtn->setChecked(false);
    if (m_stage && m_stage->gameCanvas()) m_stage->gameCanvas()->clearFrame();
    if (m_dsBottomCanvas) m_dsBottomCanvas->clearFrame();
    if (m_stage && m_stage->isShowingGame())
        m_stage->showEmptyShowcase(m_lib->findSystem(m_activeSystemId), m_lib->allRoms().size());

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

bool RetroidDeckWindow::isActiveGameDualScreen() const {
    if (m_host && m_host->isRunning() && m_host->isDualScreenGame())
        return true;
    if (m_lib && !m_activeSystemIdPlaying.isEmpty()) {
        if (const SystemSpec *sys = m_lib->findSystem(m_activeSystemIdPlaying))
            return sys->dualScreen;
    }
    return false;
}

void RetroidDeckWindow::resetInGameIdleTimer() {
    if (m_portPlayingActive) {
        m_inGameIdleTimer->stop();
        return;
    }
    if (m_cfg.autoDimBottomInGame &&
        (m_host->isRunning() || (m_standaloneProc && m_standaloneProc->state() != QProcess::NotRunning)) &&
        !isActiveGameDualScreen()) {
        m_inGameIdleTimer->start(std::max(5, m_cfg.autoDimSeconds) * 1000);
    } else {
        m_inGameIdleTimer->stop();
    }
}

void RetroidDeckWindow::positionDsOverlays() {
    if (m_dsQuickOverlay && m_dsQuickOverlay->isVisible()) {
        const int ow = std::max(360, width() - 96);
        const int oh = std::min(276, std::max(220, height() - 96));
        m_dsQuickOverlay->setGeometry(QRect((width() - ow) / 2, (height() - oh) / 2, ow, oh));
    }
    if (m_dsPerfDrawer && m_dsPerfDrawer->isVisible()) {
        const int dw = std::min(740, std::max(340, width() - 28));
        const int dh = m_cfg.showFrameTimeGraph ? 164 : 52;
        const int topY = m_dsToolbar ? (m_dsToolbar->height() + 6) : 34;
        m_dsPerfDrawer->setGeometry(QRect((width() - dw) / 2, topY, dw, dh));
    }
}

void RetroidDeckWindow::toggleDsQuickOverlay() {
    if (!m_dsQuickOverlay)
        return;
    const bool show = !m_dsQuickOverlay->isVisible();
    m_host->setPaused(show);
    if (show) {
        if (m_dsPerfDrawer) m_dsPerfDrawer->hide();
        if (m_dsPerfToggleBtn) m_dsPerfToggleBtn->setChecked(false);
        if (m_dsBottomCanvas) m_dsBottomCanvas->setOverlayDirty(true);
        m_dsQuickOverlay->show();
        positionDsOverlays();
        m_dsQuickOverlay->raise();
    } else {
        m_dsQuickOverlay->hide();
        if (m_dsBottomCanvas) {
            m_dsBottomCanvas->setOverlayDirty(false);
            m_dsBottomCanvas->forceNextUpload(2);
        }
    }
}

void RetroidDeckWindow::toggleDsPerfDrawer() {
    if (!m_dsPerfDrawer)
        return;
    const bool show = !m_dsPerfDrawer->isVisible();
    if (show) {
        applyTelemetryVisibility();
        updateTelemetryStrip();
        m_dsPerfDrawer->show();
        positionDsOverlays();
        m_dsPerfDrawer->raise();
    } else {
        m_dsPerfDrawer->hide();
        if (m_dsBottomCanvas) m_dsBottomCanvas->forceNextUpload(2);
    }
    if (m_dsPerfToggleBtn)
        m_dsPerfToggleBtn->setChecked(show);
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
    // Poll MangoHud v0.7.x timestamped CSV when running standalone emulators (PPSSPP / Azahar / RetroArch)
    if (!m_mangohudDir.isEmpty() && m_standaloneProc && m_standaloneProc->state() != QProcess::NotRunning) {
        ingestMangoHudCsv(m_mangohudDir, m_standaloneLaunchEpochSec);
    }

    const int cpuTempC = readCpuTempC();
    const int cpuMhz = readCpuA73Mhz();
    const int gpuMhz = readGpuMhz();
    const int gpuTempC = readGpuTempC();
    int ramUsedMb = 0, ramTotalMb = 0;
    readRamUsedTotalMb(ramUsedMb, ramTotalMb);

    const HostFrameStats st = m_host ? m_host->latestStats() : HostFrameStats{};
    const bool embedded = m_host && m_host->isRunning();
    const double fps = embedded
                           ? ((st.fps > 0.1) ? st.fps : m_lastFps)
                           : m_lastFps;
    const double frameMs = embedded
                               ? ((st.avgFrameMs > 0.1) ? st.avgFrameMs : m_lastFrameMs)
                               : m_lastFrameMs;

    QString boostTag;
    if (embedded && st.pinnedEcoLittle)
        boostTag = QStringLiteral("Eco-60 A53");
    else if (m_gamemodeActive)
        boostTag = QStringLiteral("Game Boost");
    else
        boostTag = QStringLiteral("Balanced");

    if (m_podTelemetryLabel) {
        if (embedded) {
            const QString raTag = st.runAheadActive ? QStringLiteral(" · RA-1f") : QString{};
            m_podTelemetryLabel->setText(QStringLiteral("%1 · %2%3 · core %4 ms")
                                             .arg(m_host->coreName(), boostTag, raTag)
                                             .arg(st.coreExecMs, 0, 'f', 2));
        } else if (m_portPlayingActive) {
            const PortSettings ps = portSettingsForSlug(m_activePortSlug);
            const QString be = m_activePortBackendLabel.isEmpty() ? QStringLiteral("GLES 3.2") : m_activePortBackendLabel;
            const QString drawTag = (m_portLastDraws > 0) ? QStringLiteral(" · %1 drw").arg(m_portLastDraws) : QString{};
            m_podTelemetryLabel->setText(QStringLiteral("%1 · %2% · %3 FPS · %4%5")
                                             .arg(be).arg(ps.renderScalePercent).arg(ps.fpsCap).arg(boostTag, drawTag));
        } else if (m_retroArchIpcActive) {
            m_podTelemetryLabel->setText(QStringLiteral("RetroArch Vulkan · %1").arg(boostTag));
        } else {
            m_podTelemetryLabel->setText(QStringLiteral("Standalone · %1").arg(boostTag));
        }
    }

    const QString fpsTxt = (fps > 0.1)
                               ? QStringLiteral("FPS %1 (%2ms)").arg(fps, 0, 'f', 1).arg(frameMs > 0.1 ? frameMs : (1000.0 / fps), 0, 'f', 1)
                               : QStringLiteral("FPS --");
    const QString cpuTxt = (cpuMhz > 0)
                               ? QStringLiteral("CPU %1°C · %2 MHz").arg(cpuTempC).arg(cpuMhz)
                               : QStringLiteral("CPU %1°C").arg(cpuTempC);
    const QString gpuTxt = (m_portPlayingActive && m_portLastGpuLoadPct >= 0)
                               ? (gpuTempC > 0
                                      ? QStringLiteral("GPU %1% · %2°C").arg(m_portLastGpuLoadPct).arg(gpuTempC)
                                      : QStringLiteral("GPU %1% · %2 MHz").arg(m_portLastGpuLoadPct).arg(gpuMhz))
                               : ((gpuTempC > 0)
                                      ? QStringLiteral("GPU %1 MHz · %2°C").arg(gpuMhz).arg(gpuTempC)
                                      : QStringLiteral("GPU %1 MHz").arg(gpuMhz));
    const QString ramTxt = (ramTotalMb > 0)
                               ? QStringLiteral("RAM %1/%2 GB")
                                     .arg(static_cast<double>(ramUsedMb) / 1024.0, 0, 'f', 1)
                                     .arg(static_cast<double>(ramTotalMb) / 1024.0, 0, 'f', 1)
                               : QStringLiteral("RAM --");

    if (m_metricFpsLbl) m_metricFpsLbl->setText(fpsTxt);
    if (m_metricCpuLbl) m_metricCpuLbl->setText(cpuTxt);
    if (m_metricGpuLbl) m_metricGpuLbl->setText(gpuTxt);
    if (m_metricRamLbl) m_metricRamLbl->setText(ramTxt);

    const QString combinedLine = QStringLiteral("%1  ·  %2  ·  %3  ·  %4").arg(fpsTxt, cpuTxt, gpuTxt, ramTxt);
    if (m_dsDrawerMetricsLbl)
        m_dsDrawerMetricsLbl->setText(combinedLine);
    if (m_dsToolbarStatsLbl) {
        if (m_cfg.showHardwareMetrics) {
            const QString skipTag = (st.dp1PresentedFrames + st.dp1SkippedFrames > 0)
                                        ? QStringLiteral(" · DP1 skip %1%").arg(st.dp1SkipPercent, 0, 'f', 0)
                                        : QString{};
            m_dsToolbarStatsLbl->setText(QStringLiteral("%1 · CPU %2°C · GPU %3 MHz%4")
                                             .arg(fpsTxt).arg(cpuTempC).arg(gpuMhz).arg(skipTag));
        } else {
            m_dsToolbarStatsLbl->setText(QStringLiteral("NDS Touch"));
        }
    }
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
    positionDsOverlays();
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
