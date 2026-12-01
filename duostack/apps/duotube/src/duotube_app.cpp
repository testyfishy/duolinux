#include "duotube_app.h"
#include "duo_gamepad.h"
#include "duo_haptics.h"
#include "duo_icon.h"
#include "duo_mpv_audio.h"
#include "duo_osk.h"
#include "duo_power.h"
#include "duo_stage_gestures.h"
#include "duo_ui.h"
#include "tube_client.h"
#include "tube_config.h"
#include "tube_video_widget.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>

namespace duotube {

namespace {

constexpr int kStageArtSize = 52;
constexpr int kDeckArtSize = 96;

QString formatTrackLine(const TubeTrack &t) {
    QStringList meta;
    if (!t.artist.isEmpty())
        meta.append(t.artist);
    if (t.durationSeconds > 0.5)
        meta.append(duoshared::formatDuration(t.durationSeconds));
    if (t.isShort)
        meta.append(QStringLiteral("Short"));
    return meta.isEmpty() ? t.displayTitle() : (t.displayTitle() + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

int qualityIndexFromHeight(int h) {
    if (h <= 360) return 0;
    if (h <= 480) return 1;
    if (h <= 720) return 2;
    return 3;
}

int heightFromQualityIndex(int idx) {
    switch (idx) {
    case 0: return 360;
    case 1: return 480;
    case 2: return 720;
    default: return 1080;
    }
}

QString resolvedChannelId(const TubeTrack &t) {
    QString raw = t.channelId.trimmed().isEmpty() ? t.channelUrl.trimmed() : t.channelId.trimmed();
    if (raw.isEmpty())
        return {};
    if (raw.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) ||
        raw.startsWith(QLatin1String("https://"), Qt::CaseInsensitive)) {
        raw = QUrl(raw).path();
    }
    if (raw.startsWith(QLatin1String("/channel/"), Qt::CaseInsensitive))
        raw = raw.mid(9);
    else if (raw.startsWith(QLatin1String("/@")))
        raw = raw.mid(1);
    else if (raw.startsWith(QLatin1String("/c/"), Qt::CaseInsensitive))
        raw = raw.mid(3);
    else if (raw.startsWith(QLatin1String("/user/"), Qt::CaseInsensitive))
        raw = raw.mid(6);
    while (raw.startsWith(QLatin1Char('/')))
        raw.remove(0, 1);
    const int slash = raw.indexOf(QLatin1Char('/'));
    if (slash > 0)
        raw = raw.left(slash);
    const int qm = raw.indexOf(QLatin1Char('?'));
    if (qm >= 0)
        raw = raw.left(qm);
    return raw.trimmed();
}

} // namespace

// ---------------------------------------------------------------------------
// TubeStageWindow (Top Screen DSI-1 1200x675 — Library + Video Stage + OSK Mirror)
// ---------------------------------------------------------------------------

TubeStageWindow::TubeStageWindow(TubeClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoTube Library"));

    const TubeConfig cfg = m_client ? m_client->config() : TubeConfigStore::loadConfig();
    buildUi();
    applyTheme(duoshared::parseThemeMode(cfg.themeMode));

    if (m_client)
        connect(m_client, &TubeClient::artworkReady, this, &TubeStageWindow::onArtworkReady);
}

void TubeStageWindow::buildUi() {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_rootStack = new QStackedWidget(this);
    outer->addWidget(m_rootStack);

    // Page 0: Main Browser on DSI-1
    auto *mainPage = new QWidget(this);
    mainPage->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(mainPage);
    lay->setContentsMargins(20, 14, 20, 14);
    lay->setSpacing(10);

    m_header = new duoshared::DuoHeaderBar(mainPage);
    m_header->addTab(TabHome, QStringLiteral("Home"));
    m_header->addTab(TabSubs, QStringLiteral("Subscriptions"));
    m_header->addTab(TabPlaylists, QStringLiteral("Playlists"));
    m_header->addTab(TabSearch, QStringLiteral("Search"));
    m_header->addTab(TabQueue, QStringLiteral("Queue"));
    m_header->setActiveTab(TabHome);
    connect(m_header, &duoshared::DuoHeaderBar::tabSelected, this, &TubeStageWindow::switchTab);
    connect(m_header, &duoshared::DuoHeaderBar::themeToggleClicked, this, &TubeStageWindow::themeToggleRequested);
    connect(m_header, &duoshared::DuoHeaderBar::quitClicked, this, &TubeStageWindow::quitRequested);
    lay->addWidget(m_header);

    m_bannerLabel = new QLabel(QStringLiteral("Home"), mainPage);
    m_bannerLabel->setObjectName(QStringLiteral("SecondaryText"));
    lay->addWidget(m_bannerLabel);

    m_loadingBar = duoshared::createLoadingBar(mainPage);
    lay->addWidget(m_loadingBar);

    m_tabStack = new QStackedWidget(mainPage);
    lay->addWidget(m_tabStack, 1);

    const QColor tubeAccent(duoshared::appBrand(duoshared::AppId::DuoTube).accentHex);

    auto makeList = [](QWidget *p) {
        auto *lw = new QListWidget(p);
        lw->setIconSize(QSize(kStageArtSize, kStageArtSize));
        duoshared::enableTouchScroll(lw);
        return lw;
    };

    // Tab 0: Home / Trending
    m_homeList = makeList(mainPage);
    connect(m_homeList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        if (shouldDedupActivation(item, false))
            return;
        const int r = m_homeList->row(item);
        if (r >= 0 && r < m_homeTracks.size())
            Q_EMIT trackPlayRequested(m_homeTracks.at(r), m_homeTracks, r);
    });
    connect(m_homeList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!shouldDedupActivation(item, true))
            Q_EMIT m_homeList->itemActivated(item);
    });
    m_tabStack->addWidget(m_homeList);

    // Tab 1: Local Subscriptions (split left channels + Unsubscribe, right channel uploads)
    auto *subsPage = new QWidget(mainPage);
    auto *subsLay = new QHBoxLayout(subsPage);
    subsLay->setContentsMargins(0, 0, 0, 0);
    subsLay->setSpacing(12);
    auto *subsLeftCol = new QVBoxLayout();
    subsLeftCol->setSpacing(6);
    m_subsList = makeList(subsPage);
    duoshared::attachAlphabetFastScroll(m_subsList, tubeAccent);
    m_unsubTabBtn = new QPushButton(QStringLiteral("Unsubscribe Selected"), subsPage);
    m_unsubTabBtn->setMinimumHeight(44);
    m_unsubTabBtn->setEnabled(false);
    connect(m_unsubTabBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_subsList->currentRow();
        if (r >= 0 && r < m_subs.size())
            Q_EMIT unsubscribeRequested(m_subs.at(r).id);
    });
    subsLeftCol->addWidget(m_subsList, 1);
    subsLeftCol->addWidget(m_unsubTabBtn);
    m_subVideosList = makeList(subsPage);
    duoshared::attachAlphabetFastScroll(m_subVideosList, tubeAccent);
    auto loadSubRow = [this](int r) {
        if (r < 0 || r >= m_subs.size() || r == m_lastLoadedSubRow)
            return;
        m_lastLoadedSubRow = r;
        m_subTracks.clear();
        m_subVideosList->clear();
        m_unsubTabBtn->setEnabled(true);
        Q_EMIT channelVideosRequested(m_subs.at(r).id);
    };
    connect(m_subsList, &QListWidget::currentRowChanged, this, loadSubRow);
    connect(m_subsList, &QListWidget::itemClicked, this, [this, loadSubRow](QListWidgetItem *item) {
        const int r = m_subsList->row(item);
        if (r != m_lastLoadedSubRow)
            loadSubRow(r);
    });
    connect(m_subVideosList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        if (shouldDedupActivation(item, false))
            return;
        const int r = m_subVideosList->row(item);
        if (r >= 0 && r < m_subTracks.size())
            Q_EMIT trackPlayRequested(m_subTracks.at(r), m_subTracks, r);
    });
    connect(m_subVideosList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!shouldDedupActivation(item, true))
            Q_EMIT m_subVideosList->itemActivated(item);
    });
    subsLay->addLayout(subsLeftCol, 1);
    subsLay->addWidget(m_subVideosList, 2);
    m_tabStack->addWidget(subsPage);

    // Tab 2: Playlists (local playlists.json + remote playlist ID import)
    auto *plPage = new QWidget(mainPage);
    auto *plLay = new QHBoxLayout(plPage);
    plLay->setContentsMargins(0, 0, 0, 0);
    plLay->setSpacing(12);
    auto *plLeftCol = new QVBoxLayout();
    plLeftCol->setSpacing(6);
    m_playlistInput = new QLineEdit(plPage);
    m_playlistInput->setPlaceholderText(QStringLiteral("Name or playlist ID..."));
    m_playlistInput->setMinimumHeight(44);
    auto *plBtnRow = new QHBoxLayout();
    plBtnRow->setSpacing(6);
    auto *savePlBtn = new QPushButton(QStringLiteral("+ Save Q"), plPage);
    auto *importPlBtn = new QPushButton(QStringLiteral("Import ID"), plPage);
    auto *delPlBtn = new QPushButton(QStringLiteral("Del"), plPage);
    savePlBtn->setMinimumHeight(44);
    importPlBtn->setMinimumHeight(44);
    delPlBtn->setMinimumHeight(44);
    connect(savePlBtn, &QPushButton::clicked, this, [this]() {
        const QString name = m_playlistInput->text().trimmed();
        Q_EMIT saveQueueAsPlaylistRequested(name);
        m_playlistInput->clear();
    });
    connect(importPlBtn, &QPushButton::clicked, this, [this]() {
        const QString id = m_playlistInput->text().trimmed();
        if (!id.isEmpty()) {
            Q_EMIT importPlaylistRequested(id);
            m_playlistInput->clear();
        }
    });
    connect(delPlBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_playlistsList->currentRow();
        if (r >= 0 && r < m_playlists.size())
            Q_EMIT deletePlaylistRequested(m_playlists.at(r).id);
    });
    plBtnRow->addWidget(savePlBtn, 1);
    plBtnRow->addWidget(importPlBtn, 1);
    plBtnRow->addWidget(delPlBtn);
    m_playlistsList = makeList(plPage);
    duoshared::attachAlphabetFastScroll(m_playlistsList, tubeAccent);
    m_playlistTracksList = makeList(plPage);
    duoshared::attachAlphabetFastScroll(m_playlistTracksList, tubeAccent);
    auto loadPlRow = [this](int r) {
        if (r < 0 || r >= m_playlists.size() || r == m_lastLoadedPlRow)
            return;
        m_lastLoadedPlRow = r;
        m_playlistTracks.clear();
        m_playlistTracksList->clear();
        Q_EMIT playlistRequested(m_playlists.at(r).id);
    };
    connect(m_playlistsList, &QListWidget::currentRowChanged, this, loadPlRow);
    connect(m_playlistsList, &QListWidget::itemClicked, this, [this, loadPlRow](QListWidgetItem *item) {
        const int r = m_playlistsList->row(item);
        if (r != m_lastLoadedPlRow)
            loadPlRow(r);
    });
    connect(m_playlistTracksList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        if (shouldDedupActivation(item, false))
            return;
        const int r = m_playlistTracksList->row(item);
        if (r >= 0 && r < m_playlistTracks.size())
            Q_EMIT trackPlayRequested(m_playlistTracks.at(r), m_playlistTracks, r);
    });
    connect(m_playlistTracksList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!shouldDedupActivation(item, true))
            Q_EMIT m_playlistTracksList->itemActivated(item);
    });
    plLeftCol->addWidget(m_playlistInput);
    plLeftCol->addLayout(plBtnRow);
    plLeftCol->addWidget(m_playlistsList, 1);
    plLay->addLayout(plLeftCol, 1);
    plLay->addWidget(m_playlistTracksList, 2);
    m_tabStack->addWidget(plPage);

    // Tab 3: Search Results
    m_searchList = makeList(mainPage);
    connect(m_searchList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        if (shouldDedupActivation(item, false))
            return;
        const int r = m_searchList->row(item);
        if (r >= 0 && r < m_searchTracks.size())
            Q_EMIT trackPlayRequested(m_searchTracks.at(r), m_searchTracks, r);
    });
    connect(m_searchList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!shouldDedupActivation(item, true))
            Q_EMIT m_searchList->itemActivated(item);
    });
    m_tabStack->addWidget(m_searchList);

    // Tab 4: Queue
    auto *queuePage = new QWidget(mainPage);
    auto *qLay = new QVBoxLayout(queuePage);
    qLay->setContentsMargins(0, 0, 0, 0);
    qLay->setSpacing(6);
    auto *qBar = new QHBoxLayout();
    auto *qRemBtn = new QPushButton(QStringLiteral("Remove Selected"), queuePage);
    auto *qClearBtn = new QPushButton(QStringLiteral("Clear Queue"), queuePage);
    qRemBtn->setMinimumHeight(44);
    qClearBtn->setMinimumHeight(44);
    connect(qRemBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_queueList->currentRow();
        if (r >= 0 && r < m_queue.size())
            Q_EMIT queueRemoveRequested(r);
    });
    connect(qClearBtn, &QPushButton::clicked, this, &TubeStageWindow::queueClearRequested);
    qBar->addWidget(qRemBtn);
    qBar->addWidget(qClearBtn);
    qBar->addStretch(1);
    m_queueList = makeList(queuePage);
    connect(m_queueList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        if (shouldDedupActivation(item, false))
            return;
        const int r = m_queueList->row(item);
        if (r >= 0 && r < m_queue.size())
            Q_EMIT queueIndexRequested(r);
    });
    connect(m_queueList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!shouldDedupActivation(item, true))
            Q_EMIT m_queueList->itemActivated(item);
    });
    qLay->addLayout(qBar);
    qLay->addWidget(m_queueList, 1);
    m_tabStack->addWidget(queuePage);

    m_rootStack->addWidget(mainPage);

    // Page 1: Interactive Top-Screen OSK Dock Host
    m_oskDockHost = new duoshared::DuoOskDockHost(duoshared::AppId::DuoTube, this);
    m_rootStack->addWidget(m_oskDockHost);

    // Page 2: Edge-to-Edge libmpv2 Video Canvas + Swipe Gestures (Left=Vol/Mute, Right=DSI-1 Brightness)
    m_videoWidget = new TubeVideoWidget(this);
    m_rootStack->addWidget(m_videoWidget);

    m_videoGestures = new duoshared::DuoStageGestureFilter(
        this, m_videoWidget, duoshared::DuoStageGestureFilter::Mode::FullSplit, this);
    m_videoGestures->setAccentColor(tubeAccent);
    m_videoGestures->setEnabledCallback([this]() { return isShowingVideo(); });
    connect(m_videoGestures, &duoshared::DuoStageGestureFilter::volumeRequested,
            this, &TubeStageWindow::gestureVolumeRequested);

    m_browserGestures = new duoshared::DuoStageGestureFilter(
        this, m_tabStack, duoshared::DuoStageGestureFilter::Mode::EdgeStrips, this);
    m_browserGestures->setAccentColor(tubeAccent);
    m_browserGestures->setEnabledCallback([this]() {
        return m_rootStack && m_rootStack->currentIndex() == 0;
    });
    connect(m_browserGestures, &duoshared::DuoStageGestureFilter::volumeRequested,
            this, &TubeStageWindow::gestureVolumeRequested);

    m_scrubOverlay = new duoshared::DuoScrubOverlay(this);
    m_scrubOverlay->setAccentColor(tubeAccent);
    m_toastPill = new duoshared::DuoToastPill(this);
    m_toastPill->setAccentColor(tubeAccent);
    m_nextUpCard = new duoshared::DuoNextUpCard(this);
    m_nextUpCard->setAccentColor(tubeAccent);
    connect(m_nextUpCard, &duoshared::DuoNextUpCard::playNowRequested,
            this, &TubeStageWindow::nextUpPlayNowRequested);
    connect(m_nextUpCard, &duoshared::DuoNextUpCard::cancelRequested,
            this, &TubeStageWindow::nextUpCancelRequested);

    m_rootStack->setCurrentIndex(0);
}

void TubeStageWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoTube));
    if (m_header) m_header->setThemeMode(mode);
    if (m_oskDockHost) m_oskDockHost->applyTheme(mode);
}

void TubeStageWindow::switchTab(int tabIdx) {
    m_tabStack->setCurrentIndex(tabIdx);
    m_header->setActiveTab(tabIdx);
    if (m_rootStack->currentIndex() != 1)
        m_rootStack->setCurrentIndex(0);
}

void TubeStageWindow::showVideoStage() {
    if (!m_rootStack)
        return;
    if (m_rootStack->currentIndex() == 1)
        m_preMirrorIdx = 2;
    else
        m_rootStack->setCurrentIndex(2);
}

void TubeStageWindow::showLibraryStage() {
    if (!m_rootStack)
        return;
    hideScrubPreview();
    hideNextUpCountdown();
    if (m_rootStack->currentIndex() == 1)
        m_preMirrorIdx = 0;
    else
        m_rootStack->setCurrentIndex(0);
}

bool TubeStageWindow::isShowingVideo() const {
    return m_rootStack && m_rootStack->currentIndex() == 2;
}

bool TubeStageWindow::shouldDedupActivation(QListWidgetItem *item, bool fromClick) {
    if (!item)
        return false;
    if (!fromClick) {
        if (m_lastClickedItem == item && m_lastClickClock.isValid() && m_lastClickClock.elapsed() < 200) {
            m_lastClickedItem = nullptr;
            return true;
        }
        return false;
    }
    m_lastClickedItem = item;
    m_lastClickClock.restart();
    return false;
}

void TubeStageWindow::toggleSplitPaneFocus() {
    if (m_tabStack->currentIndex() == TabSubs || m_tabStack->currentIndex() == TabPlaylists)
        m_focusLeftSplitPane = !m_focusLeftSplitPane;
}

void TubeStageWindow::moveCursor(int delta) {
    QListWidget *lw = nullptr;
    switch (m_tabStack->currentIndex()) {
    case TabHome: lw = m_homeList; break;
    case TabSubs:
        lw = (m_focusLeftSplitPane || m_subVideosList->count() == 0) ? m_subsList : m_subVideosList;
        break;
    case TabPlaylists:
        lw = (m_focusLeftSplitPane || m_playlistTracksList->count() == 0) ? m_playlistsList : m_playlistTracksList;
        break;
    case TabSearch: lw = m_searchList; break;
    case TabQueue: lw = m_queueList; break;
    default: break;
    }
    if (!lw || lw->count() == 0)
        return;
    const int cur = std::max(0, lw->currentRow());
    const int next = std::clamp(cur + delta, 0, lw->count() - 1);
    lw->setCurrentRow(next);
}

void TubeStageWindow::activateCursor() {
    QListWidget *lw = nullptr;
    switch (m_tabStack->currentIndex()) {
    case TabHome: lw = m_homeList; break;
    case TabSubs:
        lw = (m_focusLeftSplitPane || m_subVideosList->count() == 0) ? m_subsList : m_subVideosList;
        break;
    case TabPlaylists:
        lw = (m_focusLeftSplitPane || m_playlistTracksList->count() == 0) ? m_playlistsList : m_playlistTracksList;
        break;
    case TabSearch: lw = m_searchList; break;
    case TabQueue: lw = m_queueList; break;
    default: break;
    }
    if (lw && lw->currentItem())
        Q_EMIT lw->itemActivated(lw->currentItem());
}

void TubeStageWindow::populateTrackList(QListWidget *lw, const QVector<TubeTrack> &tracks) {
    lw->clear();
    for (const auto &t : tracks) {
        auto *it = new QListWidgetItem(duoshared::placeholderCoverIcon(kStageArtSize, 8), formatTrackLine(t), lw);
        it->setSizeHint(QSize(0, 68));
        if (m_client && !t.artworkUrl.isEmpty())
            m_client->requestArtwork(t.id, t.artworkUrl);
    }
    if (lw->count() > 0)
        lw->setCurrentRow(0);
}

void TubeStageWindow::setTracksForSource(const QString &sourceTag, const QVector<TubeTrack> &tracks) {
    if (sourceTag == QLatin1String("search")) {
        m_searchTracks = tracks;
        populateTrackList(m_searchList, m_searchTracks);
        if (!isShowingVideo())
            switchTab(TabSearch);
        m_bannerLabel->setText(QStringLiteral("Search results: %1 items").arg(tracks.size()));
    } else if (sourceTag == QLatin1String("playlist")) {
        m_playlistTracks = tracks;
        populateTrackList(m_playlistTracksList, m_playlistTracks);
        m_bannerLabel->setText(QStringLiteral("Playlist loaded: %1 items").arg(tracks.size()));
    } else if (sourceTag == QLatin1String("channel")) {
        m_subTracks = tracks;
        populateTrackList(m_subVideosList, m_subTracks);
        m_bannerLabel->setText(QStringLiteral("Channel uploads: %1 videos").arg(tracks.size()));
    } else {
        m_homeTracks = tracks;
        populateTrackList(m_homeList, m_homeTracks);
        m_bannerLabel->setText(QStringLiteral("YouTube Home: %1 items").arg(tracks.size()));
    }
}

void TubeStageWindow::setPlaylists(const QVector<TubePlaylist> &playlists) {
    m_playlists = playlists;
    m_lastLoadedPlRow = -1;
    m_playlistsList->clear();
    for (const auto &pl : m_playlists) {
        auto *it = new QListWidgetItem(duoshared::placeholderCoverIcon(kStageArtSize, 8),
                                       QStringLiteral("%1 (%2)").arg(pl.name).arg(pl.trackCount),
                                       m_playlistsList);
        it->setSizeHint(QSize(0, 64));
        if (m_client && !pl.thumbnailUrl.isEmpty())
            m_client->requestArtwork(pl.id, pl.thumbnailUrl);
    }
    if (!m_playlists.isEmpty())
        m_playlistsList->setCurrentRow(0);
}

void TubeStageWindow::setSubscriptions(const QVector<TubeChannel> &subs) {
    m_subs = subs;
    m_lastLoadedSubRow = -1;
    m_subsList->clear();
    for (const auto &ch : m_subs) {
        auto *it = new QListWidgetItem(
            QIcon(duoshared::renderDualScreenAppIconPixmap(kStageArtSize, duoshared::AppId::DuoTube)),
            ch.name,
            m_subsList);
        it->setSizeHint(QSize(0, 60));
    }
    if (m_unsubTabBtn)
        m_unsubTabBtn->setEnabled(!m_subs.isEmpty());
    if (m_subs.isEmpty()) {
        m_subVideosList->clear();
        m_subTracks.clear();
    } else {
        m_subsList->setCurrentRow(0);
    }
}

void TubeStageWindow::setQueue(const QVector<TubeTrack> &queue, int currentIdx) {
    m_queue = queue;
    m_currentQueueIdx = currentIdx;
    m_queueList->clear();
    for (int i = 0; i < m_queue.size(); ++i) {
        const auto &t = m_queue.at(i);
        const QString prefix = (i == m_currentQueueIdx) ? QStringLiteral("▶  ") : QStringLiteral("%1. ").arg(i + 1);
        auto *it = new QListWidgetItem(duoshared::placeholderCoverIcon(kStageArtSize, 8),
                                       prefix + formatTrackLine(t),
                                       m_queueList);
        it->setSizeHint(QSize(0, 64));
        if (m_client && !t.artworkUrl.isEmpty())
            m_client->requestArtwork(t.id, t.artworkUrl);
    }
    if (m_currentQueueIdx >= 0 && m_currentQueueIdx < m_queueList->count())
        m_queueList->setCurrentRow(m_currentQueueIdx);
}

void TubeStageWindow::closeEvent(QCloseEvent *event) {
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void TubeStageWindow::setStatusMessage(const QString &msg) {
    m_bannerLabel->setText(msg);
}

void TubeStageWindow::setLoading(bool loading, const QString &msg) {
    if (m_loadingBar)
        m_loadingBar->setVisible(loading);
    if (!msg.isEmpty() && m_bannerLabel)
        m_bannerLabel->setText(msg);
}

void TubeStageWindow::showScrubPreview(double targetSec, double curSec, double durSec) {
    if (m_scrubOverlay && isShowingVideo())
        m_scrubOverlay->showTime(targetSec, curSec, durSec);
}

void TubeStageWindow::hideScrubPreview() {
    if (m_scrubOverlay)
        m_scrubOverlay->hideOverlay();
}

void TubeStageWindow::showToast(const QString &text, int durationMs) {
    if (m_toastPill && isShowingVideo())
        m_toastPill->showToast(text, durationMs);
}

void TubeStageWindow::showNextUpCountdown(const QString &title, int secondsRemaining, int totalSeconds) {
    if (m_nextUpCard && isShowingVideo())
        m_nextUpCard->showCountdown(title, secondsRemaining, totalSeconds);
}

void TubeStageWindow::hideNextUpCountdown() {
    if (m_nextUpCard)
        m_nextUpCard->hideCard();
}

void TubeStageWindow::setHeaderUserText(const QString &text) {
    if (m_header)
        m_header->setUserText(text);
}

void TubeStageWindow::onArtworkReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (pixmap.isNull())
        return;
    const QIcon icon(duoshared::roundedCoverPixmap(pixmap, kStageArtSize, 8));
    auto updateList = [&](QListWidget *lw, const QVector<TubeTrack> &tracks) {
        for (int i = 0; i < tracks.size() && i < lw->count(); ++i) {
            if (tracks.at(i).id == cacheKey)
                lw->item(i)->setIcon(icon);
        }
    };
    updateList(m_homeList, m_homeTracks);
    updateList(m_subVideosList, m_subTracks);
    updateList(m_playlistTracksList, m_playlistTracks);
    updateList(m_searchList, m_searchTracks);
    updateList(m_queueList, m_queue);
    for (int i = 0; i < m_playlists.size() && i < m_playlistsList->count(); ++i) {
        if (m_playlists.at(i).id == cacheKey)
            m_playlistsList->item(i)->setIcon(icon);
    }
}

