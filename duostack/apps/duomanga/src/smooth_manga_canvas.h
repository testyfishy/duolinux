#pragma once

#include "kavita_models.h"

#include <QColor>
#include <QElapsedTimer>
#include <QHash>
#include <QImage>
#include <QOpenGLExtraFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QPixmap>
#include <QPointF>
#include <QRectF>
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
    double totalUploadMs = 0.0;
    int uploadedPages = 0;
    int grayscalePages = 0;
    int pboUploads = 0;
    int mipmapPages = 0;
    quint64 totalVramBytes = 0;
    double avgCropGainPct = 0.0;
};

// GPU-accelerated, Wayland-vsync-locked (60.00 Hz) OpenGL ES 3.0 manga & webtoon canvas
// tuned for the Duo Lite's rotated 60 Hz IPS LCD (SM6125 + Adreno 610):
// - Off-thread page decoding + GLES 3.0 Pixel Buffer Object (PBO) async DMA texture uploads
// - Single-channel GL_R8 grayscale texture fast path for B&W manga (4x less VRAM & upload BW!)
// - Adreno 610 trilinear mipmaps + 4-tap Rotated-Grid Anti-Moiré shader for halftone screentones
// - Pure-C++ Connected-Component Guided Panel Flow mode with silky 60 Hz GPU viewport animation
// - Zero-copy GPU Smart White/Black Margin Auto-Crop UV shader + Warm Night + Crisp Ink
// - Smart Double-Page Spread Split in single-page FitWidth/FitHeight modes (RTL & LTR aware)
// - Slices tall webtoon pages into GPU-safe <=1024px vertical textures in Adreno 610 VRAM
// - Strict physical-pixel-row snapping + exact 60.0 Hz integer-cadence Auto-Scroll
class SmoothMangaCanvas : public QOpenGLWidget, protected QOpenGLExtraFunctions {
    Q_OBJECT
public:
    explicit SmoothMangaCanvas(QWidget *parent = nullptr);
    ~SmoothMangaCanvas() override;

    void setCanvasBackground(const QColor &color);
    void setChapterLayout(int pageCount, MangaViewMode mode, int zoomPercent, int currentPage);
    void setReadingDirection(ReadingDirection dir);
    void setPageImage(int pageIndex, const QPixmap &pixmap);
    void setPageImageRaw(int pageIndex, const QImage &image);
    void setPageDecoded(int pageIndex, const DecodedMangaPage &decoded);
    void setPageMessage(int pageIndex, const QString &message);
    void setCurrentSinglePage(int pageIndex, bool startAtLastPanel = false);
    void clearAllPages();

    // Hardware & Visual Enhancer Controls (GPU shader controls)
    void setAutoCropMargins(bool enabled);
    bool autoCropMargins() const { return m_autoCropMargins; }
    void setAntiMoireFilter(bool enabled);
    bool antiMoireFilter() const { return m_antiMoireFilter; }
    void setPboUploadEnabled(bool enabled);
    bool pboUploadEnabled() const { return m_pboUploadEnabled; }
    bool supportsGles3Pbo() const { return m_supportsGles3; }
    void setWarmthPreset(MangaWarmthPreset preset);
    MangaWarmthPreset warmthPreset() const { return m_warmthPreset; }
    void setCrispInkBoost(bool enabled);
    bool crispInkBoost() const { return m_crispInkBoost; }
    void setSmartSpreadSplit(bool enabled);
    bool smartSpreadSplit() const { return m_smartSpreadSplit; }
    void setGrayscaleFastPath(bool enabled);
    bool grayscaleFastPath() const { return m_grayscaleFastPath; }

    // Smart Spread Split stepping: returns true if moved to the other half of a wide spread (consumed page turn)
    bool stepSpreadHalf(int logicalDelta);
    bool isActivePageSpread() const;
    int activeSpreadHalf() const { return m_spreadHalf; } // 0 = first half, 1 = second half

