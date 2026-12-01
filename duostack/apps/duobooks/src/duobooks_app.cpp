#include "duobooks_app.h"
#include "abs_client.h"
#include "abs_config.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_mpv_audio.h"
#include "duo_osk.h"
#include "duo_power.h"
#include "duo_stage_gestures.h"
#include "duo_ui.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSlider>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace duobooks {

namespace {

constexpr int kListCoverSize = 56;
constexpr int kDetailCoverSize = 176;

QString formatBookRowText(const AbsBookItem &book) {
    QStringList meta;
    if (!book.author.isEmpty())
        meta.append(book.author);
    if (book.durationSec > 0.0)
        meta.append(duoshared::formatDuration(book.durationSec));
    if (book.isFinished)
        meta.append(QStringLiteral("Finished"));
    else if (book.currentTimeSec > 1.0 && book.durationSec > 0.0) {
        const int pct = std::clamp(static_cast<int>(std::lround((book.currentTimeSec / book.durationSec) * 100.0)), 1, 99);
        meta.append(QStringLiteral("%1% · %2").arg(pct).arg(duoshared::formatDuration(book.currentTimeSec)));
    }
    if (book.isDownloadedOffline)
        meta.append(QStringLiteral("[Offline]"));
    return meta.isEmpty() ? book.title : (book.title + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

} // namespace

LibraryWindow::LibraryWindow(AbsClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoBooks Library"));
    m_cfg = m_client ? m_client->config() : AbsConfigStore::load();

    buildUi();
    applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));

    if (m_client) {
        connect(m_client, &AbsClient::serverPinged, this, &LibraryWindow::onServerPinged);
        connect(m_client, &AbsClient::authenticated, this, &LibraryWindow::onAuthenticated);
        connect(m_client, &AbsClient::librariesLoaded, this, &LibraryWindow::onLibrariesLoaded);
        connect(m_client, &AbsClient::inProgressLoaded, this, &LibraryWindow::onInProgressLoaded);
        connect(m_client, &AbsClient::libraryItemsLoaded, this, &LibraryWindow::onLibraryItemsLoaded);
        connect(m_client, &AbsClient::searchResultsLoaded, this, &LibraryWindow::onSearchResultsLoaded);
        connect(m_client, &AbsClient::bookDetailsLoaded, this, &LibraryWindow::onBookDetailsLoaded);
        connect(m_client, &AbsClient::coverReady, this, &LibraryWindow::onCoverReady);
        connect(m_client, &AbsClient::offlineDownloadProgress, this, &LibraryWindow::onOfflineDownloadProgress);
        connect(m_client, &AbsClient::offlineDownloadFinished, this, &LibraryWindow::onOfflineDownloadFinished);
    }

    m_libGamepad = new duoshared::DuoGamepad(this);
    connect(m_libGamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button btn) {
        if (m_rootStack->currentIndex() != 1)
            return;
        using B = duoshared::DuoGamepad::Button;
        const int tab = m_leftStack->currentIndex();
        QListWidget *activeList = (tab == 0) ? m_continueList
                                  : (tab == 1) ? m_libList
                                  : (tab == 2) ? m_offlineList
                                  : (tab == 3) ? m_searchList : nullptr;
        switch (btn) {
        case B::DpadUp:
            if (activeList && activeList->count() > 0)
                activeList->setCurrentRow(std::max(0, activeList->currentRow() - 1));
            break;
        case B::DpadDown:
            if (activeList && activeList->count() > 0)
                activeList->setCurrentRow(std::min(activeList->count() - 1, std::max(0, activeList->currentRow() + 1)));
            break;
        case B::L1:
            if (!m_playerActive)
                switchLeftTab((tab + 4) % 5);
            break;
        case B::R1:
            if (!m_playerActive)
                switchLeftTab((tab + 1) % 5);
            break;
        case B::South:
            if (!m_playerActive && m_hasSelectedBook)
                Q_EMIT playRequested(m_selectedBook, -1.0);
            break;
        default:
            break;
        }
    });

    refreshDownloadsList();
}

void LibraryWindow::buildUi() {
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);

    m_rootStack = new QStackedWidget(this);
    lay->addWidget(m_rootStack);

    m_rootStack->addWidget(createLoginPage());
    m_rootStack->addWidget(createLibraryPage());
    m_oskDockHost = new duoshared::DuoOskDockHost(duoshared::AppId::DuoBooks, this);
    m_rootStack->addWidget(m_oskDockHost);

    m_gestures = new duoshared::DuoStageGestureFilter(
        this, m_rootStack, duoshared::DuoStageGestureFilter::Mode::EdgeStrips, this);
    m_gestures->setAccentColor(QColor(duoshared::appBrand(duoshared::AppId::DuoBooks).accentHex));
    m_gestures->setEnabledCallback([this]() {
        return m_rootStack && m_rootStack->currentIndex() == 1;
    });
    connect(m_gestures, &duoshared::DuoStageGestureFilter::volumeRequested,
            this, &LibraryWindow::gestureVolumeRequested);

    m_rootStack->setCurrentIndex(0);
}

QWidget *LibraryWindow::createLoginPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(36, 24, 36, 24);
    lay->setSpacing(14);

    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(12);
    auto *iconLbl = new QLabel(page);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(48, duoshared::AppId::DuoBooks));
    auto *title = new QLabel(QStringLiteral("DuoBooks"), page);
    title->setObjectName(QStringLiteral("PageTitle"));

    m_loginThemeBtn = new QPushButton(duoshared::themeModeDisplayName(duoshared::parseThemeMode(m_cfg.themeMode)), page);
    m_loginThemeBtn->setMinimumWidth(148);
    connect(m_loginThemeBtn, &QPushButton::clicked, this, [this]() {
        const auto next = (duoshared::parseThemeMode(m_cfg.themeMode) == duoshared::ThemeMode::Amoled)
                              ? duoshared::ThemeMode::Midnight
                              : duoshared::ThemeMode::Amoled;
        Q_EMIT themeChangeRequested(next);
    });

    auto *quitBtn = new QPushButton(QStringLiteral("Quit"), page);
    quitBtn->setMinimumWidth(96);
    connect(quitBtn, &QPushButton::clicked, this, &LibraryWindow::quitRequested);

    topRow->addWidget(iconLbl);
    topRow->addWidget(title, 1);
    topRow->addWidget(m_loginThemeBtn);
    topRow->addWidget(quitBtn);
    lay->addLayout(topRow);

    auto *srvRow = new QHBoxLayout();
    srvRow->setSpacing(10);
    m_serverEdit = new QLineEdit(page);
    m_serverEdit->setPlaceholderText(QStringLiteral("http://server:13378"));
    m_serverEdit->setText(m_cfg.serverUrl);
    auto *pingBtn = new QPushButton(QStringLiteral("Check Server"), page);
    pingBtn->setObjectName(QStringLiteral("PrimaryButton"));
    pingBtn->setMinimumWidth(160);
    connect(pingBtn, &QPushButton::clicked, this, &LibraryWindow::onPingServer);
    connect(m_serverEdit, &QLineEdit::returnPressed, this, &LibraryWindow::onPingServer);
    m_serverOskBtn = new QPushButton(QStringLiteral("⌨"), page);
    m_serverOskBtn->setMinimumSize(54, 48);
    connect(m_serverOskBtn, &QPushButton::clicked, this, [this]() {
        m_serverEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable())
        m_serverOskBtn->hide();
    srvRow->addWidget(m_serverEdit, 1);
    srvRow->addWidget(m_serverOskBtn);
    srvRow->addWidget(pingBtn);
    lay->addLayout(srvRow);

    m_serverStatusLabel = new QLabel(QString(), page);
    m_serverStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    lay->addWidget(m_serverStatusLabel);

    auto *authBox = new QGroupBox(QStringLiteral("Account"), page);
    auto *authLay = new QVBoxLayout(authBox);
    authLay->setSpacing(10);

    m_userEdit = new QLineEdit(authBox);
    m_userEdit->setPlaceholderText(QStringLiteral("Username"));
    m_userEdit->setText(m_cfg.username);

    m_passEdit = new QLineEdit(authBox);
    m_passEdit->setPlaceholderText(QStringLiteral("Password"));
    m_passEdit->setEchoMode(QLineEdit::Password);
    connect(m_passEdit, &QLineEdit::returnPressed, this, &LibraryWindow::onLogin);

    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(12);
    auto *signBtn = new QPushButton(QStringLiteral("Sign In"), authBox);
    signBtn->setObjectName(QStringLiteral("PrimaryButton"));
    signBtn->setMinimumHeight(52);
    connect(signBtn, &QPushButton::clicked, this, &LibraryWindow::onLogin);

    auto *offlineBtn = new QPushButton(QStringLiteral("Offline Downloads"), authBox);
    offlineBtn->setMinimumHeight(52);
    connect(offlineBtn, &QPushButton::clicked, this, [this]() {
        refreshDownloadsList();
        m_userPill->setText(QStringLiteral("Offline Mode"));
        m_rootStack->setCurrentIndex(1);
        switchLeftTab(2);
    });

    btnRow->addWidget(signBtn, 1);
    btnRow->addWidget(offlineBtn, 1);

    authLay->addWidget(m_userEdit);
    authLay->addWidget(m_passEdit);
    authLay->addLayout(btnRow);
    lay->addWidget(authBox);

    m_loginErrorLabel = new QLabel(page);
    m_loginErrorLabel->setObjectName(QStringLiteral("ErrorText"));
    m_loginErrorLabel->setWordWrap(true);
    m_loginErrorLabel->hide();
    lay->addWidget(m_loginErrorLabel);
    lay->addStretch(1);

    return page;
}