void TubeStageWindow::dockInteractiveDeck(QWidget *deckContent) {
    if (!m_oskDockHost || !deckContent)
        return;
    if (m_rootStack->currentIndex() != 1)
        m_preMirrorIdx = m_rootStack->currentIndex();
    m_oskDockHost->dockWidget(deckContent);
    m_rootStack->setCurrentIndex(1);
}

void TubeStageWindow::undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent) {
    if (!m_oskDockHost)
        return;
    if (m_oskDockHost->isDocked())
        m_oskDockHost->undockWidget(originalParentLayout, originalParent);
    if (m_rootStack->currentIndex() == 1)
        m_rootStack->setCurrentIndex(m_preMirrorIdx);
}

bool TubeStageWindow::isDeckDocked() const {
    return m_oskDockHost && m_oskDockHost->isDocked();
}

// ---------------------------------------------------------------------------
// TubeDeckWindow (Bottom Screen DP-1 800x600 — Unified Video + Music Controls)
// ---------------------------------------------------------------------------

TubeDeckWindow::TubeDeckWindow(TubeClient *client, TubeStageWindow *stage, QWidget *parent)
    : QWidget(parent), m_client(client), m_stage(stage) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoTube Player"));

    m_cfg = m_client ? m_client->config() : TubeConfigStore::loadConfig();
    m_subs = TubeConfigStore::loadSubscriptions();
    m_playlists = TubeConfigStore::loadPlaylists();
    m_audio = new duoshared::DuoMpvAudio(this);
    m_audio->setVolume(m_cfg.volume);
    m_video = m_stage ? m_stage->videoWidget() : nullptr;
    if (m_video) {
        m_video->setVolume(m_cfg.volume);
        m_video->setHwdec(m_cfg.hwdecMode);
    }

    buildUi();
    applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));
    updateModeUiState();

    m_oskWatcher = new duoshared::DuoOskWatcher(this);
    m_oskWatcher->attachBottomWindow(this);
    connect(m_oskWatcher, &duoshared::DuoOskWatcher::keyboardVisibilityChanged, this, [this](bool) {
        syncOskUiState();
    });
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (auto *le = qobject_cast<QLineEdit *>(now)) {
            if (isAncestorOf(le))
                m_activeInput = le;
        }
        if (m_oskWatcher && m_oskWatcher->isKeyboardOpen())
            syncOskUiState();
    });
    for (QLineEdit *le : {m_serverEdit, m_profileEdit, m_regionEdit, m_searchEdit}) {
        if (le)
            connect(le, &QLineEdit::textChanged, this, [this]() { syncOskUiState(); });
    }
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable()) {
        if (m_step0OskBtn) m_step0OskBtn->hide();
        if (m_step1OskBtn) m_step1OskBtn->hide();
        if (m_playerOskBtn) m_playerOskBtn->hide();
    }

    m_gamepad = new duoshared::DuoGamepad(this);
    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button b) {
        onGamepadButton(static_cast<int>(b));
    });

    m_screenInhibitor = new duoshared::DuoScreenInhibitor(QStringLiteral("DuoTube"), this);
    m_volSaveTimer = new QTimer(this);
    m_volSaveTimer->setSingleShot(true);
    m_volSaveTimer->setInterval(250);
    connect(m_volSaveTimer, &QTimer::timeout, this, [this]() {
        TubeConfigStore::saveConfig(m_cfg);
    });

    m_dimClockTimer = new QTimer(this);
    m_dimClockTimer->setInterval(15000);
    connect(m_dimClockTimer, &QTimer::timeout, this, [this]() {
        if (m_stage) {
            m_stage->setHeaderUserText(duoshared::readDeviceTelemetry(
                {m_lastDualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
        }
        if (m_dimOverlay && m_dimOverlay->isVisible())
            updateDimDetails();
    });
    m_dimClockTimer->start();

    m_nextUpTimer = new QTimer(this);
    m_nextUpTimer->setInterval(1000);
    connect(m_nextUpTimer, &QTimer::timeout, this, [this]() {
        --m_nextUpCountdownSec;
        if (m_nextUpCountdownSec <= 0) {
            const int target = m_nextUpTargetIdx;
            cancelNextUpCountdown();
            if (target >= 0 && target < m_queue.size()) {
                m_queueIdx = target;
                TubeConfigStore::saveQueue(m_queue, m_queueIdx);
                if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
                playTrack(m_queue.at(m_queueIdx));
            }
            return;
        }
        if (m_stage && m_nextUpTargetIdx >= 0 && m_nextUpTargetIdx < m_queue.size()) {
            m_stage->showNextUpCountdown(m_queue.at(m_nextUpTargetIdx).displayTitle(),
                                         m_nextUpCountdownSec, 5);
        }
    });

    if (m_audio) {
        connect(m_audio, &duoshared::DuoMpvAudio::positionChanged, this,
                [this](double sec) { onPlaybackPositionTick(false, sec); });
        connect(m_audio, &duoshared::DuoMpvAudio::durationChanged, this,
                [this](double dur) { onPlaybackDurationTick(false, dur); });
        connect(m_audio, &duoshared::DuoMpvAudio::pauseChanged, this,
                [this](bool paused) { onPlaybackPauseTick(false, paused); });
        connect(m_audio, &duoshared::DuoMpvAudio::trackEnded, this,
                [this]() { onPlaybackEndTick(false); });
        connect(m_audio, &duoshared::DuoMpvAudio::playbackError, this, [this](const QString &msg) {
            if (!m_playingVideo)
                m_statusLabel->setText(QStringLiteral("Audio error: %1").arg(msg));
        });
    }

    if (m_video) {
        connect(m_video, &TubeVideoWidget::positionChanged, this,
                [this](double sec) { onPlaybackPositionTick(true, sec); });
        connect(m_video, &TubeVideoWidget::durationChanged, this,
                [this](double dur) { onPlaybackDurationTick(true, dur); });
        connect(m_video, &TubeVideoWidget::pauseChanged, this,
                [this](bool paused) { onPlaybackPauseTick(true, paused); });
        connect(m_video, &TubeVideoWidget::videoSizeChanged, this, [this](int w, int h) {
            if (m_playingVideo && w > 0 && h > 0) {
                m_statusLabel->setText(QStringLiteral("Video %1x%2 · %3")
                                           .arg(w)
                                           .arg(h)
                                           .arg(m_cfg.sponsorBlockEnabled ? QStringLiteral("SponsorBlock ON")
                                                                          : QStringLiteral("SponsorBlock OFF")));
            }
        });
        connect(m_video, &TubeVideoWidget::playbackEnded, this,
                [this]() { onPlaybackEndTick(true); });
        connect(m_video, &TubeVideoWidget::playbackError, this, [this](const QString &msg) {
            if (m_playingVideo)
                m_statusLabel->setText(QStringLiteral("Video error: %1").arg(msg));
        });
    }

    if (m_client) {
        connect(m_client, &TubeClient::serverProbed, this, &TubeDeckWindow::onServerProbed);
        connect(m_client, &TubeClient::upstreamStatusReady, this, &TubeDeckWindow::onUpstreamStatusReady);
        connect(m_client, &TubeClient::upstreamUpdateFinished, this, &TubeDeckWindow::onUpstreamUpdateFinished);
        connect(m_client, &TubeClient::tracksLoaded, this, &TubeDeckWindow::onTracksLoaded);
        connect(m_client, &TubeClient::playlistsLoaded, this, &TubeDeckWindow::onPlaylistsLoaded);
        connect(m_client, &TubeClient::playlistImported, this, [this](const TubePlaylist &pl) {
            bool replaced = false;
            for (int i = 0; i < m_playlists.size(); ++i) {
                if (m_playlists[i].id == pl.id) {
                    m_playlists[i] = pl;
                    replaced = true;
                    break;
                }
            }
            if (!replaced)
                m_playlists.append(pl);
            TubeConfigStore::savePlaylists(m_playlists);
            if (m_stage) m_stage->setPlaylists(m_playlists);
        });
        connect(m_client, &TubeClient::playbackResolved, this, &TubeDeckWindow::onPlaybackResolved);
        connect(m_client, &TubeClient::sponsorSegmentsLoaded, this, &TubeDeckWindow::onSponsorSegmentsLoaded);
        connect(m_client, &TubeClient::artworkReady, this, &TubeDeckWindow::onArtworkReady);
    }

    if (m_stage) {
        connect(m_stage, &TubeStageWindow::trackPlayRequested, this,
                [this](const TubeTrack &, const QVector<TubeTrack> &ctx, int idx) { playQueue(ctx, idx); });
        connect(m_stage, &TubeStageWindow::queueIndexRequested, this,
                [this](int idx) { playQueue(m_queue, idx); });
        connect(m_stage, &TubeStageWindow::queueRemoveRequested, this, [this](int idx) {
            if (idx < 0 || idx >= m_queue.size())
                return;
            const bool removedActive = (idx == m_queueIdx);
            m_queue.removeAt(idx);
            if (m_queue.isEmpty()) {
                cancelNextUpCountdown();
                m_queueIdx = -1;
                m_mediaLoaded = false;
                if (m_video) m_video->stop();
                if (m_audio) m_audio->stop();
                if (m_stage) m_stage->showLibraryStage();
                m_playingVideo = false;
            } else if (removedActive) {
                cancelNextUpCountdown();
                m_queueIdx = std::clamp(idx, 0, static_cast<int>(m_queue.size()) - 1);
                playTrack(m_queue.at(m_queueIdx));
            } else if (idx < m_queueIdx) {
                --m_queueIdx;
            }
            TubeConfigStore::saveQueue(m_queue, m_queueIdx);
            if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
            updateNowPlayingCard();
        });
        connect(m_stage, &TubeStageWindow::queueClearRequested, this, [this]() {
            cancelNextUpCountdown();
            m_queue.clear();
            m_queueIdx = -1;
            m_mediaLoaded = false;
            if (m_video) m_video->stop();
            if (m_audio) m_audio->stop();
            m_playingVideo = false;
            if (m_stage) {
                m_stage->showLibraryStage();
                m_stage->setQueue({}, -1);
            }
            TubeConfigStore::saveQueue({}, 0);
            m_titleLabel->setText(QStringLiteral("Ready"));
            m_artistLabel->setText(QStringLiteral("Queue cleared"));
        });
        connect(m_stage, &TubeStageWindow::saveQueueAsPlaylistRequested, this, [this](const QString &rawName) {
            if (m_queue.isEmpty())
                return;
            TubePlaylist pl;
            pl.id = QStringLiteral("local_%1").arg(QDateTime::currentMSecsSinceEpoch());
            pl.name = rawName.isEmpty() ? m_queue.first().displayTitle() : rawName;
            pl.thumbnailUrl = m_queue.first().artworkUrl;
            pl.tracks = m_queue;
            pl.trackCount = m_queue.size();
            m_playlists.append(pl);
            TubeConfigStore::savePlaylists(m_playlists);
            m_stage->setPlaylists(m_playlists);
        });
        connect(m_stage, &TubeStageWindow::importPlaylistRequested, this, [this](const QString &id) {
            if (m_stage) m_stage->setLoading(true, QStringLiteral("Importing playlist..."));
            if (m_client)
                m_client->fetchPlaylistTracks(id, true);
        });
        connect(m_stage, &TubeStageWindow::deletePlaylistRequested, this, [this](const QString &pid) {
            for (int i = 0; i < m_playlists.size(); ++i) {
                if (m_playlists[i].id == pid) {
                    m_playlists.removeAt(i);
                    break;
                }
            }
            TubeConfigStore::savePlaylists(m_playlists);
            if (m_stage) m_stage->setPlaylists(m_playlists);
        });
        connect(m_stage, &TubeStageWindow::playlistRequested, this, [this](const QString &pid) {
            if (m_stage) m_stage->setLoading(true, QStringLiteral("Loading playlist..."));
            if (m_client) m_client->fetchPlaylistTracks(pid, false);
        });
        connect(m_stage, &TubeStageWindow::channelVideosRequested, this, [this](const QString &cid) {
            if (m_stage) m_stage->setLoading(true, QStringLiteral("Loading channel uploads..."));
            if (m_client) m_client->fetchChannelVideos(cid);
        });
        connect(m_stage, &TubeStageWindow::nextUpPlayNowRequested, this, [this]() {
            const int target = m_nextUpTargetIdx;
            cancelNextUpCountdown();
            if (target >= 0 && target < m_queue.size()) {
                m_queueIdx = target;
                TubeConfigStore::saveQueue(m_queue, m_queueIdx);
                if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
                playTrack(m_queue.at(m_queueIdx));
            }
        });
        connect(m_stage, &TubeStageWindow::nextUpCancelRequested, this, [this]() {
            cancelNextUpCountdown();
            if (m_stage) m_stage->showLibraryStage();
            m_playingVideo = false;
            m_mediaLoaded = false;
            setPlayPauseButtonState(true);
            syncPowerFlags();
            updateModeUiState();
        });
        connect(m_stage, &TubeStageWindow::unsubscribeRequested, this, [this](const QString &cid) {
            for (int i = 0; i < m_subs.size(); ++i) {
                if (m_subs[i].id == cid) {
                    m_subs.removeAt(i);
                    break;
                }
            }
            TubeConfigStore::saveSubscriptions(m_subs);
            if (m_stage) m_stage->setSubscriptions(m_subs);
            updateSubscribeButton();
        });
        connect(m_stage, &TubeStageWindow::gestureVolumeRequested, this, [this](int pct) {
            if (m_volSlider)
                m_volSlider->setValue(std::clamp(pct, 0, 100));
        });
        if (auto *gf = m_stage->videoGestureFilter()) {
            gf->setVolumeGetter([this]() { return m_cfg.volume; });
        }
        connect(m_stage, &TubeStageWindow::themeToggleRequested, m_themeBtn, &QPushButton::click);
        connect(m_stage, &TubeStageWindow::quitRequested, this, &TubeDeckWindow::quitRequested);

        // Connect before populating so initial row 0 loads channel uploads cleanly
        m_stage->setSubscriptions(m_subs);
        m_stage->setPlaylists(m_playlists);
    }
}

void TubeDeckWindow::closeEvent(QCloseEvent *event) {
    if (m_stage && m_stage->isDeckDocked())
        m_stage->undockInteractiveDeck(m_outerLayout, this);
    if (m_dimOverlay)
        m_dimOverlay->restoreBacklightIfDimmed();
    stopPlayback();
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void TubeDeckWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (m_dimOverlay)
        m_dimOverlay->setGeometry(rect());
}

void TubeDeckWindow::buildUi() {
    m_outerLayout = new QVBoxLayout(this);
    m_outerLayout->setContentsMargins(0, 0, 0, 0);
    m_outerLayout->setSpacing(0);

    m_oskPlaceholder = new duoshared::DuoOskDeckPlaceholder(QStringLiteral("DuoTube"), this);
    m_oskPlaceholder->hide();
    m_outerLayout->addWidget(m_oskPlaceholder);

    m_rootStack = new QStackedWidget(this);
    m_rootStack->addWidget(createSetupPage());
    m_rootStack->addWidget(createPlayerPage());
    m_outerLayout->addWidget(m_rootStack, 1);

    m_dimOverlay = new duoshared::CinemaDimOverlay(this);
    m_dimOverlay->setAccentColor(duoshared::appBrand(duoshared::AppId::DuoTube).accentHex);
    m_dimOverlay->hide();
    connect(m_dimOverlay, &duoshared::CinemaDimOverlay::wakeRequested, m_dimOverlay, &QWidget::hide);
}

QWidget *TubeDeckWindow::createSetupPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(24, 16, 24, 16);
    lay->setSpacing(10);

    auto *hdrRow = new QHBoxLayout();
    auto *iconLbl = new QLabel(page);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(44, duoshared::AppId::DuoTube));
    auto *titleLbl = new QLabel(QStringLiteral("DuoTube  ·  YouTube + Music"), page);
    titleLbl->setObjectName(QStringLiteral("PageTitle"));
    auto *quitBtn = new QPushButton(QStringLiteral("Quit"), page);
    quitBtn->setMinimumHeight(46);
    connect(quitBtn, &QPushButton::clicked, this, &TubeDeckWindow::quitRequested);
    hdrRow->addWidget(iconLbl);
    hdrRow->addWidget(titleLbl, 1);
    hdrRow->addWidget(quitBtn);
    lay->addLayout(hdrRow);

    m_setupStepStack = new QStackedWidget(page);
    lay->addWidget(m_setupStepStack, 1);

    // Step 0: Server / Backend source ONLY
    auto *step0 = new QFrame(page);
    step0->setObjectName(QStringLiteral("CardFrame"));
    auto *s0Lay = new QVBoxLayout(step0);
    s0Lay->setContentsMargins(20, 16, 20, 16);
    s0Lay->setSpacing(10);

    auto *s0Title = new QLabel(QStringLiteral("YouTube Source"), step0);
    s0Title->setObjectName(QStringLiteral("SectionHeading"));
    auto *s0Hint = new QLabel(
        QStringLiteral("Enter server address or use built-in mode."),
        step0);
    s0Hint->setObjectName(QStringLiteral("SecondaryText"));
    s0Hint->setWordWrap(true);

    m_serverEdit = new QLineEdit(step0);
    m_serverEdit->setPlaceholderText(QStringLiteral("server.example.com"));
    QStringList allServers;
    if (!m_cfg.serverUrl.trimmed().isEmpty())
        allServers.append(m_cfg.serverUrl.trimmed());
    for (const QString &fb : m_cfg.fallbackServers) {
        if (!fb.trimmed().isEmpty() && !allServers.contains(fb.trimmed()))
            allServers.append(fb.trimmed());
    }
    m_serverEdit->setText(allServers.join(QStringLiteral(", ")));
    m_serverEdit->setMinimumHeight(46);
    connect(m_serverEdit, &QLineEdit::returnPressed, this, &TubeDeckWindow::onProbeClicked);

    auto *upstreamRow = new QHBoxLayout();
    upstreamRow->setSpacing(8);
    m_upstreamStatusLabel = new QLabel(QStringLiteral("Built-in engine: checking…"), step0);
    m_upstreamStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_updateUpstreamBtn = new QPushButton(QStringLiteral("↻ Update Engine"), step0);
    m_updateUpstreamBtn->setMinimumHeight(38);
    m_updateUpstreamBtn->setEnabled(TubeClient::isYtDlpAvailable());
    connect(m_updateUpstreamBtn, &QPushButton::clicked, this, [this]() {
        if (!m_client)
            return;
        m_updateUpstreamBtn->setEnabled(false);
        m_setupStatusLabel->setText(QStringLiteral("Updating playback engine…"));
        m_client->updateUpstreamBackend();
    });
    upstreamRow->addWidget(m_upstreamStatusLabel, 1);
    upstreamRow->addWidget(m_updateUpstreamBtn);

    m_setupStatusLabel = new QLabel(step0);
    m_setupStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_setupStatusLabel->setWordWrap(true);

    auto *s0Btns = new QHBoxLayout();
    m_probeBtn = new QPushButton(QStringLiteral("Continue →"), step0);
    m_probeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_probeBtn->setMinimumHeight(46);
    connect(m_probeBtn, &QPushButton::clicked, this, &TubeDeckWindow::onProbeClicked);

    const bool hasYtDlp = TubeClient::isYtDlpAvailable();
    m_ytdlpDirectBtn = new QPushButton(hasYtDlp
                                           ? QStringLiteral("Built-In Mode")
                                           : QStringLiteral("Built-In Unavailable"),
                                       step0);
    m_ytdlpDirectBtn->setEnabled(hasYtDlp);
    m_ytdlpDirectBtn->setMinimumHeight(46);
    connect(m_ytdlpDirectBtn, &QPushButton::clicked, this, &TubeDeckWindow::onEnterYtDlpClicked);

    m_step0OskBtn = new QPushButton(QStringLiteral("⌨"), step0);
    m_step0OskBtn->setMinimumSize(54, 46);
    connect(m_step0OskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_serverEdit;
        m_serverEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    s0Btns->addWidget(m_probeBtn, 1);
    s0Btns->addWidget(m_ytdlpDirectBtn);
    s0Btns->addWidget(m_step0OskBtn);

    s0Lay->addWidget(s0Title);
    s0Lay->addWidget(s0Hint);
    s0Lay->addWidget(m_serverEdit);
    s0Lay->addLayout(upstreamRow);
    s0Lay->addWidget(m_setupStatusLabel);
    s0Lay->addStretch(1);
    s0Lay->addLayout(s0Btns);
    m_setupStepStack->addWidget(step0);

    // Step 1: Preferences (scrollable so never clipped on 800x600 DP-1)
    auto *step1Scroll = new QScrollArea(page);
    step1Scroll->setWidgetResizable(true);
    step1Scroll->setFrameShape(QFrame::NoFrame);
    duoshared::enableTouchScroll(step1Scroll);
    auto *step1 = new QFrame(step1Scroll);
    step1->setObjectName(QStringLiteral("CardFrame"));
    auto *s1Lay = new QVBoxLayout(step1);
    s1Lay->setContentsMargins(18, 14, 18, 14);
    s1Lay->setSpacing(10);

    auto *s1Top = new QHBoxLayout();
    auto *backBtn = new QPushButton(QStringLiteral("← Back"), step1);
    backBtn->setMinimumHeight(42);
    connect(backBtn, &QPushButton::clicked, this, [this]() {
        m_setupStepStack->setCurrentIndex(0);
        syncOskUiState();
    });
    m_step1BackendLabel = new QLabel(step1);
    m_step1BackendLabel->setObjectName(QStringLiteral("AccentText"));
    m_step1OskBtn = new QPushButton(QStringLiteral("⌨"), step1);
    m_step1OskBtn->setMinimumSize(50, 42);
    connect(m_step1OskBtn, &QPushButton::clicked, this, [this]() {
        if (m_activeInput != m_profileEdit && m_activeInput != m_regionEdit)
            m_activeInput = m_profileEdit;
        if (m_activeInput) m_activeInput->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    s1Top->addWidget(backBtn);
    s1Top->addWidget(m_step1BackendLabel, 1);
    s1Top->addWidget(m_step1OskBtn);

    auto *rowMeta = new QHBoxLayout();
    m_profileEdit = new QLineEdit(step1);
    m_profileEdit->setPlaceholderText(QStringLiteral("Profile label"));
    m_profileEdit->setText(m_cfg.profileLabel);
    m_regionEdit = new QLineEdit(step1);
    m_regionEdit->setPlaceholderText(QStringLiteral("Region (US)"));
    m_regionEdit->setText(m_cfg.region);
    m_regionEdit->setMaximumWidth(110);
    m_setupQualityCombo = new QComboBox(step1);
    m_setupQualityCombo->addItems({QStringLiteral("360p"), QStringLiteral("480p"), QStringLiteral("720p"), QStringLiteral("1080p")});
    m_setupQualityCombo->setCurrentIndex(qualityIndexFromHeight(m_cfg.maxVideoHeight));
    duoshared::enableTouchCombo(m_setupQualityCombo);
    rowMeta->addWidget(m_profileEdit, 1);
    rowMeta->addWidget(m_regionEdit);
    rowMeta->addWidget(m_setupQualityCombo);

    m_setupMusicOnlyCheck = new QCheckBox(QStringLiteral("Audio-only mode"), step1);
    m_setupMusicOnlyCheck->setChecked(m_cfg.musicOnlyMode);

    m_setupSponsorBlockCheck = new QCheckBox(QStringLiteral("Auto-skip sponsor segments"), step1);
    m_setupSponsorBlockCheck->setChecked(m_cfg.sponsorBlockEnabled);

    m_setupAutoFailoverCheck = new QCheckBox(QStringLiteral("Automatic server failover"), step1);
    m_setupAutoFailoverCheck->setChecked(parseBackendMode(m_cfg.backendMode) == TubeBackendMode::Auto);

    m_mirrorOskCheck = new QCheckBox(QStringLiteral("Show controls on top while typing"), step1);
    m_mirrorOskCheck->setChecked(m_cfg.mirrorOskToTop);
    connect(m_mirrorOskCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.mirrorOskToTop = on;
        TubeConfigStore::saveConfig(m_cfg);
        syncOskUiState();
    });

    auto *s1BottomRow = new QHBoxLayout();
    s1BottomRow->setSpacing(10);

    m_finishSetupBtn = new QPushButton(QStringLiteral("Open DuoTube"), step1);
    m_finishSetupBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_finishSetupBtn->setMinimumHeight(48);
    connect(m_finishSetupBtn, &QPushButton::clicked, this, &TubeDeckWindow::onCompleteStep1Clicked);

    auto *aboutBtn = new QPushButton(QStringLiteral("About DuoTube"), step1);
    aboutBtn->setMinimumHeight(48);
    connect(aboutBtn, &QPushButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle(QStringLiteral("About DuoTube"));
        dlg.setModal(true);
        dlg.resize(680, 440);
        dlg.setStyleSheet(duoshared::duoAppStyleSheet(
            duoshared::parseThemeMode(m_cfg.themeMode), duoshared::AppId::DuoTube));
        auto *dLay = new QVBoxLayout(&dlg);
        dLay->setContentsMargins(18, 16, 18, 14);
        dLay->setSpacing(10);

        auto *hdr = new QLabel(QStringLiteral("DuoTube v%1").arg(QStringLiteral(DUOTUBE_VERSION)), &dlg);
        hdr->setObjectName(QStringLiteral("PageTitle"));
        auto *summary = new QLabel(
            QStringLiteral("Dual-screen YouTube video and music player with ad-free playback."), &dlg);
        summary->setObjectName(QStringLiteral("SecondaryText"));
        summary->setWordWrap(true);
        dLay->addWidget(hdr);
        dLay->addWidget(summary);

        auto *sa = new QScrollArea(&dlg);
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        duoshared::enableTouchScroll(sa);
        auto *card = new QFrame(sa);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *cLay = new QVBoxLayout(card);
        cLay->setContentsMargins(14, 12, 14, 12);
        cLay->setSpacing(8);

        auto *techHdr = new QLabel(QStringLiteral("Technical Details"), card);
        techHdr->setObjectName(QStringLiteral("SectionHeading"));
        auto *techBody = new QLabel(
            QStringLiteral(
                "• Runtime: Native Qt6 / C++20 (Zero-Electron)\n"
                "• Video & Audio Engine: libmpv2 OpenGL with Venus V4L2-M2M hardware decode & PipeWire/ALSA\n"
                "• Stream Resolution: Local upstream yt-dlp worker + Piped / Invidious / Companion failover & Atom/RSS fast-path\n"
                "• Playback Features: SponsorBlock auto-skip, chapters, local subscriptions & playlists\n"
                "• Display Routing: Wayland dual-screen (DSI-1 Stage + DP-1 Deck), Cinema Dim & lid-closed audio"),
            card);
        techBody->setObjectName(QStringLiteral("SecondaryText"));
        techBody->setWordWrap(true);
        cLay->addWidget(techHdr);
        cLay->addWidget(techBody);
        cLay->addStretch(1);
        sa->setWidget(card);
        dLay->addWidget(sa, 1);

        auto *closeBtn = new QPushButton(QStringLiteral("Close"), &dlg);
        closeBtn->setObjectName(QStringLiteral("PrimaryButton"));
        closeBtn->setMinimumHeight(44);
        connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
        dLay->addWidget(closeBtn);
        dlg.exec();
    });

    s1BottomRow->addWidget(m_finishSetupBtn, 1);
    s1BottomRow->addWidget(aboutBtn);

    s1Lay->addLayout(s1Top);
    s1Lay->addLayout(rowMeta);
    s1Lay->addWidget(m_setupMusicOnlyCheck);
    s1Lay->addWidget(m_setupSponsorBlockCheck);
    s1Lay->addWidget(m_setupAutoFailoverCheck);
    s1Lay->addWidget(m_mirrorOskCheck);
    s1Lay->addStretch(1);
    s1Lay->addLayout(s1BottomRow);
    step1Scroll->setWidget(step1);
    m_setupStepStack->addWidget(step1Scroll);

    return page;
}

QWidget *TubeDeckWindow::createPlayerPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(12, 8, 12, 10);
    lay->setSpacing(6);

    // Row 1: Search + Source / Theme Bar
    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(6);

    m_searchEdit = new QLineEdit(page);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search YouTube videos or music..."));
    m_searchEdit->setMinimumHeight(42);
    auto submitSearch = [this]() {
        duoshared::DuoOskWatcher::hideOsk();
        if (m_loadingBar) m_loadingBar->show();
        if (m_stage) m_stage->setLoading(true, QStringLiteral("Searching YouTube..."));
        m_client->searchTracks(m_searchEdit->text());
    };
    connect(m_searchEdit, &QLineEdit::returnPressed, this, submitSearch);

    m_searchBtn = new QPushButton(QStringLiteral("Search"), page);
    m_searchBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_searchBtn->setMinimumHeight(42);
    connect(m_searchBtn, &QPushButton::clicked, this, submitSearch);

    m_playerOskBtn = new QPushButton(QStringLiteral("⌨"), page);
    m_playerOskBtn->setMinimumSize(46, 42);
    connect(m_playerOskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_searchEdit;
        m_searchEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    m_setupOpenBtn = new QPushButton(QStringLiteral("Settings"), page);
    m_setupOpenBtn->setMinimumHeight(42);
    connect(m_setupOpenBtn, &QPushButton::clicked, this, [this]() {
        m_mediaLoaded = false;
        m_playingVideo = false;
        if (m_video) m_video->stop();
        if (m_audio) m_audio->stop();
        if (m_stage) m_stage->showLibraryStage();
        if (m_serverEdit) m_serverEdit->setText(m_cfg.serverUrl);
        if (m_profileEdit) m_profileEdit->setText(m_cfg.profileLabel);
        if (m_regionEdit) m_regionEdit->setText(m_cfg.region);
        m_mirrorOskCheck->setChecked(m_cfg.mirrorOskToTop);
        m_setupMusicOnlyCheck->setChecked(m_cfg.musicOnlyMode);
        m_setupSponsorBlockCheck->setChecked(m_cfg.sponsorBlockEnabled);
        if (m_setupAutoFailoverCheck)
            m_setupAutoFailoverCheck->setChecked(parseBackendMode(m_cfg.backendMode) == TubeBackendMode::Auto);
        m_setupQualityCombo->setCurrentIndex(qualityIndexFromHeight(m_cfg.maxVideoHeight));
        m_rootStack->setCurrentIndex(0);
        m_setupStepStack->setCurrentIndex(0);
        if (m_client)
            m_client->checkUpstreamStatus();
    });

    m_themeBtn = new QPushButton(QStringLiteral("Theme"), page);
    m_themeBtn->setMinimumHeight(42);
    connect(m_themeBtn, &QPushButton::clicked, this, [this]() {
        const auto cur = duoshared::parseThemeMode(m_cfg.themeMode);
        const auto next = (cur == duoshared::ThemeMode::Amoled) ? duoshared::ThemeMode::Midnight : duoshared::ThemeMode::Amoled;
        m_cfg.themeMode = duoshared::themeModeKey(next);
        TubeConfigStore::saveConfig(m_cfg);
        applyTheme(next);
    });

    topRow->addWidget(m_searchEdit, 1);
    topRow->addWidget(m_searchBtn);
    topRow->addWidget(m_playerOskBtn);
    topRow->addWidget(m_setupOpenBtn);
    topRow->addWidget(m_themeBtn);
    lay->addLayout(topRow);

    m_loadingBar = duoshared::createLoadingBar(page);
    lay->addWidget(m_loadingBar);

    // Row 2: Video / Music-Only / Stage / Quality / SponsorBlock / Speed strip
    auto *modeRow = new QHBoxLayout();
    modeRow->setSpacing(6);

    m_musicOnlyBtn = new QPushButton(QStringLiteral("Music Only"), page);
    m_musicOnlyBtn->setCheckable(true);
    m_musicOnlyBtn->setChecked(m_cfg.musicOnlyMode);
    m_musicOnlyBtn->setMinimumHeight(44);
    connect(m_musicOnlyBtn, &QPushButton::toggled, this, &TubeDeckWindow::onToggleMusicOnly);

    m_stageToggleBtn = new QPushButton(QStringLiteral("Browse Library"), page);
    m_stageToggleBtn->setMinimumHeight(44);
    connect(m_stageToggleBtn, &QPushButton::clicked, this, [this]() {
        if (!m_stage)
            return;
        if (m_stage->isDeckDocked())
            return;
        if (m_stage->isShowingVideo()) {
            m_stage->showLibraryStage();
            m_stageToggleBtn->setText(QStringLiteral("Show Video"));
        } else if (m_playingVideo) {
            m_stage->showVideoStage();
            m_stageToggleBtn->setText(QStringLiteral("Browse Library"));
        } else {
            m_stage->switchTab(TubeStageWindow::TabHome);
        }
    });

    m_qualityCombo = new QComboBox(page);
    m_qualityCombo->addItems({QStringLiteral("360p"), QStringLiteral("480p"), QStringLiteral("720p"), QStringLiteral("1080p")});
    m_qualityCombo->setCurrentIndex(qualityIndexFromHeight(m_cfg.maxVideoHeight));
    duoshared::enableTouchCombo(m_qualityCombo);
    m_qualityCombo->setMinimumHeight(44);
    connect(m_qualityCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        const int nextH = heightFromQualityIndex(idx);
        if (nextH == m_cfg.maxVideoHeight)
            return;
        m_cfg.maxVideoHeight = nextH;
        TubeConfigStore::saveConfig(m_cfg);
        m_client->setConfig(m_cfg);
        if (!m_cfg.musicOnlyMode && m_mediaLoaded && m_queueIdx >= 0 && m_queueIdx < m_queue.size())
            playTrack(m_queue.at(m_queueIdx), activePosition(), activeIsPaused());
    });

    m_sponsorBlockBtn = new QPushButton(m_cfg.sponsorBlockEnabled ? QStringLiteral("SB On") : QStringLiteral("SB Off"), page);
    m_sponsorBlockBtn->setCheckable(true);
    m_sponsorBlockBtn->setChecked(m_cfg.sponsorBlockEnabled);
    m_sponsorBlockBtn->setMinimumHeight(44);
    connect(m_sponsorBlockBtn, &QPushButton::toggled, this, [this](bool on) {
        m_cfg.sponsorBlockEnabled = on;
        m_sponsorBlockBtn->setText(on ? QStringLiteral("SB On") : QStringLiteral("SB Off"));
        TubeConfigStore::saveConfig(m_cfg);
        m_client->setConfig(m_cfg);
        if (on && m_mediaLoaded && m_queueIdx >= 0 && m_queueIdx < m_queue.size())
            m_client->fetchSponsorSegments(m_queue.at(m_queueIdx).id);
        else if (!on) {
            m_sponsorSegs.clear();
            m_skippedSegs.clear();
        }
    });

    m_speedBtn = new QPushButton(QStringLiteral("1.0x"), page);
    m_speedBtn->setMinimumHeight(44);
    connect(m_speedBtn, &QPushButton::clicked, this, [this]() {
        double next = 1.0;
        if (m_playbackSpeed < 1.15) next = 1.25;
        else if (m_playbackSpeed < 1.40) next = 1.5;
        else if (m_playbackSpeed < 1.85) next = 2.0;
        else next = 1.0;
        setActiveSpeed(next);
    });

    modeRow->addWidget(m_musicOnlyBtn);
    modeRow->addWidget(m_stageToggleBtn, 1);
    modeRow->addWidget(m_qualityCombo);
    modeRow->addWidget(m_sponsorBlockBtn);
    modeRow->addWidget(m_speedBtn);
    lay->addLayout(modeRow);

    // Row 3: Now Playing Card + Local Subscribe + Chapters
    auto *playerCard = new QFrame(page);
    playerCard->setObjectName(QStringLiteral("CardFrame"));
    auto *pcLay = new QHBoxLayout(playerCard);
    pcLay->setContentsMargins(12, 10, 12, 10);
    pcLay->setSpacing(12);

    m_artLabel = new QLabel(playerCard);
    m_artLabel->setFixedSize(kDeckArtSize, kDeckArtSize);
    m_artLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(kDeckArtSize, duoshared::AppId::DuoTube));
    pcLay->addWidget(m_artLabel);

    auto *metaCol = new QVBoxLayout();
    metaCol->setSpacing(4);
    m_titleLabel = new QLabel(QStringLiteral("Ready"), playerCard);
    m_titleLabel->setObjectName(QStringLiteral("PlayTitle"));
    m_titleLabel->setWordWrap(true);

    auto *chanRow = new QHBoxLayout();
    chanRow->setSpacing(8);
    m_artistLabel = new QLabel(QStringLiteral("No video selected"), playerCard);
    m_artistLabel->setObjectName(QStringLiteral("AccentText"));
    m_subscribeBtn = new QPushButton(QStringLiteral("+ Subscribe"), playerCard);
    m_subscribeBtn->setMinimumHeight(40);
    m_subscribeBtn->setEnabled(false);
    connect(m_subscribeBtn, &QPushButton::clicked, this, &TubeDeckWindow::onToggleSubscribe);
    chanRow->addWidget(m_artistLabel, 1);
    chanRow->addWidget(m_subscribeBtn);

    auto *statRow = new QHBoxLayout();
    statRow->setSpacing(8);
    m_statusLabel = new QLabel(QStringLiteral("Ready"), playerCard);
    m_statusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_chapterCombo = new QComboBox(playerCard);
    m_chapterCombo->setMinimumHeight(40);
    duoshared::enableTouchCombo(m_chapterCombo);
    m_chapterCombo->hide();
    connect(m_chapterCombo, qOverload<int>(&QComboBox::activated), this, [this](int idx) {
        if (idx >= 0 && idx < m_chapters.size())
            seekActive(m_chapters.at(idx).startSeconds);
    });
    statRow->addWidget(m_statusLabel, 1);
    statRow->addWidget(m_chapterCombo);

    metaCol->addStretch(1);
    metaCol->addWidget(m_titleLabel);
    metaCol->addLayout(chanRow);
    metaCol->addLayout(statRow);
    metaCol->addStretch(1);
    pcLay->addLayout(metaCol, 1);
    lay->addWidget(playerCard, 1);

    // Row 4: Timeline SeekBar
    auto *seekRow = new QHBoxLayout();
    m_posLabel = new QLabel(QStringLiteral("00:00"), page);
    m_posLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_seekSlider = new duoshared::TouchSlider(Qt::Horizontal, page);
    m_seekSlider->setRange(0, 100);
    m_durLabel = new QLabel(QStringLiteral("00:00"), page);
    m_durLabel->setObjectName(QStringLiteral("SecondaryText"));
    connect(m_seekSlider, &QSlider::sliderPressed, this, [this]() {
        m_userScrubbing = true;
        if (m_stage && m_playingVideo)
            m_stage->showScrubPreview(static_cast<double>(m_seekSlider->value()), activePosition(), activeDuration());
    });
    connect(m_seekSlider, &QSlider::sliderMoved, this, [this](int val) {
        m_posLabel->setText(duoshared::formatDuration(static_cast<double>(val)));
        if (m_stage && m_playingVideo)
            m_stage->showScrubPreview(static_cast<double>(val), activePosition(), activeDuration());
    });
    connect(m_seekSlider, &QSlider::sliderReleased, this, [this]() {
        m_userScrubbing = false;
        if (m_stage) m_stage->hideScrubPreview();
        seekActive(static_cast<double>(m_seekSlider->value()));
    });
    seekRow->addWidget(m_posLabel);
    seekRow->addWidget(m_seekSlider, 1);
    seekRow->addWidget(m_durLabel);
    lay->addLayout(seekRow);

    // Row 5: Big Transport Row
    auto *transRow = new QHBoxLayout();
    transRow->setSpacing(8);

    m_shuffleBtn = new QPushButton(QStringLiteral("Shuffle"), page);
    m_shuffleBtn->setCheckable(true);
    m_shuffleBtn->setChecked(m_cfg.shuffle);
    m_shuffleBtn->setMinimumHeight(56);
    connect(m_shuffleBtn, &QPushButton::clicked, this, [this](bool on) {
        m_cfg.shuffle = on;
        TubeConfigStore::saveConfig(m_cfg);
    });

    m_prevBtn = new QPushButton(QStringLiteral("⏮  Prev"), page);
    m_prevBtn->setMinimumHeight(64);
    connect(m_prevBtn, &QPushButton::clicked, this, [this]() { stepQueue(-1); });

    m_playPauseBtn = new QPushButton(page);
    m_playPauseBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_playPauseBtn->setMinimumHeight(60);
    setPlayPauseButtonState(true);
    connect(m_playPauseBtn, &QPushButton::clicked, this, [this]() {
        if ((!m_mediaLoaded || m_queueIdx < 0) && !m_queue.isEmpty())
            playQueue(m_queue, (m_queueIdx >= 0 && m_queueIdx < m_queue.size()) ? m_queueIdx : 0);
        else
            toggleActivePause();
    });

    m_stopBtn = new QPushButton(page);
    m_stopBtn->setObjectName(QStringLiteral("DangerButton"));
    m_stopBtn->setIcon(duoshared::transportIcon(QStringLiteral("stop"), 18));
    m_stopBtn->setIconSize(QSize(18, 18));
    m_stopBtn->setMinimumSize(58, 60);
    connect(m_stopBtn, &QPushButton::clicked, this, &TubeDeckWindow::stopPlayback);

    m_nextBtn = new QPushButton(QStringLiteral("Next  ⏭"), page);
    m_nextBtn->setMinimumHeight(60);
    connect(m_nextBtn, &QPushButton::clicked, this, [this]() { stepQueue(+1); });

    m_repeatBtn = new QPushButton(QStringLiteral("Repeat"), page);
    m_repeatBtn->setCheckable(true);
    m_repeatBtn->setChecked(m_cfg.repeatOne);
    m_repeatBtn->setMinimumHeight(54);
    connect(m_repeatBtn, &QPushButton::clicked, this, [this](bool on) {
        m_cfg.repeatOne = on;
        TubeConfigStore::saveConfig(m_cfg);
    });

    transRow->addWidget(m_shuffleBtn);
    transRow->addWidget(m_prevBtn, 1);
    transRow->addWidget(m_playPauseBtn, 2);
    transRow->addWidget(m_stopBtn);
    transRow->addWidget(m_nextBtn, 1);
    transRow->addWidget(m_repeatBtn);
    lay->addLayout(transRow);

    // Row 6: Volume + Background Play + Cinema Dim
    auto *volRow = new QHBoxLayout();
    volRow->setSpacing(6);
    auto *volDown = new QPushButton(QStringLiteral("Vol -"), page);
    volDown->setMinimumHeight(44);
    connect(volDown, &QPushButton::clicked, this, [this]() { m_volSlider->setValue(std::max(0, m_cfg.volume - 10)); });

    m_volSlider = new duoshared::TouchSlider(Qt::Horizontal, page);
    m_volSlider->setRange(0, 100);
    m_volSlider->setValue(m_cfg.volume);
    connect(m_volSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.volume = val;
        setActiveVolume(val);
        m_volLabel->setText(val == 0 ? QStringLiteral("Muted") : QStringLiteral("%1%").arg(val));
        if (m_volSaveTimer)
            m_volSaveTimer->start();
    });

    auto *volUp = new QPushButton(QStringLiteral("Vol +"), page);
    volUp->setMinimumHeight(44);
    connect(volUp, &QPushButton::clicked, this, [this]() { m_volSlider->setValue(std::min(100, m_cfg.volume + 10)); });

    m_volLabel = new QLabel(m_cfg.volume == 0 ? QStringLiteral("Muted") : QStringLiteral("%1%").arg(m_cfg.volume), page);
    m_volLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_volLabel->setMinimumWidth(46);

    m_bgPlayBtn = new QPushButton(QStringLiteral("🌙 Bg"), page);
    m_bgPlayBtn->setMinimumHeight(44);
    connect(m_bgPlayBtn, &QPushButton::clicked, this, [this]() {
        const QString title = (m_queueIdx >= 0 && m_queueIdx < m_queue.size())
                                  ? m_queue.at(m_queueIdx).displayTitle()
                                  : QString();
        if (duoshared::enterBackgroundAudioPlay(QStringLiteral("DuoTube"), title, m_stage, this, true)) {
            if (!m_cfg.musicOnlyMode && m_mediaLoaded) {
                if (m_musicOnlyBtn) m_musicOnlyBtn->setChecked(true);
            }
            syncPowerFlags();
        }
    });

    m_dimBtn = new QPushButton(QStringLiteral("Cinema Dim"), page);
    m_dimBtn->setMinimumHeight(44);
    connect(m_dimBtn, &QPushButton::clicked, this, [this]() {
        updateDimDetails();
        m_dimOverlay->setGeometry(rect());
        m_dimOverlay->show();
        m_dimOverlay->raise();
    });

    volRow->addWidget(volDown);
    volRow->addWidget(m_volSlider, 1);
    volRow->addWidget(volUp);
    volRow->addWidget(m_volLabel);
    volRow->addWidget(m_bgPlayBtn);
    volRow->addWidget(m_dimBtn);
    lay->addLayout(volRow);

    return page;
}

void TubeDeckWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoTube));
    if (m_stage) m_stage->applyTheme(mode);
}

void TubeDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    m_lastDualScreen = assignment.dualScreen;
    if (m_stage) {
        m_stage->setHeaderUserText(duoshared::readDeviceTelemetry(
            {assignment.dualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
    }
}

void TubeDeckWindow::setPlayPauseButtonState(bool paused) {
    if (!m_playPauseBtn)
        return;
    m_playPauseBtn->setIcon(duoshared::transportIcon(paused ? QStringLiteral("play") : QStringLiteral("pause"), 18));
    m_playPauseBtn->setIconSize(QSize(18, 18));
    m_playPauseBtn->setText(paused ? QStringLiteral("  Play") : QStringLiteral("  Pause"));
}

void TubeDeckWindow::startNextUpCountdown(int targetIdx) {
    if (targetIdx < 0 || targetIdx >= m_queue.size() || !m_stage || !m_nextUpTimer)
        return;
    m_nextUpTargetIdx = targetIdx;
    m_nextUpCountdownSec = 5;
    m_stage->showNextUpCountdown(m_queue.at(targetIdx).displayTitle(), m_nextUpCountdownSec, 5);
    m_nextUpTimer->start();
}

void TubeDeckWindow::cancelNextUpCountdown() {
    if (m_nextUpTimer)
        m_nextUpTimer->stop();
    m_nextUpCountdownSec = 0;
    m_nextUpTargetIdx = -1;
    if (m_stage)
        m_stage->hideNextUpCountdown();
}

void TubeDeckWindow::stopPlayback() {
    cancelNextUpCountdown();
    m_mediaLoaded = false;
    m_playingVideo = false;
    m_pendingStartSeconds = 0.0;
    m_pendingStartPaused = false;
    if (m_loadingBar) m_loadingBar->hide();
    if (m_video) m_video->stop();
    if (m_audio) m_audio->stop();
    if (m_stage) m_stage->showLibraryStage();
    if (m_dimOverlay && m_dimOverlay->isVisible())
        m_dimOverlay->hide();
    setPlayPauseButtonState(true);
    if (m_posLabel) m_posLabel->setText(QStringLiteral("00:00"));
    if (m_durLabel) m_durLabel->setText(QStringLiteral("00:00"));
    if (m_seekSlider) {
        QSignalBlocker b(m_seekSlider);
        m_seekSlider->setValue(0);
    }
    if (m_statusLabel)
        m_statusLabel->setText(QStringLiteral("Stopped"));
    syncPowerFlags();
    updateModeUiState();
}

void TubeDeckWindow::updateDimDetails() {
    if (!m_dimOverlay)
        return;
    const QString title = m_titleLabel ? m_titleLabel->text() : QString();
    const QString artist = m_artistLabel ? m_artistLabel->text() : QString();
    const QString modeStr = m_playingVideo
                                ? QStringLiteral("Video %1p · %2 · %3x")
                                      .arg(m_cfg.maxVideoHeight)
                                      .arg(m_cfg.sponsorBlockEnabled ? QStringLiteral("SponsorBlock ON") : QStringLiteral("SponsorBlock OFF"))
                                      .arg(m_playbackSpeed, 0, 'f', 2)
                                : QStringLiteral("Audio Only · Track %1 / %2 · %3x")
                                      .arg(std::max(1, m_queueIdx + 1))
                                      .arg(std::max(1, static_cast<int>(m_queue.size())))
                                      .arg(m_playbackSpeed, 0, 'f', 2);
    m_dimOverlay->setMediaDetails(title, artist, modeStr, true);
    m_dimOverlay->updateStatus(activePosition(), activeDuration(), {});
}

void TubeDeckWindow::syncPowerFlags() {
    const bool playingAudio = m_mediaLoaded && !m_playingVideo && !activeIsPaused();
    const bool playingVid = m_mediaLoaded && m_playingVideo && !activeIsPaused();
    duoshared::syncAudioKeepAwakePid(playingAudio);
    if (m_screenInhibitor)
        m_screenInhibitor->setInhibited(playingVid, QStringLiteral("DuoTube video playback"));
}

void TubeDeckWindow::updateModeUiState() {
    if (m_musicOnlyBtn) {
        QSignalBlocker b(m_musicOnlyBtn);
        m_musicOnlyBtn->setChecked(m_cfg.musicOnlyMode);
    }
    if (m_qualityCombo)
        m_qualityCombo->setEnabled(!m_cfg.musicOnlyMode);
    if (m_stageToggleBtn) {
        if (m_cfg.musicOnlyMode)
            m_stageToggleBtn->setText(QStringLiteral("Audio Library"));
        else if (m_stage && m_stage->isShowingVideo())
            m_stageToggleBtn->setText(QStringLiteral("Browse Library"));
        else
            m_stageToggleBtn->setText(m_playingVideo ? QStringLiteral("Show Video") : QStringLiteral("Home Library"));
    }
    if (m_searchEdit) {
        m_searchEdit->setPlaceholderText(m_cfg.musicOnlyMode
                                             ? QStringLiteral("Search YouTube Music songs & artists...")
                                             : QStringLiteral("Search YouTube videos or music..."));
    }
}

double TubeDeckWindow::activePosition() const {
    return (m_playingVideo && m_video) ? m_video->position() : (m_audio ? m_audio->position() : 0.0);
}

double TubeDeckWindow::activeDuration() const {
    return (m_playingVideo && m_video) ? m_video->duration() : (m_audio ? m_audio->duration() : 0.0);
}

bool TubeDeckWindow::activeIsPaused() const {
    return (m_playingVideo && m_video) ? m_video->isPaused() : (m_audio ? m_audio->isPaused() : false);
}

void TubeDeckWindow::seekActive(double seconds) {
    const double target = std::max(0.0, seconds);
    for (auto it = m_skippedSegs.begin(); it != m_skippedSegs.end();) {
        const int idx = *it;
        if (idx >= 0 && idx < m_sponsorSegs.size() && m_sponsorSegs.at(idx).endSec > target)
            it = m_skippedSegs.erase(it);
        else
            ++it;
    }
    if (m_playingVideo && m_video)
        m_video->seekAbsolute(target);
    else if (m_audio)
        m_audio->seekAbsolute(target);
}

void TubeDeckWindow::toggleActivePause() {
    if (m_playingVideo && m_video)
        m_video->togglePause();
    else if (m_audio)
        m_audio->togglePause();
}

void TubeDeckWindow::setActiveVolume(int val) {
    if (m_audio) m_audio->setVolume(val);
    if (m_video) m_video->setVolume(val);
}

void TubeDeckWindow::setActiveSpeed(double speed) {
    m_playbackSpeed = speed;
    if (m_speedBtn)
        m_speedBtn->setText(QStringLiteral("%1x").arg(speed, 0, 'f', speed == 1.0 || speed == 2.0 ? 1 : 2));
    if (m_audio) m_audio->setSpeed(speed);
    if (m_video) m_video->setSpeed(speed);
}

void TubeDeckWindow::onPlaybackPositionTick(bool fromVideo, double sec) {
    if (fromVideo != m_playingVideo)
        return;
    m_posLabel->setText(duoshared::formatDuration(sec));
    if (!m_userScrubbing) {
        QSignalBlocker b(m_seekSlider);
        m_seekSlider->setValue(static_cast<int>(sec));
    }
    if (m_dimOverlay->isVisible())
        updateDimDetails();

    if (m_cfg.sponsorBlockEnabled) {
        const double dur = activeDuration();
        for (int i = 0; i < m_sponsorSegs.size(); ++i) {
            if (m_skippedSegs.contains(i))
                continue;
            const auto &seg = m_sponsorSegs.at(i);
            if (sec >= seg.startSec && sec < seg.endSec - 0.3) {
                m_skippedSegs.insert(i);
                const QString cat = seg.category.isEmpty() ? QStringLiteral("segment") : seg.category;
                const QString startStr = duoshared::formatDuration(seg.startSec);
                const QString endStr = duoshared::formatDuration(seg.endSec);
                m_statusLabel->setText(QStringLiteral("SponsorBlock skipped %1 (%2 -> %3)")
                                           .arg(cat, startStr, endStr));
                if (m_stage && m_playingVideo) {
                    m_stage->showToast(
                        QStringLiteral("⏭ Skipped %1 (%2 → %3)").arg(cat, startStr, endStr), 2600);
                }
                duoshared::DuoHaptics::instance().playTick();
                if (dur > 0.5 && seg.endSec >= dur - 0.5)
                    onPlaybackEndTick(fromVideo);
                else
                    seekActive(seg.endSec + 0.05);
                break;
            }
        }
    }
}

void TubeDeckWindow::onPlaybackDurationTick(bool fromVideo, double dur) {
    if (fromVideo != m_playingVideo)
        return;
    m_durLabel->setText(duoshared::formatDuration(dur));
    QSignalBlocker b(m_seekSlider);
    m_seekSlider->setRange(0, std::max(1, static_cast<int>(dur)));
}

void TubeDeckWindow::onPlaybackPauseTick(bool fromVideo, bool paused) {
    if (fromVideo != m_playingVideo)
        return;
    setPlayPauseButtonState(paused);
    syncPowerFlags();
}

void TubeDeckWindow::onPlaybackEndTick(bool fromVideo) {
    if (fromVideo != m_playingVideo)
        return;
    if (m_cfg.repeatOne && m_queueIdx >= 0 && m_queueIdx < m_queue.size()) {
        playTrack(m_queue.at(m_queueIdx));
        return;
    }
    if (fromVideo && m_queue.size() > 1 && m_stage && m_stage->isShowingVideo()) {
        int nextIdx = m_queueIdx;
        if (m_cfg.shuffle) {
            while (nextIdx == m_queueIdx)
                nextIdx = QRandomGenerator::global()->bounded(static_cast<int>(m_queue.size()));
        } else {
            nextIdx = (m_queueIdx + 1) % m_queue.size();
        }
        startNextUpCountdown(nextIdx);
        return;
    }
    stepQueue(+1);
}

void TubeDeckWindow::autoConnectSavedSession() {
    if (!m_cfg.hasSession())
        return;
    m_client->setConfig(m_cfg);
    m_rootStack->setCurrentIndex(1);
    loadInitialLibrary();
}

void TubeDeckWindow::onProbeClicked() {
    m_setupStatusLabel->setText(QStringLiteral("Connecting…"));
    m_probeBtn->setEnabled(false);
    m_client->probeServer(m_serverEdit->text());
}

void TubeDeckWindow::onServerProbed(bool ok, const QString &resolvedUrl, const QString &detectedFlavor, const QString &message) {
    m_probeBtn->setEnabled(true);
    m_setupStatusLabel->setText(message);
    if (!ok) {
        syncOskUiState();
        return;
    }
    // Preserve any additional comma-separated fallback servers entered alongside the primary server
    QStringList fallbacks;
    const QStringList rawEntries = m_serverEdit->text().split(QRegularExpression(QStringLiteral("[,;\\r\\n]+")), Qt::SkipEmptyParts);
    for (int i = 1; i < rawEntries.size(); ++i) {
        QString fb = rawEntries.at(i).trimmed();
        if (!fb.isEmpty() && !fb.contains(QLatin1String("://")))
            fb.prepend(QStringLiteral("https://"));
        while (fb.endsWith(QLatin1Char('/')))
            fb.chop(1);
        if (!fb.isEmpty() && fb != resolvedUrl && !fallbacks.contains(fb))
            fallbacks.append(fb);
    }

    m_cfg.backendMode = QStringLiteral("piped");
    m_cfg.apiFlavor = detectedFlavor.isEmpty() ? QStringLiteral("piped") : detectedFlavor;
    m_cfg.serverUrl = resolvedUrl;
    m_cfg.fallbackServers = fallbacks;
    QStringList displayUrls = {resolvedUrl};
    displayUrls.append(fallbacks);
    m_serverEdit->setText(displayUrls.join(QStringLiteral(", ")));
    if (m_setupAutoFailoverCheck)
        m_setupAutoFailoverCheck->setChecked(false);

    const QString flavorLabel = (m_cfg.apiFlavor == QLatin1String("invidious"))
                                    ? QStringLiteral("Invidious")
                                    : (m_cfg.apiFlavor == QLatin1String("companion")
                                           ? QStringLiteral("Invidious Companion")
                                           : QStringLiteral("Piped"));
    m_step1BackendLabel->setText(fallbacks.isEmpty()
                                     ? QStringLiteral("%1: %2").arg(flavorLabel, resolvedUrl)
                                     : QStringLiteral("%1: %2 (+%3 fallback)")
                                           .arg(flavorLabel, resolvedUrl)
                                           .arg(fallbacks.size()));
    m_setupStepStack->setCurrentIndex(1);
    syncOskUiState();
}

void TubeDeckWindow::onUpstreamStatusReady(const TubeUpstreamStatus &status) {
    if (m_upstreamStatusLabel) {
        m_upstreamStatusLabel->setText(status.available
                                           ? QStringLiteral("Built-in engine: Ready")
                                           : QStringLiteral("Built-in engine: Unavailable"));
    }
    if (m_updateUpstreamBtn)
        m_updateUpstreamBtn->setEnabled(status.available || TubeClient::isYtDlpAvailable());
    if (m_ytdlpDirectBtn) {
        m_ytdlpDirectBtn->setEnabled(status.available || TubeClient::isYtDlpAvailable());
        if (status.available)
            m_ytdlpDirectBtn->setText(QStringLiteral("Built-In Mode"));
    }
}

void TubeDeckWindow::onUpstreamUpdateFinished(bool ok, const QString &message, const QString &) {
    if (m_updateUpstreamBtn)
        m_updateUpstreamBtn->setEnabled(true);
    if (m_setupStatusLabel)
        m_setupStatusLabel->setText(ok ? QStringLiteral("✓ %1").arg(message) : QStringLiteral("Update failed: %1").arg(message));
}

void TubeDeckWindow::onEnterYtDlpClicked() {
    if (m_client)
        m_client->cancelPendingProbe();
    if (m_probeBtn)
        m_probeBtn->setEnabled(true);
    if (m_setupStatusLabel)
        m_setupStatusLabel->clear();
    m_cfg.backendMode = QStringLiteral("ytdlp");
    m_cfg.serverUrl.clear();
    m_cfg.fallbackServers.clear();
    if (m_setupAutoFailoverCheck)
        m_setupAutoFailoverCheck->setChecked(false);
    m_step1BackendLabel->setText(QStringLiteral("Built-In Mode"));
    m_setupStepStack->setCurrentIndex(1);
    syncOskUiState();
}

void TubeDeckWindow::onCompleteStep1Clicked() {
    m_cfg.profileLabel = m_profileEdit->text().trimmed().isEmpty()
                             ? QStringLiteral("YouTube + Music")
                             : m_profileEdit->text().trimmed();
    m_cfg.region = m_regionEdit->text().trimmed().isEmpty()
                       ? QStringLiteral("US")
                       : m_regionEdit->text().trimmed().toUpper();
    m_cfg.musicOnlyMode = m_setupMusicOnlyCheck->isChecked();
    m_cfg.sponsorBlockEnabled = m_setupSponsorBlockCheck->isChecked();
    if (m_setupAutoFailoverCheck && m_setupAutoFailoverCheck->isChecked())
        m_cfg.backendMode = QStringLiteral("auto");
    m_cfg.maxVideoHeight = heightFromQualityIndex(m_setupQualityCombo->currentIndex());
    m_cfg.mirrorOskToTop = m_mirrorOskCheck->isChecked();

    TubeConfigStore::saveConfig(m_cfg);
    m_client->setConfig(m_cfg);

    {
        QSignalBlocker b1(m_qualityCombo);
        m_qualityCombo->setCurrentIndex(qualityIndexFromHeight(m_cfg.maxVideoHeight));
        QSignalBlocker b2(m_sponsorBlockBtn);
        m_sponsorBlockBtn->setChecked(m_cfg.sponsorBlockEnabled);
        m_sponsorBlockBtn->setText(m_cfg.sponsorBlockEnabled ? QStringLiteral("SB On") : QStringLiteral("SB Off"));
    }
    updateModeUiState();

    duoshared::DuoOskWatcher::hideOsk();
    m_rootStack->setCurrentIndex(1);
    loadInitialLibrary();
    syncOskUiState();
}

void TubeDeckWindow::loadInitialLibrary() {
    m_playlists = TubeConfigStore::loadPlaylists();
    if (m_stage) {
        m_stage->setPlaylists(m_playlists);
        m_stage->setLoading(true, QStringLiteral("Loading YouTube Home..."));
    }
    m_client->fetchTrending();
    m_client->fetchPlaylists();
    const QVector<TubeTrack> saved = TubeConfigStore::loadSavedQueue();
    if (!saved.isEmpty()) {
        m_queue = saved;
        m_queueIdx = std::clamp(TubeConfigStore::loadSavedQueueIndex(), 0, static_cast<int>(m_queue.size()) - 1);
        if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
        updateNowPlayingCard();
    }
}

void TubeDeckWindow::onTracksLoaded(const QString &sourceTag, bool ok, const QVector<TubeTrack> &tracks, const QString &error) {
    if (m_loadingBar) m_loadingBar->hide();
    if (m_stage) m_stage->setLoading(false);
    if (!ok) {
        m_statusLabel->setText(QStringLiteral("Load failed: %1").arg(error));
        if (m_stage) m_stage->setStatusMessage(QStringLiteral("Error: %1").arg(error));
        return;
    }
    if (m_stage)
        m_stage->setTracksForSource(sourceTag, tracks);
    if (m_queue.isEmpty() && !tracks.isEmpty()) {
        m_queue = tracks;
        m_queueIdx = 0;
        if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
        updateNowPlayingCard();
    }
}

void TubeDeckWindow::onPlaylistsLoaded(bool ok, const QVector<TubePlaylist> &playlists, const QString &error) {
    if (m_stage) m_stage->setLoading(false);
    if (!ok) {
        if (m_stage) m_stage->setStatusMessage(QStringLiteral("Playlist error: %1").arg(error));
        return;
    }
    m_playlists = playlists;
    if (m_stage)
        m_stage->setPlaylists(m_playlists);
}

void TubeDeckWindow::playQueue(const QVector<TubeTrack> &queue, int startIndex) {
    if (queue.isEmpty())
        return;
    m_queue = queue;
    m_queueIdx = std::clamp(startIndex, 0, static_cast<int>(m_queue.size()) - 1);
    TubeConfigStore::saveQueue(m_queue, m_queueIdx);
    if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
    playTrack(m_queue.at(m_queueIdx));
}

void TubeDeckWindow::playTrack(const TubeTrack &track, double startSeconds, bool startPaused) {
    cancelNextUpCountdown();
    m_expectedArtKey = track.id;
    m_pendingStartSeconds = std::max(0.0, startSeconds);
    m_pendingStartPaused = startPaused;
    m_sponsorSegs.clear();
    m_skippedSegs.clear();
    m_chapters.clear();
    m_chapterCombo->hide();
    updateNowPlayingCard();
    if (m_loadingBar) m_loadingBar->show();
    m_statusLabel->setText(m_cfg.musicOnlyMode
                               ? QStringLiteral("Loading audio…")
                               : QStringLiteral("Loading video (%1p)…").arg(m_cfg.maxVideoHeight));
    if (!track.artworkUrl.isEmpty())
        m_client->requestArtwork(track.id, track.artworkUrl);
    m_client->resolveStream(track, m_cfg.musicOnlyMode);
}

void TubeDeckWindow::onPlaybackResolved(const ResolvedPlayback &pb, bool ok, const QString &error) {
    if (m_loadingBar) m_loadingBar->hide();
    if (!ok) {
        m_mediaLoaded = false;
        m_pendingStartSeconds = 0.0;
        m_pendingStartPaused = false;
        if (m_audio) m_audio->stop();
        if (m_video) m_video->stop();
        m_playingVideo = false;
        if (m_stage) m_stage->showLibraryStage();
        setPlayPauseButtonState(true);
        m_statusLabel->setText(QStringLiteral("Stream error: %1").arg(error));
        syncPowerFlags();
        updateModeUiState();
        return;
    }

    // Update queue track metadata (channelId/title/chapters) without overriding URLs needed for mode switches
    if (m_queueIdx >= 0 && m_queueIdx < m_queue.size() && m_queue.at(m_queueIdx).id == pb.track.id) {
        if (m_queue[m_queueIdx].channelId.isEmpty() && !pb.track.channelId.isEmpty())
            m_queue[m_queueIdx].channelId = pb.track.channelId;
        if (m_queue[m_queueIdx].channelUrl.isEmpty() && !pb.track.channelUrl.isEmpty())
            m_queue[m_queueIdx].channelUrl = pb.track.channelUrl;
        if (m_queue[m_queueIdx].artist.isEmpty() && !pb.track.artist.isEmpty())
            m_queue[m_queueIdx].artist = pb.track.artist;
        m_queue[m_queueIdx].chapters = pb.chapters;
        updateNowPlayingCard();
    }

    m_chapters = pb.chapters;
    m_chapterCombo->clear();
    if (!m_chapters.isEmpty()) {
        for (const auto &ch : m_chapters)
            m_chapterCombo->addItem(QStringLiteral("%1 (%2)").arg(ch.title, duoshared::formatDuration(ch.startSeconds)));
        m_chapterCombo->show();
    } else {
        m_chapterCombo->hide();
    }

    const double startSec = m_pendingStartSeconds;
    const bool startPaused = m_pendingStartPaused;
    m_pendingStartSeconds = 0.0;
    m_pendingStartPaused = false;

    if (pb.isVideo && m_video && !m_cfg.musicOnlyMode) {
        if (m_audio) m_audio->stop();
        m_playingVideo = true;
        m_mediaLoaded = true;
        if (m_stage && (!m_cfg.mirrorOskToTop || !m_oskWatcher || !m_oskWatcher->isKeyboardOpen()))
            m_stage->showVideoStage();
        m_video->setVolume(m_cfg.volume);
        m_video->setSpeed(m_playbackSpeed);
        m_video->setHwdec(m_cfg.hwdecMode);
        m_video->loadMedia(pb.primaryUrl, pb.separateAudioUrl, startSec, pb.httpHeaders);
        if (startPaused)
            m_video->setPaused(true);
        m_statusLabel->setText(QStringLiteral("Playing Video"));
    } else {
        if (m_video) m_video->stop();
        m_playingVideo = false;
        m_mediaLoaded = true;
        if (m_stage && (!m_cfg.mirrorOskToTop || !m_oskWatcher || !m_oskWatcher->isKeyboardOpen()))
            m_stage->showLibraryStage();
        m_audio->setVolume(m_cfg.volume);
        m_audio->setSpeed(m_playbackSpeed);
        m_audio->loadTrack(pb.primaryUrl, startSec, {}, pb.httpHeaders);
        if (startPaused)
            m_audio->setPaused(true);
        m_statusLabel->setText(QStringLiteral("Playing Audio"));
    }
    setPlayPauseButtonState(startPaused);
    syncPowerFlags();
    updateModeUiState();

    if (m_cfg.sponsorBlockEnabled)
        m_client->fetchSponsorSegments(pb.track.id);
}

void TubeDeckWindow::onSponsorSegmentsLoaded(const QString &videoId, const QVector<TubeSponsorSegment> &segments) {
    if (m_queueIdx >= 0 && m_queueIdx < m_queue.size() && m_queue.at(m_queueIdx).id == videoId) {
        m_sponsorSegs = segments;
        m_skippedSegs.clear();
    }
}

void TubeDeckWindow::onArtworkReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (cacheKey == m_expectedArtKey && !pixmap.isNull())
        m_artLabel->setPixmap(duoshared::roundedCoverPixmap(pixmap, kDeckArtSize, 10));
}

void TubeDeckWindow::updateNowPlayingCard() {
    if (m_queueIdx < 0 || m_queueIdx >= m_queue.size())
        return;
    const TubeTrack &t = m_queue.at(m_queueIdx);
    m_expectedArtKey = t.id;
    m_titleLabel->setText(t.displayTitle());
    m_artistLabel->setText(t.artist.isEmpty() ? QStringLiteral("YouTube") : t.artist);
    m_artLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(kDeckArtSize, duoshared::AppId::DuoTube));
    if (!t.artworkUrl.isEmpty())
        m_client->requestArtwork(t.id, t.artworkUrl);
    updateSubscribeButton();
}

