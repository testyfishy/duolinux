#include "smooth_reader_canvas.h"

#include <QAbstractTextDocumentLayout>
#include <QFont>
#include <QGuiApplication>
#include <QImage>
#include <QMetaObject>
#include <QMouseEvent>
#include <QMutexLocker>
#include <QPainter>
#include <QRegularExpression>
#include <QSurfaceFormat>
#include <QTextBlock>
#include <QTextLayout>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace duoread {

namespace {

constexpr double kPageTopPad = 24.0;
constexpr double kPageBottomPad = 28.0;

constexpr const char *kVertShaderSrc =
    "attribute vec2 aPos;\n"
    "attribute vec2 aUv;\n"
    "uniform vec4 uRect;\n"
    "varying vec2 vUv;\n"
    "void main() {\n"
    "    vec2 p = uRect.xy + aPos * uRect.zw;\n"
    "    gl_Position = vec4(p, 0.0, 1.0);\n"
    "    vUv = aUv;\n"
    "}\n";

constexpr const char *kFragShaderSrc =
    "#ifdef GL_ES\n"
    "precision mediump float;\n"
    "#endif\n"
    "uniform sampler2D uTex;\n"
    "varying vec2 vUv;\n"
    "void main() {\n"
    "    gl_FragColor = texture2D(uTex, vUv);\n"
    "}\n";

} // namespace

// Persistent background worker living on a single dedicated QThread so Qt6's
// thread-local QFontCache / FreeType FT_Face handles NEVER get torn down while
// a cached QTextDocument is alive!
class SmoothReaderCanvas::TileRasterWorker : public QObject {
public:
    explicit TileRasterWorker() = default;
    ~TileRasterWorker() override { doc.reset(); }

    void resetDoc() {
        doc.reset();
        generation = 0;
    }

    quint64 generation = 0;
    std::unique_ptr<QTextDocument> doc;
};

