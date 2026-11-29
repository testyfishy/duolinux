#include "duo_osk.h"
#include "duo_icon.h"

#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputMethod>
#include <QLabel>
#include <QProcess>
#include <QPushButton>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <unistd.h>

namespace duoshared {

namespace {

constexpr const char *kDuoOskBin = "/usr/local/bin/duo-osk";

QString stateFilePath() {
    QString xdg = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (xdg.isEmpty())
        xdg = QStringLiteral("/run/user/%1").arg(static_cast<qulonglong>(::getuid()));
    return xdg + QStringLiteral("/duo-osk.on");
}

QString stripTrailingSlashes(QString s) {
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    return s;
}

bool isIpOrLocalhost(const QString &host) {
    if (host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0 ||
        host.contains(QLatin1Char(':'))) {
        return true; // localhost or IPv6
    }
    const QStringList parts = host.split(QLatin1Char('.'));
    if (parts.size() != 4)
        return false;
    for (const QString &p : parts) {
        bool ok = false;
        const int v = p.toInt(&ok);
        if (!ok || v < 0 || v > 255)
            return false;
    }
    return true;
}

bool preferHttpsFirst(const QUrl &parsed) {
    const int port = parsed.port(-1);
    if (port == 443 || port == 8443 || port == 8920)
        return true;
    const QString host = parsed.host();
    if (host.isEmpty() || isIpOrLocalhost(host))
        return false;
    return port == -1 && host.contains(QLatin1Char('.'));
}

QString replaceScheme(const QString &url, const QString &newScheme) {
    const int sep = url.indexOf(QStringLiteral("://"));
    if (sep < 0)
        return newScheme + QStringLiteral("://") + url;
    return newScheme + QStringLiteral("://") + url.mid(sep + 3);
}

} // namespace

QStringList buildServerUrlCandidates(const QString &rawInput) {
    const QString trimmed = stripTrailingSlashes(rawInput.trimmed());
    if (trimmed.isEmpty())
        return {};

    QStringList out;
    auto addUnique = [&out](const QString &u) {
        if (!u.isEmpty() && !out.contains(u))
            out.append(u);
    };

    const bool hasHttp = trimmed.startsWith(QLatin1String("http://"), Qt::CaseInsensitive);
    const bool hasHttps = trimmed.startsWith(QLatin1String("https://"), Qt::CaseInsensitive);

    if (hasHttps) {
        const QString normalized = QStringLiteral("https://") + trimmed.mid(8);
        addUnique(normalized);
        addUnique(replaceScheme(normalized, QStringLiteral("http")));
        return out;
    }
    if (hasHttp) {
        const QString normalized = QStringLiteral("http://") + trimmed.mid(7);
        addUnique(normalized);
        addUnique(replaceScheme(normalized, QStringLiteral("https")));
        return out;
    }

    const QUrl probe(QStringLiteral("http://") + trimmed);
    if (preferHttpsFirst(probe)) {
        addUnique(QStringLiteral("https://") + trimmed);
        addUnique(QStringLiteral("http://") + trimmed);
    } else {
        addUnique(QStringLiteral("http://") + trimmed);
        addUnique(QStringLiteral("https://") + trimmed);
    }
    return out;
}

DuoOskWatcher::DuoOskWatcher(QObject *parent)
    : QObject(parent),
      m_stateFile(stateFilePath()),
      m_dirWatcher(new QFileSystemWatcher(this)),
      m_pollTimer(new QTimer(this)) {
    const QString runtimeDir = QFileInfo(m_stateFile).absolutePath();
    if (QFileInfo::exists(runtimeDir))
        m_dirWatcher->addPath(runtimeDir);
    connect(m_dirWatcher, &QFileSystemWatcher::directoryChanged, this, &DuoOskWatcher::evaluate);
    connect(m_dirWatcher, &QFileSystemWatcher::fileChanged, this, &DuoOskWatcher::evaluate);

    m_pollTimer->setInterval(250);
    connect(m_pollTimer, &QTimer::timeout, this, &DuoOskWatcher::evaluate);
    m_pollTimer->start();
    if (auto *im = QGuiApplication::inputMethod())
        connect(im, &QInputMethod::visibleChanged, this, &DuoOskWatcher::evaluate);
    evaluate();
}

void DuoOskWatcher::attachBottomWindow(QWidget *bottomWindow) {
    if (m_bottomWindow)
        m_bottomWindow->removeEventFilter(this);
    m_bottomWindow = bottomWindow;
    if (m_bottomWindow)
        m_bottomWindow->installEventFilter(this);
    evaluate();
}

void DuoOskWatcher::setSimulatedOpen(std::optional<bool> simulated) {
    m_simulated = simulated;
    evaluate();
}

bool DuoOskWatcher::isOskScriptAvailable() {
    const QFileInfo fi(QString::fromLatin1(kDuoOskBin));
    return fi.exists() && fi.isExecutable();
}

bool DuoOskWatcher::isStateFileActive() {
    return QFileInfo::exists(stateFilePath());
}

void DuoOskWatcher::showOsk() {
    if (isOskScriptAvailable() && !isStateFileActive())
        QProcess::startDetached(QString::fromLatin1(kDuoOskBin), {QStringLiteral("show")});
}

void DuoOskWatcher::hideOsk() {
    if (isOskScriptAvailable() && isStateFileActive())
        QProcess::startDetached(QString::fromLatin1(kDuoOskBin), {QStringLiteral("hide")});
}

void DuoOskWatcher::toggleOsk() {
    if (isOskScriptAvailable())
        QProcess::startDetached(QString::fromLatin1(kDuoOskBin), {QStringLiteral("toggle")});
}

bool DuoOskWatcher::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_bottomWindow && event->type() == QEvent::Resize)
        evaluate();
    return QObject::eventFilter(watched, event);
}