void TubeDeckWindow::updateSubscribeButton() {
    if (!m_subscribeBtn)
        return;
    if (m_queueIdx < 0 || m_queueIdx >= m_queue.size()) {
        m_subscribeBtn->setEnabled(false);
        return;
    }
    const QString cid = resolvedChannelId(m_queue.at(m_queueIdx));
    m_subscribeBtn->setEnabled(!cid.isEmpty());
    bool subscribed = false;
    if (!cid.isEmpty()) {
        for (const auto &ch : m_subs) {
            if (ch.id == cid) {
                subscribed = true;
                break;
            }
        }
    }
    m_subscribeBtn->setText(subscribed ? QStringLiteral("Subscribed") : QStringLiteral("+ Subscribe"));
}

void TubeDeckWindow::onToggleSubscribe() {
    if (m_queueIdx < 0 || m_queueIdx >= m_queue.size())
        return;
    const TubeTrack &t = m_queue.at(m_queueIdx);
    const QString cid = resolvedChannelId(t);
    const QString cname = t.artist.isEmpty() ? cid : t.artist;
    if (cid.isEmpty())
        return;

    for (int i = 0; i < m_subs.size(); ++i) {
        if (m_subs[i].id == cid) {
            m_subs.removeAt(i);
            TubeConfigStore::saveSubscriptions(m_subs);
            if (m_stage) m_stage->setSubscriptions(m_subs);
            updateSubscribeButton();
            return;
        }
    }

    TubeChannel ch;
    ch.id = cid;
    ch.name = cname;
    ch.url = t.channelUrl;
    m_subs.append(ch);
    TubeConfigStore::saveSubscriptions(m_subs);
    if (m_stage) m_stage->setSubscriptions(m_subs);
    updateSubscribeButton();
}