SmoothReaderCanvas::SmoothReaderCanvas(QWidget *parent)
    : QOpenGLWidget(parent) {
    QSurfaceFormat fmt = format();
    fmt.setSwapInterval(1); // Lock strictly to DSI-1 60.00 Hz Wayland vsync!
    setFormat(fmt);

    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
    setFocusPolicy(Qt::ClickFocus);
    setAttribute(Qt::WA_OpaquePaintEvent, true);

    m_doc = new QTextDocument(this);
    m_doc->setDocumentMargin(0.0);
    // DSI-1 is a rotated (Rotation: 2) IPS LCD with vertical RGB subpixels — force pure grayscale AA
    // so FreeType never introduces horizontal RGB color fringing on rotated text!
    QFont baseFont = m_doc->defaultFont();
    baseFont.setPixelSize(22); // Always pixel-sized (pointSize=-1) to prevent Qt6 pt-vs-px font collapse!
    baseFont.setStyleStrategy(static_cast<QFont::StyleStrategy>(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    m_doc->setDefaultFont(baseFont);

    connect(this, &QOpenGLWidget::frameSwapped, this, &SmoothReaderCanvas::onFrameSwapped);

    // Pre-warm the next & previous off-screen 500px tiles off-thread while idle
    m_prewarmTimer = new QTimer(this);
    m_prewarmTimer->setSingleShot(true);
    m_prewarmTimer->setInterval(30);
    connect(m_prewarmTimer, &QTimer::timeout, this, [this]() {
        if (m_docHeight <= 0.0)
            return;
        const int viewH = std::max(1, height());
        const int firstVis = std::max(0, static_cast<int>(std::floor(m_scrollY / static_cast<double>(kTileLogicalH))));
        const int lastVis = std::max(firstVis, static_cast<int>(std::floor((m_scrollY + viewH) / static_cast<double>(kTileLogicalH))));
        if (m_offThreadPreRaster) {
            scheduleOffThreadPreRaster(firstVis, lastVis);
            // If an adjacent tile QImage is already rasterized off-thread, upload it lazily while idle!
            if (m_glReady && isVisible() && context()) {
                const int candidates[2] = {lastVis + 1, firstVis - 1};
                for (int t : candidates) {
                    if (t < 0 || m_tiles.contains(t))
                        continue;
                    QImage ready;
                    {
                        QMutexLocker lk(&m_readyMutex);
                        auto it = m_readyTileImages.find(t);
                        if (it != m_readyTileImages.end()) {
                            ready = it.value();
                            m_readyTileImages.erase(it);
                        }
                    }
                    if (!ready.isNull()) {
                        makeCurrent();
                        ++m_preRasterHits;
                        uploadTileImageToGpu(t, ready);
                        doneCurrent();
                        break;
                    }
                }
            }
        } else if (m_glReady && isVisible() && context()) {
            const int maxTile = static_cast<int>(std::floor(m_docHeight / static_cast<double>(kTileLogicalH)));
            const int nextTile = lastVis + 1;
            if (nextTile <= maxTile && !m_tiles.contains(nextTile)) {
                makeCurrent();
                ensureTileTexture(nextTile);
                doneCurrent();
            }
        }
    });

    // Fallback timer ONLY for non-vsync platforms (e.g. offscreen QPA) or initial kick
    m_fallbackTick = new QTimer(this);
    m_fallbackTick->setTimerType(Qt::PreciseTimer);
    m_fallbackTick->setInterval(16);
    connect(m_fallbackTick, &QTimer::timeout, this, [this]() {
        if (!hasActiveScrollDriver() && std::fabs(m_velocity) < 4.0) {
            m_velocity = 0.0;
            m_animating = false;
            m_fallbackTick->stop();
            return;
        }
        // On real Wayland EGL, paintGL()+frameSwapped() drives the locked 60 Hz loop;
        // only use fallback ticking if no GL swap occurred for >= 48 ms (offscreen QPA / hidden).
        if (!m_glReady || !isVisible() || (m_frameClock.isValid() && m_frameClock.elapsed() >= 48)) {
            stepScrollPhysics();
            update();
        }
    });
}

SmoothReaderCanvas::~SmoothReaderCanvas() {
    m_docGeneration.fetch_add(1, std::memory_order_release);
    if (m_rasterThread) {
        waitForPendingPreRaster(2500);
        if (m_rasterWorker && m_rasterThread->isRunning()) {
            TileRasterWorker *w = m_rasterWorker;
            QMetaObject::invokeMethod(w, [w]() { w->resetDoc(); }, Qt::BlockingQueuedConnection);
        }
        m_rasterThread->quit();
        m_rasterThread->wait(2500);
        delete m_rasterThread;
        m_rasterThread = nullptr;
        m_rasterWorker = nullptr;
    }
    if (m_glReady && context()) {
        makeCurrent();
        invalidateTiles();
        doneCurrent();
    }
}

void SmoothReaderCanvas::setBackgroundColor(const QColor &color) {
    if (m_bgColor == color)
        return;
    m_bgColor = color;
    bumpDocGeneration(false);
    invalidateTiles();
    update();
}

void SmoothReaderCanvas::setDefaultFont(const QFont &font) {
    QFont f = font;
    if (f.pixelSize() <= 0) {
        const int fallbackPx = (f.pointSize() > 0) ? std::clamp(static_cast<int>(std::lround(f.pointSizeF() * 96.0 / 72.0)), 16, 36) : 22;
        f.setPixelSize(fallbackPx);
    }
    f.setStyleStrategy(static_cast<QFont::StyleStrategy>(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    m_doc->setDefaultFont(f);
    bumpDocGeneration(false);
}

void SmoothReaderCanvas::setDefaultStyleSheet(const QString &css) {
    m_defaultCss = css;
    m_doc->setDefaultStyleSheet(css);
    bumpDocGeneration(false);
}

void SmoothReaderCanvas::setHtml(const QString &html) {
    m_doc->setHtml(html);
    m_htmlSnapshot = html;
    m_htmlSnapshotDirty = false;
    m_lastLayoutWidth = 0;
    updateDocumentMetrics();
    bumpDocGeneration(false);
    invalidateTiles();
    m_scrollY = std::clamp(m_scrollY, 0.0, maxScrollY());
    update();
    if (m_offThreadPreRaster) {
        const int viewH = std::max(1, height());
        const int firstVis = std::max(0, static_cast<int>(std::floor(m_scrollY / static_cast<double>(kTileLogicalH))));
        const int lastVis = std::max(firstVis, static_cast<int>(std::floor((m_scrollY + viewH) / static_cast<double>(kTileLogicalH))));
        scheduleOffThreadPreRaster(firstVis, lastVis);
    }
    if (m_prewarmTimer)
        m_prewarmTimer->start();
}

QString SmoothReaderCanvas::toPlainText() const {
    return m_doc ? m_doc->toPlainText() : QString();
}

QString SmoothReaderCanvas::toHtml() const {
    return m_doc ? m_doc->toHtml() : QString();
}

void SmoothReaderCanvas::notifyDocumentChanged(const QString &snapshotHtml) {
    updateDocumentMetrics();
    if (!snapshotHtml.isEmpty()) {
        m_htmlSnapshot = snapshotHtml;
        m_htmlSnapshotDirty = false;
        bumpDocGeneration(false);
    } else {
        bumpDocGeneration(true);
    }
    invalidateTiles();
    m_scrollY = std::clamp(m_scrollY, 0.0, maxScrollY());
    update();
}

void SmoothReaderCanvas::notifyDocumentAppended(double previousDocHeight, const QString &snapshotHtml) {
    updateDocumentMetrics();
    const int dirtyFrom = std::max(0, static_cast<int>(std::floor(std::max(0.0, previousDocHeight) / static_cast<double>(kTileLogicalH))));
    m_docGeneration.fetch_add(1, std::memory_order_release);
    if (!snapshotHtml.isEmpty()) {
        m_htmlSnapshot = snapshotHtml;
        m_htmlSnapshotDirty = false;
    } else {
        m_htmlSnapshotDirty = true;
    }
    m_activeSnapshot.reset();
    {
        QMutexLocker lk(&m_readyMutex);
        for (auto it = m_readyTileImages.begin(); it != m_readyTileImages.end(); ) {
            if (it.key() >= dirtyFrom)
                it = m_readyTileImages.erase(it);
            else
                ++it;
        }
        m_pendingTiles.clear();
    }
    invalidateTilesFrom(dirtyFrom);
    m_scrollY = std::clamp(m_scrollY, 0.0, maxScrollY());
    update();
}

double SmoothReaderCanvas::maxScrollY() const {
    return std::max(0.0, m_docHeight - static_cast<double>(std::max(1, height())));
}

void SmoothReaderCanvas::setScrollY(double y) {
    const double clamped = std::clamp(y, 0.0, maxScrollY());
    if (std::fabs(clamped - m_scrollY) < 0.01)
        return;
    m_scrollY = clamped;
    update();
    Q_EMIT scrolled(m_scrollY);
}

void SmoothReaderCanvas::scrollByPixels(double deltaPx) {
    if (m_paginatedMode || std::fabs(deltaPx) < 0.01)
        return;
    // Direct drag input overrides any previous kinetic coast velocity
    m_velocity = 0.0;
    setScrollY(m_scrollY + deltaPx);
}

void SmoothReaderCanvas::applyScrollFling(double velPxPerSec) {
    if (m_paginatedMode)
        return;
    if (std::fabs(velPxPerSec) < 25.0) {
        m_velocity = 0.0;
        return;
    }
    if (m_autoScrollEnabled && velPxPerSec < 0.0)
        setAutoScrollEnabled(false);
    m_velocity = std::clamp(velPxPerSec, -4200.0, 4200.0);
    ensureAnimationRunning();
}

void SmoothReaderCanvas::setPaginatedMode(bool enabled) {
    if (m_paginatedMode == enabled)
        return;
    stopMotion();
    m_paginatedMode = enabled;
    if (m_paginatedMode) {
        recomputePages();
        // Keep user on the page containing their current scroll position
        int bestPage = 0;
        for (int i = 0; i < m_pages.size(); ++i) {
            if (m_pages.at(i).first <= m_scrollY + 12.0)
                bestPage = i;
            else
                break;
        }
        m_currentPage = std::clamp(bestPage, 0, std::max(0, static_cast<int>(m_pages.size()) - 1));
        if (!m_pages.isEmpty())
            m_scrollY = m_pages.at(m_currentPage).first;
        Q_EMIT pageChanged(m_currentPage, pageCount());
    }
    update();
}

double SmoothReaderCanvas::pageRatio() const {
    const int cnt = pageCount();
    if (cnt <= 1)
        return 0.0;
    return std::clamp(static_cast<double>(m_currentPage) / static_cast<double>(cnt - 1), 0.0, 1.0);
}

bool SmoothReaderCanvas::goToPage(int pageIndex) {
    if (!m_paginatedMode)
        return false;
    if (m_pages.isEmpty())
        recomputePages();
    const int clamped = std::clamp(pageIndex, 0, std::max(0, static_cast<int>(m_pages.size()) - 1));
    const double targetY = m_pages.isEmpty() ? 0.0 : m_pages.at(clamped).first;
    const bool changed = (clamped != m_currentPage) || (std::fabs(targetY - m_scrollY) >= 0.5);
    m_currentPage = clamped;
    m_scrollY = targetY;
    update();
    if (m_prewarmTimer)
        m_prewarmTimer->start();
    Q_EMIT pageChanged(m_currentPage, pageCount());
    if (changed)
        Q_EMIT scrolled(m_scrollY);
    return true;
}

bool SmoothReaderCanvas::stepPage(int delta) {
    if (!m_paginatedMode || delta == 0)
        return false;
    if (m_pages.isEmpty())
        recomputePages();
    const int target = m_currentPage + (delta > 0 ? 1 : -1);
    if (target < 0 || target >= m_pages.size())
        return false;
    return goToPage(target);
}

void SmoothReaderCanvas::syncPageToRatio(double ratio) {
    if (!m_paginatedMode)
        return;
    recomputePages();
    const int cnt = pageCount();
    const int idx = (cnt <= 1)
                        ? 0
                        : std::clamp(static_cast<int>(std::lround(std::clamp(ratio, 0.0, 1.0) * static_cast<double>(cnt - 1))),
                                     0, cnt - 1);
    m_currentPage = idx;
    m_scrollY = m_pages.isEmpty() ? 0.0 : m_pages.at(idx).first;
    update();
    if (m_prewarmTimer)
        m_prewarmTimer->start();
    Q_EMIT pageChanged(m_currentPage, cnt);
}

void SmoothReaderCanvas::recomputePages() {
    m_pages.clear();
    const int viewH = std::max(140, height());
    const double usableH = std::max(80.0, static_cast<double>(viewH) - kPageTopPad - kPageBottomPad);

    QAbstractTextDocumentLayout *layout = m_doc ? m_doc->documentLayout() : nullptr;
    if (!layout || m_docHeight <= 1.0) {
        m_pages.append({0.0, std::max(1.0, usableH)});
        m_currentPage = 0;
        return;
    }

    double pageTop = 0.0;
    double pageBot = 0.0;
    bool hasContentOnPage = false;

    for (QTextBlock b = m_doc->begin(); b.isValid(); b = b.next()) {
        const QRectF br = layout->blockBoundingRect(b);
        if (br.height() <= 0.1 && b.text().trimmed().isEmpty())
            continue;

        QTextLayout *tl = b.layout();
        const int lineCount = tl ? tl->lineCount() : 0;
        if (lineCount > 0) {
            for (int k = 0; k < lineCount; ++k) {
                const QTextLine line = tl->lineAt(k);
                if (!line.isValid())
                    continue;
                const double lineTop = br.top() + line.y();
                const double lineBot = lineTop + std::max(1.0, line.height());
                if (hasContentOnPage && (lineBot - pageTop > usableH) && (lineTop > pageTop + 1.0)) {
                    m_pages.append({pageTop, lineTop});
                    pageTop = lineTop;
                    pageBot = lineBot;
                } else {
                    if (!hasContentOnPage) {
                        pageTop = std::min(pageTop, lineTop);
                        hasContentOnPage = true;
                    }
                    pageBot = std::max(pageBot, lineBot);
                }
            }
        } else if (br.height() > 0.5) {
            // Non-text block (e.g., embedded image, horizontal rule, or table block)
            const double bTop = br.top();
            const double bBot = br.bottom();
            if (hasContentOnPage && (bBot - pageTop > usableH) && (bTop > pageTop + 1.0)) {
                m_pages.append({pageTop, bTop});
                pageTop = bTop;
                pageBot = bBot;
            }
            while (bBot - pageTop > usableH) {
                m_pages.append({pageTop, pageTop + usableH});
                pageTop += usableH;
            }
            hasContentOnPage = true;
            pageBot = std::max(pageBot, bBot);
        }
    }

    const double finalEnd = std::max(pageTop + 1.0, std::min(m_docHeight + 4.0, std::max(pageBot + 6.0, pageTop + usableH)));
    if (m_pages.isEmpty() || finalEnd > pageTop + 1.0)
        m_pages.append({pageTop, finalEnd});

    m_currentPage = std::clamp(m_currentPage, 0, std::max(0, static_cast<int>(m_pages.size()) - 1));
}

void SmoothReaderCanvas::setScrollConfig(int speed1To10, int accel0To100) {
    m_scrollSpeed = std::clamp(speed1To10, 1, 10);
    m_accelPct = std::clamp(accel0To100, 0, 100);
}

void SmoothReaderCanvas::setDpadDirection(int dirY) {
    if (m_paginatedMode) {
        m_dpadDir = 0;
        return;
    }
    const int clamped = (dirY < 0) ? -1 : (dirY > 0 ? 1 : 0);
    if (clamped == m_dpadDir)
        return;
    if (clamped != 0) {
        if ((clamped > 0 && m_dpadDir <= 0) || (clamped < 0 && m_dpadDir >= 0))
            m_dpadHoldSec = 0.0;
        // Reversing with D-Pad Up while auto-scrolling pauses auto-scroll intuitively
        if (clamped < 0 && m_autoScrollEnabled)
            setAutoScrollEnabled(false);
    }
    m_dpadDir = clamped;
    if (m_dpadDir != 0)
        ensureAnimationRunning();
}

void SmoothReaderCanvas::setStickAxisY(double axisY) {
    if (m_paginatedMode) {
        m_stickAxisY = 0.0;
        return;
    }
    m_stickAxisY = std::clamp(axisY, -1.0, 1.0);
    if (std::fabs(m_stickAxisY) >= 0.16)
        ensureAnimationRunning();
}

void SmoothReaderCanvas::setAutoScrollEnabled(bool enabled) {
    if (m_paginatedMode)
        enabled = false;
    if (m_autoScrollEnabled == enabled)
        return;
    m_autoScrollEnabled = enabled;
    m_autoRampSec = 0.0;
    m_autoPhysAccum = 0.0;
    if (m_autoScrollEnabled)
        ensureAnimationRunning();
    Q_EMIT autoScrollStateChanged(m_autoScrollEnabled);
}

void SmoothReaderCanvas::setAutoScrollSpeed(int speed1To10) {
    m_autoScrollSpeed = std::clamp(speed1To10, 1, 10);
}

void SmoothReaderCanvas::stopMotion() {
    m_dpadDir = 0;
    m_stickAxisY = 0.0;
    m_dpadHoldSec = 0.0;
    m_velocity = 0.0;
    m_touchDown = false;
    m_touchDragged = false;
    if (m_autoScrollEnabled) {
        m_autoScrollEnabled = false;
        Q_EMIT autoScrollStateChanged(false);
    }
    m_animating = false;
    if (m_fallbackTick)
        m_fallbackTick->stop();
}

bool SmoothReaderCanvas::isMoving() const {
    return m_animating || hasActiveScrollDriver() || std::fabs(m_velocity) >= 4.0;
}

void SmoothReaderCanvas::resetPerfStats() {
    m_perfFrames = 0;
    m_perfTotalMs = 0.0;
    m_perfMaxMs = 0.0;
    m_perfDropped = 0;
    m_perfTotalDrawMs = 0.0;
    m_perfMaxTileMs = 0.0;
    m_preRasterHits = 0;
    m_syncRasterFallbacks = 0;
}

ScrollPerfStats SmoothReaderCanvas::perfStats() const {
    ScrollPerfStats s;
    s.frameCount = m_perfFrames;
    s.avgFrameMs = (m_perfFrames > 0) ? (m_perfTotalMs / static_cast<double>(m_perfFrames)) : 0.0;
    s.maxFrameMs = m_perfMaxMs;
    s.droppedFrames = m_perfDropped;
    s.avgGpuDrawMs = (m_perfFrames > 0) ? (m_perfTotalDrawMs / static_cast<double>(m_perfFrames)) : 0.0;
    s.preRasterHits = m_preRasterHits;
    s.syncRasterFallbacks = m_syncRasterFallbacks;
    s.maxTileMs = m_perfMaxTileMs;
    return s;
}

void SmoothReaderCanvas::setOffThreadPreRasterEnabled(bool enabled) {
    if (m_offThreadPreRaster == enabled)
        return;
    m_offThreadPreRaster = enabled;
    if (!enabled) {
        m_docGeneration.fetch_add(1, std::memory_order_release);
        QMutexLocker lk(&m_readyMutex);
        m_readyTileImages.clear();
        m_pendingTiles.clear();
    }
}

bool SmoothReaderCanvas::hasReadyTileImage(int tileIndex) const {
    QMutexLocker lk(&m_readyMutex);
    return m_readyTileImages.contains(tileIndex);
}

void SmoothReaderCanvas::triggerPreRasterNow() {
    if (!m_offThreadPreRaster || m_docHeight <= 0.0)
        return;
    const int viewH = std::max(1, height());
    const int firstVis = std::max(0, static_cast<int>(std::floor(m_scrollY / static_cast<double>(kTileLogicalH))));
    const int lastVis = std::max(firstVis, static_cast<int>(std::floor((m_scrollY + viewH) / static_cast<double>(kTileLogicalH))));
    scheduleOffThreadPreRaster(firstVis, lastVis);
}

void SmoothReaderCanvas::waitForPendingPreRaster(int timeoutMs) {
    QMutexLocker lk(&m_readyMutex);
    if (m_inFlightTasks <= 0)
        return;
    QElapsedTimer t;
    t.start();
    const qint64 limitMs = std::max(10, timeoutMs);
    while (m_inFlightTasks > 0) {
        const qint64 rem = limitMs - t.elapsed();
        if (rem <= 0)
            break;
        m_rasterIdleCond.wait(&m_readyMutex, static_cast<unsigned long>(rem));
    }
}

void SmoothReaderCanvas::ensureRasterThread() {
    if (m_rasterThread && m_rasterWorker)
        return;
    m_rasterThread = new QThread();
    m_rasterThread->setObjectName(QStringLiteral("DuoTileRaster"));
    auto *worker = new TileRasterWorker();
    worker->moveToThread(m_rasterThread);
    connect(m_rasterThread, &QThread::finished, worker, &QObject::deleteLater);
    m_rasterWorker = worker;
    m_rasterThread->start(QThread::LowPriority);
}

void SmoothReaderCanvas::bumpDocGeneration(bool htmlDirty) {
    m_docGeneration.fetch_add(1, std::memory_order_release);
    if (htmlDirty)
        m_htmlSnapshotDirty = true;
    m_activeSnapshot.reset();
    QMutexLocker lk(&m_readyMutex);
    m_readyTileImages.clear();
    m_pendingTiles.clear();
}

std::shared_ptr<const SmoothReaderCanvas::DocSnapshot> SmoothReaderCanvas::ensureDocSnapshot() {
    const quint64 gen = m_docGeneration.load(std::memory_order_acquire);
    const int logicalW = std::max(320, width());
    const qreal dpr = std::max(1.0, devicePixelRatioF());
    if (m_activeSnapshot &&
        m_activeSnapshot->generation == gen &&
        m_activeSnapshot->logicalW == logicalW &&
        std::fabs(m_activeSnapshot->dpr - dpr) < 0.001) {
        return m_activeSnapshot;
    }
    if (m_htmlSnapshotDirty) {
        m_htmlSnapshot = m_doc ? m_doc->toHtml() : QString();
        // Defense-in-depth: never allow Qt's toHtml() <body style="font-size:9pt"> to override pixel-sized spans
        static const QRegularExpression bodyPtRe(QStringLiteral("(?i)(<body\\b[^>]*style=\"[^\"]*)font-size\\s*:\\s*[0-9.]+pt\\s*;?"));
        m_htmlSnapshot.replace(bodyPtRe, QStringLiteral("\\1"));
        m_htmlSnapshotDirty = false;
    }
    auto snap = std::make_shared<DocSnapshot>();
    snap->generation = gen;
    snap->html = m_htmlSnapshot;
    snap->defaultCss = m_defaultCss;
    snap->defaultFont = m_doc ? m_doc->defaultFont() : QFont();
    snap->bgColor = m_bgColor;
    snap->logicalW = logicalW;
    snap->dpr = dpr;
    snap->docHeight = m_docHeight;
    m_activeSnapshot = snap;
    return snap;
}

void SmoothReaderCanvas::enqueueTilePreRaster(int tileIndex, const std::shared_ptr<const DocSnapshot> &snap) {
    if (!m_offThreadPreRaster || !snap || tileIndex < 0)
        return;
    const double topY = static_cast<double>(tileIndex * kTileLogicalH);
    if (topY > snap->docHeight + 1.0 && tileIndex > 0)
        return;
    if (m_tiles.contains(tileIndex))
        return;
    ensureRasterThread();
    {
        QMutexLocker lk(&m_readyMutex);
        if (m_readyTileImages.contains(tileIndex) || m_pendingTiles.contains(tileIndex))
            return;
        m_pendingTiles.insert(tileIndex);
        ++m_inFlightTasks;
    }

    TileRasterWorker *worker = m_rasterWorker;
    QMetaObject::invokeMethod(worker, [this, worker, tileIndex, snap]() {
        struct TaskDoneGuard {
            SmoothReaderCanvas *self;
            int idx;
            ~TaskDoneGuard() {
                QMutexLocker lk(&self->m_readyMutex);
                self->m_pendingTiles.remove(idx);
                if (self->m_inFlightTasks > 0)
                    --self->m_inFlightTasks;
                if (self->m_inFlightTasks == 0)
                    self->m_rasterIdleCond.wakeAll();
            }
        } doneGuard{this, tileIndex};

        if (m_docGeneration.load(std::memory_order_acquire) != snap->generation)
            return;

        if (!worker->doc || worker->generation != snap->generation) {
            auto doc = std::make_unique<QTextDocument>();
            doc->setDocumentMargin(0.0);
            doc->setDefaultFont(snap->defaultFont);
            if (!snap->defaultCss.isEmpty())
                doc->setDefaultStyleSheet(snap->defaultCss);
            doc->setHtml(snap->html);
            doc->setTextWidth(static_cast<qreal>(snap->logicalW));
            worker->doc = std::move(doc);
            worker->generation = snap->generation;
        }
        if (m_docGeneration.load(std::memory_order_acquire) != snap->generation)
            return;

        const int physW = std::max(1, static_cast<int>(std::lround(snap->logicalW * snap->dpr)));
        const int physH = std::max(1, static_cast<int>(std::lround(kTileLogicalH * snap->dpr)));
        const double topYLocal = static_cast<double>(tileIndex * kTileLogicalH);

        QImage img(physW, physH, QImage::Format_RGBA8888);
        img.setDevicePixelRatio(snap->dpr);
        img.fill(snap->bgColor);
        {
            QPainter p(&img);
            p.setRenderHint(QPainter::TextAntialiasing, true);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.translate(0.0, -topYLocal);
            worker->doc->drawContents(&p, QRectF(0.0, topYLocal, snap->logicalW, kTileLogicalH));
        }

        QMutexLocker lk(&m_readyMutex);
        if (m_docGeneration.load(std::memory_order_acquire) == snap->generation) {
            if (m_readyTileImages.size() >= kMaxCachedTiles) {
                int farKey = -1;
                int farDist = -1;
                for (auto it = m_readyTileImages.cbegin(); it != m_readyTileImages.cend(); ++it) {
                    const int d = std::abs(it.key() - tileIndex);
                    if (d > farDist) {
                        farDist = d;
                        farKey = it.key();
                    }
                }
                if (farKey >= 0)
                    m_readyTileImages.remove(farKey);
            }
            m_readyTileImages.insert(tileIndex, img);
        }
    }, Qt::QueuedConnection);
}

void SmoothReaderCanvas::scheduleOffThreadPreRaster(int firstVisTile, int lastVisTile) {
    if (!m_offThreadPreRaster || m_docHeight <= 0.0)
        return;
    const int maxTile = static_cast<int>(std::floor(m_docHeight / static_cast<double>(kTileLogicalH)));
    const auto snap = ensureDocSnapshot();
    // Always pre-render next tile (+1) and previous tile (-1), plus +2 lookahead!
    if (lastVisTile + 1 <= maxTile)
        enqueueTilePreRaster(lastVisTile + 1, snap);
    if (firstVisTile - 1 >= 0)
        enqueueTilePreRaster(firstVisTile - 1, snap);
    if (lastVisTile + 2 <= maxTile)
        enqueueTilePreRaster(lastVisTile + 2, snap);
}

void SmoothReaderCanvas::invalidateTiles() {
    if (m_glReady && context() && QOpenGLContext::currentContext() == context()) {
        for (auto it = m_tiles.begin(); it != m_tiles.end(); ++it) {
            if (it.value().texId != 0)
                glDeleteTextures(1, &it.value().texId);
        }
    } else if (m_glReady && context()) {
        makeCurrent();
        for (auto it = m_tiles.begin(); it != m_tiles.end(); ++it) {
            if (it.value().texId != 0)
                glDeleteTextures(1, &it.value().texId);
        }
        doneCurrent();
    }
    m_tiles.clear();
}

void SmoothReaderCanvas::invalidateTilesFrom(int minTileIndex) {
    QVector<int> toRemove;
    for (auto it = m_tiles.cbegin(); it != m_tiles.cend(); ++it) {
        if (it.key() >= minTileIndex)
            toRemove.append(it.key());
    }
    if (toRemove.isEmpty())
        return;
    const bool alreadyCurrent = (m_glReady && context() && QOpenGLContext::currentContext() == context());
    const bool canMakeCurrent = (!alreadyCurrent && m_glReady && context());
    if (canMakeCurrent)
        makeCurrent();
    for (int k : toRemove) {
        const GLuint tid = m_tiles.value(k).texId;
        if (tid != 0 && (alreadyCurrent || canMakeCurrent))
            glDeleteTextures(1, &tid);
        m_tiles.remove(k);
    }
    if (canMakeCurrent)
        doneCurrent();
}

void SmoothReaderCanvas::updateDocumentMetrics() {
    const int w = std::max(320, width());
    if (m_lastLayoutWidth != w) {
        m_lastLayoutWidth = w;
        m_doc->setTextWidth(static_cast<qreal>(w));
    }
    if (auto *layout = m_doc->documentLayout())
        m_docHeight = layout->documentSize().height();
    else
        m_docHeight = 0.0;
    m_lastLayoutHeight = height();
    if (m_paginatedMode)
        recomputePages();
}

bool SmoothReaderCanvas::hasActiveScrollDriver() const {
    return m_touchDown || m_dpadDir != 0 || std::fabs(m_stickAxisY) >= 0.16 || m_autoScrollEnabled;
}

void SmoothReaderCanvas::ensureAnimationRunning() {
    if (!m_animating) {
        m_animating = true;
        m_frameClock.restart();
        update();
    }
    if (m_fallbackTick && !m_fallbackTick->isActive())
        m_fallbackTick->start();
}

void SmoothReaderCanvas::stepScrollPhysics() {
    if (!m_animating && !hasActiveScrollDriver() && std::fabs(m_velocity) < 4.0)
        return;

    const qint64 ns = m_frameClock.isValid() ? m_frameClock.nsecsElapsed() : 16666667LL;
    m_frameClock.restart();
    const double rawMs = static_cast<double>(ns) / 1e6;
    const double dtSec = std::clamp(rawMs / 1000.0, 0.002, 0.050);

    // Track real frame pacing while scrolling is in motion
    if (rawMs > 1.0 && rawMs < 150.0 && (hasActiveScrollDriver() || std::fabs(m_velocity) > 10.0)) {
        ++m_perfFrames;
        m_perfTotalMs += rawMs;
        if (rawMs > m_perfMaxMs)
            m_perfMaxMs = rawMs;
        if (rawMs > 24.0)
            ++m_perfDropped;
    }

    if (m_touchDown) {
        // Direct 1:1 finger tracking; velocity is computed from move deltas
        return;
    }

    const double maxPxPerSec = 140.0 + static_cast<double>(std::clamp(m_scrollSpeed, 1, 10) - 1) * 82.0;
    const double accel = static_cast<double>(std::clamp(m_accelPct, 0, 100)) / 100.0;
    const double curveExp = 1.0 + 2.0 * accel;
    double targetVel = 0.0;
    bool hasTarget = false;

    // 1. Analog stick (when enabled via DuoGamepad)
    constexpr double kDeadzone = 0.16;
    if (std::fabs(m_stickAxisY) >= kDeadzone) {
        const double norm = (m_stickAxisY > 0.0 ? (m_stickAxisY - kDeadzone) : (m_stickAxisY + kDeadzone)) / (1.0 - kDeadzone);
        const double curved = (norm >= 0.0 ? 1.0 : -1.0) * std::pow(std::fabs(norm), curveExp);
        targetVel = curved * maxPxPerSec;
        hasTarget = true;
    }

    // 2. D-Pad Up / Down -> silky analog-like smoothstep acceleration curve!
    if (m_dpadDir != 0) {
        m_dpadHoldSec = std::min(2.0, m_dpadHoldSec + dtSec);
        const double rampSec = 0.14 + 0.68 * accel;
        const double t = std::clamp(m_dpadHoldSec / rampSec, 0.0, 1.0);
        const double smoothEase = 0.22 + 0.78 * (t * t * (3.0 - 2.0 * t));
        targetVel = static_cast<double>(m_dpadDir) * maxPxPerSec * smoothEase;
        hasTarget = true;
    } else {
        m_dpadHoldSec = 0.0;
    }

    // 3. Teleprompter Auto-Scroll tuned for fixed 60.0 Hz IPS LCD (exact physical-pixel cadence!):
    //    Speeds 1..10 map to exact divisors/multiples of 60 Hz physical pixels/sec:
    //    15, 20, 30, 60, 120, 180, 240, 300, 420, 600 phys px/s -> zero 3:2 micro-judder!
    bool useExactAutoCadence = false;
    double exactAutoStepLogical = 0.0;
    if (!hasTarget && m_autoScrollEnabled) {
        static constexpr double kAutoPhysPxPerSec[10] = {
            15.0, 20.0, 30.0, 60.0, 120.0, 180.0, 240.0, 300.0, 420.0, 600.0
        };
        const qreal dpr = std::max(1.0, devicePixelRatioF());
        const double physPerSec = kAutoPhysPxPerSec[std::clamp(m_autoScrollSpeed, 1, 10) - 1];
        m_autoRampSec = std::min(1.0, m_autoRampSec + dtSec);
        if (m_autoRampSec >= 0.22 && rawMs >= 10.0 && rawMs <= 24.0) {
            // Exact uniform 60 Hz step (e.g. 1.0, 2.0, 3.0 phys px per vsync!) eliminates LCD judder
            m_autoPhysAccum += physPerSec / 60.0;
            const double wholePhys = std::floor(m_autoPhysAccum);
            m_autoPhysAccum -= wholePhys;
            exactAutoStepLogical = wholePhys / dpr;
            m_velocity = physPerSec / dpr;
            useExactAutoCadence = true;
            hasTarget = true;
        } else {
            const double t = std::clamp(m_autoRampSec / 0.22, 0.0, 1.0);
            targetVel = (physPerSec / dpr) * (0.25 + 0.75 * t);
            hasTarget = true;
        }
    }

    if (useExactAutoCadence) {
        const double maxY = maxScrollY();
        const double nextY = std::clamp(m_scrollY + exactAutoStepLogical, 0.0, maxY);
        if (std::fabs(nextY - m_scrollY) >= 0.005) {
            m_scrollY = nextY;
            Q_EMIT scrolled(m_scrollY);
        } else if (nextY >= maxY - 0.5 && maxY > 0.0) {
            setAutoScrollEnabled(false);
            m_velocity = 0.0;
        }
        return;
    }

    if (hasTarget) {
        const double followRate = 22.0 - 11.0 * accel;
        const double alpha = 1.0 - std::exp(-dtSec * followRate);
        m_velocity += (targetVel - m_velocity) * alpha;
    } else {
        // Silky exponential deceleration for both D-Pad release, Right-Stick wheel, and Touch Fling!
        const double dampRate = 9.5 - 4.0 * accel;
        m_velocity *= std::exp(-dtSec * dampRate);
        if (std::fabs(m_velocity) < 4.0) {
            m_velocity = 0.0;
            m_animating = false;
            if (m_fallbackTick)
                m_fallbackTick->stop();
            return;
        }
    }

    const double maxY = maxScrollY();
    const double nextY = std::clamp(m_scrollY + m_velocity * dtSec, 0.0, maxY);
    if (std::fabs(nextY - m_scrollY) >= 0.005) {
        m_scrollY = nextY;
        Q_EMIT scrolled(m_scrollY);
    } else if (m_autoScrollEnabled && nextY >= maxY - 0.5 && maxY > 0.0) {
        // Auto-scroll gently pauses when reaching the very end of the loaded book
        setAutoScrollEnabled(false);
        m_velocity = 0.0;
    }
}

void SmoothReaderCanvas::initializeGL() {
    initializeOpenGLFunctions();
    m_prog.removeAllShaders();
    m_prog.addShaderFromSourceCode(QOpenGLShader::Vertex, kVertShaderSrc);
    m_prog.addShaderFromSourceCode(QOpenGLShader::Fragment, kFragShaderSrc);
    m_prog.link();
    m_attrPos = m_prog.attributeLocation("aPos");
    m_attrUv = m_prog.attributeLocation("aUv");
    m_unifRect = m_prog.uniformLocation("uRect");
    m_unifTex = m_prog.uniformLocation("uTex");
    m_glReady = m_prog.isLinked();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
}

void SmoothReaderCanvas::resizeGL(int w, int h) {
    if ((w > 0 && w != m_lastLayoutWidth) || (m_paginatedMode && h > 0 && h != m_lastLayoutHeight)) {
        const double prevRatio = m_paginatedMode ? pageRatio() : 0.0;
        const bool widthChanged = (w > 0 && w != m_lastLayoutWidth);
        updateDocumentMetrics();
        if (widthChanged) {
            bumpDocGeneration(false);
            invalidateTiles();
        }
        if (m_paginatedMode)
            syncPageToRatio(prevRatio);
        else
            m_scrollY = std::clamp(m_scrollY, 0.0, maxScrollY());
    }
}

SmoothReaderCanvas::TileTex *SmoothReaderCanvas::uploadTileImageToGpu(int tileIndex, const QImage &img) {
    if (!m_glReady || img.isNull())
        return nullptr;
    GLuint texId = 0;
    glGenTextures(1, &texId);
    glBindTexture(GL_TEXTURE_2D, texId);
    // Exact 1:1 physical-pixel texel sampling (GL_NEAREST) prevents bilinear blur & stroke-weight
    // shimmer on the rotated 60 Hz IPS LCD panel during vertical scrolling!
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, img.width(), img.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE, img.constBits());
    glBindTexture(GL_TEXTURE_2D, 0);

    TileTex entry;
    entry.texId = texId;
    entry.tileIndex = tileIndex;
    entry.logicalH = kTileLogicalH;
    entry.lastUsedFrame = m_frameSeq;
    m_tiles.insert(tileIndex, entry);
    evictOldTiles();
    return &m_tiles[tileIndex];
}

SmoothReaderCanvas::TileTex *SmoothReaderCanvas::ensureTileTexture(int tileIndex, bool *wasCreated) {
    if (wasCreated)
        *wasCreated = false;
    if (!m_glReady || tileIndex < 0)
        return nullptr;
    auto it = m_tiles.find(tileIndex);
    if (it != m_tiles.end()) {
        it.value().lastUsedFrame = m_frameSeq;
        return &it.value();
    }

    const int logicalW = std::max(1, width());
    const double topY = static_cast<double>(tileIndex * kTileLogicalH);
    if (topY > m_docHeight + 1.0 && tileIndex > 0)
        return nullptr;

    QElapsedTimer tileTimer;
    tileTimer.start();

    const qreal dpr = std::max(1.0, devicePixelRatioF());
    const int physW = std::max(1, static_cast<int>(std::lround(logicalW * dpr)));
    const int physH = std::max(1, static_cast<int>(std::lround(kTileLogicalH * dpr)));

    // Fast path: check if the off-thread background worker already pre-rasterized this tile!
    QImage img;
    if (m_offThreadPreRaster) {
        QMutexLocker lk(&m_readyMutex);
        auto rit = m_readyTileImages.find(tileIndex);
        if (rit != m_readyTileImages.end()) {
            const QImage &cand = rit.value();
            if (cand.width() == physW && cand.height() == physH)
                img = cand;
            m_readyTileImages.erase(rit);
        }
    }

    if (!img.isNull()) {
        ++m_preRasterHits;
    } else {
        // Synchronous fallback only on cold first frame or large random jump
        ++m_syncRasterFallbacks;
        img = QImage(physW, physH, QImage::Format_RGBA8888);
        img.setDevicePixelRatio(dpr);
        img.fill(m_bgColor);
        {
            QPainter p(&img);
            p.setRenderHint(QPainter::TextAntialiasing, true);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.translate(0.0, -topY);
            m_doc->drawContents(&p, QRectF(0.0, topY, logicalW, kTileLogicalH));
        }
    }

    TileTex *entry = uploadTileImageToGpu(tileIndex, img);
    const double tileMs = static_cast<double>(tileTimer.nsecsElapsed()) / 1e6;
    if (tileMs > m_perfMaxTileMs)
        m_perfMaxTileMs = tileMs;
    if (wasCreated)
        *wasCreated = (entry != nullptr);
    return entry;
}

void SmoothReaderCanvas::evictOldTiles() {
    while (m_tiles.size() > kMaxCachedTiles) {
        int oldestKey = -1;
        quint64 oldestFrame = UINT64_MAX;
        for (auto it = m_tiles.cbegin(); it != m_tiles.cend(); ++it) {
            if (it.value().lastUsedFrame < oldestFrame) {
                oldestFrame = it.value().lastUsedFrame;
                oldestKey = it.key();
            }
        }
        if (oldestKey < 0)
            break;
        const GLuint tid = m_tiles.value(oldestKey).texId;
        if (tid != 0)
            glDeleteTextures(1, &tid);
        m_tiles.remove(oldestKey);
    }
}

void SmoothReaderCanvas::paintGL() {
    // Advance physics synchronized with Wayland's exact 60.00 Hz frame swap!
    if (m_animating)
        stepScrollPhysics();

    QElapsedTimer drawTimer;
    drawTimer.start();

    ++m_frameSeq;
    const qreal dpr = std::max(1.0, devicePixelRatioF());
    const int viewW = std::max(1, width());
    const int viewH = std::max(1, height());
    const int physViewW = std::max(1, static_cast<int>(std::lround(viewW * dpr)));
    const int physViewH = std::max(1, static_cast<int>(std::lround(viewH * dpr)));
    const int physTileH = std::max(1, static_cast<int>(std::lround(kTileLogicalH * dpr)));
    glViewport(0, 0, physViewW, physViewH);
    glClearColor(m_bgColor.redF(), m_bgColor.greenF(), m_bgColor.blueF(), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!m_glReady || m_docHeight <= 0.0)
        return;

    // Snap strictly to exact physical IPS LCD pixel rows both stationary and scrolling so
    // GL_NEAREST texels map 1:1 onto physical panel rows with zero bilinear blur or shimmer!
    double effectiveRenderY = m_scrollY;
    bool usePageScissor = false;
    double clipTopLogical = 0.0;
    double clipSpanLogical = static_cast<double>(viewH);
    if (m_paginatedMode && !m_pages.isEmpty()) {
        const int pIdx = std::clamp(m_currentPage, 0, static_cast<int>(m_pages.size()) - 1);
        const double pTop = m_pages.at(pIdx).first;
        const double pBot = m_pages.at(pIdx).second;
        effectiveRenderY = pTop - kPageTopPad;
        clipTopLogical = kPageTopPad;
        clipSpanLogical = std::clamp(pBot - pTop, 1.0, std::max(1.0, static_cast<double>(viewH) - kPageTopPad));
        usePageScissor = true;
    }

    const double renderYPhys = std::round(effectiveRenderY * dpr);
    const double renderY = renderYPhys / dpr;

    const double visTopDoc = std::max(0.0, renderY + (usePageScissor ? clipTopLogical : 0.0));
    const double visBotDoc = visTopDoc + clipSpanLogical;
    const int firstTile = std::max(0, static_cast<int>(std::floor(visTopDoc / static_cast<double>(kTileLogicalH))));
    const int lastTile = std::max(firstTile, static_cast<int>(std::floor(visBotDoc / static_cast<double>(kTileLogicalH))));

    if (usePageScissor) {
        const int scTopPhys = std::max(0, static_cast<int>(std::floor(clipTopLogical * dpr)));
        const int scHPhys = std::clamp(static_cast<int>(std::ceil(clipSpanLogical * dpr)),
                                       1, std::max(1, physViewH - scTopPhys));
        const int scBottomPhys = std::max(0, physViewH - (scTopPhys + scHPhys));
        glEnable(GL_SCISSOR_TEST);
        glScissor(0, scBottomPhys, physViewW, scHPhys);
    }

    static constexpr GLfloat kQuadPos[8] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        0.0f, 1.0f,
        1.0f, 1.0f,
    };
    static constexpr GLfloat kQuadUv[8] = {
        0.0f, 0.0f,
        1.0f, 0.0f,
        0.0f, 1.0f,
        1.0f, 1.0f,
    };

    m_prog.bind();
    m_prog.enableAttributeArray(m_attrPos);
    m_prog.enableAttributeArray(m_attrUv);
    m_prog.setAttributeArray(m_attrPos, GL_FLOAT, kQuadPos, 2);
    m_prog.setAttributeArray(m_attrUv, GL_FLOAT, kQuadUv, 2);
    m_prog.setUniformValue(m_unifTex, 0);
    glActiveTexture(GL_TEXTURE0);

    bool rasterizedAny = false;
    for (int t = firstTile; t <= lastTile; ++t) {
        bool created = false;
        TileTex *tile = ensureTileTexture(t, &created);
        if (created)
            rasterizedAny = true;
        if (!tile || tile->texId == 0)
            continue;
        const double tileTopPhys = static_cast<double>(t * physTileH) - renderYPhys;
        // Convert exact physical Y [0..physViewH] (top-down) to OpenGL NDC [+1..-1] (bottom-up)
        const float ndcTop = 1.0f - static_cast<float>(2.0 * tileTopPhys / static_cast<double>(physViewH));
        const float ndcH = -static_cast<float>(2.0 * static_cast<double>(physTileH) / static_cast<double>(physViewH));
        m_prog.setUniformValue(m_unifRect, QVector4D(-1.0f, ndcTop, 2.0f, ndcH));
        glBindTexture(GL_TEXTURE_2D, tile->texId);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }

    if (usePageScissor)
        glDisable(GL_SCISSOR_TEST);

    // Off-thread pre-rasterization of adjacent 500px tiles (next +1, prev -1, lookahead +2) so
    // scrolling & page turns upload ready QImages with ZERO main-thread drawContents() spikes!
    if (m_offThreadPreRaster) {
        scheduleOffThreadPreRaster(firstTile, lastTile);
    } else if (!rasterizedAny) {
        const int maxTile = static_cast<int>(std::floor(m_docHeight / static_cast<double>(kTileLogicalH)));
        if (m_velocity > 15.0 && lastTile + 1 <= maxTile && !m_tiles.contains(lastTile + 1))
            ensureTileTexture(lastTile + 1);
        else if (m_velocity < -15.0 && firstTile - 1 >= 0 && !m_tiles.contains(firstTile - 1))
            ensureTileTexture(firstTile - 1);
    }

    glBindTexture(GL_TEXTURE_2D, 0);
    m_prog.disableAttributeArray(m_attrPos);
    m_prog.disableAttributeArray(m_attrUv);
    m_prog.release();

    if (m_animating && m_perfFrames > 0)
        m_perfTotalDrawMs += static_cast<double>(drawTimer.nsecsElapsed()) / 1e6;
}

void SmoothReaderCanvas::onFrameSwapped() {
    if (m_animating && (hasActiveScrollDriver() || std::fabs(m_velocity) >= 4.0)) {
        update();
    } else if (m_animating && !hasActiveScrollDriver()) {
        m_velocity = 0.0;
        m_animating = false;
        if (m_fallbackTick)
            m_fallbackTick->stop();
    }
}

void SmoothReaderCanvas::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        // Right 78px strip is reserved for DuoStageGestureFilter brightness swipe
        if (event->position().x() >= width() - 78) {
            QOpenGLWidget::mousePressEvent(event);
            return;
        }
        m_touchDown = true;
        m_touchDragged = false;
        m_touchStartPos = event->position();
        m_lastTouchPos = event->position();
        m_touchMoveClock.restart();
        m_touchReleaseVel = 0.0;
        m_velocity = 0.0;
        if (m_autoScrollEnabled)
            setAutoScrollEnabled(false);
        event->accept();
        return;
    }
    QOpenGLWidget::mousePressEvent(event);
}