QWidget *LibraryWindow::createLibraryPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(16, 12, 16, 12);
    lay->setSpacing(10);

    // Top Navigation Bar
    auto *navRow = new QHBoxLayout();
    navRow->setSpacing(8);
    m_navContinueBtn = new QPushButton(QStringLiteral("Continue"), page);
    m_navLibBtn = new QPushButton(QStringLiteral("Libraries"), page);
    m_navDownloadsBtn = new QPushButton(QStringLiteral("Downloads"), page);
    m_navSearchBtn = new QPushButton(QStringLiteral("Search"), page);
    m_navSettingsBtn = new QPushButton(QStringLiteral("Settings"), page);
    for (QPushButton *b : {m_navContinueBtn, m_navLibBtn, m_navDownloadsBtn, m_navSearchBtn, m_navSettingsBtn}) {
        b->setCheckable(true);
        b->setMinimumHeight(48);
    }
    connect(m_navContinueBtn, &QPushButton::clicked, this, [this]() { switchLeftTab(0); });
    connect(m_navLibBtn, &QPushButton::clicked, this, [this]() { switchLeftTab(1); });
    connect(m_navDownloadsBtn, &QPushButton::clicked, this, [this]() {
        refreshDownloadsList();
        switchLeftTab(2);
    });
    connect(m_navSearchBtn, &QPushButton::clicked, this, [this]() { switchLeftTab(3); });
    connect(m_navSettingsBtn, &QPushButton::clicked, this, [this]() { switchLeftTab(4); });

    m_userPill = new QLabel(QStringLiteral("Offline"), page);
    m_userPill->setObjectName(QStringLiteral("UserPill"));
    m_userPill->setMaximumWidth(200);

    auto *quitBtn = new QPushButton(QStringLiteral("Quit"), page);
    quitBtn->setMinimumSize(88, 48);
    connect(quitBtn, &QPushButton::clicked, this, &LibraryWindow::quitRequested);

    navRow->addWidget(m_navContinueBtn);
    navRow->addWidget(m_navLibBtn);
    navRow->addWidget(m_navDownloadsBtn);
    navRow->addWidget(m_navSearchBtn);
    navRow->addWidget(m_navSettingsBtn);
    navRow->addStretch(1);
    navRow->addWidget(m_userPill);
    navRow->addWidget(quitBtn);
    lay->addLayout(navRow);

    m_loadingBar = duoshared::createLoadingBar(page);
    lay->addWidget(m_loadingBar);

    // Split body: left lists/settings + right detail showcase
    auto *bodyRow = new QHBoxLayout();
    bodyRow->setSpacing(12);
    m_leftStack = new QStackedWidget(page);
    bodyRow->addWidget(m_leftStack, 5);

    // Left 0: Continue Listening
    auto *contPage = new QWidget(m_leftStack);
    contPage->setObjectName(QStringLiteral("PageContainer"));
    auto *contLay = new QVBoxLayout(contPage);
    contLay->setContentsMargins(0, 0, 0, 0);
    contLay->setSpacing(8);
    auto *contHdr = new QHBoxLayout();
    auto *contTitle = new QLabel(QStringLiteral("Continue Listening"), contPage);
    contTitle->setObjectName(QStringLiteral("SectionHeading"));
    auto *refreshBtn = new QPushButton(QStringLiteral("Refresh"), contPage);
    refreshBtn->setMinimumWidth(112);
    connect(refreshBtn, &QPushButton::clicked, this, &LibraryWindow::fetchOnlineHome);
    contHdr->addWidget(contTitle, 1);
    contHdr->addWidget(refreshBtn);
    contLay->addLayout(contHdr);

    m_continueList = new QListWidget(contPage);
    m_continueList->setIconSize(QSize(kListCoverSize, kListCoverSize));
    m_continueList->setSpacing(4);
    duoshared::enableTouchScroll(m_continueList);
    connect(m_continueList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_continueItems.size())
            showBookDetail(m_continueItems[row]);
    });
    contLay->addWidget(m_continueList, 1);
    m_leftStack->addWidget(contPage);

    // Left 1: Libraries
    auto *libPage = new QWidget(m_leftStack);
    libPage->setObjectName(QStringLiteral("PageContainer"));
    auto *libLay = new QVBoxLayout(libPage);
    libLay->setContentsMargins(0, 0, 0, 0);
    libLay->setSpacing(8);

    auto *libScroll = new QScrollArea(libPage);
    libScroll->setFixedHeight(54);
    libScroll->setFrameShape(QFrame::NoFrame);
    libScroll->setWidgetResizable(true);
    duoshared::enableHorizontalTouchScroll(libScroll);
    m_libBarWidget = new QWidget(libScroll);
    m_libBarWidget->setObjectName(QStringLiteral("PageContainer"));
    auto *libBarLay = new QHBoxLayout(m_libBarWidget);
    libBarLay->setContentsMargins(0, 2, 0, 2);
    libBarLay->setSpacing(8);
    libScroll->setWidget(m_libBarWidget);
    libLay->addWidget(libScroll);

    auto *filterRow = new QHBoxLayout();
    filterRow->setSpacing(6);
    m_filterAllBtn = new QPushButton(QStringLiteral("All"), libPage);
    m_filterUnfinishedBtn = new QPushButton(QStringLiteral("Unfinished"), libPage);
    m_filterOfflineBtn = new QPushButton(QStringLiteral("Offline"), libPage);
    for (QPushButton *fb : {m_filterAllBtn, m_filterUnfinishedBtn, m_filterOfflineBtn}) {
        fb->setCheckable(true);
        fb->setMinimumHeight(38);
    }
    m_filterAllBtn->setChecked(true);
    auto setFilter = [this](int mode) {
        m_libFilterMode = mode;
        m_filterAllBtn->setChecked(mode == 0);
        m_filterUnfinishedBtn->setChecked(mode == 1);
        m_filterOfflineBtn->setChecked(mode == 2);
        applyLibraryFilter();
    };
    connect(m_filterAllBtn, &QPushButton::clicked, this, [setFilter]() { setFilter(0); });
    connect(m_filterUnfinishedBtn, &QPushButton::clicked, this, [setFilter]() { setFilter(1); });
    connect(m_filterOfflineBtn, &QPushButton::clicked, this, [setFilter]() { setFilter(2); });
    filterRow->addWidget(m_filterAllBtn);
    filterRow->addWidget(m_filterUnfinishedBtn);
    filterRow->addWidget(m_filterOfflineBtn);
    filterRow->addStretch(1);
    libLay->addLayout(filterRow);

    m_libList = new QListWidget(libPage);
    m_libList->setIconSize(QSize(kListCoverSize, kListCoverSize));
    m_libList->setSpacing(4);
    duoshared::enableTouchScroll(m_libList);
    duoshared::attachAlphabetFastScroll(m_libList, QColor(duoshared::appBrand(duoshared::AppId::DuoBooks).accentHex));
    connect(m_libList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_libItems.size())
            showBookDetail(m_libItems[row]);
    });
    libLay->addWidget(m_libList, 1);
    m_leftStack->addWidget(libPage);

    // Left 2: Offline Downloads
    auto *offPage = new QWidget(m_leftStack);
    offPage->setObjectName(QStringLiteral("PageContainer"));
    auto *offLay = new QVBoxLayout(offPage);
    offLay->setContentsMargins(0, 0, 0, 0);
    offLay->setSpacing(8);
    m_offlineStatusLabel = new QLabel(QStringLiteral("Downloads"), offPage);
    m_offlineStatusLabel->setObjectName(QStringLiteral("SectionHeading"));
    offLay->addWidget(m_offlineStatusLabel);
    m_offlineList = new QListWidget(offPage);
    m_offlineList->setIconSize(QSize(kListCoverSize, kListCoverSize));
    m_offlineList->setSpacing(4);
    duoshared::enableTouchScroll(m_offlineList);
    duoshared::attachAlphabetFastScroll(m_offlineList, QColor(duoshared::appBrand(duoshared::AppId::DuoBooks).accentHex));
    connect(m_offlineList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_offlineItems.size())
            showBookDetail(m_offlineItems[row], false);
    });
    offLay->addWidget(m_offlineList, 1);
    m_leftStack->addWidget(offPage);

    // Left 3: Search
    auto *srchPage = new QWidget(m_leftStack);
    srchPage->setObjectName(QStringLiteral("PageContainer"));
    auto *srchLay = new QVBoxLayout(srchPage);
    srchLay->setContentsMargins(0, 0, 0, 0);
    srchLay->setSpacing(8);
    auto *srchRow = new QHBoxLayout();
    srchRow->setSpacing(8);
    m_searchEdit = new QLineEdit(srchPage);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search library..."));
    m_searchOskBtn = new QPushButton(QStringLiteral("⌨"), srchPage);
    m_searchOskBtn->setMinimumSize(54, 48);
    connect(m_searchOskBtn, &QPushButton::clicked, this, [this]() {
        m_searchEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable())
        m_searchOskBtn->hide();
    auto *goBtn = new QPushButton(QStringLiteral("Search"), srchPage);
    goBtn->setObjectName(QStringLiteral("PrimaryButton"));
    goBtn->setMinimumWidth(116);
    auto runSearch = [this]() {
        const QString q = m_searchEdit->text().trimmed();
        if (!q.isEmpty() && !m_activeLibraryId.isEmpty()) {
            duoshared::DuoOskWatcher::hideOsk();
            m_searchItems.clear();
            m_searchList->clear();
            setLoading(true);
            m_client->searchLibrary(m_activeLibraryId, q);
        }
    };
    connect(goBtn, &QPushButton::clicked, this, runSearch);
    connect(m_searchEdit, &QLineEdit::returnPressed, this, runSearch);
    srchRow->addWidget(m_searchEdit, 1);
    srchRow->addWidget(m_searchOskBtn);
    srchRow->addWidget(goBtn);
    srchLay->addLayout(srchRow);

    m_searchList = new QListWidget(srchPage);
    m_searchList->setIconSize(QSize(kListCoverSize, kListCoverSize));
    m_searchList->setSpacing(4);
    duoshared::enableTouchScroll(m_searchList);
    connect(m_searchList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_searchItems.size())
            showBookDetail(m_searchItems[row]);
    });
    srchLay->addWidget(m_searchList, 1);
    m_leftStack->addWidget(srchPage);

    // Left 4: Settings (2 side-by-side cards on 1200x675 Stage: Playback | Display & Account)
    auto *setScroll = new QScrollArea(m_leftStack);
    setScroll->setFrameShape(QFrame::NoFrame);
    setScroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(setScroll);
    auto *setInner = new QWidget(setScroll);
    setInner->setObjectName(QStringLiteral("ScrollContent"));
    auto *setCols = new QHBoxLayout(setInner);
    setCols->setContentsMargins(6, 6, 6, 6);
    setCols->setSpacing(14);

    // Left Card: Playback
    auto *playCard = new QFrame(setInner);
    playCard->setObjectName(QStringLiteral("CardFrame"));
    auto *playLay = new QVBoxLayout(playCard);
    playLay->setContentsMargins(18, 16, 18, 16);
    playLay->setSpacing(12);
    auto *playHeading = new QLabel(QStringLiteral("Playback"), playCard);
    playHeading->setObjectName(QStringLiteral("SectionHeading"));
    playLay->addWidget(playHeading);

    auto *playForm = new QFormLayout();
    playForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    playForm->setSpacing(12);

    m_settingsSpeedCombo = new QComboBox(playCard);
    for (double sp : {0.8, 1.0, 1.25, 1.5, 1.75, 2.0})
        m_settingsSpeedCombo->addItem(QStringLiteral("%1x").arg(sp, 0, 'f', 2), sp);
    duoshared::enableTouchCombo(m_settingsSpeedCombo);
    if (const int idx = m_settingsSpeedCombo->findData(m_cfg.defaultSpeed); idx >= 0)
        m_settingsSpeedCombo->setCurrentIndex(idx);
    else
        m_settingsSpeedCombo->setCurrentIndex(1);
    connect(m_settingsSpeedCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi)
            return;
        m_cfg.defaultSpeed = m_settingsSpeedCombo->currentData().toDouble();
        saveConfig();
    });

    m_settingsSkipBackCombo = new QComboBox(playCard);
    for (int sec : {10, 15, 30, 45})
        m_settingsSkipBackCombo->addItem(QStringLiteral("-%1s").arg(sec), sec);
    duoshared::enableTouchCombo(m_settingsSkipBackCombo);
    if (const int idx = m_settingsSkipBackCombo->findData(m_cfg.skipBackSec); idx >= 0)
        m_settingsSkipBackCombo->setCurrentIndex(idx);
    connect(m_settingsSkipBackCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi)
            return;
        m_cfg.skipBackSec = m_settingsSkipBackCombo->currentData().toInt();
        saveConfig();
    });

    m_settingsSkipFwdCombo = new QComboBox(playCard);
    for (int sec : {15, 30, 45, 60})
        m_settingsSkipFwdCombo->addItem(QStringLiteral("+%1s").arg(sec), sec);
    duoshared::enableTouchCombo(m_settingsSkipFwdCombo);
    if (const int idx = m_settingsSkipFwdCombo->findData(m_cfg.skipFwdSec); idx >= 0)
        m_settingsSkipFwdCombo->setCurrentIndex(idx);
    connect(m_settingsSkipFwdCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi)
            return;
        m_cfg.skipFwdSec = m_settingsSkipFwdCombo->currentData().toInt();
        saveConfig();
    });

    auto *volRow = new QHBoxLayout();
    m_settingsVolSlider = new duoshared::TouchSlider(Qt::Horizontal, playCard);
    m_settingsVolSlider->setRange(0, 100);
    m_settingsVolSlider->setValue(m_cfg.defaultVolume);
    m_settingsVolLabel = new QLabel(QStringLiteral("%1%").arg(m_cfg.defaultVolume), playCard);
    m_settingsVolLabel->setMinimumWidth(52);
    m_settingsVolLabel->setAlignment(Qt::AlignCenter);
    connect(m_settingsVolSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.defaultVolume = val;
        m_settingsVolLabel->setText(QStringLiteral("%1%").arg(val));
        saveConfig();
    });
    volRow->addWidget(m_settingsVolSlider, 1);
    volRow->addWidget(m_settingsVolLabel);

    playForm->addRow(QStringLiteral("Speed"), m_settingsSpeedCombo);
    playForm->addRow(QStringLiteral("Skip Back"), m_settingsSkipBackCombo);
    playForm->addRow(QStringLiteral("Skip Forward"), m_settingsSkipFwdCombo);
    playForm->addRow(QStringLiteral("Volume"), volRow);
    playLay->addLayout(playForm);
    playLay->addStretch(1);

    // Right Card: Display & Account
    auto *acctCard = new QFrame(setInner);
    acctCard->setObjectName(QStringLiteral("CardFrame"));
    auto *acctCardLay = new QVBoxLayout(acctCard);
    acctCardLay->setContentsMargins(18, 16, 18, 16);
    acctCardLay->setSpacing(12);
    auto *acctHeading = new QLabel(QStringLiteral("Display && Account"), acctCard);
    acctHeading->setObjectName(QStringLiteral("SectionHeading"));
    acctCardLay->addWidget(acctHeading);

    auto *acctForm = new QFormLayout();
    acctForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    acctForm->setSpacing(12);

    m_settingsThemeCombo = new QComboBox(acctCard);
    m_settingsThemeCombo->addItem(QStringLiteral("AMOLED Black"), QStringLiteral("amoled"));
    m_settingsThemeCombo->addItem(QStringLiteral("Midnight Slate"), QStringLiteral("midnight"));
    duoshared::enableTouchCombo(m_settingsThemeCombo);
    connect(m_settingsThemeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi)
            return;
        Q_EMIT themeChangeRequested(duoshared::parseThemeMode(m_settingsThemeCombo->currentData().toString()));
    });

    const auto detectedScreens = duoshared::DuoScreenRouter::detectScreens();
    m_screenSummary = detectedScreens.summary;
    m_settingsScreenLabel = new QLabel(
        detectedScreens.dualScreen ? QStringLiteral("Dual Screen") : QStringLiteral("Single Screen"),
        acctCard);
    m_settingsScreenLabel->setObjectName(QStringLiteral("AccentText"));
    m_settingsScreenLabel->setWordWrap(true);

    auto *acctCol = new QVBoxLayout();
    acctCol->setSpacing(10);
    m_settingsAcctLabel = new QLabel(QStringLiteral("Not signed in"), acctCard);
    m_settingsAcctLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_settingsAcctLabel->setWordWrap(true);
    auto *acctBtns = new QHBoxLayout();
    acctBtns->setSpacing(10);
    auto *clearCacheBtn = new QPushButton(QStringLiteral("Clear Cache"), acctCard);
    auto *logoutBtn = new QPushButton(QStringLiteral("Sign Out"), acctCard);
    logoutBtn->setObjectName(QStringLiteral("DangerButton"));
    connect(clearCacheBtn, &QPushButton::clicked, this, [this]() {
        m_client->clearCoverCache();
        fetchOnlineHome();
    });
    connect(logoutBtn, &QPushButton::clicked, this, [this]() {
        m_cfg.token.clear();
        m_cfg.userId.clear();
        saveConfig();

        m_libraries.clear();
        m_activeLibraryId.clear();
        m_libButtons.clear();
        if (auto *ll = qobject_cast<QHBoxLayout *>(m_libBarWidget->layout())) {
            while (ll->count() > 0) {
                auto *it = ll->takeAt(0);
                if (it->widget())
                    it->widget()->deleteLater();
                delete it;
            }
        }
        m_continueItems.clear();
        m_allLibItems.clear();
        m_libItems.clear();
        m_searchItems.clear();
        m_coverTargets.clear();
        m_continueList->clear();
        m_libList->clear();
        m_searchList->clear();
        m_detailChaptersList->clear();
        m_hasSelectedBook = false;
        m_selectedBook = AbsBookItem{};
        m_detailTitleLabel->setText(QStringLiteral("Select an audiobook"));
        m_detailAuthorLabel->clear();
        m_detailMetaLabel->clear();
        m_detailDescLabel->clear();
        m_detailProgBar->setValue(0);
        m_detailProgLabel->clear();
        m_detailCoverLabel->setPixmap(QPixmap());
        m_listenBtn->setEnabled(false);
        m_restartBtn->hide();
        m_offlineBtn->setEnabled(false);
        m_userPill->setText(QStringLiteral("Offline"));
        m_settingsAcctLabel->setText(QStringLiteral("Not signed in"));
        Q_EMIT selectedBookChanged(AbsBookItem{}, false);

        switchLeftTab(0);
        m_rootStack->setCurrentIndex(0);
    });
    acctBtns->addWidget(clearCacheBtn);
    acctBtns->addWidget(logoutBtn);
    acctCol->addWidget(m_settingsAcctLabel);
    acctCol->addLayout(acctBtns);

    acctForm->addRow(QStringLiteral("Appearance"), m_settingsThemeCombo);
    acctForm->addRow(QStringLiteral("Display"), m_settingsScreenLabel);
    acctForm->addRow(QStringLiteral("Account"), acctCol);
    acctCardLay->addLayout(acctForm);
    acctCardLay->addStretch(1);

    m_aboutBtn = new QPushButton(QStringLiteral("About DuoBooks"), acctCard);
    m_aboutBtn->setMinimumHeight(46);
    connect(m_aboutBtn, &QPushButton::clicked, this, &LibraryWindow::showAboutDialog);
    acctCardLay->addWidget(m_aboutBtn);

    setCols->addWidget(playCard, 1);
    setCols->addWidget(acctCard, 1);
    setScroll->setWidget(setInner);
    m_leftStack->addWidget(setScroll);

    // Right Detail Pane
    m_detailPane = new QFrame(page);
    m_detailPane->setObjectName(QStringLiteral("CardFrame"));
    auto *detLay = new QVBoxLayout(m_detailPane);
    detLay->setContentsMargins(16, 16, 16, 16);
    detLay->setSpacing(10);

    auto *topMetaRow = new QHBoxLayout();
    topMetaRow->setSpacing(14);

    m_detailCoverLabel = new QLabel(QStringLiteral("No Cover"), m_detailPane);
    m_detailCoverLabel->setFixedSize(kDetailCoverSize, kDetailCoverSize);
    m_detailCoverLabel->setAlignment(Qt::AlignCenter);
    m_detailCoverLabel->setStyleSheet(QStringLiteral("background-color: #10141C; border: 1px solid #2A3446; border-radius: 12px;"));

    auto *metaCol = new QVBoxLayout();
    metaCol->setSpacing(6);
    m_detailTitleLabel = new QLabel(QStringLiteral("Select an audiobook"), m_detailPane);
    m_detailTitleLabel->setObjectName(QStringLiteral("PageTitle"));
    m_detailTitleLabel->setWordWrap(true);
    m_detailAuthorLabel = new QLabel(m_detailPane);
    m_detailAuthorLabel->setObjectName(QStringLiteral("AccentText"));
    m_detailAuthorLabel->setWordWrap(true);
    m_detailMetaLabel = new QLabel(m_detailPane);
    m_detailMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_detailMetaLabel->setWordWrap(true);
    m_detailProgBar = new QProgressBar(m_detailPane);
    m_detailProgBar->setRange(0, 1000);
    m_detailProgBar->setTextVisible(false);
    m_detailProgBar->setFixedHeight(8);
    m_detailProgLabel = new QLabel(m_detailPane);
    m_detailProgLabel->setObjectName(QStringLiteral("SecondaryText"));

    metaCol->addWidget(m_detailTitleLabel);
    metaCol->addWidget(m_detailAuthorLabel);
    metaCol->addWidget(m_detailMetaLabel);
    metaCol->addStretch(1);
    metaCol->addWidget(m_detailProgBar);
    metaCol->addWidget(m_detailProgLabel);
    topMetaRow->addWidget(m_detailCoverLabel);
    topMetaRow->addLayout(metaCol, 1);
    detLay->addLayout(topMetaRow);

    m_detailDescLabel = new QLabel(m_detailPane);
    m_detailDescLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_detailDescLabel->setWordWrap(true);
    m_detailDescLabel->setMaximumHeight(64);
    detLay->addWidget(m_detailDescLabel);

    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(10);
    m_listenBtn = new QPushButton(QStringLiteral(" Listen"), m_detailPane);
    m_listenBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_listenBtn->setIcon(duoshared::transportIcon(QStringLiteral("play"), 16));
    m_listenBtn->setIconSize(QSize(16, 16));
    m_listenBtn->setEnabled(false);
    connect(m_listenBtn, &QPushButton::clicked, this, [this]() {
        if (m_hasSelectedBook)
            Q_EMIT playRequested(m_selectedBook, -1.0);
    });

    m_restartBtn = new QPushButton(QStringLiteral("↺ Restart"), m_detailPane);
    m_restartBtn->hide();
    connect(m_restartBtn, &QPushButton::clicked, this, [this]() {
        if (m_hasSelectedBook)
            Q_EMIT playRequested(m_selectedBook, 0.0);
    });

    m_offlineBtn = new QPushButton(QStringLiteral("⬇ Download Offline"), m_detailPane);
    m_offlineBtn->setEnabled(false);
    connect(m_offlineBtn, &QPushButton::clicked, this, [this]() {
        if (!m_hasSelectedBook)
            return;
        if (m_selectedBook.isDownloadedOffline) {
            AbsConfigStore::removeOfflineBook(m_selectedBook.id);
            m_selectedBook.isDownloadedOffline = false;
            refreshDownloadsList();
            showBookDetail(m_selectedBook, false);
        } else {
            m_downloadingItemId = m_selectedBook.id;
            m_offlineBtn->setEnabled(false);
            m_offlineBtn->setText(QStringLiteral("Downloading..."));
            m_client->downloadBookOffline(m_selectedBook);
        }
    });

    actRow->addWidget(m_listenBtn, 2);
    actRow->addWidget(m_restartBtn, 1);
    actRow->addWidget(m_offlineBtn, 2);
    detLay->addLayout(actRow);

    auto *chHdr = new QLabel(QStringLiteral("Chapters"), m_detailPane);
    chHdr->setObjectName(QStringLiteral("SectionHeading"));
    detLay->addWidget(chHdr);

    m_detailChaptersList = new QListWidget(m_detailPane);
    duoshared::enableTouchScroll(m_detailChaptersList);
    connect(m_detailChaptersList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        if (!m_hasSelectedBook || !it)
            return;
        if (m_selectedBook.isPodcast) {
            const QString epId = it->data(Qt::UserRole + 1).toString();
            if (!epId.isEmpty()) {
                AbsBookItem chosen = m_selectedBook;
                chosen.activeEpisodeId = epId;
                for (const auto &ep : std::as_const(m_selectedBook.episodes)) {
                    if (ep.id == epId) {
                        chosen.tracks = {ep.track};
                        chosen.durationSec = ep.durationSec;
                        break;
                    }
                }
                Q_EMIT playRequested(chosen, 0.0);
                return;
            }
        }
        Q_EMIT playRequested(m_selectedBook, it->data(Qt::UserRole).toDouble());
    });
    detLay->addWidget(m_detailChaptersList, 1);

    bodyRow->addWidget(m_detailPane, 6);
    lay->addLayout(bodyRow, 1);

    switchLeftTab(0);
    return page;
}