void DuoOskWatcher::evaluate() {
    bool nextOpen = false;
    if (m_simulated.has_value()) {
        nextOpen = m_simulated.value();
    } else {
        const bool byStateFile = QFileInfo::exists(m_stateFile);
        const bool byCrampedWindow = (m_bottomWindow && m_bottomWindow->isVisible() &&
                                      m_bottomWindow->height() > 0 && m_bottomWindow->height() < 340);
        const auto *im = QGuiApplication::inputMethod();
        const bool byInputMethod = (im && im->isVisible());
        nextOpen = byStateFile || byCrampedWindow || byInputMethod;
    }

    if (nextOpen != m_open) {
        m_open = nextOpen;
        Q_EMIT keyboardVisibilityChanged(m_open);
    }
}

DuoKeyboardMirrorWidget::DuoKeyboardMirrorWidget(AppId appId, QWidget *parent)
    : QWidget(parent), m_appId(appId) {
    setObjectName(QStringLiteral("DuoRoot"));
    setAttribute(Qt::WA_StyledBackground, true);
    setAutoFillBackground(true);
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(48, 34, 48, 34);
    outer->setSpacing(18);

    auto *hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(14);
    m_iconLabel = new QLabel(this);
    m_iconLabel->setPixmap(renderDualScreenAppIconPixmap(52, m_appId));

    m_contextTitleLabel = new QLabel(appBrand(m_appId).displayName, this);
    m_contextTitleLabel->setObjectName(QStringLiteral("PageTitle"));

    m_kbdPillLabel = new QLabel(QStringLiteral("On-Screen Keyboard Mirror"), this);
    m_kbdPillLabel->setObjectName(QStringLiteral("UserPill"));

    hdrRow->addWidget(m_iconLabel);
    hdrRow->addWidget(m_contextTitleLabel, 1);
    hdrRow->addWidget(m_kbdPillLabel);
    outer->addLayout(hdrRow);

    auto *card = new QFrame(this);
    card->setObjectName(QStringLiteral("CardFrame"));
    auto *cardLay = new QVBoxLayout(card);
    cardLay->setContentsMargins(28, 24, 28, 24);
    cardLay->setSpacing(14);

    auto *fieldRow = new QHBoxLayout();
    m_fieldLabel = new QLabel(QStringLiteral("Active Input"), card);
    m_fieldLabel->setObjectName(QStringLiteral("AccentText"));
    m_lenLabel = new QLabel(QStringLiteral("0 chars"), card);
    m_lenLabel->setObjectName(QStringLiteral("SecondaryText"));
    fieldRow->addWidget(m_fieldLabel, 1);
    fieldRow->addWidget(m_lenLabel);
    cardLay->addLayout(fieldRow);

    m_valueLabel = new QLabel(QStringLiteral("Ready for input..."), card);
    m_valueLabel->setWordWrap(true);
    m_valueLabel->setMinimumHeight(96);
    m_valueLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    cardLay->addWidget(m_valueLabel);

    m_statusLabel = new QLabel(card);
    m_statusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_statusLabel->setWordWrap(true);
    cardLay->addWidget(m_statusLabel);

    m_errorLabel = new QLabel(card);
    m_errorLabel->setObjectName(QStringLiteral("ErrorText"));
    m_errorLabel->setWordWrap(true);
    m_errorLabel->hide();
    cardLay->addWidget(m_errorLabel);

    outer->addWidget(card);

    m_contextLinesLabel = new QLabel(this);
    m_contextLinesLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_contextLinesLabel->setWordWrap(true);
    m_contextLinesLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    outer->addWidget(m_contextLinesLabel, 1);

    applyTheme(ThemeMode::Amoled);
}

