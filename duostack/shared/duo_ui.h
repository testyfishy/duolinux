#pragma once

#include "duo_theme.h"

#include <QHash>
#include <QIcon>
#include <QPixmap>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QWidget>

class QHBoxLayout;
class QLabel;
class QPushButton;

namespace duoshared {

QString readBatteryPercent();
QString readDeviceTelemetry(const QStringList &leadingParts = {});

QPixmap roundedCoverPixmap(const QPixmap &src, const QSize &size, int radius = 10);
inline QPixmap roundedCoverPixmap(const QPixmap &src, int size, int radius = 10) {
    return roundedCoverPixmap(src, QSize(size, size), radius);
}
QIcon placeholderCoverIcon(const QSize &size, int radius = 8);
inline QIcon placeholderCoverIcon(int size, int radius = 8) {
    return placeholderCoverIcon(QSize(size, size), radius);
}

class DuoHeaderBar : public QWidget {
    Q_OBJECT
public:
    explicit DuoHeaderBar(QWidget *parent = nullptr);

    QPushButton *addTab(int id, const QString &label);
    void setActiveTab(int id);
    void setTabVisible(int id, bool visible);
    QPushButton *tabButton(int id) const;

    void setUserText(const QString &text);
    void setThemeButtonVisible(bool visible);
    void setQuitButtonVisible(bool visible);
    void setThemeMode(ThemeMode mode);
    void setCompactHeight(int heightPx);
    void addRightWidget(QWidget *widget);

Q_SIGNALS:
    void tabSelected(int id);
    void themeToggleClicked();
    void quitClicked();

private:
    QHBoxLayout *m_tabLayout = nullptr;
    QHBoxLayout *m_rightLayout = nullptr;
    QLabel *m_userPill = nullptr;
    QPushButton *m_themeBtn = nullptr;
    QPushButton *m_quitBtn = nullptr;
    QHash<int, QPushButton *> m_tabs;
    ThemeMode m_themeMode = ThemeMode::Midnight;
    int m_buttonHeight = 48;
};

} // namespace duoshared