void LibraryWindow::applyTheme(duoshared::ThemeMode mode) {
    m_cfg.themeMode = duoshared::themeModeKey(mode);
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoBooks));
    if (m_oskDockHost)
        m_oskDockHost->applyTheme(mode);
    m_syncingUi = true;
    if (m_loginThemeBtn)
        m_loginThemeBtn->setText(duoshared::themeModeDisplayName(mode));
    if (m_settingsThemeCombo) {
        const int idx = m_settingsThemeCombo->findData(m_cfg.themeMode);
        if (idx >= 0)
            m_settingsThemeCombo->setCurrentIndex(idx);
    }
    m_syncingUi = false;
}

void LibraryWindow::dockInteractiveDeck(QWidget *deckContent) {
    if (!m_oskDockHost || !m_rootStack || !deckContent)
        return;
    if (m_rootStack->currentIndex() != 2)
        m_preMirrorStackIdx = m_rootStack->currentIndex();
    m_oskDockHost->dockWidget(deckContent);
    m_rootStack->setCurrentIndex(2);
}

void LibraryWindow::undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent) {
    if (!m_oskDockHost || !m_rootStack)
        return;
    if (m_oskDockHost->isDocked())
        m_oskDockHost->undockWidget(originalParentLayout, originalParent);
    if (m_rootStack->currentIndex() == 2)
        m_rootStack->setCurrentIndex(m_preMirrorStackIdx == 1 ? 1 : 0);
}

bool LibraryWindow::isDeckDocked() const {
    return m_oskDockHost && m_oskDockHost->isDocked();
}

void LibraryWindow::setScreenSummary(const QString &summary) {
    m_screenSummary = summary;
    if (m_settingsScreenLabel) {
        const bool dual = summary.contains(QStringLiteral("Dual"), Qt::CaseInsensitive);
        m_settingsScreenLabel->setText(dual ? QStringLiteral("Dual Screen") : QStringLiteral("Single Screen"));
    }
}

void LibraryWindow::showAboutDialog() {
    QDialog dlg(this);
    dlg.setObjectName(QStringLiteral("DuoRoot"));
    dlg.setWindowTitle(QStringLiteral("About DuoBooks"));
    dlg.setModal(true);
    dlg.setStyleSheet(duoshared::duoAppStyleSheet(
        duoshared::parseThemeMode(m_cfg.themeMode), duoshared::AppId::DuoBooks));
    dlg.resize(700, 440);

    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(20, 18, 20, 16);
    lay->setSpacing(12);

    auto *hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(12);
    auto *iconLbl = new QLabel(&dlg);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(44, duoshared::AppId::DuoBooks));
    auto *titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    auto *nameLbl = new QLabel(QStringLiteral("DuoBooks"), &dlg);
    nameLbl->setObjectName(QStringLiteral("PageTitle"));
    auto *verLbl = new QLabel(QStringLiteral("Version %1").arg(QStringLiteral(DUOBOOKS_VERSION)), &dlg);
    verLbl->setObjectName(QStringLiteral("AccentText"));
    titleCol->addWidget(nameLbl);
    titleCol->addWidget(verLbl);
    hdrRow->addWidget(iconLbl);
    hdrRow->addLayout(titleCol, 1);
    lay->addLayout(hdrRow);

    auto *summaryLbl = new QLabel(QStringLiteral("Dual-screen audiobook player for Audiobookshelf."), &dlg);
    summaryLbl->setObjectName(QStringLiteral("SecondaryText"));
    summaryLbl->setWordWrap(true);
    lay->addWidget(summaryLbl);

    auto *scroll = new QScrollArea(&dlg);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);

    auto *card = new QFrame(scroll);
    card->setObjectName(QStringLiteral("CardFrame"));
    auto *cardLay = new QVBoxLayout(card);
    cardLay->setContentsMargins(16, 14, 16, 14);
    cardLay->setSpacing(10);

    auto *techHdr = new QLabel(QStringLiteral("Technical Details"), card);
    techHdr->setObjectName(QStringLiteral("SectionHeading"));
    cardLay->addWidget(techHdr);

    auto *form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setSpacing(8);
    auto addDetail = [&](const QString &k, const QString &v) {
        auto *val = new QLabel(v, card);
        val->setObjectName(QStringLiteral("SecondaryText"));
        val->setWordWrap(true);
        form->addRow(k, val);
    };
    addDetail(QStringLiteral("Architecture"), QStringLiteral("Native C++20 · Qt6 (Zero-Electron)"));
    addDetail(QStringLiteral("Audio Engine"), QStringLiteral("libmpv direct audio playback · PipeWire / ALSA"));
    addDetail(QStringLiteral("Library & Sync"), QStringLiteral("Audiobookshelf REST API · Local offline storage (0600 credentials)"));
    addDetail(QStringLiteral("Display Routing"),
              m_screenSummary.isEmpty() ? duoshared::DuoScreenRouter::detectScreens().summary : m_screenSummary);
    addDetail(QStringLiteral("Input & Controls"), QStringLiteral("Touch gestures · Gamepad (/dev/input/js*) · Cinema Dim"));
    cardLay->addLayout(form);
    cardLay->addStretch(1);

    scroll->setWidget(card);
    lay->addWidget(scroll, 1);

    auto *btnRow = new QHBoxLayout();
    btnRow->addStretch(1);
    auto *closeBtn = new QPushButton(QStringLiteral("Close"), &dlg);
    closeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    closeBtn->setMinimumSize(116, 46);
    connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    btnRow->addWidget(closeBtn);
    lay->addLayout(btnRow);

    dlg.exec();
}

void LibraryWindow::switchLeftTab(int idx) {
    m_leftStack->setCurrentIndex(idx);
    m_navContinueBtn->setChecked(idx == 0);
    m_navLibBtn->setChecked(idx == 1);
    m_navDownloadsBtn->setChecked(idx == 2);
    m_navSearchBtn->setChecked(idx == 3);
    m_navSettingsBtn->setChecked(idx == 4);
    m_detailPane->setVisible(idx < 4);
}

void LibraryWindow::autoConnectSavedSession() {
    if (!m_cfg.hasSession())
        return;

    m_serverStatusLabel->setText(QStringLiteral("Signing in..."));
    m_client->authorize();
}

void LibraryWindow::setLoading(bool loading) {
    if (m_loadingBar)
        m_loadingBar->setVisible(loading);
}

void LibraryWindow::applyLibraryFilter() {
    m_libItems.clear();
    if (m_libFilterMode == 0) {
        m_libItems = m_allLibItems;
    } else if (m_libFilterMode == 1) {
        for (const auto &b : std::as_const(m_allLibItems)) {
            const bool done = b.isFinished || (b.durationSec > 4.0 && b.currentTimeSec >= b.durationSec - 1.5);
            if (!done)
                m_libItems.append(b);
        }
    } else {
        for (const auto &b : std::as_const(m_allLibItems)) {
            if (b.isDownloadedOffline)
                m_libItems.append(b);
        }
    }
    populateBookList(m_libList, m_libItems);
}

void LibraryWindow::fetchOnlineHome() {
    if (!m_client->config().hasSession())
        return;
    setLoading(true);
    m_client->refreshUserProgress();
    m_client->fetchLibraries();
    m_client->fetchInProgress();
}

void LibraryWindow::refreshDownloadsList() {
    m_offlineItems = AbsConfigStore::loadOfflineBooks();
    m_offlineStatusLabel->setText(QStringLiteral("Downloads (%1)").arg(m_offlineItems.size()));
    populateBookList(m_offlineList, m_offlineItems);
}

void LibraryWindow::saveConfig() {
    m_client->setConfig(m_cfg);
    AbsConfigStore::save(m_cfg);
    Q_EMIT configChanged(m_cfg);
}

void LibraryWindow::onPingServer() {
    m_loginErrorLabel->hide();
    m_serverStatusLabel->setText(QStringLiteral("Checking server..."));
    m_client->pingServer(m_serverEdit->text());
}

void LibraryWindow::onServerPinged(bool ok, const QString &normalizedUrl, const QString &message) {
    if (!ok) {
        m_serverStatusLabel->setText(QStringLiteral("Cannot reach server: %1").arg(message));
        return;
    }
    m_serverEdit->setText(normalizedUrl);
    m_serverStatusLabel->setText(QStringLiteral("Ready: %1").arg(normalizedUrl));
}

void LibraryWindow::onLogin() {
    m_loginErrorLabel->hide();
    duoshared::DuoOskWatcher::hideOsk();
    const QString url = AbsClient::normalizeUrl(m_serverEdit->text());
    const QString user = m_userEdit->text().trimmed();
    if (url.isEmpty() || user.isEmpty()) {
        m_loginErrorLabel->setText(QStringLiteral("Enter server URL and username"));
        m_loginErrorLabel->show();
        return;
    }
    m_client->login(url, user, m_passEdit->text());
}

