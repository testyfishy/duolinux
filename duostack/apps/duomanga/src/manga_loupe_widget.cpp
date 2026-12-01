#include "manga_loupe_widget.h"

#include <QFont>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace duomanga {

MangaLoupeWidget::MangaLoupeWidget(QWidget *parent)
    : QWidget(parent) {
    setMinimumHeight(180);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    setAttribute(Qt::WA_OpaquePaintEvent, false);
}

void MangaLoupeWidget::setPageData(int pageIndex,
                                   const QImage &pageImage,
                                   const QVector<QRectF> &panels,
                                   int activePanelIdx) {
    const bool pageChanged = (m_pageIndex != pageIndex ||
                              m_pageImage.cacheKey() != pageImage.cacheKey());
    m_pageIndex = pageIndex;
    m_pageImage = pageImage;
    m_panels = panels;
    m_activePanelIdx = std::clamp(activePanelIdx, 0, std::max(0, static_cast<int>(m_panels.size()) - 1));
    if (pageChanged) {
        m_minimapCache = QImage();
        m_minimapCacheSize = QSize();
        if (!m_panels.isEmpty() && m_activePanelIdx < m_panels.size())
            m_focusNorm = m_panels.at(m_activePanelIdx).center();
        else
            m_focusNorm = QPointF(0.5, 0.35);
    }
    update();
}

void MangaLoupeWidget::setActivePanelIndex(int panelIdx) {
    if (m_panels.isEmpty())
        return;
    m_activePanelIdx = std::clamp(panelIdx, 0, static_cast<int>(m_panels.size()) - 1);
    m_focusNorm = m_panels.at(m_activePanelIdx).center();
    update();
}

void MangaLoupeWidget::setFocusNormalized(const QPointF &normPt) {
    m_focusNorm = QPointF(std::clamp(normPt.x(), 0.0, 1.0),
                          std::clamp(normPt.y(), 0.0, 1.0));
    update();
}

void MangaLoupeWidget::setLoupeZoom(double zoomFactor) {
    m_loupeZoom = std::clamp(zoomFactor, 1.5, 4.0);
    update();
}

void MangaLoupeWidget::clearPage() {
    m_pageIndex = -1;
    m_pageImage = QImage();
    m_minimapCache = QImage();
    m_minimapCacheSize = QSize();
    m_panels.clear();
    m_activePanelIdx = 0;
    update();
}

QPointF MangaLoupeWidget::mapWidgetToNorm(const QPointF &pt) const {
    if (m_minimapRect.width() < 2.0 || m_minimapRect.height() < 2.0)
        return m_focusNorm;
    const double nx = (pt.x() - m_minimapRect.left()) / m_minimapRect.width();
    const double ny = (pt.y() - m_minimapRect.top()) / m_minimapRect.height();
    return QPointF(std::clamp(nx, 0.0, 1.0), std::clamp(ny, 0.0, 1.0));
}

int MangaLoupeWidget::panelAtNorm(const QPointF &normPt) const {
    for (int i = 0; i < m_panels.size(); ++i) {
        if (m_panels.at(i).contains(normPt))
            return i;
    }
    return -1;
}

