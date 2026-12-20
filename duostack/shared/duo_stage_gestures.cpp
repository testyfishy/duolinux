#include "duo_stage_gestures.h"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusReply>
#include <QEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace duoshared {

namespace {

QString findTopInternalBrightnessDisplayId() {
    QDBusInterface root(QStringLiteral("org.kde.Solid.PowerManagement"),
                        QStringLiteral("/org/kde/ScreenBrightness"),
                        QStringLiteral("org.freedesktop.DBus.Properties"),
                        QDBusConnection::sessionBus());
    if (!root.isValid())
        return {};

    QDBusReply<QVariant> idsReply = root.call(QStringLiteral("Get"),
                                              QStringLiteral("org.kde.ScreenBrightness"),
                                              QStringLiteral("DisplaysDBusNames"));
    if (!idsReply.isValid())
        return {};

    const QStringList ids = idsReply.value().toStringList();
    QString fallbackId;
    for (const QString &id : ids) {
        QDBusInterface disp(QStringLiteral("org.kde.Solid.PowerManagement"),
                            QStringLiteral("/org/kde/ScreenBrightness/%1").arg(id),
                            QStringLiteral("org.freedesktop.DBus.Properties"),
                            QDBusConnection::sessionBus());
        if (!disp.isValid())
            continue;

        QDBusReply<QVariant> internalRep = disp.call(QStringLiteral("Get"),
                                                     QStringLiteral("org.kde.ScreenBrightness.Display"),
                                                     QStringLiteral("IsInternal"));
        QDBusReply<QVariant> labelRep = disp.call(QStringLiteral("Get"),
                                                  QStringLiteral("org.kde.ScreenBrightness.Display"),
                                                  QStringLiteral("Label"));
        const bool isInternal = internalRep.isValid() && internalRep.value().toBool();
        const QString label = labelRep.isValid() ? labelRep.value().toString() : QString();
        const bool looksBottom = label.contains(QStringLiteral("Bottom"), Qt::CaseInsensitive) ||
                                 id.contains(QStringLiteral("serial"), Qt::CaseInsensitive);
        if (isInternal && !looksBottom)
            return id;
        if (fallbackId.isEmpty() && !looksBottom)
            fallbackId = id;
    }
    return fallbackId;
}

} // namespace

DuoGestureOverlayWidget::DuoGestureOverlayWidget(QWidget *parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setFixedSize(84, 248);

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    m_hideTimer->setInterval(950);
    connect(m_hideTimer, &QTimer::timeout, this, &QWidget::hide);
    hide();
}

void DuoGestureOverlayWidget::setAccentColor(const QColor &color) {
    if (color.isValid()) {
        m_accentColor = color;
        update();
    }
}

void DuoGestureOverlayWidget::showHud(const QString &icon, const QString &label, int percent, bool onRightSide) {
    m_icon = icon;
    m_label = label;
    m_percent = std::clamp(percent, 0, 125);

    if (QWidget *p = parentWidget()) {
        const int margin = 38;
        const int x = onRightSide ? (p->width() - width() - margin) : margin;
        const int y = std::max(24, (p->height() - height()) / 2);
        move(std::max(12, x), y);
    }

    show();
    raise();
    update();
    m_hideTimer->start();
}