void LibraryWindow::onAuthenticated(bool ok,
                                    const QString &userId,
                                    const QString &username,
                                    const QString &token,
                                    const QString &error) {
    if (!ok) {
        if (error.contains(QLatin1String("401")) || error.contains(QLatin1String("403")) ||
            error.contains(QLatin1String("Unauthorized"), Qt::CaseInsensitive)) {
            m_cfg.token.clear();
            m_cfg.userId.clear();
            saveConfig();
            m_rootStack->setCurrentIndex(0);
            m_loginErrorLabel->setText(QStringLiteral("Session expired (%1)").arg(error));
            m_loginErrorLabel->show();
            return;
        }
        if (m_rootStack->currentIndex() == 0) {
            m_loginErrorLabel->setText(QStringLiteral("Sign-in failed: %1").arg(error));
            m_loginErrorLabel->show();
        } else {
            m_offlineStatusLabel->setText(QStringLiteral("Auth error: %1").arg(error));
        }
        return;
    }

    m_loginErrorLabel->hide();
    m_cfg.serverUrl = m_client->config().serverUrl;
    m_cfg.userId = userId;
    m_cfg.username = username;
    m_cfg.token = token;
    saveConfig();

    m_passEdit->clear();
    m_userPill->setText(username);
    m_settingsAcctLabel->setText(QStringLiteral("%1 @ %2").arg(username, m_cfg.serverUrl));
    m_rootStack->setCurrentIndex(1);
    fetchOnlineHome();
}

void LibraryWindow::onLibrariesLoaded(bool ok, const QVector<AbsLibrary> &libs, const QString &error) {
    if (!ok) {
        m_offlineStatusLabel->setText(QStringLiteral("Library load failed: %1").arg(error));
        return;
    }
    m_libraries = libs;
    m_libButtons.clear();
    if (auto *ll = qobject_cast<QHBoxLayout *>(m_libBarWidget->layout())) {
        while (ll->count() > 0) {
            auto *it = ll->takeAt(0);
            if (it->widget())
                it->widget()->deleteLater();
            delete it;
        }
        for (int i = 0; i < m_libraries.size(); ++i) {
            const auto &lib = m_libraries[i];
            auto *btn = new QPushButton(lib.name, m_libBarWidget);
            btn->setCheckable(true);
            btn->setMinimumHeight(46);
            btn->setChecked(i == 0);
            connect(btn, &QPushButton::clicked, this, [this, btn, lib]() {
                for (QPushButton *other : std::as_const(m_libButtons))
                    other->setChecked(other == btn);
                m_activeLibraryId = lib.id;
                m_allLibItems.clear();
                m_libItems.clear();
                m_libList->clear();
                setLoading(true);
                m_client->fetchLibraryItems(lib.id);
            });
            m_libButtons.append(btn);
            ll->addWidget(btn);
        }
        ll->addStretch(1);
    }

    if (!m_libraries.isEmpty()) {
        m_activeLibraryId = m_libraries.first().id;
        setLoading(true);
        m_client->fetchLibraryItems(m_activeLibraryId);
    }
}

void LibraryWindow::onInProgressLoaded(bool ok, const QVector<AbsBookItem> &items, const QString &error) {
    setLoading(false);
    if (!ok) {
        m_offlineStatusLabel->setText(QStringLiteral("Continue load failed: %1").arg(error));
        return;
    }
    m_continueItems = items;
    populateBookList(m_continueList, m_continueItems);
    if (!items.isEmpty() && !m_hasSelectedBook)
        showBookDetail(items.first());
}

void LibraryWindow::onLibraryItemsLoaded(const QString &libraryId,
                                         bool ok,
                                         const QVector<AbsBookItem> &items,
                                         const QString &error) {
    if (libraryId != m_activeLibraryId)
        return;
    setLoading(false);
    if (!ok) {
        m_detailMetaLabel->setText(QStringLiteral("Library load failed: %1").arg(error));
        return;
    }
    m_allLibItems = items;
    applyLibraryFilter();
    if (!m_libItems.isEmpty() && !m_hasSelectedBook)
        showBookDetail(m_libItems.first());
}

void LibraryWindow::onSearchResultsLoaded(bool ok, const QVector<AbsBookItem> &items, const QString &error) {
    setLoading(false);
    if (!ok) {
        m_detailMetaLabel->setText(QStringLiteral("Search failed: %1").arg(error));
        return;
    }
    m_searchItems = items;
    populateBookList(m_searchList, m_searchItems);
}

void LibraryWindow::onBookDetailsLoaded(bool ok, const AbsBookItem &book, const QString &error) {
    if (!ok) {
        m_detailMetaLabel->setText(QStringLiteral("Details load failed: %1").arg(error));
        return;
    }
    if (!m_hasSelectedBook || book.id != m_selectedBook.id)
        return;
    showBookDetail(book, false);
}

void LibraryWindow::populateBookList(QListWidget *list, const QVector<AbsBookItem> &items) {
    for (auto it = m_coverTargets.begin(); it != m_coverTargets.end();) {
        auto &vec = it.value();
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [list](const CoverTarget &t) { return t.list == list; }),
                  vec.end());
        if (vec.isEmpty())
            it = m_coverTargets.erase(it);
        else
            ++it;
    }

    list->clear();
    const QIcon fallback = duoshared::placeholderCoverIcon(kListCoverSize, 8);
    for (int i = 0; i < items.size(); ++i) {
        const auto &b = items[i];
        list->addItem(new QListWidgetItem(fallback, formatBookRowText(b)));
        if (!b.id.isEmpty()) {
            const QString key = QStringLiteral("%1_cover_160").arg(b.id);
            m_coverTargets[key].append(CoverTarget{list, i});
            m_client->requestCover(b.id, 160);
        }
    }
}

void LibraryWindow::onCoverReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (pixmap.isNull())
        return;
    if (cacheKey == m_expectedDetailCoverKey) {
        m_detailCoverLabel->setText(QString());
        m_detailCoverLabel->setPixmap(duoshared::roundedCoverPixmap(pixmap, kDetailCoverSize, 12));
    }
    const auto it = m_coverTargets.constFind(cacheKey);
    if (it == m_coverTargets.constEnd())
        return;
    const QIcon icon(duoshared::roundedCoverPixmap(pixmap, kListCoverSize, 8));
    for (const auto &target : it.value()) {
        if (target.list && target.row >= 0 && target.row < target.list->count()) {
            if (auto *row = target.list->item(target.row))
                row->setIcon(icon);
        }
    }
}

void LibraryWindow::showBookDetail(const AbsBookItem &book, bool fetchExpanded) {
    m_selectedBook = book;
    m_hasSelectedBook = true;

    m_detailTitleLabel->setText(book.title.isEmpty() ? QStringLiteral("Untitled Audiobook") : book.title);
    m_detailAuthorLabel->setText(book.author.isEmpty() ? QStringLiteral("Unknown Author") : book.author);

    QStringList meta;
    if (!book.seriesName.isEmpty())
        meta.append(book.seriesName);
    if (!book.narrator.isEmpty())
        meta.append(QStringLiteral("Narrated by %1").arg(book.narrator));
    if (book.durationSec > 0.0)
        meta.append(duoshared::formatDuration(book.durationSec));
    if (book.numAudioFiles > 0)
        meta.append(QStringLiteral("%1 files").arg(book.numAudioFiles));
    m_detailMetaLabel->setText(meta.join(QStringLiteral(" · ")));

    m_detailDescLabel->setText(book.description);
    m_detailDescLabel->setVisible(!book.description.trimmed().isEmpty());

    const bool atEndOrFinished = book.isFinished ||
                                 (book.durationSec > 4.0 && book.currentTimeSec >= book.durationSec - 1.5);
    if (book.durationSec > 0.0 && book.currentTimeSec > 1.0 && !atEndOrFinished) {
        const int pct = std::clamp(static_cast<int>(std::lround((book.currentTimeSec / book.durationSec) * 1000.0)), 1, 1000);
        m_detailProgBar->setValue(pct);
        m_detailProgLabel->setText(QStringLiteral("Progress: %1 / %2 (%3%)")
                                       .arg(duoshared::formatDuration(book.currentTimeSec),
                                            duoshared::formatDuration(book.durationSec))
                                       .arg(pct / 10));
        m_listenBtn->setText(QStringLiteral(" Resume %1").arg(duoshared::formatDuration(book.currentTimeSec)));
        m_restartBtn->show();
    } else {
        m_detailProgBar->setValue(atEndOrFinished ? 1000 : 0);
        m_detailProgLabel->setText(atEndOrFinished ? QStringLiteral("Finished") : QStringLiteral("Not started"));
        m_listenBtn->setText(atEndOrFinished ? QStringLiteral(" Replay") : QStringLiteral(" Listen"));
        m_restartBtn->hide();
    }
    m_listenBtn->setEnabled(!book.id.isEmpty());

    updateOfflineButtonState();

    m_detailChaptersList->clear();
    if (book.isPodcast && !book.episodes.isEmpty()) {
        for (int i = book.episodes.size() - 1; i >= 0; --i) {
            const auto &ep = book.episodes[i];
            auto *it = new QListWidgetItem(
                QStringLiteral("%1 (%2)").arg(ep.title, duoshared::formatDuration(ep.durationSec)));
            it->setData(Qt::UserRole, 0.0);
            it->setData(Qt::UserRole + 1, ep.id);
            m_detailChaptersList->addItem(it);
        }
    } else {
        for (int i = 0; i < book.chapters.size(); ++i) {
            const auto &ch = book.chapters[i];
            auto *it = new QListWidgetItem(
                QStringLiteral("%1  —  %2").arg(duoshared::formatDuration(ch.startSec), ch.title));
            it->setData(Qt::UserRole, ch.startSec);
            m_detailChaptersList->addItem(it);
        }
    }

    m_detailCoverLabel->setPixmap(QPixmap());
    m_detailCoverLabel->setText(book.title);
    if (!book.id.isEmpty()) {
        m_expectedDetailCoverKey = QStringLiteral("%1_cover_400").arg(book.id);
        m_client->requestCover(book.id, 400);
    }

    Q_EMIT selectedBookChanged(book, true);

    if (fetchExpanded && !book.isDownloadedOffline && m_client->config().hasSession() && book.chapters.isEmpty())
        m_client->fetchBookDetails(book.id);
}

void LibraryWindow::updateOfflineButtonState() {
    if (!m_hasSelectedBook) {
        m_offlineBtn->setEnabled(false);
        return;
    }
    if (m_client->isDownloadingOffline() || !m_downloadingItemId.isEmpty()) {
        m_offlineBtn->setEnabled(false);
        return;
    }
    if (m_selectedBook.isDownloadedOffline) {
        m_offlineBtn->setText(QStringLiteral("🗑 Remove Offline"));
        m_offlineBtn->setEnabled(true);
    } else {
        m_offlineBtn->setText(QStringLiteral("⬇ Download Offline"));
        m_offlineBtn->setEnabled(m_client->config().hasSession());
    }
}

void LibraryWindow::onOfflineDownloadProgress(const QString &itemId, int completedTracks, int totalTracks) {
    if (itemId == m_selectedBook.id)
        m_offlineBtn->setText(QStringLiteral("Downloading %1/%2...").arg(completedTracks).arg(totalTracks));
}

void LibraryWindow::onOfflineDownloadFinished(const QString &itemId, bool ok, const QString &error) {
    if (m_downloadingItemId == itemId)
        m_downloadingItemId.clear();
    refreshDownloadsList();
    if (m_hasSelectedBook && m_selectedBook.id == itemId) {
        if (ok) {
            m_selectedBook.isDownloadedOffline = true;
            m_selectedBook.offlineDir = AbsConfigStore::bookOfflineDir(itemId);
            showBookDetail(m_selectedBook, false);
        } else {
            m_offlineBtn->setText(QStringLiteral("Download Failed: %1").arg(error));
            m_offlineBtn->setEnabled(true);
        }
    }
}

void LibraryWindow::onBookProgressUpdated(const QString &itemId, double currentTimeSec, bool isFinished) {
    auto updateVec = [&](QVector<AbsBookItem> &vec, QListWidget *list) {
        for (int i = 0; i < vec.size(); ++i) {
            if (vec[i].id == itemId) {
                vec[i].currentTimeSec = currentTimeSec;
                vec[i].isFinished = isFinished;
                if (list) {
                    if (auto *row = list->item(i))
                        row->setText(formatBookRowText(vec[i]));
                }
            }
        }
    };
    updateVec(m_continueItems, m_continueList);
    updateVec(m_allLibItems, nullptr);
    updateVec(m_libItems, m_libList);
    updateVec(m_offlineItems, m_offlineList);
    updateVec(m_searchItems, m_searchList);
    if (m_hasSelectedBook && m_selectedBook.id == itemId) {
        m_selectedBook.currentTimeSec = currentTimeSec;
        m_selectedBook.isFinished = isFinished;
        const double dur = m_selectedBook.durationSec;
        const bool atEndOrFinished = isFinished || (dur > 4.0 && currentTimeSec >= dur - 1.5);
        // Update progress bar, label, Resume/Replay button, and Deck preview immediately in place
        if (m_detailProgBar && m_detailProgLabel && m_listenBtn && m_restartBtn) {
            if (dur > 0.5 && currentTimeSec > 1.0 && !atEndOrFinished) {
                const int pctVal = std::clamp(static_cast<int>(std::lround((currentTimeSec / dur) * 1000.0)), 1, 1000);
                m_detailProgBar->setValue(pctVal);
                m_detailProgLabel->setText(QStringLiteral("Progress: %1 / %2 (%3%)")
                                               .arg(duoshared::formatDuration(currentTimeSec),
                                                    duoshared::formatDuration(dur))
                                               .arg(pctVal / 10));
                m_listenBtn->setText(QStringLiteral(" Resume %1").arg(duoshared::formatDuration(currentTimeSec)));
                m_restartBtn->show();
            } else {
                m_detailProgBar->setValue(atEndOrFinished ? 1000 : 0);
                m_detailProgLabel->setText(atEndOrFinished ? QStringLiteral("Finished") : QStringLiteral("Not started"));
                m_listenBtn->setText(atEndOrFinished ? QStringLiteral(" Replay") : QStringLiteral(" Listen"));
                m_restartBtn->hide();
            }
        }
        Q_EMIT selectedBookChanged(m_selectedBook, true);
    }
}

