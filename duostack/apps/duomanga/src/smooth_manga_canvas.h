#pragma once

#include "kavita_models.h"

#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QPixmap>
#include <QPointF>
#include <QVector>

class QMouseEvent;
class QResizeEvent;
class QTimer;
class QWheelEvent;

namespace duomanga {

struct MangaScrollPerfStats {
    int frameCount = 0;
    double avgFrameMs = 0.0;
    double maxFrameMs = 0.0;
    int droppedFrames = 0; // frames with dt > 24 ms while actively scrolling
    double avgGpuDrawMs = 0.0;
};

// GPU-accelerated, Wayland-vsync-locked (60.00 Hz) OpenGL ES manga & webtoon canvas
// tuned for the Duo Lite's rotated 60 Hz IPS LCD:
// - Slices tall webtoon pages into GPU-safe <=1024px vertical textures in Adreno 610 VRAM
// - Instant 60 fps GPU zooming (100%..175%) with zero CPU QPixmap::scaledToWidth stalls
// - Strict physical-pixel-row snapping + exact 60.0 Hz integer-cadence Auto-Scroll
// - Unified D-Pad smoothstep glide, 2D Analog Stick pan, Right-Stick wheel & Touch fling
class SmoothMangaCanvas : public QOpenGLWidget, protected QOpenGLFunctions {
    Q_OBJECT
public:
    explicit SmoothMangaCanvas(QWidget *parent = nullptr);
    ~SmoothMangaCanvas() override;

    void setCanvasBackground(const QColor &color);
    void setChapterLayout(int pageCount, MangaViewMode mode, int zoomPercent, int currentPage);
    void setPageImage(int pageIndex, const QPixmap &pixmap);
    void setPageMessage(int pageIndex, const QString &message);
    void setCurrentSinglePage(int pageIndex);
    void clearAllPages();

    int pageCount() const { return m_pageCount; }
    int renderedSlotCount() const; // 1 in single-page modes, m_pageCount in ContinuousScroll
    bool hasPageLoaded(int pageIndex) const { return m_pageImages.contains(pageIndex); }

    double scrollX() const { return m_scrollX; }
    double scrollY() const { return m_scrollY; }
    double maxScrollX() const;
    double maxScrollY() const;
    void setScrollPos(double x, double y, bool emitSignal = true);
    void scrollByPixels(double dx, double dy);
    void scrollToPage(int pageIndex);
    void scrollToBottom();
    int pageIndexAtViewportCenter() const;

    // Unified smooth input controls (D-Pad, 2D Stick, Wheel, Auto-Scroll)
    void setScrollConfig(int speed1To10, int accel0To100);
    void setDpadDirection(int dirY); // -1 = up, 0 = released, +1 = down
    void setStickAxes(double axisX, double axisY);
    void setAutoScrollEnabled(bool enabled);
    bool isAutoScrollEnabled() const { return m_autoScrollEnabled; }
    void setAutoScrollSpeed(int speed1To10);
    int autoScrollSpeed() const { return m_autoScrollSpeed; }
    void handleWheelEvent(QWheelEvent *event);
    void stopMotion();
    bool isMoving() const;

    // Frame-pacing telemetry for on-device 60 fps verification
    void resetPerfStats();
    MangaScrollPerfStats perfStats() const;

Q_SIGNALS:
    void scrolled(double scrollX, double scrollY);
    void overscrollEdge(int deltaDir); // +1 past bottom edge, -1 past top edge
    void singlePageTapRequested(int visualDelta); // -1 left third tap, +1 right third tap
    void canvasTapped();
    void autoScrollStateChanged(bool running);

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    struct TextureSlice {
        GLuint texId = 0;
        int srcY = 0;
        int srcH = 0;
        int srcW = 0;
    };

    struct PageGpuEntry {
        QVector<TextureSlice> slices;
        int imgW = 0;
        int imgH = 0;
        bool isMessage = false;
        quint64 lastUsedFrame = 0;
    };

    struct PageLayoutSlot {
        double topY = 0.0;
        double width = 0.0;
        double height = 0.0;
    };

    static constexpr int kMaxSlicePx = 1024;
    static constexpr double kPageGapLogical = 6.0;
    static constexpr int kMaxCachedGpuPages = 16;

    QColor m_bgColor = QColor(24, 28, 36); // Soft Dark low-ghost IPS LCD default
    MangaViewMode m_viewMode = MangaViewMode::ContinuousScroll;
    int m_pageCount = 0;
    int m_singlePageIdx = 0;
    int m_zoomPercent = 100;

    QHash<int, QImage> m_pageImages;
    QHash<int, QString> m_pageMessages;
    QVector<PageLayoutSlot> m_slots;
    double m_totalWidth = 0.0;
    double m_totalHeight = 0.0;
    double m_scrollX = 0.0;
    double m_scrollY = 0.0;

    // OpenGL ES 2.0/3.0 shader + per-page sliced texture cache
    bool m_glReady = false;
    QOpenGLShaderProgram m_prog;
    int m_attrPos = -1;
    int m_attrUv = -1;
    int m_unifRect = -1;
    int m_unifTex = -1;
    QHash<int, PageGpuEntry> m_gpuPages;
    quint64 m_frameSeq = 0;

    // Unified 60 Hz vsync-locked smooth motion state
    int m_scrollSpeed = 5;       // 1..10
    int m_accelPct = 50;         // 0..100
    int m_dpadDirY = 0;          // -1, 0, +1
    double m_stickX = 0.0;       // -1..+1
    double m_stickY = 0.0;       // -1..+1
    bool m_autoScrollEnabled = false;
    int m_autoScrollSpeed = 3;   // 1..10
    double m_dpadHoldSec = 0.0;
    double m_autoRampSec = 0.0;
    double m_autoPhysAccum = 0.0;
    double m_velX = 0.0;
    double m_velY = 0.0;
    double m_edgeOverscrollAccum = 0.0;
    QElapsedTimer m_frameClock;
    bool m_animating = false;
    QTimer *m_fallbackTick = nullptr;

    // Touch drag + inertial 2D fling state
    bool m_touchDown = false;
    bool m_touchDragged = false;
    QPointF m_touchPressPos;
    QPointF m_lastTouchPos;
    QElapsedTimer m_touchMoveClock;
    double m_touchVelX = 0.0;
    double m_touchVelY = 0.0;

    // Performance telemetry
    int m_perfFrames = 0;
    double m_perfTotalMs = 0.0;
    double m_perfMaxMs = 0.0;
    int m_perfDropped = 0;
    double m_perfTotalDrawMs = 0.0;

    void recomputeLayout(bool preserveFocusPage = false, int anchorPage = -1);
    void deleteGpuPage(int pageIndex);
    void clearAllGpuTextures();
    void evictDistantGpuPages(int centerPage);
    PageGpuEntry *ensurePageTexture(int pageIndex, bool *wasCreated = nullptr);
    QImage renderPlaceholderImage(int pageIndex, const QString &text, int physW, int physH) const;
    void uploadImageToEntry(const QImage &img, PageGpuEntry &entry, bool isMessage);
    bool hasActiveScrollDriver() const;
    void ensureAnimationRunning();
    void stepScrollPhysics();
    void onFrameSwapped();
};

} // namespace duomanga