void DuoKeyboardMirrorWidget::applyTheme(ThemeMode mode) {
    const AppBrand b = appBrand(m_appId);
    setStyleSheet(duoAppStyleSheet(mode, m_appId));
    const QString boxBg = (mode == ThemeMode::Amoled) ? QStringLiteral("#0B0B10") : QStringLiteral("#151C28");
    const QString textCol = (mode == ThemeMode::Amoled) ? QStringLiteral("#F8FAFC") : QStringLiteral("#FFFFFF");
    m_valueLabel->setStyleSheet(QStringLiteral(
        "background-color: %1; border: 2px solid %2; border-radius: 14px;"
        "padding: 18px 22px; font-size: 30px; font-weight: 700; color: %3;")
                                    .arg(boxBg, b.accentHex, textCol));
}

void DuoKeyboardMirrorWidget::setMirrorState(const QString &contextTitle,
                                             const QString &fieldLabel,
                                             const QString &valueText,
                                             bool isPassword,
                                             const QString &statusText,
                                             const QString &errorText,
                                             const QStringList &contextLines) {
    m_contextTitleLabel->setText(contextTitle.isEmpty() ? appBrand(m_appId).displayName : contextTitle);
    m_fieldLabel->setText(fieldLabel.isEmpty() ? QStringLiteral("Active Input") : fieldLabel);
    m_lenLabel->setText(QStringLiteral("%1 chars").arg(valueText.size()));

    if (valueText.isEmpty()) {
        m_valueLabel->setText(QStringLiteral("(empty — type on the bottom screen keyboard)"));
    } else if (isPassword) {
        m_valueLabel->setText(QString(valueText.size(), QChar(0x2022)));
    } else {
        m_valueLabel->setText(valueText);
    }

    m_statusLabel->setText(statusText);
    m_statusLabel->setVisible(!statusText.isEmpty());

    m_errorLabel->setText(errorText);
    m_errorLabel->setVisible(!errorText.isEmpty());

    if (contextLines.isEmpty()) {
        m_contextLinesLabel->hide();
    } else {
        m_contextLinesLabel->setText(contextLines.join(QLatin1Char('\n')));
        m_contextLinesLabel->show();
    }
}