    // Pure-C++ Connected-Component Guided Panel Flow controls
    QVector<QRectF> panelsForPage(int pageIndex);
    int currentPanelIndex() const { return m_currentPanelIdx; }
    int currentPagePanelCount();
    bool stepPanel(int logicalDelta); // returns true if stepped to another panel on same page
    void setCurrentPanel(int panelIdx, bool animate = true);
    void focusNormalizedPoint(const QPointF &normPt, int panelIdx = -1);
    QImage pageImageForLoupe(int pageIndex) const { return m_pageImages.value(pageIndex); }

    // Static thread-safe helpers exposed for off-thread QThreadPool workers, A/B benchmarks & selftests
    static bool isImageGrayscaleFast(const QImage &img);
    static QImage extractGrayscaleFast(const QImage &src);
    static QRectF detectContentCropNormalized(const QImage &img);
    static QVector<QRectF> detectMangaPanels(const QImage &img, ReadingDirection dir);
    static DecodedMangaPage decodePageBytesOffThread(const QByteArray &bytes,
                                                     bool allowGrayscaleFastPath = true,
                                                     bool computeAutoCrop = true);
    static DecodedMangaPage decodePageFileOffThread(const QString &filePath,
                                                    bool allowGrayscaleFastPath = true,
                                                    bool computeAutoCrop = true);

    int pageCount() const { return m_pageCount; }
    int renderedSlotCount() const; // 1 in single-page modes, m_pageCount in ContinuousScroll
    bool hasPageLoaded(int pageIndex) const { return m_pageImages.contains(pageIndex); }

    double scrollX() const { return m_scrollX; }
    double scrollY() const { return m_scrollY; }
    double maxScrollX() const;
    double maxScrollY() const;
    void setScrollPos(double x, double y, bool emitSignal = true);
    void scrollByPixels(double dx, double dy);
    void scrollByTrackpadDelta(double dy);
    void applyScrollFling(double velPxPerSec);
    void scrollToPage(int pageIndex);
    void scrollToBottom();
    int pageIndexAtViewportCenter() const;

    // Unified smooth input controls (D-Pad, 2D Stick, Trackpad, Wheel, Auto-Scroll)
    void setScrollConfig(int speed1To10, int accel0To100);
    void setTrackpadAccel(int accel0To100);
    int trackpadAccel() const { return m_trackpadAccel; }
    void setDpadDirection(int dirY); // -1 = up, 0 = released, +1 = down
    void setStickAxes(double axisX, double axisY);
    void setAutoScrollEnabled(bool enabled);
    bool isAutoScrollEnabled() const { return m_autoScrollEnabled; }
    void setAutoScrollSpeed(int speed1To10);
    int autoScrollSpeed() const { return m_autoScrollSpeed; }
    void handleWheelEvent(QWheelEvent *event);
    void stopMotion();
    bool isMoving() const;