void LibraryWindow::closeEvent(QCloseEvent *event) {
    Q_EMIT quitRequested();
    QWidget::closeEvent(event);
}

// ============================================================================
// Bottom Screen: PlayerWindow (DP-1)
// ============================================================================

PlayerWindow::PlayerWindow(AbsClient *client, LibraryWindow *libraryWin, QWidget *parent)
    : QWidget(parent),
      m_client(client),
      m_libraryWin(libraryWin),
      m_audio(new duoshared::DuoMpvAudio(this)),
      m_gamepad(new duoshared::DuoGamepad(this)) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoBooks Player"));
    m_cfg = m_client ? m_client->config() : AbsConfigStore::load();

    buildUi();
    setThemeMode(duoshared::parseThemeMode(m_cfg.themeMode), false);
    qApp->installEventFilter(this);

    m_syncTimer = new QTimer(this);
    m_syncTimer->setInterval(15000);
    connect(m_syncTimer, &QTimer::timeout, this, [this]() { flushProgressSync(false); });

    m_switchTimeoutTimer = new QTimer(this);
    m_switchTimeoutTimer->setSingleShot(true);
    m_switchTimeoutTimer->setInterval(1500);
    connect(m_switchTimeoutTimer, &QTimer::timeout, this, [this]() {
        m_switchingTrack = false;
    });

    m_sleepTimer = new QTimer(this);
    m_sleepTimer->setInterval(1000);
    connect(m_sleepTimer, &QTimer::timeout, this, [this]() {
        if (!m_hasActiveSession || m_sleepModeMinutes <= 0)
            return;
        if (!m_audio->isPaused()) {
            m_sleepRemainingSec = std::max(0, m_sleepRemainingSec - 1);
            if (m_sleepRemainingSec == 0) {
                m_audio->setPaused(true);
                setSleepTimerMode(0);
                m_sleepStatusLabel->setText(QStringLiteral("Paused by timer"));
            }
        }
        updateTelemetry();
    });

    m_deviceTimer = new QTimer(this);
    m_deviceTimer->setInterval(5000);
    connect(m_deviceTimer, &QTimer::timeout, this, &PlayerWindow::updateTelemetry);
    m_deviceTimer->start();
    updateTelemetry();

    m_oskWatcher = new duoshared::DuoOskWatcher(this);
    m_oskWatcher->attachBottomWindow(this);
    connect(m_oskWatcher, &duoshared::DuoOskWatcher::keyboardVisibilityChanged, this, [this](bool) {
        syncOskMirror();
    });
    if (m_bmNoteEdit)
        connect(m_bmNoteEdit, &QLineEdit::textChanged, this, [this]() { syncOskMirror(); });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *) {
        if (m_oskWatcher && m_oskWatcher->isKeyboardOpen())
            syncOskMirror();
    });

    if (m_libraryWin) {
        connect(m_libraryWin, &LibraryWindow::themeChangeRequested, this, [this](duoshared::ThemeMode mode) {
            setThemeMode(mode, true);
        });
        connect(m_libraryWin, &LibraryWindow::configChanged, this, &PlayerWindow::onConfigChanged);
        connect(m_libraryWin, &LibraryWindow::gestureVolumeRequested, this, [this](int pct) {
            if (m_volSlider)
                m_volSlider->setValue(std::clamp(pct, 0, 100));
        });
        if (auto *gf = m_libraryWin->gestureFilter())
            gf->setVolumeGetter([this]() { return m_volSlider ? m_volSlider->value() : 100; });
    }

    if (m_client) {
        connect(m_client, &AbsClient::playSessionStarted, this, &PlayerWindow::onPlaySessionStarted);
        connect(m_client, &AbsClient::bookmarkCreated, this, &PlayerWindow::onBookmarkCreated);
        connect(m_client, &AbsClient::bookmarkDeleted, this, &PlayerWindow::onBookmarkDeleted);
        connect(m_client, &AbsClient::offlineDownloadProgress, this, [this](const QString &itemId, int done, int total) {
            if (m_idleOfflineBtn && m_hasPreviewBook && m_previewBook.id == itemId) {
                m_idleOfflineBtn->setEnabled(false);
                m_idleOfflineBtn->setText(QStringLiteral("%1/%2...").arg(done).arg(total));
            }
        });
        connect(m_client, &AbsClient::offlineDownloadFinished, this, [this](const QString &itemId, bool ok, const QString &) {
            if (!m_idleOfflineBtn)
                return;
            if (m_hasPreviewBook && m_previewBook.id == itemId) {
                if (ok) {
                    m_previewBook.isDownloadedOffline = true;
                    m_idleOfflineBtn->setEnabled(false);
                    m_idleOfflineBtn->setText(QStringLiteral("Offline Ready"));
                } else {
                    m_idleOfflineBtn->setEnabled(m_client->config().hasSession());
                    m_idleOfflineBtn->setText(QStringLiteral("⬇ Offline"));
                }
            } else if (m_hasPreviewBook) {
                m_idleOfflineBtn->setEnabled(!m_previewBook.isDownloadedOffline && m_client->config().hasSession());
            }
        });
    }

    connect(m_audio, &duoshared::DuoMpvAudio::positionChanged, this, &PlayerWindow::onAudioPositionChanged);
    connect(m_audio, &duoshared::DuoMpvAudio::durationChanged, this, &PlayerWindow::onAudioDurationChanged);
    connect(m_audio, &duoshared::DuoMpvAudio::pauseChanged, this, &PlayerWindow::onAudioPauseChanged);
    connect(m_audio, &duoshared::DuoMpvAudio::bufferingChanged, this, &PlayerWindow::onAudioBufferingChanged);
    connect(m_audio, &duoshared::DuoMpvAudio::volumeChanged, this, &PlayerWindow::onAudioVolumeChanged);
    connect(m_audio, &duoshared::DuoMpvAudio::speedChanged, this, &PlayerWindow::onAudioSpeedChanged);
    connect(m_audio, &duoshared::DuoMpvAudio::trackEnded, this, &PlayerWindow::onAudioTrackEnded);
    connect(m_audio, &duoshared::DuoMpvAudio::playbackError, this, &PlayerWindow::onAudioError);

    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button btn) {
        using B = duoshared::DuoGamepad::Button;
        if (!m_hasActiveSession) {
            if (btn == B::South && m_hasPreviewBook && m_stack->currentIndex() == 0)
                startBookPlayback(m_previewBook, -1.0);
            return;
        }
        switch (btn) {
        case B::L1: stepChapter(-1); break;
        case B::R1: stepChapter(1); break;
        case B::South: m_playPauseBtn->click(); break;
        case B::DpadLeft: seekToGlobalTime(m_currentGlobalPos - m_cfg.skipBackSec); break;
        case B::DpadRight: seekToGlobalTime(m_currentGlobalPos + m_cfg.skipFwdSec); break;
        default: break;
        }
    });
}

void PlayerWindow::buildUi() {
    m_rootLayout = new QVBoxLayout(this);
    m_rootLayout->setContentsMargins(0, 0, 0, 0);
    m_rootLayout->setSpacing(0);

    m_oskPlaceholder = new duoshared::DuoOskDeckPlaceholder(QStringLiteral("DuoBooks"), this);
    m_oskPlaceholder->hide();
    m_rootLayout->addWidget(m_oskPlaceholder);

    m_stack = new QStackedWidget(this);
    m_rootLayout->addWidget(m_stack, 1);
    m_stack->addWidget(createIdlePage());
    m_stack->addWidget(createPlayerPage());

    m_dimOverlay = new duoshared::CinemaDimOverlay(this);
    m_dimOverlay->setAccentColor(duoshared::appBrand(duoshared::AppId::DuoBooks).accentHex);
    connect(m_dimOverlay, &duoshared::CinemaDimOverlay::wakeRequested, this, [this]() {
        m_dimOverlay->hide();
    });

    m_stack->setCurrentIndex(0);
}

QWidget *PlayerWindow::createIdlePage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(16, 12, 16, 12);
    lay->setSpacing(12);

    auto *topRow = new QHBoxLayout();
    auto *title = new QLabel(QStringLiteral("DuoBooks"), page);
    title->setObjectName(QStringLiteral("PageTitle"));

    m_idleStatusPill = new QLabel(QStringLiteral("Ready"), page);
    m_idleStatusPill->setObjectName(QStringLiteral("UserPill"));

    m_idleThemeBtn = new QPushButton(QStringLiteral("AMOLED Black"), page);
    m_idleThemeBtn->setMinimumWidth(140);
    connect(m_idleThemeBtn, &QPushButton::clicked, this, [this]() {
        const auto next = (duoshared::parseThemeMode(m_cfg.themeMode) == duoshared::ThemeMode::Amoled)
                              ? duoshared::ThemeMode::Midnight
                              : duoshared::ThemeMode::Amoled;
        setThemeMode(next, true);
    });

    topRow->addWidget(title, 1);
    topRow->addWidget(m_idleStatusPill);
    topRow->addWidget(m_idleThemeBtn);
    lay->addLayout(topRow);

    auto *card = new QFrame(page);
    card->setObjectName(QStringLiteral("CardFrame"));
    auto *cLay = new QVBoxLayout(card);
    cLay->setContentsMargins(18, 18, 18, 18);
    cLay->setSpacing(10);

    m_idleTitleLabel = new QLabel(QStringLiteral("No Audiobook Selected"), card);
    m_idleTitleLabel->setObjectName(QStringLiteral("PlayTitle"));
    m_idleTitleLabel->setWordWrap(true);

    m_idleAuthorLabel = new QLabel(QString(), card);
    m_idleAuthorLabel->setObjectName(QStringLiteral("AccentText"));
    m_idleAuthorLabel->setWordWrap(true);

    m_idleMetaLabel = new QLabel(card);
    m_idleMetaLabel->setObjectName(QStringLiteral("SecondaryText"));

    m_idleProgBar = new QProgressBar(card);
    m_idleProgBar->setRange(0, 1000);
    m_idleProgBar->setTextVisible(false);
    m_idleProgBar->setFixedHeight(8);
    m_idleProgLabel = new QLabel(card);
    m_idleProgLabel->setObjectName(QStringLiteral("SecondaryText"));

    auto *btnsRow = new QHBoxLayout();
    btnsRow->setSpacing(10);
    m_idleListenBtn = new QPushButton(QStringLiteral(" Listen"), card);
    m_idleListenBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_idleListenBtn->setIcon(duoshared::transportIcon(QStringLiteral("play"), 18));
    m_idleListenBtn->setIconSize(QSize(18, 18));
    m_idleListenBtn->setMinimumHeight(54);
    m_idleListenBtn->setEnabled(false);
    connect(m_idleListenBtn, &QPushButton::clicked, this, [this]() {
        if (m_hasPreviewBook)
            startBookPlayback(m_previewBook, -1.0);
    });

    m_idleRestartBtn = new QPushButton(QStringLiteral("↺ Restart"), card);
    m_idleRestartBtn->setMinimumHeight(54);
    m_idleRestartBtn->hide();
    connect(m_idleRestartBtn, &QPushButton::clicked, this, [this]() {
        if (m_hasPreviewBook)
            startBookPlayback(m_previewBook, 0.0);
    });

    m_idleOfflineBtn = new QPushButton(QStringLiteral("⬇ Offline"), card);
    m_idleOfflineBtn->setMinimumHeight(54);
    m_idleOfflineBtn->setEnabled(false);
    connect(m_idleOfflineBtn, &QPushButton::clicked, this, [this]() {
        if (m_hasPreviewBook && !m_previewBook.isDownloadedOffline && !m_client->isDownloadingOffline()) {
            m_idleOfflineBtn->setEnabled(false);
            m_idleOfflineBtn->setText(QStringLiteral("Starting..."));
            m_client->downloadBookOffline(m_previewBook);
        }
    });

    btnsRow->addWidget(m_idleListenBtn, 2);
    btnsRow->addWidget(m_idleRestartBtn, 1);
    btnsRow->addWidget(m_idleOfflineBtn, 1);

    cLay->addWidget(m_idleTitleLabel);
    cLay->addWidget(m_idleAuthorLabel);
    cLay->addWidget(m_idleMetaLabel);
    cLay->addStretch(1);
    cLay->addWidget(m_idleProgBar);
    cLay->addWidget(m_idleProgLabel);
    cLay->addLayout(btnsRow);
    lay->addWidget(card, 1);

    return page;
}

