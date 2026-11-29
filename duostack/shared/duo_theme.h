#pragma once

#include <QColor>
#include <QSlider>
#include <QString>
#include <QWidget>

class QAbstractItemView;
class QComboBox;
class QLabel;
class QMouseEvent;
class QKeyEvent;
class QEvent;
class QPaintEvent;
class QProgressBar;
class QScrollArea;
class QShowEvent;
class QHideEvent;
class QTimer;

namespace duoshared {

enum class ThemeMode {
    Amoled,
    Midnight,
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
QString themeModeKey(ThemeMode mode);
QString themeModeDisplayName(ThemeMode mode);

QString duoAppStyleSheet(ThemeMode mode,
                         const QString &accentHex = QStringLiteral("#38BDF8"),
                         const QString &primaryBgHex = QStringLiteral("#075985"),
                         const QString &primaryHoverHex = QStringLiteral("#0369A1"));
QString duoAppStyleSheet(ThemeMode mode, AppId id);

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

    void setAccentColor(const QString &accentHex);
    void updateStatus(double posSec, double durSec, const QString &subText = {});

Q_SIGNALS:
    void wakeRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QLabel *m_clockLabel = nullptr;
    QLabel *m_progressText = nullptr;
    QLabel *m_subTextLabel = nullptr;
    QProgressBar *m_progressBar = nullptr;
    QTimer *m_clockTimer = nullptr;
};

QString formatDuration(double seconds);
void enableTouchScroll(QAbstractItemView *view);
void enableTouchScroll(QScrollArea *area);
void enableHorizontalTouchScroll(QScrollArea *area);
void enableTouchCombo(QComboBox *cb);

} // namespace duoshared