void DuoGestureOverlayWidget::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF bgRect = QRectF(rect()).adjusted(1.0, 1.0, -1.0, -1.0);
    QPainterPath bgPath;
    bgPath.addRoundedRect(bgRect, 22.0, 22.0);
    p.fillPath(bgPath, QColor(8, 10, 16, 206));
    p.setPen(QPen(QColor(255, 255, 255, 42), 1.5));
    p.drawPath(bgPath);

    // Top icon
    QFont iconFont = font();
    iconFont.setPixelSize(24);
    p.setFont(iconFont);
    p.setPen(QColor(241, 245, 249));
    p.drawText(QRectF(0, 12, width(), 30), Qt::AlignCenter, m_icon);

    // Vertical filling track + unified 0..100% accent + 100..125% orange boost bar
    const qreal trackW = 10.0;
    const qreal trackX = (width() - trackW) / 2.0;
    const qreal trackTop = 52.0;
    const qreal trackH = 122.0;
    const QRectF trackRect(trackX, trackTop, trackW, trackH);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 34));
    p.drawRoundedRect(trackRect, 5.0, 5.0);

    const bool isVolHud = (m_label == QLatin1String("Volume") || m_label == QLatin1String("Boost") || m_label == QLatin1String("Muted"));
    if (isVolHud) {
        const qreal splitY = trackTop + trackH * (1.0 - 100.0 / 125.0);
        const qreal normalH = trackH * (std::clamp(static_cast<qreal>(m_percent), 0.0, 100.0) / 125.0);
        if (normalH > 0.5) {
            const QRectF blueRect(trackX, trackTop + (trackH - normalH), trackW, normalH);
            p.setBrush(m_accentColor);
            p.drawRoundedRect(blueRect, 5.0, 5.0);
        }
        if (m_percent > 100) {
            const qreal boostH = trackH * (std::clamp(static_cast<qreal>(m_percent - 100), 0.0, 25.0) / 125.0);
            const QRectF boostRect(trackX, splitY - boostH, trackW, boostH);
            p.setBrush(QColor(245, 158, 11));
            p.drawRoundedRect(boostRect, 5.0, 5.0);
        }
        // Subtle 100% threshold notch
        p.setBrush(QColor(255, 255, 255, 150));
        p.drawRect(QRectF(trackX - 2.0, splitY - 1.0, trackW + 4.0, 2.0));
    } else {
        const qreal fillRatio = std::clamp(static_cast<qreal>(m_percent) / 100.0, 0.0, 1.0);
        if (fillRatio > 0.0) {
            const qreal fillH = std::max(6.0, trackH * fillRatio);
            const QRectF fillRect(trackX, trackTop + (trackH - fillH), trackW, fillH);
            p.setBrush(m_accentColor);
            p.drawRoundedRect(fillRect, 5.0, 5.0);
        }
    }

    // Percentage readout
    QFont pctFont = font();
    pctFont.setPixelSize(18);
    pctFont.setBold(true);
    p.setFont(pctFont);
    p.setPen(m_percent > 100 ? QColor(245, 158, 11) : QColor(248, 250, 252));
    p.drawText(QRectF(0, 184, width(), 26), Qt::AlignCenter, QStringLiteral("%1%").arg(m_percent));

    // Subtle caption
    QFont lblFont = font();
    lblFont.setPixelSize(11);
    lblFont.setBold(true);
    p.setFont(lblFont);
    p.setPen(QColor(148, 163, 184));
    p.drawText(QRectF(4, 212, width() - 8, 22), Qt::AlignCenter, m_label);
}

DuoStageGestureFilter::DuoStageGestureFilter(QWidget *stageWindow,
                                             QWidget *gestureSurface,
                                             Mode mode,
                                             QObject *parent)
    : QObject(parent),
      m_stageWindow(stageWindow),
      m_surface(gestureSurface),
      m_mode(mode) {
    if (m_stageWindow)
        m_hud = new DuoGestureOverlayWidget(m_stageWindow);
    if (m_surface)
        m_surface->installEventFilter(this);
}

void DuoStageGestureFilter::setAccentColor(const QColor &color) {
    if (m_hud)
        m_hud->setAccentColor(color);
}

void DuoStageGestureFilter::showVolumeHud(int percent) {
    if (!m_hud)
        return;
    const int clamped = std::clamp(percent, 0, 125);
    const QString icon = (clamped == 0) ? QStringLiteral("🔇") : QStringLiteral("🔊");
    const QString label = (clamped == 0)
                              ? QStringLiteral("Muted")
                              : (clamped > 100 ? QStringLiteral("Boost") : QStringLiteral("Volume"));
    m_hud->showHud(icon, label, clamped, false);
}

void DuoStageGestureFilter::showBrightnessHud(int percent) {
    if (!m_hud)
        return;
    const int clamped = std::clamp(percent, 1, 100);
    m_hud->showHud(QStringLiteral("☀"), QStringLiteral("Top Screen"), clamped, true);
}

int DuoStageGestureFilter::readTopScreenBrightnessPercent() {
    const QString dispId = findTopInternalBrightnessDisplayId();
    if (dispId.isEmpty())
        return 60;

    QDBusInterface props(QStringLiteral("org.kde.Solid.PowerManagement"),
                         QStringLiteral("/org/kde/ScreenBrightness/%1").arg(dispId),
                         QStringLiteral("org.freedesktop.DBus.Properties"),
                         QDBusConnection::sessionBus());
    if (!props.isValid())
        return 60;

    QDBusReply<QVariant> curRep = props.call(QStringLiteral("Get"),
                                             QStringLiteral("org.kde.ScreenBrightness.Display"),
                                             QStringLiteral("Brightness"));
    QDBusReply<QVariant> maxRep = props.call(QStringLiteral("Get"),
                                             QStringLiteral("org.kde.ScreenBrightness.Display"),
                                             QStringLiteral("MaxBrightness"));
    if (!curRep.isValid() || !maxRep.isValid())
        return 60;

    const int cur = curRep.value().toInt();
    const int maxV = maxRep.value().toInt();
    if (maxV <= 0)
        return 60;
    return std::clamp(static_cast<int>(std::lround(100.0 * static_cast<double>(cur) / static_cast<double>(maxV))), 1, 100);
}