QWidget *PlayerWindow::createPlayerPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(12, 8, 12, 8);
    lay->setSpacing(8);

    // Header Row
    auto *hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(10);
    auto *titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    m_playTitleLabel = new QLabel(QStringLiteral("Now Playing"), page);
    m_playTitleLabel->setObjectName(QStringLiteral("PlayTitle"));
    m_playTitleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_playChapterLabel = new QLabel(QStringLiteral("Loading..."), page);
    m_playChapterLabel->setObjectName(QStringLiteral("PlayStats"));
    m_playChapterLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    titleCol->addWidget(m_playTitleLabel);
    titleCol->addWidget(m_playChapterLabel);

    m_deviceStatusLabel = new QLabel(page);
    m_deviceStatusLabel->setObjectName(QStringLiteral("DeviceStatus"));

    auto *bgBtn = new QPushButton(QStringLiteral("🌙 Bg"), page);
    bgBtn->setMinimumWidth(78);
    connect(bgBtn, &QPushButton::clicked, this, [this]() {
        if (duoshared::enterBackgroundAudioPlay(
                QStringLiteral("DuoBooks"), m_session.book.title, m_libraryWin, this, true)) {
            syncAudioPowerFlag();
        }
    });

    auto *dimBtn = new QPushButton(QStringLiteral("Cinema Dim"), page);
    dimBtn->setMinimumWidth(114);
    connect(dimBtn, &QPushButton::clicked, this, [this]() {
        updateDimDetails();
        m_dimOverlay->setGeometry(rect());
        m_dimOverlay->show();
        m_dimOverlay->raise();
        m_dimOverlay->setFocus();
    });

    auto *stopBtn = new QPushButton(QStringLiteral(" Stop"), page);
    stopBtn->setObjectName(QStringLiteral("DangerButton"));
    stopBtn->setIcon(duoshared::transportIcon(QStringLiteral("stop"), 16));
    stopBtn->setIconSize(QSize(16, 16));
    stopBtn->setMinimumWidth(88);
    connect(stopBtn, &QPushButton::clicked, this, &PlayerWindow::shutdownPlayback);

    hdrRow->addLayout(titleCol, 1);
    hdrRow->addWidget(m_deviceStatusLabel);
    hdrRow->addWidget(bgBtn);
    hdrRow->addWidget(dimBtn);
    hdrRow->addWidget(stopBtn);
    lay->addLayout(hdrRow);

    // Seekbar Row
    auto *seekRow = new QHBoxLayout();
    seekRow->setSpacing(10);
    m_elapsedLabel = new QLabel(QStringLiteral("00:00"), page);
    m_elapsedLabel->setFixedWidth(72);
    m_elapsedLabel->setAlignment(Qt::AlignCenter);

    m_seekSlider = new duoshared::TouchSlider(Qt::Horizontal, page);
    m_seekSlider->setRange(0, 0);
    connect(m_seekSlider, &QSlider::sliderMoved, this, [this](int val) {
        m_elapsedLabel->setText(duoshared::formatDuration(static_cast<double>(val)));
    });
    connect(m_seekSlider, &QSlider::sliderReleased, this, [this]() {
        seekToGlobalTime(static_cast<double>(m_seekSlider->value()));
    });

    m_durationLabel = new QLabel(QStringLiteral("00:00"), page);
    m_durationLabel->setFixedWidth(76);
    m_durationLabel->setAlignment(Qt::AlignCenter);

    seekRow->addWidget(m_elapsedLabel);
    seekRow->addWidget(m_seekSlider, 1);
    seekRow->addWidget(m_durationLabel);
    lay->addLayout(seekRow);

    // Transport Row (5 clean, generous touch buttons — no duplicate +30s/-30s)
    auto *transRow = new QHBoxLayout();
    transRow->setSpacing(10);
    m_prevChBtn = new QPushButton(QStringLiteral("⏮ Ch"), page);
    m_backSkipBtn = new QPushButton(QStringLiteral("-%1s").arg(m_cfg.skipBackSec), page);
    m_playPauseBtn = new QPushButton(page);
    m_playPauseBtn->setObjectName(QStringLiteral("TransportPlayButton"));
    m_playPauseBtn->setMinimumWidth(164);
    setPlayPauseButtonState(true);
    m_fwdSkipBtn = new QPushButton(QStringLiteral("+%1s").arg(m_cfg.skipFwdSec), page);
    m_nextChBtn = new QPushButton(QStringLiteral("Ch ⏭"), page);

    for (QPushButton *b : {m_prevChBtn, m_backSkipBtn, m_fwdSkipBtn, m_nextChBtn}) {
        b->setObjectName(QStringLiteral("TransportButton"));
        b->setMinimumWidth(88);
    }

    connect(m_prevChBtn, &QPushButton::clicked, this, [this]() { stepChapter(-1); });
    connect(m_backSkipBtn, &QPushButton::clicked, this, [this]() { seekToGlobalTime(m_currentGlobalPos - m_cfg.skipBackSec); });
    connect(m_playPauseBtn, &QPushButton::clicked, this, [this]() {
        if (m_sessionEnded) {
            beginSessionPlayback(m_session, 0.0);
        } else {
            m_audio->togglePause();
        }
    });
    connect(m_fwdSkipBtn, &QPushButton::clicked, this, [this]() { seekToGlobalTime(m_currentGlobalPos + m_cfg.skipFwdSec); });
    connect(m_nextChBtn, &QPushButton::clicked, this, [this]() { stepChapter(1); });

    transRow->addWidget(m_prevChBtn, 1);
    transRow->addWidget(m_backSkipBtn, 1);
    transRow->addWidget(m_playPauseBtn, 2);
    transRow->addWidget(m_fwdSkipBtn, 1);
    transRow->addWidget(m_nextChBtn, 1);
    lay->addLayout(transRow);

    // Bottom Player Tabs
    auto *tabs = new QTabWidget(page);
    tabs->tabBar()->setExpanding(true);
    lay->addWidget(tabs, 1);

    // Tab 0: Chapters
    auto *chTab = new QWidget(tabs);
    chTab->setObjectName(QStringLiteral("ScrollContent"));
    auto *chLay = new QVBoxLayout(chTab);
    chLay->setContentsMargins(10, 8, 10, 8);
    m_chaptersList = new QListWidget(chTab);
    duoshared::enableTouchScroll(m_chaptersList);
    connect(m_chaptersList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        if (it)
            seekToGlobalTime(it->data(Qt::UserRole).toDouble());
    });
    chLay->addWidget(m_chaptersList, 1);
    tabs->addTab(chTab, QStringLiteral("Chapters"));

    // Tab 1: Bookmarks & Speed
    auto *bmTab = new QWidget(tabs);
    bmTab->setObjectName(QStringLiteral("ScrollContent"));
    auto *bmLay = new QVBoxLayout(bmTab);
    bmLay->setContentsMargins(10, 8, 10, 8);
    bmLay->setSpacing(8);

    auto *bmAddRow = new QHBoxLayout();
    bmAddRow->setSpacing(8);
    m_bmNoteEdit = new QLineEdit(bmTab);
    m_bmNoteEdit->setPlaceholderText(QStringLiteral("Bookmark note"));
    m_bmOskBtn = new QPushButton(QStringLiteral("⌨"), bmTab);
    m_bmOskBtn->setMinimumSize(50, 44);
    connect(m_bmOskBtn, &QPushButton::clicked, this, [this]() {
        m_bmNoteEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable())
        m_bmOskBtn->hide();
    m_addBmBtn = new QPushButton(QStringLiteral("+ Bookmark"), bmTab);
    m_addBmBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_addBmBtn->setMinimumWidth(164);
    m_delBmBtn = new QPushButton(QStringLiteral("Delete"), bmTab);
    m_delBmBtn->setObjectName(QStringLiteral("DangerButton"));
    m_delBmBtn->setMinimumWidth(92);
    connect(m_addBmBtn, &QPushButton::clicked, this, [this]() {
        if (!m_hasActiveSession)
            return;
        QString note = m_bmNoteEdit->text().trimmed();
        if (note.isEmpty())
            note = QStringLiteral("At %1").arg(duoshared::formatDuration(m_currentGlobalPos));
        m_bmNoteEdit->clear();
        duoshared::DuoOskWatcher::hideOsk();
        if (!m_session.isOffline && !m_session.isLocalTest && m_client->config().hasSession()) {
            m_client->createBookmark(m_session.itemId, m_currentGlobalPos, note);
        } else {
            AbsBookmark bm;
            bm.libraryItemId = m_session.itemId;
            bm.title = note;
            bm.timeSec = std::round(m_currentGlobalPos);
            bm.rawTimeStr = QString::number(static_cast<qint64>(bm.timeSec));
            bm.createdAtMs = QDateTime::currentMSecsSinceEpoch();
            m_session.book.bookmarks.erase(
                std::remove_if(m_session.book.bookmarks.begin(), m_session.book.bookmarks.end(),
                               [&bm](const AbsBookmark &ex) { return std::abs(ex.timeSec - bm.timeSec) < 0.5; }),
                m_session.book.bookmarks.end());
            m_session.book.bookmarks.append(bm);
            if (m_session.isOffline)
                AbsConfigStore::saveOfflineBook(m_session.book);
            refreshBookmarkList();
        }
    });
    connect(m_delBmBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_bookmarksList->currentRow();
        if (r < 0 || r >= m_session.book.bookmarks.size())
            return;
        const double ts = m_session.book.bookmarks[r].timeSec;
        const QString rawTs = m_session.book.bookmarks[r].rawTimeStr;
        if (!m_session.isOffline && !m_session.isLocalTest && m_client->config().hasSession()) {
            m_client->deleteBookmark(m_session.itemId, ts, rawTs);
        } else {
            m_session.book.bookmarks.removeAt(r);
            if (m_session.isOffline)
                AbsConfigStore::saveOfflineBook(m_session.book);
            refreshBookmarkList();
        }
    });
    bmAddRow->addWidget(m_bmNoteEdit, 1);
    bmAddRow->addWidget(m_bmOskBtn);
    bmAddRow->addWidget(m_addBmBtn);
    bmAddRow->addWidget(m_delBmBtn);
    bmLay->addLayout(bmAddRow);

    m_bookmarksList = new QListWidget(bmTab);
    duoshared::enableTouchScroll(m_bookmarksList);
    connect(m_bookmarksList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        if (it)
            seekToGlobalTime(it->data(Qt::UserRole).toDouble());
    });
    bmLay->addWidget(m_bookmarksList, 1);

    auto *spdRow = new QHBoxLayout();
    spdRow->setSpacing(6);
    auto *spdLbl = new QLabel(QStringLiteral("Speed"), bmTab);
    spdLbl->setObjectName(QStringLiteral("SectionHeading"));
    spdRow->addWidget(spdLbl);
    m_speedBtns.clear();
    for (double sp : {0.8, 1.0, 1.25, 1.5, 1.75, 2.0}) {
        auto *sb = new QPushButton(QStringLiteral("%1x").arg(sp), bmTab);
        sb->setCheckable(true);
        sb->setChecked(std::abs(sp - m_cfg.defaultSpeed) < 0.05);
        connect(sb, &QPushButton::clicked, this, [this, sp]() {
            for (const auto &pair : std::as_const(m_speedBtns))
                pair.second->setChecked(std::abs(pair.first - sp) < 0.05);
            m_audio->setSpeed(sp);
        });
        m_speedBtns.append(qMakePair(sp, sb));
        spdRow->addWidget(sb, 1);
    }
    bmLay->addLayout(spdRow);
    tabs->addTab(bmTab, QStringLiteral("Bookmarks && Speed"));

    // Tab 2: Controls & Sleep
    auto *ctrlScroll = new QScrollArea(tabs);
    ctrlScroll->setFrameShape(QFrame::NoFrame);
    ctrlScroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(ctrlScroll);
    auto *ctrlTab = new QWidget(ctrlScroll);
    ctrlTab->setObjectName(QStringLiteral("ScrollContent"));
    auto *cForm = new QFormLayout(ctrlTab);
    cForm->setContentsMargins(10, 8, 10, 8);
    cForm->setSpacing(8);

    auto *volRow = new QHBoxLayout();
    m_volSlider = new duoshared::TouchSlider(Qt::Horizontal, ctrlTab);
    m_volSlider->setRange(0, 100);
    m_volSlider->setValue(m_cfg.defaultVolume);
    m_volValueLabel = new QLabel(QStringLiteral("%1%").arg(m_cfg.defaultVolume), ctrlTab);
    m_volValueLabel->setFixedWidth(50);
    m_volValueLabel->setAlignment(Qt::AlignCenter);
    m_muteBtn = new QPushButton(QStringLiteral("Mute"), ctrlTab);
    m_muteBtn->setCheckable(true);
    m_muteBtn->setMinimumWidth(92);
    connect(m_volSlider, &QSlider::valueChanged, this, [this](int v) {
        if (!m_syncingControls)
            m_audio->setVolume(v);
        m_volValueLabel->setText(QStringLiteral("%1%").arg(v));
    });
    connect(m_muteBtn, &QPushButton::clicked, this, [this](bool checked) {
        m_muted = checked;
        if (checked) {
            m_preMuteVol = m_volSlider->value();
            m_audio->setVolume(0);
        } else {
            m_audio->setVolume(m_preMuteVol > 0 ? m_preMuteVol : 80);
        }
    });
    volRow->addWidget(m_volSlider, 1);
    volRow->addWidget(m_volValueLabel);
    volRow->addWidget(m_muteBtn);

    auto *sleepRow = new QHBoxLayout();
    sleepRow->setSpacing(6);
    m_sleepBtns.clear();
    const QList<QPair<int, QString>> sleepOpts = {
        {0, QStringLiteral("Off")},
        {15, QStringLiteral("15m")},
        {30, QStringLiteral("30m")},
        {45, QStringLiteral("45m")},
        {60, QStringLiteral("60m")},
        {-1, QStringLiteral("End Ch")},
    };
    for (const auto &opt : sleepOpts) {
        auto *sb = new QPushButton(opt.second, ctrlTab);
        sb->setCheckable(true);
        sb->setChecked(opt.first == 0);
        connect(sb, &QPushButton::clicked, this, [this, mode = opt.first]() {
            setSleepTimerMode(mode);
        });
        m_sleepBtns.append(qMakePair(opt.first, sb));
        sleepRow->addWidget(sb, 1);
    }

    m_sleepStatusLabel = new QLabel(QStringLiteral("Off"), ctrlTab);
    m_sleepStatusLabel->setObjectName(QStringLiteral("AccentText"));

    auto *themeRow = new QHBoxLayout();
    themeRow->setSpacing(8);
    m_playAmoledBtn = new QPushButton(QStringLiteral("AMOLED Black"), ctrlTab);
    m_playMidnightBtn = new QPushButton(QStringLiteral("Midnight Slate"), ctrlTab);
    m_playAmoledBtn->setCheckable(true);
    m_playMidnightBtn->setCheckable(true);
    connect(m_playAmoledBtn, &QPushButton::clicked, this, [this]() {
        setThemeMode(duoshared::ThemeMode::Amoled, true);
    });
    connect(m_playMidnightBtn, &QPushButton::clicked, this, [this]() {
        setThemeMode(duoshared::ThemeMode::Midnight, true);
    });
    themeRow->addWidget(m_playAmoledBtn, 1);
    themeRow->addWidget(m_playMidnightBtn, 1);

    cForm->addRow(QStringLiteral("Volume"), volRow);
    cForm->addRow(QStringLiteral("Sleep Timer"), sleepRow);
    cForm->addRow(QStringLiteral("Status"), m_sleepStatusLabel);
    cForm->addRow(QStringLiteral("Theme"), themeRow);
    ctrlScroll->setWidget(ctrlTab);
    tabs->addTab(ctrlScroll, QStringLiteral("Controls && Sleep"));

    return page;
}

void PlayerWindow::applyTheme(duoshared::ThemeMode mode) {
    m_cfg.themeMode = duoshared::themeModeKey(mode);
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoBooks));
    if (m_idleThemeBtn)
        m_idleThemeBtn->setText(duoshared::themeModeDisplayName(mode));
    if (m_playAmoledBtn && m_playMidnightBtn) {
        m_playAmoledBtn->setChecked(mode == duoshared::ThemeMode::Amoled);
        m_playMidnightBtn->setChecked(mode == duoshared::ThemeMode::Midnight);
    }
}

