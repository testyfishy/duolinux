#pragma once

#include <QColor>
#include <QFrame>
#include <QIcon>
#include <QProxyStyle>
#include <QSlider>
#include <QString>
#include <QWidget>

#include <functional>

class QAbstractItemView;
class QApplication;
class QComboBox;
class QElapsedTimer;
class QLabel;
class QListWidget;
class QMouseEvent;
class QKeyEvent;
class QEvent;
class QPaintEvent;
class QProgressBar;
class QPropertyAnimation;
class QPushButton;
class QScrollArea;
class QShowEvent;
class QHideEvent;
class QTimer;

namespace duoshared {

enum class ThemeMode {
    Midnight,
    SoftDark,
    Amoled = Midnight, // Legacy backwards-compatible alias (pure #000000 AMOLED removed for IPS panels)
};

enum class AppId {
    DuoFin,
    DuoBooks,
    DuoManga,
    DuoRead,
    DuoTube,
    DuoSpot,
    DuoGuac,
    DuoSetup,
    DuoRetroid,
    DuoSteam,
};

struct AppBrand {
    AppId id = AppId::DuoFin;
    QString appKey;
    QString displayName;
    QString accentHex;
    QString primaryBgHex;
    QString primaryHoverHex;
    QColor iconGradStart;
    QColor iconGradEnd;
    QString glyphKind;
};

AppBrand appBrand(AppId id);

ThemeMode parseThemeMode(const QString &value);
ThemeMode toggleThemeMode(ThemeMode mode);
QString themeModeKey(ThemeMode mode);
QString themeModeDisplayName(ThemeMode mode);

QString duoAppStyleSheet(ThemeMode mode,
                         const QString &accentHex = QStringLiteral("#38BDF8"),
                         const QString &primaryBgHex = QStringLiteral("#075985"),
                         const QString &primaryHoverHex = QStringLiteral("#0369A1"));
QString duoAppStyleSheet(ThemeMode mode, AppId id);

class DuoCheckBoxStyle : public QProxyStyle {
public:
    explicit DuoCheckBoxStyle(const QColor &accent = QColor(56, 189, 248), QStyle *baseStyle = nullptr);
    explicit DuoCheckBoxStyle(AppId id, QStyle *baseStyle = nullptr);

    void setAccentColor(const QColor &accent);
    QColor accentColor() const { return m_accent; }

    void drawPrimitive(PrimitiveElement element,
                       const QStyleOption *option,
                       QPainter *painter,
                       const QWidget *widget = nullptr) const override;
    int pixelMetric(PixelMetric metric,
                    const QStyleOption *option = nullptr,
                    const QWidget *widget = nullptr) const override;

private:
    QColor m_accent;
};

DuoCheckBoxStyle *installDuoCheckBoxStyle(QApplication *app,
                                          const QColor &accent = QColor(56, 189, 248));
DuoCheckBoxStyle *installDuoCheckBoxStyle(QApplication *app, AppId id);

class TouchSlider : public QSlider {
    Q_OBJECT
public:
    explicit TouchSlider(Qt::Orientation orientation, QWidget *parent = nullptr);

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;

private:
    int valueFromPos(const QPointF &pos) const;
};

class CinemaDimOverlay : public QWidget {
    Q_OBJECT
public:
    explicit CinemaDimOverlay(QWidget *parent = nullptr);
    ~CinemaDimOverlay() override;

    void setAccentColor(const QString &accentHex);
    void setHoldToUnlock(bool enabled);
    bool holdToUnlock() const { return m_holdToUnlock; }
    void setDimBottomBacklight(bool enabled);
    bool dimBottomBacklight() const { return m_dimBottomBacklight; }
    void setMediaDetails(const QString &primary,
                         const QString &secondary = {},
                         const QString &tertiary = {},
                         bool showDetails = true);
    void updateStatus(double posSec, double durSec, const QString &subText = {});
    void updateCustomProgress(double fraction,
                              const QString &progressText,
                              const QString &subText = {});
    void restoreBacklightIfDimmed();

Q_SIGNALS:
    void wakeRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    void updateHintText();
    void cancelHold();