void TubeDeckWindow::onToggleMusicOnly(bool enabled) {
    cancelNextUpCountdown();
    m_cfg.musicOnlyMode = enabled;
    TubeConfigStore::saveConfig(m_cfg);
    m_client->setConfig(m_cfg);
    updateModeUiState();

    if (m_mediaLoaded && m_queueIdx >= 0 && m_queueIdx < m_queue.size()) {
        playTrack(m_queue.at(m_queueIdx), activePosition(), activeIsPaused());
    } else if (enabled && m_stage && (!m_cfg.mirrorOskToTop || !m_oskWatcher || !m_oskWatcher->isKeyboardOpen())) {
        m_stage->showLibraryStage();
    }
    if (m_stage) m_stage->setLoading(true, QStringLiteral("Refreshing YouTube Home..."));
    m_client->fetchTrending();
}

void TubeDeckWindow::stepQueue(int delta) {
    cancelNextUpCountdown();
    if (m_queue.isEmpty())
        return;
    if (m_cfg.shuffle && m_queue.size() > 1 && delta > 0) {
        int next = m_queueIdx;
        while (next == m_queueIdx)
            next = QRandomGenerator::global()->bounded(static_cast<int>(m_queue.size()));
        m_queueIdx = next;
    } else {
        m_queueIdx = (m_queueIdx + delta + m_queue.size()) % m_queue.size();
    }
    TubeConfigStore::saveQueue(m_queue, m_queueIdx);
    if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
    playTrack(m_queue.at(m_queueIdx));
}