void PlayerWindow::setThemeMode(duoshared::ThemeMode mode, bool persist) {
    m_cfg.themeMode = duoshared::themeModeKey(mode);
    applyTheme(mode);
    if (m_libraryWin)
        m_libraryWin->applyTheme(mode);
    if (persist) {
        AbsConfig c = m_client->config();
        c.themeMode = m_cfg.themeMode;
        m_client->setConfig(c);
        AbsConfigStore::save(c);
    }
}

void PlayerWindow::onSelectedBookChanged(const AbsBookItem &book, bool hasSelection) {
    m_previewBook = book;
    m_hasPreviewBook = hasSelection;
    if (!hasSelection) {
        m_idleTitleLabel->setText(QStringLiteral("No Audiobook Selected"));
        m_idleAuthorLabel->clear();
        m_idleMetaLabel->clear();
        m_idleProgBar->setValue(0);
        m_idleProgLabel->clear();
        m_idleListenBtn->setEnabled(false);
        m_idleRestartBtn->hide();
        m_idleOfflineBtn->setEnabled(false);
        return;
    }

    m_idleTitleLabel->setText(book.title);
    m_idleAuthorLabel->setText(book.author.isEmpty() ? QStringLiteral("Unknown Author") : book.author);
    m_idleMetaLabel->setText(QStringLiteral("%1 · %2 chapters · %3")
                                 .arg(duoshared::formatDuration(book.durationSec))
                                 .arg(book.chapters.size())
                                 .arg(book.isDownloadedOffline ? QStringLiteral("Saved Offline") : QStringLiteral("Online")));
    const bool atEndOrFinished = book.isFinished ||
                                 (book.durationSec > 4.0 && book.currentTimeSec >= book.durationSec - 1.5);
    if (book.durationSec > 0.0 && book.currentTimeSec > 1.0 && !atEndOrFinished) {
        const int pct = std::clamp(static_cast<int>(std::lround((book.currentTimeSec / book.durationSec) * 1000.0)), 1, 1000);
        m_idleProgBar->setValue(pct);
        m_idleProgLabel->setText(QStringLiteral("Resume from %1").arg(duoshared::formatDuration(book.currentTimeSec)));
        m_idleListenBtn->setText(QStringLiteral(" Resume %1").arg(duoshared::formatDuration(book.currentTimeSec)));
        m_idleRestartBtn->show();
    } else {
        m_idleProgBar->setValue(atEndOrFinished ? 1000 : 0);
        m_idleProgLabel->setText(atEndOrFinished ? QStringLiteral("Finished") : QStringLiteral("Ready to listen"));
        m_idleListenBtn->setText(atEndOrFinished ? QStringLiteral(" Replay") : QStringLiteral(" Listen"));
        m_idleRestartBtn->hide();
    }
    m_idleListenBtn->setEnabled(true);
    const bool dlBusy = m_client->isDownloadingOffline();
    m_idleOfflineBtn->setEnabled(!book.isDownloadedOffline && !dlBusy && m_client->config().hasSession());
    m_idleOfflineBtn->setText(book.isDownloadedOffline
                                  ? QStringLiteral("Offline Ready")
                                  : (dlBusy ? QStringLiteral("Busy...") : QStringLiteral("⬇ Offline")));
}

void PlayerWindow::onConfigChanged(const AbsConfig &cfg) {
    m_cfg = cfg;
    if (m_backSkipBtn)
        m_backSkipBtn->setText(QStringLiteral("-%1s").arg(m_cfg.skipBackSec));
    if (m_fwdSkipBtn)
        m_fwdSkipBtn->setText(QStringLiteral("+%1s").arg(m_cfg.skipFwdSec));
    if (!m_hasActiveSession && m_volSlider)
        m_volSlider->setValue(m_cfg.defaultVolume);
    for (const auto &pair : std::as_const(m_speedBtns))
        pair.second->setChecked(std::abs(pair.first - m_cfg.defaultSpeed) < 0.05);
}

void PlayerWindow::onScreensChanged(const duoshared::ScreenAssignment &assign) {
    if (m_libraryWin)
        m_libraryWin->setScreenSummary(assign.summary);
}

void PlayerWindow::startBookPlayback(const AbsBookItem &book, double overrideStartSec) {
    m_syncTimer->stop();
    if (m_switchTimeoutTimer)
        m_switchTimeoutTimer->stop();
    if (m_hasActiveSession) {
        flushProgressSync(true);
        m_audio->stop();
        m_hasActiveSession = false;
    }

    ++m_playReqGen;
    m_sessionEnded = false;
    m_idleStatusPill->setText(QStringLiteral("Opening..."));

    // Prefer offline copy if all tracks exist on disk
    const QVector<AbsBookItem> offBooks = AbsConfigStore::loadOfflineBooks();
    for (const auto &ob : offBooks) {
        if (ob.id == book.id && book.activeEpisodeId.isEmpty()) {
            AbsPlaybackSession sess;
            sess.itemId = ob.id;
            sess.book = ob;
            if (sess.book.bookmarks.isEmpty())
                sess.book.bookmarks = m_client->bookmarksForItem(ob.id);
            const double refDur = (ob.durationSec > 0.0) ? ob.durationSec : book.durationSec;
            double bestPos = std::max(ob.currentTimeSec, book.currentTimeSec);
            if ((ob.isFinished || book.isFinished) || (refDur > 4.0 && bestPos >= refDur - 1.5))
                bestPos = 0.0;
            sess.startTimeSec = (overrideStartSec >= 0.0) ? overrideStartSec : bestPos;
            sess.isOffline = true;
            beginSessionPlayback(sess, sess.startTimeSec);
            return;
        }
    }

    if (!m_client->config().hasSession()) {
        m_idleAuthorLabel->setText(QStringLiteral("Not downloaded"));
        return;
    }

    m_pendingTrackLocalPos = overrideStartSec; // carries override start before onPlaySessionStarted
    m_switchingTrack = (overrideStartSec >= 0.0);
    m_client->startPlaySession(book.id, book.activeEpisodeId);
}

void PlayerWindow::startLocalAudioTest(const QString &pathOrUrl) {
    m_syncTimer->stop();
    if (m_hasActiveSession)
        m_audio->stop();
    m_sessionEnded = false;
    AbsPlaybackSession sess;
    sess.itemId = QStringLiteral("local-test");
    sess.book.id = sess.itemId;
    sess.book.title = QFileInfo(pathOrUrl).fileName();
    if (sess.book.title.isEmpty())
        sess.book.title = pathOrUrl;
    AbsAudioTrack tr;
    tr.index = 0;
    tr.title = sess.book.title;
    tr.localPath = pathOrUrl;
    tr.contentUrl = pathOrUrl;
    sess.book.tracks.append(tr);
    sess.isOffline = true;
    sess.isLocalTest = true;
    beginSessionPlayback(sess, 0.0);
}

void PlayerWindow::onPlaySessionStarted(bool ok, const AbsPlaybackSession &session, const QString &error) {
    if (!ok) {
        m_idleStatusPill->setText(QStringLiteral("Play Error"));
        m_idleAuthorLabel->setText(QStringLiteral("Playback error: %1").arg(error));
        m_switchingTrack = false;
        return;
    }

    const double requestedStart = (m_switchingTrack && m_pendingTrackLocalPos >= 0.0)
                                      ? m_pendingTrackLocalPos
                                      : session.startTimeSec;
    beginSessionPlayback(session, requestedStart);
}

void PlayerWindow::beginSessionPlayback(const AbsPlaybackSession &session, double startTimeSec) {
    m_session = session;
    m_sessionEnded = false;
    if (m_session.book.bookmarks.isEmpty() && !m_session.isLocalTest)
        m_session.book.bookmarks = m_client->bookmarksForItem(m_session.itemId);
    if (m_session.book.durationSec <= 0.0 && !m_session.book.tracks.isEmpty()) {
        double sum = 0.0;
        for (const auto &tr : std::as_const(m_session.book.tracks))
            sum += tr.durationSec;
        m_session.book.durationSec = sum;
    }

    m_hasActiveSession = true;
    if (m_libraryWin) m_libraryWin->setPlaybackActive(true);
    m_currentGlobalPos = std::clamp(startTimeSec, 0.0,
                                    m_session.book.durationSec > 0.0 ? m_session.book.durationSec : startTimeSec);
    m_idleStatusPill->setText(m_session.isOffline ? QStringLiteral("Offline") : QStringLiteral("Streaming"));
    setPlayPauseButtonState(true);

    m_playTitleLabel->setText(m_session.book.title);
    m_durationLabel->setText(duoshared::formatDuration(m_session.book.durationSec));
    m_seekSlider->setRange(0, std::max(1, static_cast<int>(std::lround(m_session.book.durationSec))));
    m_seekSlider->setValue(static_cast<int>(std::lround(m_currentGlobalPos)));
    m_elapsedLabel->setText(duoshared::formatDuration(m_currentGlobalPos));

    populateChaptersAndBookmarks();
    updateActiveChapterUi();

    const int trackIdx = std::max(0, m_session.book.trackIndexForTime(m_currentGlobalPos));
    const double localPos = (trackIdx < m_session.book.tracks.size())
                                ? std::max(0.0, m_currentGlobalPos - m_session.book.tracks[trackIdx].startOffsetSec)
                                : 0.0;
    m_currentTrackIdx = trackIdx;
    playTrackAt(trackIdx, localPos);

    m_stack->setCurrentIndex(1);
    m_listenedClock.restart();
    if (!m_session.isOffline && !m_session.isLocalTest)
        m_syncTimer->start();
    syncAudioPowerFlag();
}

void PlayerWindow::playTrackAt(int trackIdx, double localStartSec) {
    if (trackIdx < 0 || trackIdx >= m_session.book.tracks.size())
        return;

    m_sessionEnded = false;
    m_currentTrackIdx = trackIdx;
    m_switchingTrack = true;
    m_pendingTrackLocalPos = std::max(0.0, localStartSec);
    if (m_switchTimeoutTimer)
        m_switchTimeoutTimer->start();

    const auto &tr = m_session.book.tracks[trackIdx];
    QString src;
    QString bearer;
    if (!tr.localPath.isEmpty() && QFile::exists(tr.localPath)) {
        src = tr.localPath;
    } else if (!tr.contentUrl.isEmpty()) {
        src = tr.contentUrl;
        bearer = m_client->config().token;
    } else {
        src = tr.localPath;
    }

    m_audio->loadTrack(src, localStartSec, bearer);
    m_audio->setVolume(m_volSlider->value());

    double activeSpeed = m_cfg.defaultSpeed;
    for (const auto &pair : std::as_const(m_speedBtns)) {
        if (pair.second->isChecked()) {
            activeSpeed = pair.first;
            break;
        }
    }
    m_audio->setSpeed(activeSpeed);
}

void PlayerWindow::seekToGlobalTime(double globalSec) {
    if (!m_hasActiveSession || m_session.book.tracks.isEmpty())
        return;
    const double maxDur = m_session.book.durationSec;
    if (maxDur > 0.0)
        globalSec = std::clamp(globalSec, 0.0, std::max(0.0, maxDur - 0.25));
    else
        globalSec = std::max(0.0, globalSec);

    if (m_sessionEnded) {
        beginSessionPlayback(m_session, globalSec);
        return;
    }

    const int targetTrack = std::clamp(m_session.book.trackIndexForTime(globalSec),
                                       0, static_cast<int>(m_session.book.tracks.size()) - 1);
    const double localSec = std::max(0.0, globalSec - m_session.book.tracks[targetTrack].startOffsetSec);
    m_currentGlobalPos = globalSec;
    m_elapsedLabel->setText(duoshared::formatDuration(m_currentGlobalPos));
    if (!m_seekSlider->isSliderDown())
        m_seekSlider->setValue(static_cast<int>(std::lround(m_currentGlobalPos)));
    updateActiveChapterUi();

    if (targetTrack != m_currentTrackIdx) {
        playTrackAt(targetTrack, localSec);
    } else {
        m_audio->seekAbsolute(localSec);
    }
}

void PlayerWindow::stepChapter(int delta) {
    if (!m_hasActiveSession || m_session.book.chapters.isEmpty())
        return;
    const int cur = m_session.book.chapterIndexForTime(m_currentGlobalPos);
    const int target = std::clamp(cur + delta, 0, static_cast<int>(m_session.book.chapters.size()) - 1);
    seekToGlobalTime(m_session.book.chapters[target].startSec);
    if (m_sleepModeMinutes == -1)
        m_sleepAnchorChapter = target;
}

void PlayerWindow::populateChaptersAndBookmarks() {
    m_chaptersList->clear();
    for (int i = 0; i < m_session.book.chapters.size(); ++i) {
        const auto &ch = m_session.book.chapters[i];
        auto *it = new QListWidgetItem(
            QStringLiteral("%1  —  %2").arg(duoshared::formatDuration(ch.startSec), ch.title));
        it->setData(Qt::UserRole, ch.startSec);
        m_chaptersList->addItem(it);
    }
    m_prevChBtn->setEnabled(!m_session.book.chapters.isEmpty());
    m_nextChBtn->setEnabled(!m_session.book.chapters.isEmpty());
    refreshBookmarkList();
}

void PlayerWindow::refreshBookmarkList() {
    m_bookmarksList->clear();
    for (const auto &bm : std::as_const(m_session.book.bookmarks)) {
        auto *it = new QListWidgetItem(
            QStringLiteral("%1  —  %2").arg(duoshared::formatDuration(bm.timeSec), bm.title));
        it->setData(Qt::UserRole, bm.timeSec);
        m_bookmarksList->addItem(it);
    }
}

void PlayerWindow::onBookmarkCreated(bool ok, const AbsBookmark &bm, const QString &error) {
    if (!ok) {
        m_playChapterLabel->setText(QStringLiteral("Bookmark error: %1").arg(error));
        return;
    }
    if (!m_hasActiveSession || bm.libraryItemId != m_session.itemId)
        return;
    m_session.book.bookmarks.erase(
        std::remove_if(m_session.book.bookmarks.begin(), m_session.book.bookmarks.end(),
                       [&bm](const AbsBookmark &ex) { return std::abs(ex.timeSec - bm.timeSec) < 0.5; }),
        m_session.book.bookmarks.end());
    m_session.book.bookmarks.append(bm);
    refreshBookmarkList();
}

void PlayerWindow::onBookmarkDeleted(bool ok, const QString &itemId, double timeSec, const QString &error) {
    if (!ok) {
        m_playChapterLabel->setText(QStringLiteral("Delete bookmark error: %1").arg(error));
        return;
    }
    if (!m_hasActiveSession || itemId != m_session.itemId)
        return;
    const qint64 cleanInt = static_cast<qint64>(std::llround(timeSec));
    m_session.book.bookmarks.erase(
        std::remove_if(m_session.book.bookmarks.begin(), m_session.book.bookmarks.end(),
                       [cleanInt](const AbsBookmark &b) {
                           return static_cast<qint64>(std::llround(b.timeSec)) == cleanInt;
                       }),
        m_session.book.bookmarks.end());
    refreshBookmarkList();
}

