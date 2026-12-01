#pragma once

#include <QImage>
#include <QPointF>
#include <QRectF>
#include <QVector>
#include <QWidget>

class QMouseEvent;
class QPaintEvent;

namespace duomanga {

// Live DP-1 Page Minimap + Real-Time 2.5x Speech-Bubble Loupe widget.
// Left side: full-page minimap with detected panel outlines & active panel highlight.
// Right side: real-time 2.5x zoomed speech-bubble loupe driven by dragging on DP-1.
// Tapping any area or panel on the minimap focuses DSI-1 immediately.
class MangaLoupeWidget : public QWidget {
    Q_OBJECT
public:
    explicit MangaLoupeWidget(QWidget *parent = nullptr);

    void setPageData(int pageIndex,
                     const QImage &pageImage,
                     const QVector<QRectF> &panels,
                     int activePanelIdx);
    void setActivePanelIndex(int panelIdx);
    void setFocusNormalized(const QPointF &normPt);
    void setLoupeZoom(double zoomFactor);
    void clearPage();

    QPointF focusNormalized() const { return m_focusNorm; }
    double loupeZoom() const { return m_loupeZoom; }
    int panelCount() const { return m_panels.size(); }
    bool hasPage() const { return !m_pageImage.isNull(); }

Q_SIGNALS:
    void focusAreaRequested(const QPointF &normPt, int panelIdx);

protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    int m_pageIndex = -1;
    QImage m_pageImage;
    QImage m_minimapCache;
    QSize m_minimapCacheSize;
    QVector<QRectF> m_panels;
    int m_activePanelIdx = 0;
    QPointF m_focusNorm{0.5, 0.35};
    double m_loupeZoom = 2.5;

    QRectF m_minimapRect;
    QRectF m_loupeRect;
    bool m_dragging = false;
    bool m_moved = false;
    QPointF m_pressPos;

    QPointF mapWidgetToNorm(const QPointF &pt) const;
    int panelAtNorm(const QPointF &normPt) const;
};

} // namespace duomanga
