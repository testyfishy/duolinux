#include "duo_ui.h"
#include "duo_icon.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>

namespace duoshared {

QString readBatteryPercent() {
    auto readCap = [](const QString &path) -> QString {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            return {};
        const QString val = QString::fromUtf8(f.readAll()).trimmed();
        bool ok = false;
        const int pct = val.toInt(&ok);
        return (ok && pct >= 0 && pct <= 100) ? QString::number(pct) : QString{};
    };

    if (const QString direct = readCap(QStringLiteral("/sys/class/power_supply/battery/capacity"));
        !direct.isEmpty()) {
        return direct;
    }

    QDir psDir(QStringLiteral("/sys/class/power_supply"));
    const QStringList entries = psDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &entry : entries) {
        const QString base = psDir.filePath(entry);
        QFile typeFile(base + QStringLiteral("/type"));
        if (typeFile.open(QIODevice::ReadOnly)) {
            if (QString::fromUtf8(typeFile.readAll()).trimmed().compare(QLatin1String("Battery"), Qt::CaseInsensitive) != 0)
                continue;
        }
        const QString cap = readCap(base + QStringLiteral("/capacity"));
        if (!cap.isEmpty())
            return cap;
    }
    return {};
}

QString readDeviceTelemetry(const QStringList &leadingParts) {
    QStringList parts = leadingParts;
    const QString cap = readBatteryPercent();
    if (!cap.isEmpty())
        parts.append(cap + QLatin1Char('%'));
    parts.append(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    return parts.join(QStringLiteral(" · "));
}

QPixmap roundedCoverPixmap(const QPixmap &src, const QSize &size, int radius) {
    if (src.isNull() || size.width() <= 0 || size.height() <= 0)
        return {};
    const QPixmap scaled = src.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QPixmap dst(size);
    dst.fill(Qt::transparent);
    QPainter p(&dst);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath path;
    path.addRoundedRect(QRectF(0, 0, size.width(), size.height()), radius, radius);
    p.setClipPath(path);
    const int sx = (scaled.width() - size.width()) / 2;
    const int sy = (scaled.height() - size.height()) / 2;
    p.drawPixmap(-sx, -sy, scaled);
    return dst;
}

QIcon placeholderCoverIcon(const QSize &size, int radius) {
    static QHash<QString, QIcon> s_cache;
    const QString key = QStringLiteral("%1x%2:%3").arg(size.width()).arg(size.height()).arg(radius);
    if (s_cache.contains(key))
        return s_cache.value(key);
    QPixmap px(size);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(QColor(20, 24, 34));
    p.setPen(QPen(QColor(54, 65, 86), 1.0));
    p.drawRoundedRect(QRectF(0.5, 0.5, size.width() - 1.0, size.height() - 1.0), radius, radius);
    const QIcon icon(px);
    s_cache.insert(key, icon);
    return icon;
}

DuoHeaderBar::DuoHeaderBar(QWidget *parent) : QWidget(parent) {
    auto *rootLay = new QHBoxLayout(this);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(8);

    m_tabLayout = new QHBoxLayout();
    m_tabLayout->setContentsMargins(0, 0, 0, 0);
    m_tabLayout->setSpacing(6);
    rootLay->addLayout(m_tabLayout);
    rootLay->addStretch(1);

    m_rightLayout = new QHBoxLayout();
    m_rightLayout->setContentsMargins(0, 0, 0, 0);
    m_rightLayout->setSpacing(6);
    rootLay->addLayout(m_rightLayout);

    m_userPill = new QLabel(QStringLiteral("Offline"), this);
    m_userPill->setObjectName(QStringLiteral("UserPill"));
    m_userPill->setMaximumWidth(270);

    m_themeBtn = new QPushButton(themeModeDisplayName(m_themeMode), this);
    m_themeBtn->setMinimumHeight(48);
    m_themeBtn->setMinimumWidth(140);
    m_themeBtn->hide();
    connect(m_themeBtn, &QPushButton::clicked, this, &DuoHeaderBar::themeToggleClicked);

    m_quitBtn = new QPushButton(QStringLiteral("Quit"), this);
    m_quitBtn->setMinimumSize(88, 48);
    connect(m_quitBtn, &QPushButton::clicked, this, &DuoHeaderBar::quitClicked);

    rootLay->addWidget(m_userPill);
    rootLay->addWidget(m_themeBtn);
    rootLay->addWidget(m_quitBtn);
}

QPushButton *DuoHeaderBar::addTab(int id, const QString &label) {
    auto *btn = new QPushButton(label, this);
    btn->setCheckable(true);
    btn->setMinimumHeight(m_buttonHeight);
    connect(btn, &QPushButton::clicked, this, [this, id]() {
        setActiveTab(id);
        Q_EMIT tabSelected(id);
    });
    m_tabs.insert(id, btn);
    m_tabLayout->addWidget(btn);
    return btn;
}

void DuoHeaderBar::setCompactHeight(int heightPx) {
    m_buttonHeight = std::max(30, heightPx);
    for (auto it = m_tabs.cbegin(); it != m_tabs.cend(); ++it) {
        it.value()->setMinimumHeight(m_buttonHeight);
        it.value()->setFixedHeight(m_buttonHeight);
    }
    if (m_themeBtn) {
        m_themeBtn->setMinimumHeight(m_buttonHeight);
        m_themeBtn->setFixedHeight(m_buttonHeight);
    }
    if (m_quitBtn) {
        m_quitBtn->setMinimumSize(68, m_buttonHeight);
        m_quitBtn->setFixedHeight(m_buttonHeight);
    }
}

void DuoHeaderBar::addRightWidget(QWidget *widget) {
    if (m_rightLayout && widget)
        m_rightLayout->addWidget(widget);
}

void DuoHeaderBar::setActiveTab(int id) {
    for (auto it = m_tabs.cbegin(); it != m_tabs.cend(); ++it)
        it.value()->setChecked(it.key() == id);
}

void DuoHeaderBar::setTabVisible(int id, bool visible) {
    if (QPushButton *btn = m_tabs.value(id, nullptr))
        btn->setVisible(visible);
}

QPushButton *DuoHeaderBar::tabButton(int id) const {
    return m_tabs.value(id, nullptr);
}

void DuoHeaderBar::setUserText(const QString &text) {
    if (text.isEmpty()) {
        m_userPill->hide();
    } else {
        m_userPill->setText(text);
        m_userPill->show();
    }
}

void DuoHeaderBar::setThemeButtonVisible(bool visible) {
    m_themeBtn->setVisible(visible);
}

void DuoHeaderBar::setQuitButtonVisible(bool visible) {
    m_quitBtn->setVisible(visible);
}

void DuoHeaderBar::setThemeMode(ThemeMode mode) {
    m_themeMode = mode;
    m_themeBtn->setText(themeModeDisplayName(mode));
}

} // namespace duoshared