    // Frame-pacing & VRAM/upload telemetry for on-device A/B verification
    void resetPerfStats();
    MangaScrollPerfStats perfStats() const;

Q_SIGNALS:
    void scrolled(double scrollX, double scrollY);
    void overscrollEdge(int deltaDir); // +1 past bottom edge, -1 past top edge
    void singlePageTapRequested(int visualDelta); // -1 left third tap, +1 right third tap
    void canvasTapped();
    void autoScrollStateChanged(bool running);
    void panelStateChanged(int pageIndex, int panelIndex, int panelCount);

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
        quint64 vramBytes = 0;
    };

    struct PageGpuEntry {
        QVector<TextureSlice> slices;
        int imgW = 0;
        int imgH = 0;
        bool isMessage = false;
        bool isGrayscale = false;
        bool hasMipmaps = false;
        quint64 vramBytes = 0;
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
    static constexpr int kPboRingSize = 4;
    static constexpr double kPanelAnimDurationSec = 0.22;

    QColor m_bgColor = QColor(24, 28, 36); // Soft Dark low-ghost IPS LCD default
    MangaViewMode m_viewMode = MangaViewMode::ContinuousScroll;
    ReadingDirection m_direction = ReadingDirection::Rtl;
    int m_pageCount = 0;
    int m_singlePageIdx = 0;
    int m_zoomPercent = 100;

    // Visual enhancers (GPU zero-cost / Adreno 610 tuned)
    bool m_autoCropMargins = true;
    bool m_antiMoireFilter = true;
    bool m_pboUploadEnabled = true;
    MangaWarmthPreset m_warmthPreset = MangaWarmthPreset::Neutral6500K;
    bool m_crispInkBoost = false;
    bool m_smartSpreadSplit = true;
    bool m_grayscaleFastPath = true;
    int m_spreadHalf = 0; // 0 = first half in reading order, 1 = second half

    QHash<int, QImage> m_pageImages;
    QHash<int, QRectF> m_pageCropNorm; // Normalized [0..1] content rect per page
    QHash<int, QVector<QRectF>> m_pagePanels; // Cached detected panel boxes per page
    QHash<int, bool> m_pageIsGray;
    QHash<int, QString> m_pageMessages;
    QVector<PageLayoutSlot> m_slots;
    double m_totalWidth = 0.0;
    double m_totalHeight = 0.0;
    double m_scrollX = 0.0;
    double m_scrollY = 0.0;

    // Guided Panel Flow smooth animation state
    int m_currentPanelIdx = 0;
    bool m_pendingStartAtLastPanel = false;
    QRectF m_panelCurrUv{0.0, 0.0, 1.0, 1.0};
    QRectF m_panelStartUv{0.0, 0.0, 1.0, 1.0};
    QRectF m_panelTargetUv{0.0, 0.0, 1.0, 1.0};
    bool m_panelAnimating = false;
    double m_panelAnimSec = 0.0;

    // OpenGL ES 2.0/3.0 shader + PBO ring + per-page sliced texture cache
    bool m_glReady = false;
    bool m_supportsR8 = false;
    bool m_supportsGles3 = false;
    GLuint m_pboRing[kPboRingSize] = {0, 0, 0, 0};
    int m_pboCursor = 0;
    QOpenGLShaderProgram m_prog;
    int m_attrPos = -1;
    int m_attrUv = -1;
    int m_unifRect = -1;
    int m_unifUvRect = -1;
    int m_unifTex = -1;
    int m_unifIsGray = -1;
    int m_unifTint = -1;
    int m_unifContrast = -1;
    int m_unifAntiMoire = -1;
    int m_unifMoireStep = -1;
    QHash<int, PageGpuEntry> m_gpuPages;
    quint64 m_frameSeq = 0;

    // Unified 60 Hz vsync-locked smooth motion state
    int m_scrollSpeed = 5;       // 1..10
    int m_accelPct = 50;         // 0..100
    int m_trackpadAccel = 65;    // 0..100 (trackpad kinetic fling glide tuning)
    bool m_trackpadFlingActive = false;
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

    // Performance & A/B telemetry
    int m_perfFrames = 0;
    double m_perfTotalMs = 0.0;
    double m_perfMaxMs = 0.0;
    int m_perfDropped = 0;
    double m_perfTotalDrawMs = 0.0;
    double m_perfTotalUploadMs = 0.0;
    int m_perfUploadedPages = 0;
    int m_perfGrayscalePages = 0;
    int m_perfPboUploads = 0;
    int m_perfMipmapPages = 0;
    double m_perfCropGainSum = 0.0;
    int m_perfCropCount = 0;

    QRectF effectiveUvRectForPage(int pageIndex) const;
    bool isPageSpread(int pageIndex) const;
    void syncPanelTargetForCurrentPage(bool animate);
    void recomputeLayout(bool preserveFocusPage = false, int anchorPage = -1);
    void deleteGpuPage(int pageIndex);
    void clearAllGpuTextures();
    void evictDistantGpuPages(int centerPage);
    PageGpuEntry *ensurePageTexture(int pageIndex, bool *wasCreated = nullptr);
    QImage renderPlaceholderImage(int pageIndex, const QString &text, int physW, int physH) const;
    void uploadImageToEntry(const QImage &img, bool isGray, PageGpuEntry &entry, bool isMessage);
    bool hasActiveScrollDriver() const;
    void ensureAnimationRunning();
    void stepScrollPhysics();
    void onFrameSwapped();
};

} // namespace duomanga