void SmoothReaderCanvas::mouseMoveEvent(QMouseEvent *event) {
    if (m_touchDown) {
        const QPointF cur = event->position();
        if (m_paginatedMode) {
            // Paginated mode disables vertical drag blur; horizontal swipe turns pages on release
            if ((cur - m_touchStartPos).manhattanLength() > 12.0)
                m_touchDragged = true;
            m_lastTouchPos = cur;
            event->accept();
            return;
        }
        const double dy = m_lastTouchPos.y() - cur.y();
        const double dtSec = std::clamp(static_cast<double>(m_touchMoveClock.nsecsElapsed()) / 1e9, 0.004, 0.10);
        m_touchMoveClock.restart();
        m_lastTouchPos = cur;
        if (std::fabs(dy) >= 0.5) {
            m_touchDragged = true;
            const double instVel = std::clamp(dy / dtSec, -2200.0, 2200.0);
            m_touchReleaseVel = m_touchReleaseVel * 0.45 + instVel * 0.55;
            setScrollY(m_scrollY + dy);
        }
        event->accept();
        return;
    }
    QOpenGLWidget::mouseMoveEvent(event);
}

void SmoothReaderCanvas::mouseReleaseEvent(QMouseEvent *event) {
    if (m_touchDown && event->button() == Qt::LeftButton) {
        m_touchDown = false;
        if (m_paginatedMode) {
            const QPointF cur = event->position();
            const double dx = cur.x() - m_touchStartPos.x();
            const double dy = cur.y() - m_touchStartPos.y();
            if (std::fabs(dx) >= 42.0 && std::fabs(dx) > std::fabs(dy) * 1.2) {
                Q_EMIT pageTurnRequested(dx < 0.0 ? +1 : -1);
            } else if ((cur - m_touchStartPos).manhattanLength() <= 18.0) {
                // Crisp Kindle-style tap zones: left 32% = Prev Page, right 68% = Next Page
                Q_EMIT pageTurnRequested(cur.x() < static_cast<double>(width()) * 0.32 ? -1 : +1);
            }
            m_touchDragged = false;
            event->accept();
            return;
        }
        if (m_touchDragged && std::fabs(m_touchReleaseVel) > 25.0) {
            m_velocity = m_touchReleaseVel;
            ensureAnimationRunning();
        }
        m_touchDragged = false;
        event->accept();
        return;
    }
    QOpenGLWidget::mouseReleaseEvent(event);
}

