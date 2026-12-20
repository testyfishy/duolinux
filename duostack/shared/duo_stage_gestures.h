#pragma once

#include <QColor>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QWidget>

#include <functional>

class QEvent;
class QPaintEvent;
class QTimer;

namespace duoshared {

// Custom-painted translucent vertical glass pill HUD floating over Stage content
// (icon + vertical filling bar + bold % readout + subtle label) without pausing playback.
class DuoGestureOverlayWidget : public QWidget {
    Q_OBJECT
public:
    explicit DuoGestureOverlayWidget(QWidget *parent = nullptr);

    void setAccentColor(const QColor &color);
    void showHud(const QString &icon, const QString &label, int percent, bool onRightSide);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QColor m_accentColor = QColor(56, 189, 248);
    QString m_icon;
    QString m_label;
    int m_percent = 0;
    QTimer *m_hideTimer = nullptr;
};

// Reusable vertical swipe gesture filter for DSI-1 Stage windows/viewports:
// - Left zone swipe up/down: Volume 0% (Mute) .. 100%
// - Right zone swipe up/down: Top screen (DSI-1) brightness ONLY via PowerDevil ScreenBrightness D-Bus
class DuoStageGestureFilter : public QObject {
    Q_OBJECT
public:
    enum class Mode {
        FullSplit,      // Left half = Volume, Right half = DSI-1 Brightness (video players)
        EdgeStrips,     // Left 72px strip = Volume, Right 72px strip = DSI-1 Brightness (scrollable music/books)
        RightEdgeOnly,  // Right 72px strip = DSI-1 Brightness only (manga/ebook readers)
    };

    explicit DuoStageGestureFilter(QWidget *stageWindow,
                                   QWidget *gestureSurface,
                                   Mode mode = Mode::FullSplit,
                                   QObject *parent = nullptr);

    void setAccentColor(const QColor &color);
    void setMode(Mode mode) { m_mode = mode; }
    void setEnabledCallback(std::function<bool()> cb) { m_isEnabled = std::move(cb); }
    void setVolumeGetter(std::function<int()> cb) { m_getVolume = std::move(cb); }

    // Programmatic helper for tests/keybinds to preview HUD directly.
    void showVolumeHud(int percent);
    void showBrightnessHud(int percent);
    DuoGestureOverlayWidget *overlayWidget() const { return m_hud; }

    // Reads / writes ONLY the top internal DSI-1 panel brightness (5..100%).
    static int readTopScreenBrightnessPercent();
    static bool writeTopScreenBrightnessPercent(int percent);

Q_SIGNALS:
    void volumeRequested(int percent);
    void brightnessChanged(int percent);
    void surfaceTapped();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class Side { None, LeftVolume, RightBrightness };

    QPointer<QWidget> m_stageWindow;
    QPointer<QWidget> m_surface;
    Mode m_mode = Mode::FullSplit;
    DuoGestureOverlayWidget *m_hud = nullptr;
    std::function<bool()> m_isEnabled;
    std::function<int()> m_getVolume;

    bool m_pressed = false;
    bool m_dragging = false;
    Side m_side = Side::None;
    QPointF m_startPos;
    int m_startValue = 50;
    int m_lastApplied = -1;
};

} // namespace duoshared