DuoOskDockHost::DuoOskDockHost(AppId appId, QWidget *parent)
    : QWidget(parent), m_appId(appId) {
    setObjectName(QStringLiteral("DuoRoot"));
    setAttribute(Qt::WA_StyledBackground, true);
    setAutoFillBackground(true);

    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(14, 10, 14, 10);
    outer->setSpacing(8);

    auto *bar = new QFrame(this);
    bar->setObjectName(QStringLiteral("CardFrame"));
    auto *barLay = new QHBoxLayout(bar);
    barLay->setContentsMargins(14, 6, 10, 6);
    barLay->setSpacing(10);

    m_bannerLabel = new QLabel(
        QStringLiteral("⌨ %1 Docked — Type on bottom keyboard, tap any field or button below")
            .arg(appBrand(m_appId).displayName),
        bar);
    m_bannerLabel->setObjectName(QStringLiteral("AccentText"));
    m_bannerLabel->setWordWrap(false);

    m_hideBtn = new QPushButton(QStringLiteral("Hide ⌨"), bar);
    m_hideBtn->setMinimumHeight(38);
    m_hideBtn->setMinimumWidth(104);
    connect(m_hideBtn, &QPushButton::clicked, this, [this]() {
        DuoOskWatcher::hideOsk();
        Q_EMIT hideKeyboardRequested();
    });

    barLay->addWidget(m_bannerLabel, 1);
    barLay->addWidget(m_hideBtn);
    outer->addWidget(bar);

    m_slotLayout = new QVBoxLayout();
    m_slotLayout->setContentsMargins(0, 0, 0, 0);
    m_slotLayout->setSpacing(0);
    outer->addLayout(m_slotLayout, 1);

    applyTheme(ThemeMode::Amoled);
}

void DuoOskDockHost::applyTheme(ThemeMode mode) {
    setStyleSheet(duoAppStyleSheet(mode, m_appId));
}

void DuoOskDockHost::dockWidget(QWidget *deckContent) {
    if (!deckContent || m_dockedWidget == deckContent)
        return;
    m_dockedWidget = deckContent;
    if (deckContent->parentWidget() && deckContent->parentWidget()->layout())
        deckContent->parentWidget()->layout()->removeWidget(deckContent);
    deckContent->setParent(this);
    m_slotLayout->addWidget(deckContent, 1);
    deckContent->show();
}

void DuoOskDockHost::undockWidget(QLayout *originalParentLayout, QWidget *originalParent) {
    if (!m_dockedWidget)
        return;
    QWidget *w = m_dockedWidget.data();
    m_dockedWidget.clear();
    m_slotLayout->removeWidget(w);
    if (originalParent)
        w->setParent(originalParent);
    if (originalParentLayout)
        originalParentLayout->addWidget(w);
    w->show();
}

DuoOskDeckPlaceholder::DuoOskDeckPlaceholder(const QString &appName, QWidget *parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("DuoRoot"));
    setAttribute(Qt::WA_StyledBackground, true);
    setAutoFillBackground(true);
    setStyleSheet(QStringLiteral("#DuoRoot { background-color: #000000; }"));

    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(18, 12, 18, 12);
    lay->setSpacing(8);

    auto *topRow = new QHBoxLayout();
    auto *lbl = new QLabel(
        QStringLiteral("⌨ %1 controls moved to top screen while typing").arg(appName), this);
    lbl->setStyleSheet(QStringLiteral("color: #64748B; font-size: 13px; background: transparent;"));
    m_hideBtn = new QPushButton(QStringLiteral("Hide ⌨"), this);
    m_hideBtn->setMinimumHeight(38);
    m_hideBtn->setMinimumWidth(96);
    connect(m_hideBtn, &QPushButton::clicked, this, [this]() {
        DuoOskWatcher::hideOsk();
        Q_EMIT hideKeyboardRequested();
    });
    topRow->addWidget(lbl, 1);
    topRow->addWidget(m_hideBtn);
    lay->addLayout(topRow);
    lay->addStretch(1);
}

} // namespace duoshared