void PlayerWindow::updateActiveChapterUi() {
    if (!m_hasActiveSession)
        return;
    const int chIdx = m_session.book.chapterIndexForTime(m_currentGlobalPos);
    const QString srcTag = m_session.isOffline ? QStringLiteral("Offline") : QStringLiteral("Streaming");
    if (chIdx >= 0 && chIdx < m_session.book.chapters.size()) {
        m_lastChapterText = QStringLiteral("%1 · Ch %2/%3: %4")
                                .arg(srcTag)
                                .arg(chIdx + 1)
                                .arg(m_session.book.chapters.size())
                                .arg(m_session.book.chapters[chIdx].title);
        if (m_chaptersList->currentRow() != chIdx)
            m_chaptersList->setCurrentRow(chIdx);
    } else {
        m_lastChapterText = QStringLiteral("%1 · Track %2/%3")
                                .arg(srcTag)
                                .arg(std::max(1, m_currentTrackIdx + 1))
                                .arg(std::max(1, static_cast<int>(m_session.book.tracks.size())));
    }
    m_playChapterLabel->setText(m_lastChapterText);

    if (m_sleepModeMinutes == -1 && chIdx > m_sleepAnchorChapter && m_sleepAnchorChapter >= 0) {
        m_audio->setPaused(true);
        setSleepTimerMode(0);
        m_sleepStatusLabel->setText(QStringLiteral("Paused at end of chapter"));
    }
}

void PlayerWindow::onAudioPositionChanged(double trackLocalSec) {
    if (!m_hasActiveSession || m_currentTrackIdx < 0 || m_currentTrackIdx >= m_session.book.tracks.size())
        return;

    if (m_switchingTrack) {
        if (std::abs(trackLocalSec - m_pendingTrackLocalPos) > 2.5)
            return;
        m_switchingTrack = false;
        if (m_switchTimeoutTimer)
            m_switchTimeoutTimer->stop();
    }

    const double offset = m_session.book.tracks[m_currentTrackIdx].startOffsetSec;
    m_currentGlobalPos = offset + std::max(0.0, trackLocalSec);
    m_elapsedLabel->setText(duoshared::formatDuration(m_currentGlobalPos));
    if (!m_seekSlider->isSliderDown())
        m_seekSlider->setValue(static_cast<int>(std::lround(m_currentGlobalPos)));

    updateActiveChapterUi();
    if (m_dimOverlay->isVisible())
        updateDimDetails();
}

void PlayerWindow::onAudioDurationChanged(double trackDurSec) {
    if (!m_hasActiveSession)
        return;
    if (m_session.book.durationSec <= 0.0 && trackDurSec > 0.0) {
        m_session.book.durationSec = trackDurSec;
        m_durationLabel->setText(duoshared::formatDuration(trackDurSec));
        m_seekSlider->setRange(0, std::max(1, static_cast<int>(std::lround(trackDurSec))));
    }
}

void PlayerWindow::setPlayPauseButtonState(bool playing, bool replay) {
    if (!m_playPauseBtn)
        return;
    m_playPauseBtn->setIcon(duoshared::transportIcon(playing ? QStringLiteral("pause") : QStringLiteral("play"), 18));
    m_playPauseBtn->setIconSize(QSize(18, 18));
    if (replay)
        m_playPauseBtn->setText(QStringLiteral(" Replay"));
    else
        m_playPauseBtn->setText(playing ? QStringLiteral(" Pause") : QStringLiteral(" Play"));
}

void PlayerWindow::onAudioPauseChanged(bool paused) {
    if (m_sessionEnded) {
        setPlayPauseButtonState(false, true);
        return;
    }
    setPlayPauseButtonState(!paused);
    if (!m_hasActiveSession)
        return;
    if (paused) {
        m_syncTimer->stop();
        flushProgressSync(false);
    } else {
        m_listenedClock.restart();
        if (!m_session.isOffline && !m_session.isLocalTest)
            m_syncTimer->start();
    }
    syncAudioPowerFlag();
}

void PlayerWindow::onAudioBufferingChanged(bool buffering, int percent) {
    if (!m_hasActiveSession)
        return;
    if (buffering)
        m_playChapterLabel->setText(QStringLiteral("Buffering %1%...").arg(percent));
    else if (!m_lastChapterText.isEmpty())
        m_playChapterLabel->setText(m_lastChapterText);
}

void PlayerWindow::onAudioVolumeChanged(int volume) {
    m_syncingControls = true;
    m_volSlider->setValue(volume);
    m_volValueLabel->setText(QStringLiteral("%1%").arg(volume));
    m_muteBtn->setChecked(volume == 0);
    m_syncingControls = false;
}

void PlayerWindow::onAudioSpeedChanged(double speed) {
    for (const auto &pair : std::as_const(m_speedBtns))
        pair.second->setChecked(std::abs(pair.first - speed) < 0.05);
}

void PlayerWindow::onAudioTrackEnded() {
    if (!m_hasActiveSession)
        return;
    if (m_currentTrackIdx + 1 < m_session.book.tracks.size()) {
        if (m_sleepModeMinutes == -1 && m_session.book.chapters.isEmpty()) {
            m_audio->setPaused(true);
            setSleepTimerMode(0);
            m_sleepStatusLabel->setText(QStringLiteral("Paused at end of track"));
            return;
        }
        playTrackAt(m_currentTrackIdx + 1, 0.0);
    } else {
        m_syncTimer->stop();
        m_currentGlobalPos = m_session.book.durationSec;
        m_elapsedLabel->setText(duoshared::formatDuration(m_currentGlobalPos));
        m_seekSlider->setValue(m_seekSlider->maximum());
        if (m_sleepModeMinutes == -1) {
            setSleepTimerMode(0);
            m_sleepStatusLabel->setText(QStringLiteral("Paused at end of chapter"));
        }
        m_sessionEnded = true;
        flushProgressSync(true, true);
        m_audio->stop();
        setPlayPauseButtonState(false, true);
        m_playChapterLabel->setText(QStringLiteral("Finished · %1").arg(m_session.book.title));
        syncAudioPowerFlag();
    }
}

void PlayerWindow::onAudioError(const QString &message) {
    m_playChapterLabel->setText(message);
}

void PlayerWindow::setSleepTimerMode(int modeMinutes) {
    m_sleepModeMinutes = modeMinutes;
    for (const auto &pair : std::as_const(m_sleepBtns))
        pair.second->setChecked(pair.first == modeMinutes);

    if (modeMinutes == 0) {
        m_sleepTimer->stop();
        m_sleepRemainingSec = 0;
        m_sleepAnchorChapter = -1;
        m_sleepStatusLabel->setText(QStringLiteral("Off"));
    } else if (modeMinutes == -1) {
        m_sleepTimer->stop();
        m_sleepRemainingSec = 0;
        m_sleepAnchorChapter = m_session.book.chapterIndexForTime(m_currentGlobalPos);
        m_sleepStatusLabel->setText(QStringLiteral("End of chapter"));
    } else {
        m_sleepRemainingSec = modeMinutes * 60;
        m_sleepAnchorChapter = -1;
        m_sleepTimer->start();
        m_sleepStatusLabel->setText(QStringLiteral("Sleep in %1").arg(duoshared::formatDuration(m_sleepRemainingSec)));
    }
    updateTelemetry();
}

void PlayerWindow::flushProgressSync(bool closeRemote, bool isFinished) {
    if (!m_hasActiveSession || m_session.isLocalTest)
        return;

    const double rawElapsed = static_cast<double>(m_listenedClock.restart()) / 1000.0;
    const double elapsedListened = (m_audio && m_audio->isPaused()) ? 0.0 : rawElapsed;
    m_client->setCachedProgress(m_session.itemId, m_currentGlobalPos, isFinished);

    if (m_session.isOffline) {
        m_session.book.currentTimeSec = m_currentGlobalPos;
        m_session.book.isFinished = isFinished;
        AbsConfigStore::saveOfflineBook(m_session.book);
    }
    if (!m_session.isOffline && m_client->config().hasSession()) {
        if (!m_session.sessionId.isEmpty()) {
            if (closeRemote)
                m_client->closeSession(m_session.sessionId, m_currentGlobalPos, elapsedListened, m_session.book.durationSec);
            else
                m_client->syncSession(m_session.sessionId, m_currentGlobalPos, elapsedListened, m_session.book.durationSec);
        }
        if (isFinished || m_session.sessionId.isEmpty())
            m_client->updateProgressFallback(m_session.itemId, m_currentGlobalPos, m_session.book.durationSec, isFinished);
    }
    Q_EMIT bookProgressUpdated(m_session.itemId, m_currentGlobalPos, isFinished);
}

void PlayerWindow::shutdownPlayback() {
    m_syncTimer->stop();
    if (m_switchTimeoutTimer)
        m_switchTimeoutTimer->stop();
    setSleepTimerMode(0);
    if (m_dimOverlay)
        m_dimOverlay->hide();
    if (m_hasActiveSession) {
        if (!m_sessionEnded)
            flushProgressSync(true, false);
        m_audio->stop();
        m_hasActiveSession = false;
        m_sessionEnded = false;
    }
    if (m_libraryWin)
        m_libraryWin->setPlaybackActive(false);
    syncAudioPowerFlag();
    m_stack->setCurrentIndex(0);
    m_idleStatusPill->setText(QStringLiteral("Ready"));
}

void PlayerWindow::updateTelemetry() {
    QStringList parts;
    if (m_sleepModeMinutes > 0 && m_sleepRemainingSec > 0) {
        const QString s = duoshared::formatDuration(m_sleepRemainingSec);
        m_sleepStatusLabel->setText(QStringLiteral("Sleep in %1").arg(s));
        parts.append(QStringLiteral("Sleep %1").arg(s));
    } else if (m_sleepModeMinutes == -1) {
        parts.append(QStringLiteral("Sleep EndCh"));
    }
    m_deviceStatusLabel->setText(duoshared::readDeviceTelemetry(parts));

    if (m_dimOverlay && m_dimOverlay->isVisible())
        updateDimDetails();
}

void PlayerWindow::updateDimDetails() {
    if (!m_dimOverlay)
        return;
    const QString primary = m_session.book.title;
    QString secondary = m_session.book.author;
    if (!m_session.book.narrator.isEmpty())
        secondary += secondary.isEmpty() ? m_session.book.narrator : (QStringLiteral(" · ") + m_session.book.narrator);
    QStringList meta;
    if (!m_lastChapterText.isEmpty())
        meta.append(m_lastChapterText);
    if (m_audio)
        meta.append(QStringLiteral("%1x").arg(m_audio->speed(), 0, 'f', 2));
    if (m_sleepModeMinutes > 0 && m_sleepRemainingSec > 0)
        meta.append(QStringLiteral("Sleep %1").arg(duoshared::formatDuration(m_sleepRemainingSec)));
    else if (m_sleepModeMinutes == -1)
        meta.append(QStringLiteral("Sleep End of Chapter"));
    m_dimOverlay->setMediaDetails(primary, secondary, meta.join(QStringLiteral(" · ")), true);
    m_dimOverlay->updateStatus(m_currentGlobalPos, m_session.book.durationSec, {});
}

void PlayerWindow::syncAudioPowerFlag() {
    const bool activeAudio = m_hasActiveSession && !m_sessionEnded && m_audio && !m_audio->isPaused();
    duoshared::syncAudioKeepAwakePid(activeAudio);
}

void PlayerWindow::resizeEvent(QResizeEvent *event) {
    if (m_dimOverlay && m_dimOverlay->isVisible())
        m_dimOverlay->setGeometry(rect());
    QWidget::resizeEvent(event);
}

void PlayerWindow::syncOskMirror() {
    if (!m_libraryWin || !m_oskWatcher || !m_stack || !m_rootLayout)
        return;
    const bool open = m_cfg.mirrorTopOnKeyboard && m_oskWatcher->isKeyboardOpen() &&
                      m_bmNoteEdit && m_bmNoteEdit->hasFocus();
    if (open) {
        if (!m_libraryWin->isDeckDocked()) {
            m_libraryWin->dockInteractiveDeck(m_stack);
            if (m_oskPlaceholder)
                m_oskPlaceholder->show();
        }
    } else if (m_libraryWin->isDeckDocked()) {
        if (m_oskPlaceholder)
            m_oskPlaceholder->hide();
        m_libraryWin->undockInteractiveDeck(m_rootLayout, this);
    }
}

bool PlayerWindow::handlePlayerKey(QKeyEvent *event) {
    if (!m_hasActiveSession)
        return false;
    switch (event->key()) {
    case Qt::Key_Space:
    case Qt::Key_K:
        m_playPauseBtn->click();
        event->accept();
        return true;
    case Qt::Key_Left:
        seekToGlobalTime(m_currentGlobalPos - m_cfg.skipBackSec);
        event->accept();
        return true;
    case Qt::Key_Right:
        seekToGlobalTime(m_currentGlobalPos + m_cfg.skipFwdSec);
        event->accept();
        return true;
    case Qt::Key_M:
        m_muteBtn->click();
        event->accept();
        return true;
    case Qt::Key_Escape:
        if (m_dimOverlay->isVisible())
            m_dimOverlay->hide();
        else
            shutdownPlayback();
        event->accept();
        return true;
    default:
        return false;
    }
}

bool PlayerWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::KeyPress && m_hasActiveSession && m_stack->currentIndex() == 1) {
        auto *w = qobject_cast<QWidget *>(watched);
        if (w && isAncestorOf(w) && w != m_dimOverlay &&
            !qobject_cast<QLineEdit *>(w) && !qobject_cast<QComboBox *>(w)) {
            if (handlePlayerKey(static_cast<QKeyEvent *>(event)))
                return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void PlayerWindow::keyPressEvent(QKeyEvent *event) {
    if (handlePlayerKey(event))
        return;
    QWidget::keyPressEvent(event);
}

void PlayerWindow::closeEvent(QCloseEvent *event) {
    if (m_libraryWin && m_libraryWin->isDeckDocked())
        m_libraryWin->undockInteractiveDeck(m_rootLayout, this);
    if (m_dimOverlay)
        m_dimOverlay->restoreBacklightIfDimmed();
    shutdownPlayback();
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

} // namespace duobooks