void MangaLoupeWidget::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF full = rect().adjusted(4, 4, -4, -4);
    p.fillRect(rect(), QColor(10, 12, 18));

    if (m_pageImage.isNull() || m_pageImage.width() <= 0 || m_pageImage.height() <= 0) {
        p.setPen(QColor(148, 163, 184));
        p.drawText(full, Qt::AlignCenter,
                   QStringLiteral("Page loading…\nDrag minimap to inspect speech bubbles at 2.5× zoom"));
        m_minimapRect = QRectF();
        m_loupeRect = QRectF();
        return;
    }

    const double gap = 10.0;
    const double leftW = std::max(140.0, full.width() * 0.36);
    const QRectF leftBox(full.left(), full.top(), leftW, full.height());
    m_loupeRect = QRectF(leftBox.right() + gap, full.top(),
                         std::max(120.0, full.right() - (leftBox.right() + gap)),
                         full.height());

    // Aspect-fit minimap inside leftBox
    const double imgAspect = static_cast<double>(m_pageImage.width()) / static_cast<double>(m_pageImage.height());
    double mmW = leftBox.width() - 8.0;
    double mmH = mmW / std::max(0.1, imgAspect);
    if (mmH > leftBox.height() - 8.0) {
        mmH = leftBox.height() - 8.0;
        mmW = mmH * imgAspect;
    }
    m_minimapRect = QRectF(leftBox.center().x() - mmW * 0.5,
                           leftBox.center().y() - mmH * 0.5,
                           mmW, mmH);

    // Draw subtle card frames
    p.setPen(QPen(QColor(46, 52, 72), 1.0));
    p.setBrush(QColor(16, 19, 28));
    p.drawRoundedRect(leftBox, 8, 8);
    p.drawRoundedRect(m_loupeRect, 8, 8);

    // Cache scaled minimap image for silky 60fps drag responsiveness
    const QSize targetCacheSz(std::max(16, static_cast<int>(std::lround(mmW))),
                              std::max(16, static_cast<int>(std::lround(mmH))));
    if (m_minimapCache.isNull() || m_minimapCacheSize != targetCacheSz) {
        m_minimapCache = m_pageImage.scaled(targetCacheSz, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        m_minimapCacheSize = targetCacheSz;
    }
    p.drawImage(m_minimapRect, m_minimapCache);

    // Draw detected panel bounding boxes on minimap
    QFont badgeFont = p.font();
    badgeFont.setPixelSize(11);
    badgeFont.setBold(true);
    p.setFont(badgeFont);
    for (int i = 0; i < m_panels.size(); ++i) {
        const QRectF &pr = m_panels.at(i);
        const QRectF r(m_minimapRect.left() + pr.left() * m_minimapRect.width(),
                       m_minimapRect.top() + pr.top() * m_minimapRect.height(),
                       pr.width() * m_minimapRect.width(),
                       pr.height() * m_minimapRect.height());
        const bool active = (i == m_activePanelIdx);
        p.setPen(QPen(active ? QColor(192, 132, 252) : QColor(168, 85, 247, 150), active ? 2.0 : 1.0));
        p.setBrush(active ? QColor(168, 85, 247, 36) : Qt::NoBrush);
        p.drawRect(r);
        const QRectF pill(r.left() + 2, r.top() + 2, 16, 14);
        p.fillRect(pill, active ? QColor(168, 85, 247, 220) : QColor(15, 23, 42, 190));
        p.setPen(Qt::white);
        p.drawText(pill, Qt::AlignCenter, QString::number(i + 1));
    }

    // Compute source crop rectangle for the 2.5x loupe in image pixel coordinates
    const double srcW = static_cast<double>(m_pageImage.width());
    const double srcH = static_cast<double>(m_pageImage.height());
    const double loupeAspect = m_loupeRect.width() / std::max(1.0, m_loupeRect.height());
    double cropW = srcW / m_loupeZoom;
    double cropH = cropW / std::max(0.2, loupeAspect);
    if (cropH > srcH) {
        cropH = srcH;
        cropW = std::min(srcW, cropH * loupeAspect);
    }
    const double cx = std::clamp(m_focusNorm.x() * srcW, cropW * 0.5, std::max(cropW * 0.5, srcW - cropW * 0.5));
    const double cy = std::clamp(m_focusNorm.y() * srcH, cropH * 0.5, std::max(cropH * 0.5, srcH - cropH * 0.5));
    const QRectF srcCrop(std::max(0.0, cx - cropW * 0.5),
                         std::max(0.0, cy - cropH * 0.5),
                         std::min(srcW, cropW),
                         std::min(srcH, cropH));

    // Draw live loupe reticle box on minimap
    const QRectF reticle(m_minimapRect.left() + (srcCrop.left() / srcW) * m_minimapRect.width(),
                         m_minimapRect.top() + (srcCrop.top() / srcH) * m_minimapRect.height(),
                         (srcCrop.width() / srcW) * m_minimapRect.width(),
                         (srcCrop.height() / srcH) * m_minimapRect.height());
    p.setPen(QPen(QColor(56, 189, 248), 2.0));
    p.setBrush(QColor(56, 189, 248, 34));
    p.drawRect(reticle);

    // Draw zoomed 2.5x speech-bubble loupe inside m_loupeRect (clipped to rounded rect)
    p.save();
    QPainterPath clip;
    clip.addRoundedRect(m_loupeRect.adjusted(2, 2, -2, -2), 6, 6);
    p.setClipPath(clip);
    p.drawImage(m_loupeRect.adjusted(2, 2, -2, -2), m_pageImage, srcCrop);

    // Subtle center crosshair
    const QPointF lc = m_loupeRect.center();
    p.setPen(QPen(QColor(192, 132, 252, 150), 1.0));
    p.drawLine(QPointF(lc.x() - 10, lc.y()), QPointF(lc.x() + 10, lc.y()));
    p.drawLine(QPointF(lc.x(), lc.y() - 10), QPointF(lc.x(), lc.y() + 10));

    // Compact badge pill
    const QString badgeText = QStringLiteral("%1× Loupe · %2 panels · Drag minimap · Tap to focus")
                                  .arg(m_loupeZoom, 0, 'f', 1)
                                  .arg(std::max(1, static_cast<int>(m_panels.size())));
    const QRectF badgeRect(m_loupeRect.left() + 8, m_loupeRect.top() + 8,
                           std::min(m_loupeRect.width() - 16, 320.0), 22.0);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(10, 12, 20, 210));
    p.drawRoundedRect(badgeRect, 6, 6);
    p.setPen(QColor(226, 232, 240));
    p.drawText(badgeRect.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, badgeText);
    p.restore();
}

void MangaLoupeWidget::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        m_pressPos = event->position();
        m_moved = false;
        if (m_minimapRect.contains(m_pressPos)) {
            m_dragging = true;
            m_focusNorm = mapWidgetToNorm(m_pressPos);
            update();
            event->accept();
            return;
        }
        if (m_loupeRect.contains(m_pressPos)) {
            m_loupeZoom = (m_loupeZoom < 3.0) ? 3.5 : 2.5;
            update();
            event->accept();
            return;
        }
    }
    QWidget::mousePressEvent(event);
}

void MangaLoupeWidget::mouseMoveEvent(QMouseEvent *event) {
    if (m_dragging) {
        if ((event->position() - m_pressPos).manhattanLength() > 10.0)
            m_moved = true;
        m_focusNorm = mapWidgetToNorm(event->position());
        update();
        event->accept();
        return;
    }
    QWidget::mouseMoveEvent(event);
}

void MangaLoupeWidget::mouseReleaseEvent(QMouseEvent *event) {
    if (m_dragging && event->button() == Qt::LeftButton) {
        m_dragging = false;
        m_focusNorm = mapWidgetToNorm(event->position());
        const int pIdx = panelAtNorm(m_focusNorm);
        if (!m_moved) {
            if (pIdx >= 0)
                m_activePanelIdx = pIdx;
            Q_EMIT focusAreaRequested(m_focusNorm, pIdx);
        }
        update();
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

} // namespace duomanga
