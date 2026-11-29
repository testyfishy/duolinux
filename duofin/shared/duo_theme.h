#pragma once

#include <QSlider>
#include <QString>
#include <QWidget>

class QAbstractItemView;
class QComboBox;
class QLabel;
class QMouseEvent;
class QKeyEvent;
class QProgressBar;
class QScrollArea;

namespace duoshared {

enum class ThemeMode {
    Amoled,
    Midnight,
};

ThemeMode parseThemeMode(const QString &value);
QString themeModeKey(ThemeMode mode);
QString themeModeDisplayName(ThemeMode mode);

QString duoAppStyleSheet(ThemeMode mode,
                         const QString &accentHex = QStringLiteral("#38BDF8"),
                         const QString &primaryBgHex = QStringLiteral("#075985"),
                         const QString &primaryHoverHex = QStringLiteral("#0369A1"));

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

    void updateStatus(double posSec, double durSec, const QString &subText = {});

Q_SIGNALS:
    void wakeRequested();

protected:
    void mousePressEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QLabel *m_clockLabel = nullptr;
    QLabel *m_progressText = nullptr;
    QLabel *m_subTextLabel = nullptr;
    QProgressBar *m_progressBar = nullptr;
};

QString formatDuration(double seconds);
void enableTouchScroll(QAbstractItemView *view);
void enableTouchScroll(QScrollArea *area);
void enableHorizontalTouchScroll(QScrollArea *area);
void enableTouchCombo(QComboBox *cb);

} // namespace duoshared
