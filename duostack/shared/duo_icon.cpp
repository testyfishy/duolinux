#include "duo_icon.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace duoshared {

QPixmap renderDualScreenAppIconPixmap(int size,
                                      const QColor &topGradStart,
                                      const QColor &topGradEnd,
                                      const QString &glyphKind) {
    const int s = std::max(16, size);
    QPixmap pm(s, s);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(static_cast<qreal>(s) / 128.0, static_cast<qreal>(s) / 128.0);

    // Rounded dark obsidian squircle
    QLinearGradient bgGrad(4, 4, 124, 124);
    bgGrad.setColorAt(0.0, QColor(10, 14, 23));
    bgGrad.setColorAt(1.0, QColor(17, 24, 39));
    p.setBrush(bgGrad);
    p.setPen(QPen(QColor(38, 52, 74), 2.5));
    p.drawRoundedRect(QRectF(4, 4, 120, 120), 28, 28);

    // Top 16:9 screen
    QLinearGradient stageGrad(18, 20, 110, 70);
    stageGrad.setColorAt(0.0, topGradStart);
    stageGrad.setColorAt(1.0, topGradEnd);
    p.setBrush(stageGrad);
    p.setPen(QPen(QColor(255, 255, 255, 58), 1.5));
    p.drawRoundedRect(QRectF(18, 20, 92, 50), 9, 9);

    // Center glyph on top screen
    p.setPen(QPen(QColor(255, 255, 255, 240), 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    if (glyphKind == QLatin1String("audiobooks")) {
        // Headphones arc + book spine vertical divider
        p.drawArc(QRectF(47, 30, 34, 30), 0, 180 * 16);
        p.setBrush(QColor(255, 255, 255, 240));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(43, 43, 7, 15), 3.5, 3.5);
        p.drawRoundedRect(QRectF(78, 43, 7, 15), 3.5, 3.5);
        p.drawRoundedRect(QRectF(56, 47, 3.5, 11), 1.5, 1.5);
        p.drawRoundedRect(QRectF(62.25, 42, 3.5, 16), 1.5, 1.5);
        p.drawRoundedRect(QRectF(68.5, 47, 3.5, 11), 1.5, 1.5);
    } else if (glyphKind == QLatin1String("manga")) {
        // Two comic panels
        p.setBrush(QColor(255, 255, 255, 235));
        p.setPen(Qt::NoPen);
        p.drawRoundedRect(QRectF(44, 31, 18, 28), 3.5, 3.5);
        p.drawRoundedRect(QRectF(66, 31, 18, 13), 3.0, 3.0);
        p.drawRoundedRect(QRectF(66, 46, 18, 13), 3.0, 3.0);
    } else if (glyphKind == QLatin1String("ebook")) {
        // Open book pages
        QPainterPath leftPage;
        leftPage.moveTo(64, 34);
        leftPage.quadTo(54, 31, 44, 34);
        leftPage.lineTo(44, 56);
        leftPage.quadTo(54, 53, 64, 56);
        leftPage.closeSubpath();
        QPainterPath rightPage;
        rightPage.moveTo(64, 34);
        rightPage.quadTo(74, 31, 84, 34);
        rightPage.lineTo(84, 56);
        rightPage.quadTo(74, 53, 64, 56);
        rightPage.closeSubpath();
        p.setBrush(QColor(255, 255, 255, 235));
        p.setPen(QPen(QColor(15, 23, 42, 90), 1.2));
        p.drawPath(leftPage);
        p.drawPath(rightPage);
    } else if (glyphKind == QLatin1String("music")) {
        p.setBrush(QColor(255, 255, 255, 240));
        p.setPen(Qt::NoPen);
        p.drawEllipse(QPointF(53, 53), 5.5, 4.5);
        p.drawEllipse(QPointF(71, 50), 5.5, 4.5);
        p.drawRect(QRectF(56, 33, 3.0, 20));
        p.drawRect(QRectF(74, 30, 3.0, 20));
        p.drawRect(QRectF(56, 31, 21, 5));
    } else if (glyphKind == QLatin1String("remote")) {
        // Remote desktop monitor + >_ prompt
        p.setPen(QPen(QColor(255, 255, 255, 235), 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(QColor(10, 20, 30, 115));
        p.drawRoundedRect(QRectF(42, 30, 44, 30), 4.5, 4.5);
        QPainterPath chevron;
        chevron.moveTo(50, 39);
        chevron.lineTo(57, 45);
        chevron.lineTo(50, 51);
        p.setBrush(Qt::NoBrush);
        p.drawPath(chevron);
        p.drawLine(QPointF(62, 51), QPointF(75, 51));
    } else if (glyphKind == QLatin1String("gamepad")) {
        // Handheld controller D-pad + ABXY buttons
        p.setBrush(QColor(255, 255, 255, 240));
        p.setPen(Qt::NoPen);
        // D-pad cross on left
        p.drawRoundedRect(QRectF(42, 42, 18, 6), 2.0, 2.0);
        p.drawRoundedRect(QRectF(48, 36, 6, 18), 2.0, 2.0);
        // 4 face buttons on right
        p.drawEllipse(QPointF(76, 39), 3.3, 3.3);
        p.drawEllipse(QPointF(76, 51), 3.3, 3.3);
        p.drawEllipse(QPointF(70, 45), 3.3, 3.3);
        p.drawEllipse(QPointF(82, 45), 3.3, 3.3);
    } else {
        QPainterPath tri;
        tri.moveTo(56, 34);
        tri.lineTo(75, 45);
        tri.lineTo(56, 56);
        tri.closeSubpath();
        p.setBrush(QColor(255, 255, 255, 240));
        p.setPen(Qt::NoPen);
        p.drawPath(tri);
    }

    // Hinge glow using accent
    QLinearGradient hingeGrad(46, 0, 82, 0);
    hingeGrad.setColorAt(0.0, QColor(30, 41, 59, 215));
    hingeGrad.setColorAt(0.5, topGradStart);
    hingeGrad.setColorAt(1.0, QColor(30, 41, 59, 215));
    p.setBrush(hingeGrad);
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(QRectF(46, 73, 36, 3), 1.5, 1.5);

    // Lower 4:3 Deck screen
    QColor borderCol = topGradStart;
    borderCol.setAlpha(135);
    p.setBrush(QColor(11, 17, 30));
    p.setPen(QPen(borderCol, 2.0));
    p.drawRoundedRect(QRectF(30, 79, 68, 31), 7, 7);

    // Mini scrubber + transport pills
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(30, 41, 59));
    p.drawRoundedRect(QRectF(38, 87, 52, 4.5), 2.25, 2.25);
    p.setBrush(topGradStart);
    p.drawRoundedRect(QRectF(38, 87, 30, 4.5), 2.25, 2.25);
    p.setBrush(QColor(248, 250, 252));
    p.setPen(QPen(topGradStart, 1.2));
    p.drawEllipse(QPointF(68, 89.25), 4.0, 4.0);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(51, 65, 85));
    p.drawRoundedRect(QRectF(40, 97.5, 12, 5.5), 2.75, 2.75);
    p.setBrush(topGradStart);
    p.drawRoundedRect(QRectF(55, 97.0, 18, 6.5), 3.25, 3.25);
    p.setBrush(QColor(51, 65, 85));
    p.drawRoundedRect(QRectF(76, 97.5, 12, 5.5), 2.75, 2.75);

    return pm;
}

QPixmap renderDualScreenAppIconPixmap(int size, AppId id) {
    const AppBrand b = appBrand(id);
    return renderDualScreenAppIconPixmap(size, b.iconGradStart, b.iconGradEnd, b.glyphKind);
}

QIcon createDualScreenAppIcon(const QColor &topGradStart,
                                const QColor &topGradEnd,
                                const QString &glyphKind) {
    QIcon icon;
    for (const int sz : {32, 64, 128, 256})
        icon.addPixmap(renderDualScreenAppIconPixmap(sz, topGradStart, topGradEnd, glyphKind));
    return icon;
}

QIcon createDualScreenAppIcon(AppId id) {
    const AppBrand b = appBrand(id);
    return createDualScreenAppIcon(b.iconGradStart, b.iconGradEnd, b.glyphKind);
}

} // namespace duoshared