bool DuoStageGestureFilter::writeTopScreenBrightnessPercent(int percent) {
    const QString dispId = findTopInternalBrightnessDisplayId();
    if (dispId.isEmpty())
        return false;

    const QString path = QStringLiteral("/org/kde/ScreenBrightness/%1").arg(dispId);
    QDBusInterface props(QStringLiteral("org.kde.Solid.PowerManagement"),
                         path,
                         QStringLiteral("org.freedesktop.DBus.Properties"),
                         QDBusConnection::sessionBus());
    if (!props.isValid())
        return false;

    QDBusReply<QVariant> maxRep = props.call(QStringLiteral("Get"),
                                             QStringLiteral("org.kde.ScreenBrightness.Display"),
                                             QStringLiteral("MaxBrightness"));
    if (!maxRep.isValid())
        return false;
    const int maxV = maxRep.value().toInt();
    if (maxV <= 0)
        return false;

    // 1% maps down to true dark-room hardware minimum (~0.4% = 1/255 -> 40/10000); never 0 (blank).
    const int clamped = std::clamp(percent, 1, 100);
    const int hwMin = std::max(1, static_cast<int>(std::ceil(static_cast<double>(maxV) / 255.0)));
    const int target = (clamped <= 1)
                           ? hwMin
                           : std::clamp(static_cast<int>(std::lround(static_cast<double>(maxV) * clamped / 100.0)),
                                        hwMin,
                                        maxV);

    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.Solid.PowerManagement"),
        path,
        QStringLiteral("org.kde.ScreenBrightness.Display"),
        QStringLiteral("SetBrightness"));
    msg << target << static_cast<quint32>(1); // Suppress Plasma OSD; we render our own HUD.
    QDBusConnection::sessionBus().asyncCall(msg);
    return true;
}

bool DuoStageGestureFilter::eventFilter(QObject *watched, QEvent *event) {
    if (watched != m_surface || !m_surface)
        return QObject::eventFilter(watched, event);

    if (m_isEnabled && !m_isEnabled()) {
        m_pressed = false;
        m_dragging = false;
        m_side = Side::None;
        return QObject::eventFilter(watched, event);
    }

    switch (event->type()) {
    case QEvent::MouseButtonPress: {
        auto *me = static_cast<QMouseEvent *>(event);
        if (me->button() != Qt::LeftButton)
            break;

        const qreal x = me->position().x();
        const qreal w = std::max(1.0, static_cast<qreal>(m_surface->width()));
        const qreal edgeWidth = 78.0;

        Side side = Side::None;
        if (m_mode == Mode::FullSplit) {
            side = (x < w * 0.5) ? Side::LeftVolume : Side::RightBrightness;
        } else if (m_mode == Mode::EdgeStrips) {
            if (x <= edgeWidth)
                side = Side::LeftVolume;
            else if (x >= w - edgeWidth)
                side = Side::RightBrightness;
        } else if (m_mode == Mode::RightEdgeOnly) {
            if (x >= w - edgeWidth)
                side = Side::RightBrightness;
        }

        if (side == Side::None)
            break;

        m_pressed = true;
        m_dragging = false;
        m_side = side;
        m_startPos = me->position();
        m_lastApplied = -1;
        m_startValue = (m_side == Side::LeftVolume)
                           ? std::clamp(m_getVolume ? m_getVolume() : 100, 0, 125)
                           : readTopScreenBrightnessPercent();
        // Do NOT consume press yet so taps/clicks still work normally when not swiping.
        break;
    }
    case QEvent::MouseMove: {
        if (!m_pressed || m_side == Side::None)
            break;
        auto *me = static_cast<QMouseEvent *>(event);
        const qreal dx = me->position().x() - m_startPos.x();
        const qreal dy = m_startPos.y() - me->position().y(); // Up = positive

        if (!m_dragging) {
            if (std::abs(dy) < 14.0)
                break;
            if (std::abs(dx) > std::abs(dy) * 0.9) {
                // Horizontal gesture — yield back to surface.
                m_pressed = false;
                m_side = Side::None;
                break;
            }
            m_dragging = true;
        }

        const qreal span = std::max(180.0, static_cast<qreal>(m_surface->height()) * 0.58);
        const int deltaPct = static_cast<int>(std::lround((dy / span) * 100.0));

        if (m_side == Side::LeftVolume) {
            const int target = std::clamp(m_startValue + deltaPct, 0, 100);
            if (target != m_lastApplied) {
                m_lastApplied = target;
                Q_EMIT volumeRequested(target);
                showVolumeHud(target);
            }
        } else if (m_side == Side::RightBrightness) {
            const int target = std::clamp(m_startValue + deltaPct, 1, 100);
            if (target != m_lastApplied) {
                m_lastApplied = target;
                writeTopScreenBrightnessPercent(target);
                Q_EMIT brightnessChanged(target);
                showBrightnessHud(target);
            }
        }
        return true;
    }
    case QEvent::MouseButtonRelease: {
        if (m_pressed) {
            const bool wasDragging = m_dragging;
            m_pressed = false;
            m_dragging = false;
            m_side = Side::None;
            if (wasDragging)
                return true; // Consume release so swipe doesn't trigger a click/page-turn!
            if (m_mode == Mode::FullSplit)
                Q_EMIT surfaceTapped();
        }
        break;
    }
    default:
        break;
    }

    return QObject::eventFilter(watched, event);
}

} // namespace duoshared