    QLabel *m_clockLabel = nullptr;
    QLabel *m_detailPrimaryLabel = nullptr;
    QLabel *m_detailSecondaryLabel = nullptr;
    QLabel *m_detailTertiaryLabel = nullptr;
    QLabel *m_progressText = nullptr;
    QLabel *m_subTextLabel = nullptr;
    QLabel *m_hintLabel = nullptr;
    QProgressBar *m_progressBar = nullptr;
    QProgressBar *m_unlockBar = nullptr;
    QTimer *m_clockTimer = nullptr;
    QTimer *m_holdTimer = nullptr;
    qint64 m_holdStartMs = 0;
    bool m_holding = false;
    bool m_holdToUnlock = true;
    bool m_dimBottomBacklight = true;
    bool m_backlightDimmed = false;
    int m_savedBottomBacklight = -1;
};

class DuoAlphabetOverlay : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal overlayOpacity READ overlayOpacity WRITE setOverlayOpacity)
public:
    explicit DuoAlphabetOverlay(QWidget *parent = nullptr, const QColor &accentColor = QColor(56, 189, 248));
    void setAccentColor(const QColor &accentColor);
    void showLetter(const QString &letter,
                    const QString &posText,
                    double scrollRatio,
                    bool hapticOnChange = true,
                    bool keepVisible = false);
    void scheduleHide();
    void hideImmediate();
    qreal overlayOpacity() const { return m_opacity; }
    void setOverlayOpacity(qreal opacity);
    QString currentLetter() const { return m_letter; }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QColor m_accent;
    QString m_letter;
    QString m_posText;
    qreal m_opacity = 0.0;
    QTimer *m_hideTimer = nullptr;
    QPropertyAnimation *m_fadeAnim = nullptr;
};

class DuoScrubOverlay : public QWidget {
    Q_OBJECT
public:
    explicit DuoScrubOverlay(QWidget *parent = nullptr, const QColor &accentColor = QColor(56, 189, 248));
    void setAccentColor(const QColor &accentColor);
    void showTime(double targetSec, double curSec, double durSec);
    void showLabel(const QString &mainText, const QString &subText, double ratio01);
    void hideOverlay();
    void reposition();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QColor m_accent;
    QString m_mainText;
    QString m_deltaText;
    QString m_subText;
    bool m_deltaPositive = true;
    double m_ratio = 0.0;
};

class DuoToastPill : public QWidget {
    Q_OBJECT
public:
    explicit DuoToastPill(QWidget *parent = nullptr, const QColor &accentColor = QColor(56, 189, 248));
    void setAccentColor(const QColor &accentColor);
    void showToast(const QString &text, int durationMs = 2600);
    void hideImmediate();
    void reposition();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QColor m_accent;
    QString m_text;
    QTimer *m_hideTimer = nullptr;
};

class DuoNextUpCard : public QFrame {
    Q_OBJECT
public:
    explicit DuoNextUpCard(QWidget *parent = nullptr, const QColor &accentColor = QColor(56, 189, 248));
    void setAccentColor(const QColor &accentColor);
    void showCountdown(const QString &title, int secondsRemaining, int totalSeconds = 5);
    void hideCard();
    void reposition();

Q_SIGNALS:
    void playNowRequested();
    void cancelRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QColor m_accent;
    QLabel *m_countdownLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QProgressBar *m_progressBar = nullptr;
    QPushButton *m_playNowBtn = nullptr;
    QPushButton *m_cancelBtn = nullptr;
};

QIcon transportIcon(const QString &kind, int sizePx = 20, const QColor &color = QColor(241, 245, 249));
QProgressBar *createLoadingBar(QWidget *parent);
QString sortLetterForTitle(const QString &title);
QString fuzzyChapterJumpLabel(const QString &title, int rowIndex);
DuoAlphabetOverlay *attachAlphabetFastScroll(
    QListWidget *list,
    const QColor &accentColor = QColor(56, 189, 248),
    int minItems = 8,
    std::function<bool()> enabledPred = {},
    std::function<QString(const QString &, int, int)> labelFormatter = {});
QString formatDuration(double seconds);
void enableTouchScroll(QAbstractItemView *view);
void enableTouchScroll(QScrollArea *area);
void enableHorizontalTouchScroll(QScrollArea *area);
void enableTouchCombo(QComboBox *cb);

// Suppresses KDEPlasmaPlatformTheme6 (~128 libKF6 loads, ~600-925 ms & ~38 MB RSS)
// during QApplication construction while restoring desktop env vars immediately after
// so child tools (xdg-open, Firefox, kscreen-doctor) inherit the normal Plasma session.
struct ScopedFastQtPlatformTheme {
    QByteArray savedDesktop;
    QByteArray savedKde;
    bool hadDesktop = false;
    bool hadKde = false;
    bool restored = false;

    ScopedFastQtPlatformTheme();
    ~ScopedFastQtPlatformTheme();
    void restoreAfterQAppInit();
};

QString readVmRssKb();
void scheduleBenchStartupExit(QApplication &app, const QElapsedTimer &timer);

} // namespace duoshared
