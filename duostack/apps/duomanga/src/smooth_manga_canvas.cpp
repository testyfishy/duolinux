#include "smooth_manga_canvas.h"

#include <QFont>
#include <QMouseEvent>
#include <QPainter>
#include <QSurfaceFormat>
#include <QTimer>
#include <QVector4D>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace duomanga {

namespace {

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

SmoothMangaCanvas::SmoothMangaCanvas(QWidget *parent)
    : QOpenGLWidget(parent) {
    QSurfaceFormat fmt = format();
    fmt.setSwapInterval(1); // Lock strictly to DSI-1 60.00 Hz Wayland vsync!
    setFormat(fmt);

    setUpdateBehavior(QOpenGLWidget::NoPartialUpdate);
    setFocusPolicy(Qt::ClickFocus);
    setAttribute(Qt::WA_OpaquePaintEvent, true);

    connect(this, &QOpenGLWidget::frameSwapped, this, &SmoothMangaCanvas::onFrameSwapped);

    // Fallback tick ONLY when no GL swap occurs (e.g. offscreen QPA or hidden widget)
    m_fallbackTick = new QTimer(this);
    m_fallbackTick->setTimerType(Qt::PreciseTimer);
    m_fallbackTick->setInterval(16);
    connect(m_fallbackTick, &QTimer::timeout, this, [this]() {
        if (!hasActiveScrollDriver() && std::fabs(m_velX) < 4.0 && std::fabs(m_velY) < 4.0) {
            m_velX = 0.0;
            m_velY = 0.0;
            m_animating = false;
            m_fallbackTick->stop();
            return;
        }
        if (!m_glReady || !isVisible() || (m_frameClock.isValid() && m_frameClock.elapsed() >= 48)) {
            stepScrollPhysics();
            update();
        }
    });
}

SmoothMangaCanvas::~SmoothMangaCanvas() {
    if (m_glReady && context()) {
        makeCurrent();
        clearAllGpuTextures();
        doneCurrent();
    }
}

void SmoothMangaCanvas::setCanvasBackground(const QColor &color) {
    if (m_bgColor == color)
        return;
    m_bgColor = color;
    // Refresh only placeholder/message textures whose background changed
    QVector<int> msgKeys;
    for (auto it = m_gpuPages.cbegin(); it != m_gpuPages.cend(); ++it) {
        if (it.value().isMessage)
            msgKeys.append(it.key());
    }
    for (int k : msgKeys)
        deleteGpuPage(k);
    update();
}

void SmoothMangaCanvas::setChapterLayout(int pageCount, MangaViewMode mode, int zoomPercent, int currentPage) {
    const int newCount = std::max(0, pageCount);
    const int newZoom = std::clamp(zoomPercent, 100, 175);
    const int newSingle = std::clamp(currentPage, 0, std::max(0, newCount - 1));
    const bool modeChanged = (m_viewMode != mode);
    const bool zoomChanged = (m_zoomPercent != newZoom);
    const bool countChanged = (m_pageCount != newCount);

    m_pageCount = newCount;
    m_viewMode = mode;
    m_zoomPercent = newZoom;
    m_singlePageIdx = newSingle;

    if (modeChanged || zoomChanged || countChanged) {
        recomputeLayout(zoomChanged && !modeChanged && m_viewMode == MangaViewMode::ContinuousScroll, newSingle);
    }
    update();
}

void SmoothMangaCanvas::setPageImage(int pageIndex, const QPixmap &pixmap) {
    if (pageIndex < 0 || pixmap.isNull())
        return;
    const QImage rgba = pixmap.toImage().convertToFormat(QImage::Format_RGBA8888);
    if (rgba.isNull())
        return;

    const double oldSlotH = (pageIndex < m_slots.size()) ? m_slots[pageIndex].height : 0.0;
    const int anchorPage = pageIndexAtViewportCenter();

    m_pageMessages.remove(pageIndex);
    m_pageImages.insert(pageIndex, rgba);
    deleteGpuPage(pageIndex); // Force fresh GPU upload on next paintGL

    // Keep RAM cache bounded around active reading window
    for (auto it = m_pageImages.begin(); it != m_pageImages.end();) {
        if (std::abs(it.key() - anchorPage) > 14) {
            const int k = it.key();
            it = m_pageImages.erase(it);
            deleteGpuPage(k);
        } else {
            ++it;
        }
    }

    recomputeLayout(false, -1);

    // Compensate vertical scroll when an earlier page above the viewport finishes loading
    // so the reader's current panel NEVER jumps!
    if (m_viewMode == MangaViewMode::ContinuousScroll &&
        pageIndex < anchorPage && pageIndex < m_slots.size() && oldSlotH > 0.0) {
        const double diff = m_slots[pageIndex].height - oldSlotH;
        if (std::fabs(diff) >= 0.5)
            m_scrollY = std::clamp(m_scrollY + diff, 0.0, maxScrollY());
    }
    update();
}

void SmoothMangaCanvas::setPageMessage(int pageIndex, const QString &message) {
    if (pageIndex < 0)
        return;
    m_pageMessages.insert(pageIndex, message);
    deleteGpuPage(pageIndex);
    update();
}

void SmoothMangaCanvas::setCurrentSinglePage(int pageIndex) {
    const int clamped = std::clamp(pageIndex, 0, std::max(0, m_pageCount - 1));
    m_singlePageIdx = clamped;
    if (m_viewMode != MangaViewMode::ContinuousScroll) {
        recomputeLayout(false, -1);
        m_scrollX = 0.0;
        m_scrollY = 0.0;
        update();
    }
}

void SmoothMangaCanvas::clearAllPages() {
    stopMotion();
    m_pageImages.clear();
    m_pageMessages.clear();
    m_slots.clear();
    m_pageCount = 0;
    m_singlePageIdx = 0;
    m_totalWidth = 0.0;
    m_totalHeight = 0.0;
    m_scrollX = 0.0;
    m_scrollY = 0.0;
    clearAllGpuTextures();
    update();
}

int SmoothMangaCanvas::renderedSlotCount() const {
    if (m_pageCount <= 0)
        return 0;
    return (m_viewMode == MangaViewMode::ContinuousScroll) ? m_pageCount : 1;
}

double SmoothMangaCanvas::maxScrollX() const {
    return std::max(0.0, m_totalWidth - static_cast<double>(std::max(1, width())));
}

double SmoothMangaCanvas::maxScrollY() const {
    return std::max(0.0, m_totalHeight - static_cast<double>(std::max(1, height())));
}

void SmoothMangaCanvas::setScrollPos(double x, double y, bool emitSignal) {
    const double nx = std::clamp(x, 0.0, maxScrollX());
    const double ny = std::clamp(y, 0.0, maxScrollY());
    if (std::fabs(nx - m_scrollX) < 0.01 && std::fabs(ny - m_scrollY) < 0.01)
        return;
    m_scrollX = nx;
    m_scrollY = ny;
    update();
    if (emitSignal)
        Q_EMIT scrolled(m_scrollX, m_scrollY);
}

void SmoothMangaCanvas::scrollByPixels(double dx, double dy) {
    const double maxY = maxScrollY();
    const double beforeY = m_scrollY;
    setScrollPos(m_scrollX + dx, m_scrollY + dy, true);

    if (m_viewMode == MangaViewMode::ContinuousScroll && std::fabs(dy) > 0.1) {
        if (dy > 0.0 && maxY > 0.5 && beforeY >= maxY - 4.0) {
            m_edgeOverscrollAccum += dy;
            if (m_edgeOverscrollAccum >= 48.0) {
                m_edgeOverscrollAccum = 0.0;
                Q_EMIT overscrollEdge(+1);
            }
        } else if (dy < 0.0 && beforeY <= 4.0) {
            m_edgeOverscrollAccum += dy;
            if (m_edgeOverscrollAccum <= -48.0) {
                m_edgeOverscrollAccum = 0.0;
                Q_EMIT overscrollEdge(-1);
            }
        } else {
            m_edgeOverscrollAccum = 0.0;
        }
    }
}

void SmoothMangaCanvas::scrollToPage(int pageIndex) {
    if (m_viewMode != MangaViewMode::ContinuousScroll) {
        setCurrentSinglePage(pageIndex);
        return;
    }
    if (pageIndex < 0 || pageIndex >= m_slots.size())
        return;
    m_scrollY = std::clamp(m_slots[pageIndex].topY, 0.0, maxScrollY());
    m_edgeOverscrollAccum = 0.0;
    update();
}

void SmoothMangaCanvas::scrollToBottom() {
    m_scrollY = maxScrollY();
    m_edgeOverscrollAccum = 0.0;
    update();
}

int SmoothMangaCanvas::pageIndexAtViewportCenter() const {
    if (m_pageCount <= 0)
        return 0;
    if (m_viewMode != MangaViewMode::ContinuousScroll)
        return std::clamp(m_singlePageIdx, 0, m_pageCount - 1);
    if (m_slots.isEmpty())
        return 0;
    const double midY = m_scrollY + static_cast<double>(std::max(1, height())) * 0.45;
    for (int i = 0; i < m_slots.size(); ++i) {
        const auto &s = m_slots.at(i);
        if (midY >= s.topY && midY <= s.topY + s.height + kPageGapLogical)
            return i;
    }
    return (midY > m_totalHeight * 0.5) ? (m_slots.size() - 1) : 0;
}

void SmoothMangaCanvas::setScrollConfig(int speed1To10, int accel0To100) {
    m_scrollSpeed = std::clamp(speed1To10, 1, 10);
    m_accelPct = std::clamp(accel0To100, 0, 100);
}

void SmoothMangaCanvas::setDpadDirection(int dirY) {
    const int clamped = (dirY < 0) ? -1 : (dirY > 0 ? 1 : 0);
    if (clamped == m_dpadDirY)
        return;
    if (clamped != 0) {
        if ((clamped > 0 && m_dpadDirY <= 0) || (clamped < 0 && m_dpadDirY >= 0))
            m_dpadHoldSec = 0.0;
        if (clamped < 0 && m_autoScrollEnabled)
            setAutoScrollEnabled(false);
    }
    m_dpadDirY = clamped;
    if (m_dpadDirY != 0)
        ensureAnimationRunning();
}

void SmoothMangaCanvas::setStickAxes(double axisX, double axisY) {
    m_stickX = std::clamp(axisX, -1.0, 1.0);
    m_stickY = std::clamp(axisY, -1.0, 1.0);
    if (std::fabs(m_stickX) >= 0.16 || std::fabs(m_stickY) >= 0.16)
        ensureAnimationRunning();
}

void SmoothMangaCanvas::setAutoScrollEnabled(bool enabled) {
    if (m_autoScrollEnabled == enabled)
        return;
    m_autoScrollEnabled = enabled;
    m_autoRampSec = 0.0;
    m_autoPhysAccum = 0.0;
    if (m_autoScrollEnabled)
        ensureAnimationRunning();
    Q_EMIT autoScrollStateChanged(m_autoScrollEnabled);
}

void SmoothMangaCanvas::setAutoScrollSpeed(int speed1To10) {
    m_autoScrollSpeed = std::clamp(speed1To10, 1, 10);
}

void SmoothMangaCanvas::stopMotion() {
    m_dpadDirY = 0;
    m_stickX = 0.0;
    m_stickY = 0.0;
    m_dpadHoldSec = 0.0;
    m_velX = 0.0;
    m_velY = 0.0;
    m_edgeOverscrollAccum = 0.0;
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

bool SmoothMangaCanvas::isMoving() const {
    return m_animating || hasActiveScrollDriver() || std::fabs(m_velX) >= 4.0 || std::fabs(m_velY) >= 4.0;
}

void SmoothMangaCanvas::resetPerfStats() {
    m_perfFrames = 0;
    m_perfTotalMs = 0.0;
    m_perfMaxMs = 0.0;
    m_perfDropped = 0;
    m_perfTotalDrawMs = 0.0;
}

MangaScrollPerfStats SmoothMangaCanvas::perfStats() const {
    MangaScrollPerfStats s;
    s.frameCount = m_perfFrames;
    s.avgFrameMs = (m_perfFrames > 0) ? (m_perfTotalMs / static_cast<double>(m_perfFrames)) : 0.0;
    s.maxFrameMs = m_perfMaxMs;
    s.droppedFrames = m_perfDropped;
    s.avgGpuDrawMs = (m_perfFrames > 0) ? (m_perfTotalDrawMs / static_cast<double>(m_perfFrames)) : 0.0;
    return s;
}

void SmoothMangaCanvas::recomputeLayout(bool preserveFocusPage, int anchorPage) {
    const double vpW = static_cast<double>(std::max(320, width()));
    const double vpH = static_cast<double>(std::max(240, height()));
    const double zoom = static_cast<double>(m_zoomPercent) / 100.0;

    double anchorOffsetRatio = 0.0;
    if (preserveFocusPage && anchorPage >= 0 && anchorPage < m_slots.size() && m_slots[anchorPage].height > 1.0) {
        anchorOffsetRatio = std::clamp((m_scrollY - m_slots[anchorPage].topY) / m_slots[anchorPage].height, 0.0, 1.0);
    }

    m_slots.clear();
    m_totalWidth = vpW;
    m_totalHeight = 0.0;

    if (m_pageCount <= 0)
        return;

    auto computePageSize = [&](int idx) -> QSizeF {
        const auto it = m_pageImages.constFind(idx);
        const double srcW = (it != m_pageImages.cend() && it.value().width() > 0)
                                ? static_cast<double>(it.value().width())
                                : 800.0;
        const double srcH = (it != m_pageImages.cend() && it.value().height() > 0)
                                ? static_cast<double>(it.value().height())
                                : 1140.0;
        if (m_viewMode == MangaViewMode::FitHeight) {
            const double targetH = std::max(240.0, vpH * zoom);
            const double targetW = targetH * (srcW / srcH);
            return QSizeF(targetW, targetH);
        }
        const double baseW = std::max(320.0, (vpW - 12.0) * zoom);
        const double targetH = (it != m_pageImages.cend())
                                   ? (baseW * (srcH / srcW))
                                   : std::max(520.0, vpH * 0.92);
        return QSizeF(baseW, targetH);
    };

    if (m_viewMode == MangaViewMode::ContinuousScroll) {
        m_slots.resize(m_pageCount);
        double curY = 0.0;
        double maxW = vpW;
        for (int i = 0; i < m_pageCount; ++i) {
            const QSizeF sz = computePageSize(i);
            m_slots[i] = PageLayoutSlot{curY, sz.width(), sz.height()};
            maxW = std::max(maxW, sz.width());
            curY += sz.height() + kPageGapLogical;
        }
        m_totalWidth = maxW;
        m_totalHeight = std::max(0.0, curY - kPageGapLogical);
    } else {
        const int idx = std::clamp(m_singlePageIdx, 0, m_pageCount - 1);
        const QSizeF sz = computePageSize(idx);
        m_slots.resize(1);
        const double topY = (sz.height() < vpH) ? ((vpH - sz.height()) * 0.5) : 0.0;
        m_slots[0] = PageLayoutSlot{topY, sz.width(), sz.height()};
        m_totalWidth = std::max(vpW, sz.width());
        m_totalHeight = std::max(vpH, sz.height());
    }

    if (preserveFocusPage && anchorPage >= 0 && anchorPage < m_slots.size()) {
        m_scrollY = std::clamp(m_slots[anchorPage].topY + anchorOffsetRatio * m_slots[anchorPage].height,
                               0.0, maxScrollY());
    } else {
        m_scrollY = std::clamp(m_scrollY, 0.0, maxScrollY());
    }
    m_scrollX = std::clamp(m_scrollX, 0.0, maxScrollX());
}

void SmoothMangaCanvas::deleteGpuPage(int pageIndex) {
    auto it = m_gpuPages.find(pageIndex);
    if (it == m_gpuPages.end())
        return;
    const bool alreadyCur = (m_glReady && context() && QOpenGLContext::currentContext() == context());
    const bool canMake = (!alreadyCur && m_glReady && context());
    if (canMake)
        makeCurrent();
    if (alreadyCur || canMake) {
        for (const auto &sl : it.value().slices) {
            if (sl.texId != 0)
                glDeleteTextures(1, &sl.texId);
        }
    }
    if (canMake)
        doneCurrent();
    m_gpuPages.erase(it);
}

void SmoothMangaCanvas::clearAllGpuTextures() {
    if (m_gpuPages.isEmpty())
        return;
    const bool alreadyCur = (m_glReady && context() && QOpenGLContext::currentContext() == context());
    const bool canMake = (!alreadyCur && m_glReady && context());
    if (canMake)
        makeCurrent();
    if (alreadyCur || canMake) {
        for (auto it = m_gpuPages.begin(); it != m_gpuPages.end(); ++it) {
            for (const auto &sl : it.value().slices) {
                if (sl.texId != 0)
                    glDeleteTextures(1, &sl.texId);
            }
        }
    }
    if (canMake)
        doneCurrent();
    m_gpuPages.clear();
}

void SmoothMangaCanvas::evictDistantGpuPages(int centerPage) {
    while (m_gpuPages.size() > kMaxCachedGpuPages) {
        int worstKey = -1;
        quint64 oldestFrame = UINT64_MAX;
        for (auto it = m_gpuPages.cbegin(); it != m_gpuPages.cend(); ++it) {
            if (std::abs(it.key() - centerPage) <= 2)
                continue;
            if (it.value().lastUsedFrame < oldestFrame) {
                oldestFrame = it.value().lastUsedFrame;
                worstKey = it.key();
            }
        }
        if (worstKey < 0)
            break;
        for (const auto &sl : m_gpuPages.value(worstKey).slices) {
            if (sl.texId != 0)
                glDeleteTextures(1, &sl.texId);
        }
        m_gpuPages.remove(worstKey);
    }
}

QImage SmoothMangaCanvas::renderPlaceholderImage(int pageIndex, const QString &text, int physW, int physH) const {
    const int w = std::clamp(physW, 256, 1024);
    const int h = std::clamp(physH, 200, 768);
    QImage img(w, h, QImage::Format_RGBA8888);
    img.fill(m_bgColor.lighter(115));
    QPainter p(&img);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    QFont f = p.font();
    f.setPixelSize(24);
    f.setStyleStrategy(static_cast<QFont::StyleStrategy>(QFont::PreferAntialias | QFont::NoSubpixelAntialias));
    p.setFont(f);
    p.setPen(QColor(148, 163, 184));
    const QString label = text.isEmpty()
                              ? QStringLiteral("Loading page %1 / %2…").arg(pageIndex + 1).arg(std::max(1, m_pageCount))
                              : text;
    p.drawText(img.rect().adjusted(28, 28, -28, -28), Qt::AlignCenter | Qt::TextWordWrap, label);
    return img;
}

void SmoothMangaCanvas::uploadImageToEntry(const QImage &img, PageGpuEntry &entry, bool isMessage) {
    entry.slices.clear();
    entry.imgW = img.width();
    entry.imgH = img.height();
    entry.isMessage = isMessage;
    entry.lastUsedFrame = m_frameSeq;

    const int w = img.width();
    const int totalH = img.height();
    for (int y = 0; y < totalH; y += kMaxSlicePx) {
        const int sliceH = std::min(kMaxSlicePx, totalH - y);
        const QImage sub = (y == 0 && sliceH == totalH)
                               ? img
                               : img.copy(0, y, w, sliceH);
        GLuint texId = 0;
        glGenTextures(1, &texId);
        glBindTexture(GL_TEXTURE_2D, texId);
        // GL_LINEAR gives crisp high-quality artwork scaling across 100..175% zoom on Adreno 610
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, sub.width(), sub.height(), 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, sub.constBits());
        glBindTexture(GL_TEXTURE_2D, 0);
        entry.slices.append(TextureSlice{texId, y, sliceH, sub.width()});
    }
}

SmoothMangaCanvas::PageGpuEntry *SmoothMangaCanvas::ensurePageTexture(int pageIndex, bool *wasCreated) {
    if (wasCreated)
        *wasCreated = false;
    if (!m_glReady || pageIndex < 0)
        return nullptr;

    auto it = m_gpuPages.find(pageIndex);
    if (it != m_gpuPages.end()) {
        it.value().lastUsedFrame = m_frameSeq;
        return &it.value();
    }

    PageGpuEntry entry;
    const auto imgIt = m_pageImages.constFind(pageIndex);
    if (imgIt != m_pageImages.cend() && !imgIt.value().isNull()) {
        uploadImageToEntry(imgIt.value(), entry, false);
    } else {
        const QString msg = m_pageMessages.value(pageIndex);
        const QImage ph = renderPlaceholderImage(pageIndex, msg, 768, 512);
        uploadImageToEntry(ph, entry, true);
    }

    m_gpuPages.insert(pageIndex, entry);
    evictDistantGpuPages(pageIndex);
    if (wasCreated)
        *wasCreated = true;
    return &m_gpuPages[pageIndex];
}

bool SmoothMangaCanvas::hasActiveScrollDriver() const {
    return m_touchDown || m_dpadDirY != 0 ||
           std::fabs(m_stickX) >= 0.16 || std::fabs(m_stickY) >= 0.16 ||
           m_autoScrollEnabled;
}

void SmoothMangaCanvas::ensureAnimationRunning() {
    if (!m_animating) {
        m_animating = true;
        m_frameClock.restart();
        update();
    }
    if (m_fallbackTick && !m_fallbackTick->isActive())
        m_fallbackTick->start();
}

void SmoothMangaCanvas::stepScrollPhysics() {
    if (!m_animating && !hasActiveScrollDriver() && std::fabs(m_velX) < 4.0 && std::fabs(m_velY) < 4.0)
        return;

    const qint64 ns = m_frameClock.isValid() ? m_frameClock.nsecsElapsed() : 16666667LL;
    m_frameClock.restart();
    const double rawMs = static_cast<double>(ns) / 1e6;
    const double dtSec = std::clamp(rawMs / 1000.0, 0.002, 0.050);

    if (rawMs > 1.0 && rawMs < 150.0 && (hasActiveScrollDriver() || std::fabs(m_velY) > 10.0 || std::fabs(m_velX) > 10.0)) {
        ++m_perfFrames;
        m_perfTotalMs += rawMs;
        if (rawMs > m_perfMaxMs)
            m_perfMaxMs = rawMs;
        if (rawMs > 24.0)
            ++m_perfDropped;
    }

    if (m_touchDown)
        return;

    const double maxPxPerSec = 180.0 + static_cast<double>(std::clamp(m_scrollSpeed, 1, 10) - 1) * 110.0;
    const double accel = static_cast<double>(std::clamp(m_accelPct, 0, 100)) / 100.0;
    const double curveExp = 1.0 + 2.0 * accel;
    double targetVelX = 0.0;
    double targetVelY = 0.0;
    bool hasTargetY = false;
    bool hasTargetX = false;

    constexpr double kDeadzone = 0.16;
    if (std::fabs(m_stickY) >= kDeadzone) {
        const double norm = (m_stickY > 0.0 ? (m_stickY - kDeadzone) : (m_stickY + kDeadzone)) / (1.0 - kDeadzone);
        const double curved = (norm >= 0.0 ? 1.0 : -1.0) * std::pow(std::fabs(norm), curveExp);
        targetVelY = curved * maxPxPerSec;
        hasTargetY = true;
    }
    if (std::fabs(m_stickX) >= kDeadzone && maxScrollX() > 2.0) {
        const double norm = (m_stickX > 0.0 ? (m_stickX - kDeadzone) : (m_stickX + kDeadzone)) / (1.0 - kDeadzone);
        const double curved = (norm >= 0.0 ? 1.0 : -1.0) * std::pow(std::fabs(norm), curveExp);
        targetVelX = curved * maxPxPerSec;
        hasTargetX = true;
    }

    // D-Pad Up / Down -> silky analog-like smoothstep ramp
    if (m_dpadDirY != 0) {
        m_dpadHoldSec = std::min(2.0, m_dpadHoldSec + dtSec);
        const double rampSec = 0.14 + 0.68 * accel;
        const double t = std::clamp(m_dpadHoldSec / rampSec, 0.0, 1.0);
        const double smoothEase = 0.22 + 0.78 * (t * t * (3.0 - 2.0 * t));
        targetVelY = static_cast<double>(m_dpadDirY) * maxPxPerSec * smoothEase;
        hasTargetY = true;
    } else {
        m_dpadHoldSec = 0.0;
    }

    // Teleprompter Auto-Scroll tuned for fixed 60.0 Hz IPS LCD (exact physical-pixel cadence!)
    if (!hasTargetY && m_autoScrollEnabled) {
        static constexpr double kAutoPhysPxPerSec[10] = {
            15.0, 20.0, 30.0, 60.0, 120.0, 180.0, 240.0, 300.0, 420.0, 600.0
        };
        const qreal dpr = std::max(1.0, devicePixelRatioF());
        const double physPerSec = kAutoPhysPxPerSec[std::clamp(m_autoScrollSpeed, 1, 10) - 1];
        m_autoRampSec = std::min(1.0, m_autoRampSec + dtSec);
        if (m_autoRampSec >= 0.22 && rawMs >= 10.0 && rawMs <= 24.0) {
            m_autoPhysAccum += physPerSec / 60.0;
            const double wholePhys = std::floor(m_autoPhysAccum);
            m_autoPhysAccum -= wholePhys;
            const double dy = wholePhys / dpr;
            m_velY = physPerSec / dpr;
            if (dy > 0.0) {
                const double maxY = maxScrollY();
                if (m_scrollY >= maxY - 0.5 && maxY > 0.0) {
                    if (m_viewMode == MangaViewMode::ContinuousScroll) {
                        m_edgeOverscrollAccum += dy;
                        if (m_edgeOverscrollAccum >= 48.0) {
                            m_edgeOverscrollAccum = 0.0;
                            Q_EMIT overscrollEdge(+1);
                        }
                    } else {
                        setAutoScrollEnabled(false);
                        m_velY = 0.0;
                    }
                } else {
                    setScrollPos(m_scrollX, m_scrollY + dy, true);
                }
            }
            return;
        }
        const double t = std::clamp(m_autoRampSec / 0.22, 0.0, 1.0);
        targetVelY = (physPerSec / dpr) * (0.25 + 0.75 * t);
        hasTargetY = true;
    }

    const double followRate = 22.0 - 11.0 * accel;
    const double dampRate = 9.5 - 4.0 * accel;
    const double alpha = 1.0 - std::exp(-dtSec * followRate);
    const double damp = std::exp(-dtSec * dampRate);

    if (hasTargetY)
        m_velY += (targetVelY - m_velY) * alpha;
    else
        m_velY *= damp;

    if (hasTargetX)
        m_velX += (targetVelX - m_velX) * alpha;
    else
        m_velX *= damp;

    if (!hasTargetY && !hasTargetX && std::fabs(m_velY) < 4.0 && std::fabs(m_velX) < 4.0) {
        m_velX = 0.0;
        m_velY = 0.0;
        m_animating = false;
        if (m_fallbackTick)
            m_fallbackTick->stop();
        return;
    }

    const double dx = m_velX * dtSec;
    const double dy = m_velY * dtSec;
    scrollByPixels(dx, dy);
}

void SmoothMangaCanvas::initializeGL() {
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

void SmoothMangaCanvas::resizeGL(int, int) {
    recomputeLayout(true, pageIndexAtViewportCenter());
}

void SmoothMangaCanvas::paintGL() {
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
    glViewport(0, 0, physViewW, physViewH);
    glClearColor(m_bgColor.redF(), m_bgColor.greenF(), m_bgColor.blueF(), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!m_glReady || m_slots.isEmpty())
        return;

    // Snap strictly onto physical IPS LCD pixel rows/columns for razor-sharp moving art & text!
    const double renderXPhys = std::round(m_scrollX * dpr);
    const double renderYPhys = std::round(m_scrollY * dpr);
    const double renderY = renderYPhys / dpr;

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

    bool uploadedAny = false;
    int lastVisiblePage = -1;
    int firstVisiblePage = -1;

    const int slotCount = m_slots.size();
    for (int sIdx = 0; sIdx < slotCount; ++sIdx) {
        const auto &slot = m_slots.at(sIdx);
        if (slot.topY + slot.height < renderY - 2.0 || slot.topY > renderY + viewH + 2.0)
            continue;

        const int pageIndex = (m_viewMode == MangaViewMode::ContinuousScroll) ? sIdx : m_singlePageIdx;
        if (firstVisiblePage < 0)
            firstVisiblePage = pageIndex;
        lastVisiblePage = pageIndex;

        bool created = false;
        PageGpuEntry *entry = ensurePageTexture(pageIndex, &created);
        if (created)
            uploadedAny = true;
        if (!entry || entry->slices.isEmpty() || entry->imgH <= 0)
            continue;

        const double pagePhysW = std::round(slot.width * dpr);
        const double pagePhysH = std::round(slot.height * dpr);
        const double pageLeftPhys = (pagePhysW < physViewW)
                                        ? std::round((physViewW - pagePhysW) * 0.5)
                                        : -renderXPhys;
        const double pageTopPhys = std::round(slot.topY * dpr) - renderYPhys;

        for (const auto &sl : entry->slices) {
            if (sl.texId == 0)
                continue;
            const double sliceTopFrac = static_cast<double>(sl.srcY) / static_cast<double>(entry->imgH);
            const double sliceHFrac = static_cast<double>(sl.srcH) / static_cast<double>(entry->imgH);
            const double slTopPhys = pageTopPhys + sliceTopFrac * pagePhysH;
            const double slHPhys = sliceHFrac * pagePhysH;
            if (slTopPhys + slHPhys < -2.0 || slTopPhys > physViewH + 2.0)
                continue;

            const float ndcLeft = -1.0f + static_cast<float>(2.0 * pageLeftPhys / static_cast<double>(physViewW));
            const float ndcW = static_cast<float>(2.0 * pagePhysW / static_cast<double>(physViewW));
            const float ndcTop = 1.0f - static_cast<float>(2.0 * slTopPhys / static_cast<double>(physViewH));
            const float ndcH = -static_cast<float>(2.0 * slHPhys / static_cast<double>(physViewH));
            m_prog.setUniformValue(m_unifRect, QVector4D(ndcLeft, ndcTop, ndcW, ndcH));
            glBindTexture(GL_TEXTURE_2D, sl.texId);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }

    // Pre-warm 1 already-downloaded page ahead into VRAM ONLY when no visible page uploaded this frame!
    if (!uploadedAny && m_viewMode == MangaViewMode::ContinuousScroll) {
        if (m_velY >= 0.0 && lastVisiblePage >= 0 && lastVisiblePage + 1 < m_pageCount &&
            m_pageImages.contains(lastVisiblePage + 1) && !m_gpuPages.contains(lastVisiblePage + 1)) {
            ensurePageTexture(lastVisiblePage + 1);
        } else if (m_velY < 0.0 && firstVisiblePage > 0 &&
                   m_pageImages.contains(firstVisiblePage - 1) && !m_gpuPages.contains(firstVisiblePage - 1)) {
            ensurePageTexture(firstVisiblePage - 1);
        }
    }

    glBindTexture(GL_TEXTURE_2D, 0);
    m_prog.disableAttributeArray(m_attrPos);
    m_prog.disableAttributeArray(m_attrUv);
    m_prog.release();

    if (m_animating && m_perfFrames > 0)
        m_perfTotalDrawMs += static_cast<double>(drawTimer.nsecsElapsed()) / 1e6;
}

void SmoothMangaCanvas::onFrameSwapped() {
    if (m_animating && (hasActiveScrollDriver() || std::fabs(m_velX) >= 4.0 || std::fabs(m_velY) >= 4.0)) {
        update();
    } else if (m_animating && !hasActiveScrollDriver()) {
        m_velX = 0.0;
        m_velY = 0.0;
        m_animating = false;
        if (m_fallbackTick)
            m_fallbackTick->stop();
    }
}

void SmoothMangaCanvas::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        // Reserve right 78px strip for DuoStageGestureFilter DSI-1 brightness swipe
        if (event->position().x() >= width() - 78) {
            QOpenGLWidget::mousePressEvent(event);
            return;
        }
        m_touchDown = true;
        m_touchDragged = false;
        m_touchPressPos = event->position();
        m_lastTouchPos = event->position();
        m_touchMoveClock.restart();
        m_touchVelX = 0.0;
        m_touchVelY = 0.0;
        m_velX = 0.0;
        m_velY = 0.0;
        if (m_autoScrollEnabled)
            setAutoScrollEnabled(false);
        event->accept();
        return;
    }
    QOpenGLWidget::mousePressEvent(event);
}

void SmoothMangaCanvas::mouseMoveEvent(QMouseEvent *event) {
    if (m_touchDown) {
        const QPointF cur = event->position();
        const double dx = m_lastTouchPos.x() - cur.x();
        const double dy = m_lastTouchPos.y() - cur.y();
        const double dtSec = std::clamp(static_cast<double>(m_touchMoveClock.nsecsElapsed()) / 1e9, 0.004, 0.10);
        m_touchMoveClock.restart();
        m_lastTouchPos = cur;
        if ((cur - m_touchPressPos).manhattanLength() > 10.0)
            m_touchDragged = true;
        if (std::fabs(dx) >= 0.5 || std::fabs(dy) >= 0.5) {
            m_touchVelX = m_touchVelX * 0.45 + std::clamp(dx / dtSec, -2200.0, 2200.0) * 0.55;
            m_touchVelY = m_touchVelY * 0.45 + std::clamp(dy / dtSec, -2400.0, 2400.0) * 0.55;
            scrollByPixels(dx, dy);
        }
        event->accept();
        return;
    }
    QOpenGLWidget::mouseMoveEvent(event);
}

void SmoothMangaCanvas::mouseReleaseEvent(QMouseEvent *event) {
    if (m_touchDown && event->button() == Qt::LeftButton) {
        m_touchDown = false;
        if (m_touchDragged) {
            if (std::fabs(m_touchVelX) > 25.0 || std::fabs(m_touchVelY) > 25.0) {
                m_velX = m_touchVelX;
                m_velY = m_touchVelY;
                ensureAnimationRunning();
            }
        } else {
            Q_EMIT canvasTapped();
            if (m_viewMode != MangaViewMode::ContinuousScroll) {
                const double xRatio = event->position().x() / std::max(1, width());
                if (xRatio < 0.35)
                    Q_EMIT singlePageTapRequested(-1);
                else if (xRatio > 0.65)
                    Q_EMIT singlePageTapRequested(+1);
            }
        }
        m_touchDragged = false;
        event->accept();
        return;
    }
    QOpenGLWidget::mouseReleaseEvent(event);
}

void SmoothMangaCanvas::handleWheelEvent(QWheelEvent *event) {
    if (event)
        wheelEvent(event);
}

void SmoothMangaCanvas::wheelEvent(QWheelEvent *event) {
    double dy = 0.0;
    if (!event->pixelDelta().isNull()) {
        dy = -static_cast<double>(event->pixelDelta().y());
    } else if (!event->angleDelta().isNull()) {
        dy = -(static_cast<double>(event->angleDelta().y()) / 120.0) * (28.0 + m_scrollSpeed * 7.0);
    }
    if (std::fabs(dy) > 0.1) {
        if (m_autoScrollEnabled && dy < 0.0)
            setAutoScrollEnabled(false);
        const double maxPxPerSec = 180.0 + static_cast<double>(std::clamp(m_scrollSpeed, 1, 10) - 1) * 110.0;
        const double impulseVel = std::clamp(dy * 9.5, -maxPxPerSec, maxPxPerSec);
        m_velY = m_velY * 0.35 + impulseVel * 0.65;
        ensureAnimationRunning();
        event->accept();
        return;
    }
    QOpenGLWidget::wheelEvent(event);
}

} // namespace duomanga
