#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>
#include <QPair>
#include <QPointF>
#include <QSet>
#include <QTextDocument>
#include <QThread>
#include <QVector>
#include <QWaitCondition>

#include <atomic>
#include <memory>

class QMouseEvent;
class QResizeEvent;
class QTimer;
class QWheelEvent;

namespace duoread {

struct ScrollPerfStats {
    int frameCount = 0;
    double avgFrameMs = 0.0;
    double maxFrameMs = 0.0;
    int droppedFrames = 0; // frames with dt > 24 ms while actively scrolling
    double avgGpuDrawMs = 0.0;
    int preRasterHits = 0;
    int syncRasterFallbacks = 0;
    double maxTileMs = 0.0;
};

// GPU-accelerated, Wayland-vsync-locked (60.00 Hz) tiled text canvas for DuoRead.
// Rasterizes QTextDocument strips into cached GL_TEXTURE_2D tiles and blits them at
// sub-pixel floating-point vertical offsets on the Adreno 610 GPU (<1 ms/frame) so
// D-Pad, Right Stick, Touch Fling, and Teleprompter Auto-Scroll stay locked at 60 fps
// with zero CPU text re-rasterization stutter and 0.00% idle CPU/GPU when stationary.
class SmoothReaderCanvas : public QOpenGLWidget, protected QOpenGLFunctions {
    Q_OBJECT
public:
    explicit SmoothReaderCanvas(QWidget *parent = nullptr);
    ~SmoothReaderCanvas() override;

    QTextDocument *document() const { return m_doc; }
    void setBackgroundColor(const QColor &color);
    void setDefaultFont(const QFont &font);
    QFont defaultFont() const { return m_doc ? m_doc->defaultFont() : QFont(); }
    void setDefaultStyleSheet(const QString &css);
    void setHtml(const QString &html);
    QString toPlainText() const;
    QString toHtml() const;
    QString snapshotHtml() const { return m_htmlSnapshot; }
    void notifyDocumentChanged(const QString &snapshotHtml = {});
    void notifyDocumentAppended(double previousDocHeight, const QString &snapshotHtml = {});

    double scrollY() const { return m_scrollY; }
    double maxScrollY() const;
    void setScrollY(double y);
    void scrollByPixels(double deltaPx);
    void applyScrollFling(double velPxPerSec);

    // Line-exact Page-by-Page Mode (zero 60 Hz scrolling blur, zero cut lines!)
    void setPaginatedMode(bool enabled);
    bool isPaginatedMode() const { return m_paginatedMode; }
    int currentPageIndex() const { return m_currentPage; }
    int pageCount() const { return std::max(1, static_cast<int>(m_pages.size())); }
    double pageRatio() const;
    bool goToPage(int pageIndex);
    bool stepPage(int delta);
    void syncPageToRatio(double ratio);

    // Unified smooth input controls (D-Pad, Analog Stick, Wheel, Auto-Scroll)
    void setScrollConfig(int speed1To10, int accel0To100);
    void setDpadDirection(int dirY); // -1 = up, 0 = released, +1 = down
    void setStickAxisY(double axisY);
    void setAutoScrollEnabled(bool enabled);
    bool isAutoScrollEnabled() const { return m_autoScrollEnabled; }
    void setAutoScrollSpeed(int speed1To10);
    int autoScrollSpeed() const { return m_autoScrollSpeed; }
    void handleWheelEvent(QWheelEvent *event);
    void stopMotion();
    bool isMoving() const;

    // Frame-pacing telemetry & off-thread background tile pre-rasterizer controls
    void resetPerfStats();
    ScrollPerfStats perfStats() const;
    void setOffThreadPreRasterEnabled(bool enabled);
    bool isOffThreadPreRasterEnabled() const { return m_offThreadPreRaster; }
    int preRasterHitCount() const { return m_preRasterHits; }
    int syncRasterFallbackCount() const { return m_syncRasterFallbacks; }
    bool hasReadyTileImage(int tileIndex) const;
    void triggerPreRasterNow();
    void waitForPendingPreRaster(int timeoutMs = 2500);

Q_SIGNALS:
    void scrolled(double scrollY);
    void autoScrollStateChanged(bool running);
    void pageChanged(int pageIndex, int totalPages);
    void pageTurnRequested(int delta);

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    struct TileTex {
        GLuint texId = 0;
        int tileIndex = 0;
        int logicalH = 0;
        quint64 lastUsedFrame = 0;
    };