void SmoothReaderCanvas::handleWheelEvent(QWheelEvent *event) {
    if (event)
        wheelEvent(event);
}

void SmoothReaderCanvas::wheelEvent(QWheelEvent *event) {
    if (m_paginatedMode) {
        event->accept();
        return;
    }
    // Smoothly absorb Right-Stick / mouse wheel events into the locked-60fps velocity engine!
    double dy = 0.0;
    if (!event->pixelDelta().isNull()) {
        dy = -static_cast<double>(event->pixelDelta().y());
    } else if (!event->angleDelta().isNull()) {
        dy = -(static_cast<double>(event->angleDelta().y()) / 120.0) * (24.0 + m_scrollSpeed * 6.0);
    }
    if (std::fabs(dy) > 0.1) {
        if (m_autoScrollEnabled && dy < 0.0)
            setAutoScrollEnabled(false);
        // Feed smooth velocity impulse matching our D-Pad / joystick speed curve
        const double maxPxPerSec = 140.0 + static_cast<double>(std::clamp(m_scrollSpeed, 1, 10) - 1) * 82.0;
        const double impulseVel = std::clamp(dy * 9.5, -maxPxPerSec, maxPxPerSec);
        m_velocity = m_velocity * 0.35 + impulseVel * 0.65;
        ensureAnimationRunning();
        event->accept();
        return;
    }
    QOpenGLWidget::wheelEvent(event);
}

} // namespace duoread