void TubeDeckWindow::syncOskUiState() {
    if (!m_stage || !m_rootStack || !m_outerLayout)
        return;
    const bool open = m_cfg.mirrorOskToTop && m_oskWatcher && m_oskWatcher->isKeyboardOpen();
    if (open) {
        if (!m_stage->isDeckDocked()) {
            m_stage->dockInteractiveDeck(m_rootStack);
            if (m_oskPlaceholder)
                m_oskPlaceholder->show();
        }
    } else if (m_stage->isDeckDocked()) {
        if (m_oskPlaceholder)
            m_oskPlaceholder->hide();
        m_stage->undockInteractiveDeck(m_outerLayout, this);
    }
}

void TubeDeckWindow::onGamepadButton(int button) {
    if (m_rootStack && m_rootStack->currentIndex() == 0)
        return;
    using B = duoshared::DuoGamepad::Button;
    const auto b = static_cast<B>(button);
    if (b == B::Start || b == B::South) {
        m_playPauseBtn->click();
    } else if (b == B::L1) {
        stepQueue(-1);
    } else if (b == B::R1) {
        stepQueue(+1);
    } else if (b == B::L2) {
        seekActive(std::max(0.0, activePosition() - 10.0));
    } else if (b == B::R2) {
        seekActive(activePosition() + 10.0);
    } else if (b == B::Select || b == B::West) {
        if (m_stage && !m_stage->isShowingVideo())
            m_stage->toggleSplitPaneFocus();
    } else if (b == B::DpadUp && m_stage && !m_stage->isShowingVideo()) {
        m_stage->moveCursor(-1);
    } else if (b == B::DpadDown && m_stage && !m_stage->isShowingVideo()) {
        m_stage->moveCursor(+1);
    } else if (b == B::East && m_stage && !m_stage->isShowingVideo()) {
        m_stage->activateCursor();
    }
}

} // namespace duotube