    static constexpr int kTileLogicalH = 500; // 500 * 1.6 = 800.000 exact physical px (zero tile seam!)
    static constexpr int kMaxCachedTiles = 12;

    QTextDocument *m_doc = nullptr;
    QColor m_bgColor = QColor(24, 28, 36); // Low-ghost charcoal default tuned for fast IPS LCD GtG response
    double m_docHeight = 0.0;
    double m_scrollY = 0.0;
    int m_lastLayoutWidth = 0;
    int m_lastLayoutHeight = 0;

    // Line-exact pagination state
    bool m_paginatedMode = false;
    QVector<QPair<double, double>> m_pages; // {topY, bottomY} in logical document coords
    int m_currentPage = 0;
    QPointF m_touchStartPos;

    // OpenGL ES 2.0/3.0 shader + tile cache
    bool m_glReady = false;
    QOpenGLShaderProgram m_prog;
    int m_attrPos = -1;
    int m_attrUv = -1;
    int m_unifRect = -1;
    int m_unifTex = -1;
    QHash<int, TileTex> m_tiles;
    quint64 m_frameSeq = 0;

    // Unified vsync-locked smooth motion state
    int m_scrollSpeed = 5;       // 1..10
    int m_accelPct = 50;         // 0..100
    int m_dpadDir = 0;           // -1, 0, +1
    double m_stickAxisY = 0.0;   // -1.0..+1.0
    bool m_autoScrollEnabled = false;
    int m_autoScrollSpeed = 3;   // 1..10
    double m_dpadHoldSec = 0.0;
    double m_autoRampSec = 0.0;
    double m_velocity = 0.0;     // logical px / sec
    QElapsedTimer m_frameClock;
    bool m_animating = false;
    QTimer *m_fallbackTick = nullptr;
    QTimer *m_prewarmTimer = nullptr;
    double m_autoPhysAccum = 0.0;

    // Touch drag + inertial fling state
    bool m_touchDown = false;
    bool m_touchDragged = false;
    QPointF m_lastTouchPos;
    QElapsedTimer m_touchMoveClock;
    double m_touchReleaseVel = 0.0;

    // Performance telemetry
    int m_perfFrames = 0;
    double m_perfTotalMs = 0.0;
    double m_perfMaxMs = 0.0;
    int m_perfDropped = 0;
    double m_perfTotalDrawMs = 0.0;
    double m_perfMaxTileMs = 0.0;
    int m_preRasterHits = 0;
    int m_syncRasterFallbacks = 0;

    // Off-thread snapshot-safe background tile pre-rasterizer (zero main-thread drawContents stutter!)
    struct DocSnapshot {
        quint64 generation = 0;
        QString html;
        QString defaultCss;
        QFont defaultFont;
        QColor bgColor;
        int logicalW = 320;
        qreal dpr = 1.0;
        double docHeight = 0.0;
    };
    class TileRasterWorker;

    bool m_offThreadPreRaster = true;
    QString m_defaultCss;
    QString m_htmlSnapshot;
    bool m_htmlSnapshotDirty = true;
    std::atomic<quint64> m_docGeneration{1};
    std::shared_ptr<const DocSnapshot> m_activeSnapshot;
    QThread *m_rasterThread = nullptr;
    TileRasterWorker *m_rasterWorker = nullptr;
    mutable QMutex m_readyMutex;
    QWaitCondition m_rasterIdleCond;
    int m_inFlightTasks = 0;
    QHash<int, QImage> m_readyTileImages;
    QSet<int> m_pendingTiles;

    void ensureRasterThread();
    void invalidateTiles();
    void invalidateTilesFrom(int minTileIndex);
    void bumpDocGeneration(bool htmlDirty);
    std::shared_ptr<const DocSnapshot> ensureDocSnapshot();
    void scheduleOffThreadPreRaster(int firstVisTile, int lastVisTile);
    void enqueueTilePreRaster(int tileIndex, const std::shared_ptr<const DocSnapshot> &snap);
    TileTex *uploadTileImageToGpu(int tileIndex, const QImage &img);
    void updateDocumentMetrics();
    void recomputePages();
    void ensureAnimationRunning();
    bool hasActiveScrollDriver() const;
    void stepScrollPhysics();
    TileTex *ensureTileTexture(int tileIndex, bool *wasCreated = nullptr);
    void evictOldTiles();
    void onFrameSwapped();
};

} // namespace duoread
