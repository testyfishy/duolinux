#include "duospot_app.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_mpv_audio.h"
#include "duo_osk.h"
#include "duo_power.h"
#include "duo_stage_gestures.h"
#include "duo_ui.h"
#include "spot_client.h"
#include "spot_config.h"

#include <QApplication>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QRandomGenerator>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <algorithm>

namespace duospot {

namespace {

constexpr int kStageArtSize = 52;
constexpr int kDeckArtSize = 128;

QString formatTrackLine(const SpotTrack &t) {
    QStringList meta;
    if (!t.artist.isEmpty())
        meta.append(t.artist);
    if (!t.album.isEmpty())
        meta.append(t.album);
    if (t.durationSeconds > 0.5)
        meta.append(duoshared::formatDuration(t.durationSeconds));
    return meta.isEmpty() ? t.displayTitle() : (t.displayTitle() + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

} // namespace

// ---------------------------------------------------------------------------
// SpotStageWindow (Top Screen DSI-1 1200x675 — Library, Albums & Search)
// ---------------------------------------------------------------------------

SpotStageWindow::SpotStageWindow(SpotClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoSpot Library"));

    const SpotConfig cfg = m_client ? m_client->config() : SpotConfigStore::loadConfig();
    buildUi();
    applyTheme(duoshared::parseThemeMode(cfg.themeMode));

    if (m_client)
        connect(m_client, &SpotClient::artworkReady, this, &SpotStageWindow::onArtworkReady);
}

void SpotStageWindow::buildUi() {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_rootStack = new QStackedWidget(this);
    outer->addWidget(m_rootStack);

    // Page 0: Main Library Browser
    auto *mainPage = new QWidget(this);
    mainPage->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(mainPage);
    lay->setContentsMargins(20, 14, 20, 14);
    lay->setSpacing(10);

    m_header = new duoshared::DuoHeaderBar(mainPage);
    m_header->addTab(TabPlaylists, QStringLiteral("Playlists"));
    m_header->addTab(TabAlbums, QStringLiteral("Albums"));
    m_header->addTab(TabSearch, QStringLiteral("Search Results"));
    m_header->addTab(TabQueue, QStringLiteral("Queue"));
    m_header->setActiveTab(TabPlaylists);
    connect(m_header, &duoshared::DuoHeaderBar::tabSelected, this, &SpotStageWindow::switchTab);
    connect(m_header, &duoshared::DuoHeaderBar::themeToggleClicked, this, &SpotStageWindow::themeToggleRequested);
    connect(m_header, &duoshared::DuoHeaderBar::quitClicked, this, &SpotStageWindow::quitRequested);
    lay->addWidget(m_header);

    m_bannerLabel = new QLabel(QStringLiteral("Playlists"), mainPage);
    m_bannerLabel->setObjectName(QStringLiteral("SecondaryText"));
    lay->addWidget(m_bannerLabel);

    m_loadingBar = duoshared::createLoadingBar(mainPage);
    lay->addWidget(m_loadingBar);

    m_tabStack = new QStackedWidget(mainPage);
    lay->addWidget(m_tabStack, 1);

    auto makeList = [](QWidget *p) {
        auto *lw = new QListWidget(p);
        lw->setIconSize(QSize(kStageArtSize, kStageArtSize));
        duoshared::enableTouchScroll(lw);
        return lw;
    };

    // Tab 0: Playlists split view
    auto *plPage = new QWidget(mainPage);
    auto *plLay = new QHBoxLayout(plPage);
    plLay->setContentsMargins(0, 0, 0, 0);
    plLay->setSpacing(12);
    m_playlistsList = makeList(plPage);
    m_playlistTracksList = makeList(plPage);
    const QColor spotAccent(duoshared::appBrand(duoshared::AppId::DuoSpot).accentHex);
    duoshared::attachAlphabetFastScroll(m_playlistsList, spotAccent);
    duoshared::attachAlphabetFastScroll(m_playlistTracksList, spotAccent);
    connect(m_playlistsList, &QListWidget::currentRowChanged, this, [this](int r) {
        if (r >= 0 && r < m_playlists.size() && r != m_lastLoadedPlRow) {
            m_lastLoadedPlRow = r;
            m_playlistTracks.clear();
            m_playlistTracksList->clear();
            Q_EMIT playlistRequested(m_playlists.at(r).id);
        }
    });
    connect(m_playlistsList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        const int r = m_playlistsList->row(item);
        if (r >= 0 && r < m_playlists.size() && r != m_lastLoadedPlRow) {
            m_lastLoadedPlRow = r;
            m_playlistTracks.clear();
            m_playlistTracksList->clear();
            Q_EMIT playlistRequested(m_playlists.at(r).id);
        }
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
            return;
        const int r = m_playlistTracksList->row(item);
        if (r >= 0 && r < m_playlistTracks.size())
            Q_EMIT trackPlayRequested(m_playlistTracks.at(r), m_playlistTracks, r);
    });
    plLay->addWidget(m_playlistsList, 1);
    plLay->addWidget(m_playlistTracksList, 2);
    m_tabStack->addWidget(plPage);

    // Tab 1: Saved Albums tracks
    m_albumsList = makeList(mainPage);
    duoshared::attachAlphabetFastScroll(m_albumsList, spotAccent);
    connect(m_albumsList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        if (shouldDedupActivation(item, false))
            return;
        const int r = m_albumsList->row(item);
        if (r >= 0 && r < m_albumTracks.size())
            Q_EMIT trackPlayRequested(m_albumTracks.at(r), m_albumTracks, r);
    });
    connect(m_albumsList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!shouldDedupActivation(item, true))
            return;
        const int r = m_albumsList->row(item);
        if (r >= 0 && r < m_albumTracks.size())
            Q_EMIT trackPlayRequested(m_albumTracks.at(r), m_albumTracks, r);
    });
    m_tabStack->addWidget(m_albumsList);

    // Tab 2: Search Results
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
            return;
        const int r = m_searchList->row(item);
        if (r >= 0 && r < m_searchTracks.size())
            Q_EMIT trackPlayRequested(m_searchTracks.at(r), m_searchTracks, r);
    });
    m_tabStack->addWidget(m_searchList);

    // Tab 3: Queue
    m_queueList = makeList(mainPage);
    connect(m_queueList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        if (shouldDedupActivation(item, false))
            return;
        const int r = m_queueList->row(item);
        if (r >= 0 && r < m_queue.size())
            Q_EMIT queueIndexRequested(r);
    });
    connect(m_queueList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        if (!shouldDedupActivation(item, true))
            return;
        const int r = m_queueList->row(item);
        if (r >= 0 && r < m_queue.size())
            Q_EMIT queueIndexRequested(r);
    });
    m_tabStack->addWidget(m_queueList);

    m_rootStack->addWidget(mainPage);

    // Page 1: Interactive Top-Screen OSK Dock Host
    m_oskDockHost = new duoshared::DuoOskDockHost(duoshared::AppId::DuoSpot, this);
    m_rootStack->addWidget(m_oskDockHost);

    m_gestures = new duoshared::DuoStageGestureFilter(
        this, m_tabStack, duoshared::DuoStageGestureFilter::Mode::EdgeStrips, this);
    m_gestures->setAccentColor(QColor(duoshared::appBrand(duoshared::AppId::DuoSpot).accentHex));
    m_gestures->setEnabledCallback([this]() {
        return m_rootStack && m_rootStack->currentIndex() == 0;
    });
    connect(m_gestures, &duoshared::DuoStageGestureFilter::volumeRequested,
            this, &SpotStageWindow::gestureVolumeRequested);

    m_rootStack->setCurrentIndex(0);
}

bool SpotStageWindow::shouldDedupActivation(QListWidgetItem *item, bool fromClick) {
    if (!item)
        return fromClick ? false : true;
    if (fromClick) {
        m_lastClickedItem = item;
        m_lastClickClock.restart();
        return true;
    }
    if (m_lastClickedItem == item && m_lastClickClock.isValid() && m_lastClickClock.elapsed() < 250) {
        m_lastClickedItem = nullptr;
        return true;
    }
    return false;
}

void SpotStageWindow::closeEvent(QCloseEvent *event) {
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void SpotStageWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoSpot));
    if (m_header) m_header->setThemeMode(mode);
    if (m_oskDockHost) m_oskDockHost->applyTheme(mode);
}

void SpotStageWindow::switchTab(int tabIdx) {
    m_tabStack->setCurrentIndex(tabIdx);
    m_header->setActiveTab(tabIdx);
}

void SpotStageWindow::setHeaderUserText(const QString &text) {
    if (m_header)
        m_header->setUserText(text);
}

void SpotStageWindow::toggleSplitPaneFocus() {
    if (m_tabStack->currentIndex() == TabPlaylists)
        m_focusLeftSplitPane = !m_focusLeftSplitPane;
}

void SpotStageWindow::moveCursor(int delta) {
    QListWidget *lw = nullptr;
    switch (m_tabStack->currentIndex()) {
    case TabPlaylists:
        lw = (m_focusLeftSplitPane || m_playlistTracksList->count() == 0) ? m_playlistsList : m_playlistTracksList;
        break;
    case TabAlbums: lw = m_albumsList; break;
    case TabSearch: lw = m_searchList; break;
    case TabQueue: lw = m_queueList; break;
    default: break;
    }
    if (!lw || lw->count() == 0)
        return;
    const int cur = std::max(0, lw->currentRow());
    lw->setCurrentRow(std::clamp(cur + delta, 0, lw->count() - 1));
}

void SpotStageWindow::activateCursor() {
    QListWidget *lw = nullptr;
    switch (m_tabStack->currentIndex()) {
    case TabPlaylists:
        lw = (m_focusLeftSplitPane || m_playlistTracksList->count() == 0) ? m_playlistsList : m_playlistTracksList;
        break;
    case TabAlbums: lw = m_albumsList; break;
    case TabSearch: lw = m_searchList; break;
    case TabQueue: lw = m_queueList; break;
    default: break;
    }
    if (lw && lw->currentItem())
        Q_EMIT lw->itemActivated(lw->currentItem());
}

void SpotStageWindow::populateTrackList(QListWidget *lw, const QVector<SpotTrack> &tracks) {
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

void SpotStageWindow::setPlaylists(const QVector<SpotPlaylist> &playlists) {
    m_playlists = playlists;
    m_lastLoadedPlRow = -1;
    m_playlistsList->clear();
    for (const auto &pl : m_playlists) {
        auto *it = new QListWidgetItem(duoshared::placeholderCoverIcon(kStageArtSize, 8),
                                       QStringLiteral("%1\n%2 tracks").arg(pl.name).arg(pl.totalTracks),
                                       m_playlistsList);
        it->setSizeHint(QSize(0, 68));
        if (m_client && !pl.artworkUrl.isEmpty())
            m_client->requestArtwork(pl.id, pl.artworkUrl);
    }
    if (!m_playlists.isEmpty())
        m_playlistsList->setCurrentRow(0);
}

void SpotStageWindow::setTracksForSource(const QString &sourceTag, const QVector<SpotTrack> &tracks) {
    if (sourceTag == QLatin1String("albums")) {
        m_albumTracks = tracks;
        populateTrackList(m_albumsList, m_albumTracks);
        m_bannerLabel->setText(QStringLiteral("Saved albums: %1 tracks").arg(tracks.size()));
    } else if (sourceTag == QLatin1String("search")) {
        m_searchTracks = tracks;
        populateTrackList(m_searchList, m_searchTracks);
        switchTab(TabSearch);
        m_bannerLabel->setText(QStringLiteral("Search results: %1 tracks").arg(tracks.size()));
    } else {
        m_playlistTracks = tracks;
        populateTrackList(m_playlistTracksList, m_playlistTracks);
        m_bannerLabel->setText(QStringLiteral("Playlist tracks: %1").arg(tracks.size()));
    }
}

void SpotStageWindow::setQueue(const QVector<SpotTrack> &queue, int currentIdx) {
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

void SpotStageWindow::setStatusMessage(const QString &msg) {
    m_bannerLabel->setText(msg);
}

void SpotStageWindow::setLoading(bool loading, const QString &msg) {
    if (m_loadingBar)
        m_loadingBar->setVisible(loading);
    if (!msg.isEmpty() && m_bannerLabel)
        m_bannerLabel->setText(msg);
}

void SpotStageWindow::onArtworkReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (pixmap.isNull())
        return;
    const QIcon icon(duoshared::roundedCoverPixmap(pixmap, kStageArtSize, 8));
    auto updateList = [&](QListWidget *lw, const QVector<SpotTrack> &tracks) {
        for (int i = 0; i < tracks.size() && i < lw->count(); ++i) {
            if (tracks.at(i).id == cacheKey)
                lw->item(i)->setIcon(icon);
        }
    };
    updateList(m_playlistTracksList, m_playlistTracks);
    updateList(m_albumsList, m_albumTracks);
    updateList(m_searchList, m_searchTracks);
    updateList(m_queueList, m_queue);
    for (int i = 0; i < m_playlists.size() && i < m_playlistsList->count(); ++i) {
        if (m_playlists.at(i).id == cacheKey)
            m_playlistsList->item(i)->setIcon(icon);
    }
}

void SpotStageWindow::dockInteractiveDeck(QWidget *deckContent) {
    if (!m_oskDockHost || !deckContent)
        return;
    if (m_rootStack->currentIndex() != 1)
        m_preMirrorIdx = m_rootStack->currentIndex();
    m_oskDockHost->dockWidget(deckContent);
    m_rootStack->setCurrentIndex(1);
}

void SpotStageWindow::undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent) {
    if (!m_oskDockHost)
        return;
    if (m_oskDockHost->isDocked())
        m_oskDockHost->undockWidget(originalParentLayout, originalParent);
    if (m_rootStack->currentIndex() == 1)
        m_rootStack->setCurrentIndex(m_preMirrorIdx);
}

bool SpotStageWindow::isDeckDocked() const {
    return m_oskDockHost && m_oskDockHost->isDocked();
}

// ---------------------------------------------------------------------------
// SpotDeckWindow (Bottom Screen DP-1 800x600 — Active Player & Connect Deck)
// ---------------------------------------------------------------------------

SpotDeckWindow::SpotDeckWindow(SpotClient *client, SpotStageWindow *stage, QWidget *parent)
    : QWidget(parent), m_client(client), m_stage(stage) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoSpot Player"));

    m_cfg = m_client ? m_client->config() : SpotConfigStore::loadConfig();
    m_audio = new duoshared::DuoMpvAudio(this);
    m_audio->setVolume(m_cfg.volume);

    m_volDebounceTimer = new QTimer(this);
    m_volDebounceTimer->setSingleShot(true);
    m_volDebounceTimer->setInterval(250);
    connect(m_volDebounceTimer, &QTimer::timeout, this, [this]() {
        SpotConfigStore::saveConfig(m_cfg);
        const QString devId = m_deviceCombo ? m_deviceCombo->currentData().toString() : QString();
        if (m_client && !devId.isEmpty() && devId != QLatin1String("__local__")) {
            m_client->sendConnectCommand(QStringLiteral("PUT"),
                                         QStringLiteral("/me/player/volume?volume_percent=%1").arg(m_cfg.volume));
        }
    });

    m_connectPollTimer = new QTimer(this);
    m_connectPollTimer->setInterval(1500);
    connect(m_connectPollTimer, &QTimer::timeout, this, [this]() {
        if (!m_client || !m_rootStack || m_rootStack->currentIndex() != 1)
            return;
        if (m_usingConnectPlayback || (m_cfg.useConnectControl && !m_playing && !m_mediaLoaded))
            m_client->fetchPlayerState();
    });
    m_connectPollTimer->start();

    m_connectTickTimer = new QTimer(this);
    m_connectTickTimer->setInterval(1000);
    connect(m_connectTickTimer, &QTimer::timeout, this, [this]() {
        if (!m_usingConnectPlayback || !m_playing)
            return;
        m_connectPositionSec += 1.0;
        if (m_connectDurationSec > 0.5 && m_connectPositionSec > m_connectDurationSec)
            m_connectPositionSec = m_connectDurationSec;
        m_posLabel->setText(duoshared::formatDuration(m_connectPositionSec));
        if (!m_userScrubbing) {
            QSignalBlocker b(m_seekSlider);
            m_seekSlider->setValue(static_cast<int>(m_connectPositionSec));
        }
        if (m_dimOverlay && m_dimOverlay->isVisible())
            updateDimDetails();
    });
    m_connectTickTimer->start();

    m_dimClockTimer = new QTimer(this);
    m_dimClockTimer->setInterval(15000);
    connect(m_dimClockTimer, &QTimer::timeout, this, [this]() {
        if (m_stage) {
            QStringList tags;
            if (!m_cfg.userDisplayName.isEmpty())
                tags.append(m_cfg.userDisplayName);
            tags.append(m_lastDualScreen ? QStringLiteral("Dual") : QStringLiteral("Single"));
            m_stage->setHeaderUserText(duoshared::readDeviceTelemetry(tags));
        }
        if (m_dimOverlay && m_dimOverlay->isVisible())
            updateDimDetails();
    });
    m_dimClockTimer->start();

    buildUi();
    applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));
    updateAuthButtonsUi();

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
    for (QLineEdit *le : {m_apiEdit, m_clientIdEdit, m_tokenEdit, m_searchEdit}) {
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

    if (m_audio) {
        connect(m_audio, &duoshared::DuoMpvAudio::positionChanged, this, [this](double sec) {
            if (m_usingConnectPlayback)
                return;
            m_posLabel->setText(duoshared::formatDuration(sec));
            if (!m_userScrubbing) {
                QSignalBlocker b(m_seekSlider);
                m_seekSlider->setValue(static_cast<int>(sec));
            }
            if (m_dimOverlay->isVisible())
                updateDimDetails();
        });
        connect(m_audio, &duoshared::DuoMpvAudio::durationChanged, this, [this](double dur) {
            if (m_usingConnectPlayback)
                return;
            m_durLabel->setText(duoshared::formatDuration(dur));
            QSignalBlocker b(m_seekSlider);
            m_seekSlider->setRange(0, std::max(1, static_cast<int>(dur)));
        });
        connect(m_audio, &duoshared::DuoMpvAudio::pauseChanged, this, [this](bool paused) {
            if (m_usingConnectPlayback)
                return;
            m_playing = !paused;
            setPlayPauseButtonState(m_playing);
            syncAudioPowerFlag();
        });
        connect(m_audio, &duoshared::DuoMpvAudio::trackEnded, this, [this]() {
            if (m_usingConnectPlayback)
                return;
            if (m_cfg.repeatTrack && m_queueIdx >= 0 && m_queueIdx < m_queue.size())
                playTrack(m_queue.at(m_queueIdx));
            else
                stepQueue(+1);
        });
        connect(m_audio, &duoshared::DuoMpvAudio::playbackError, this, [this](const QString &msg) {
            if (!m_usingConnectPlayback && m_statusLabel)
                m_statusLabel->setText(QStringLiteral("Audio error: %1").arg(msg));
            syncAudioPowerFlag();
        });
    }

    if (m_client) {
        connect(m_client, &SpotClient::endpointProbed, this, &SpotDeckWindow::onEndpointProbed);
        connect(m_client, &SpotClient::oauthAuthorizeUrlReady, this, [this](const QString &) {
            m_probeStatusLabel->setText(QStringLiteral("Waiting for browser sign-in…"));
            if (m_cancelOAuthBtn) m_cancelOAuthBtn->show();
            syncOskUiState();
        });
        connect(m_client, &SpotClient::authenticated, this, &SpotDeckWindow::onAuthenticated);
        connect(m_client, &SpotClient::playlistsLoaded, this, &SpotDeckWindow::onPlaylistsLoaded);
        connect(m_client, &SpotClient::tracksLoaded, this, &SpotDeckWindow::onTracksLoaded);
        connect(m_client, &SpotClient::devicesLoaded, this, &SpotDeckWindow::onDevicesLoaded);
        connect(m_client, &SpotClient::playerStateLoaded, this, &SpotDeckWindow::onPlayerStateLoaded);
        connect(m_client, &SpotClient::connectCommandResult, this, &SpotDeckWindow::onConnectResult);
        connect(m_client, &SpotClient::artworkReady, this, &SpotDeckWindow::onArtworkReady);
    }

    if (m_stage) {
        connect(m_stage, &SpotStageWindow::playlistRequested, this, [this](const QString &pid) {
            if (m_stage) m_stage->setLoading(true, QStringLiteral("Loading playlist tracks..."));
            if (m_client) m_client->fetchPlaylistTracks(pid);
        });
        connect(m_stage, &SpotStageWindow::trackPlayRequested, this,
                [this](const SpotTrack &, const QVector<SpotTrack> &ctx, int idx) { playQueue(ctx, idx); });
        connect(m_stage, &SpotStageWindow::queueIndexRequested, this,
                [this](int idx) { playQueue(m_queue, idx); });
        connect(m_stage, &SpotStageWindow::gestureVolumeRequested, this, [this](int pct) {
            if (m_volSlider)
                m_volSlider->setValue(std::clamp(pct, 0, 100));
        });
        if (auto *gf = m_stage->gestureFilter())
            gf->setVolumeGetter([this]() { return m_cfg.volume; });
        connect(m_stage, &SpotStageWindow::themeToggleRequested, m_themeBtn, &QPushButton::click);
        connect(m_stage, &SpotStageWindow::quitRequested, this, &SpotDeckWindow::quitRequested);
    }
}

void SpotDeckWindow::closeEvent(QCloseEvent *event) {
    if (m_stage && m_stage->isDeckDocked())
        m_stage->undockInteractiveDeck(m_outerLayout, this);
    if (m_dimOverlay)
        m_dimOverlay->restoreBacklightIfDimmed();
    if (m_audio) m_audio->stop();
    duoshared::syncAudioKeepAwakePid(false);
    if (m_client) {
        m_client->cancelPendingProbe();
        m_client->cancelOAuthPkce();
    }
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void SpotDeckWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (m_dimOverlay)
        m_dimOverlay->setGeometry(rect());
}

void SpotDeckWindow::buildUi() {
    m_outerLayout = new QVBoxLayout(this);
    m_outerLayout->setContentsMargins(0, 0, 0, 0);
    m_outerLayout->setSpacing(0);

    m_oskPlaceholder = new duoshared::DuoOskDeckPlaceholder(QStringLiteral("DuoSpot"), this);
    m_oskPlaceholder->hide();
    m_outerLayout->addWidget(m_oskPlaceholder);

    m_rootStack = new QStackedWidget(this);
    m_rootStack->addWidget(createLoginPage());
    m_rootStack->addWidget(createPlayerPage());
    m_outerLayout->addWidget(m_rootStack, 1);

    m_dimOverlay = new duoshared::CinemaDimOverlay(this);
    m_dimOverlay->setAccentColor(duoshared::appBrand(duoshared::AppId::DuoSpot).accentHex);
    m_dimOverlay->hide();
    connect(m_dimOverlay, &duoshared::CinemaDimOverlay::wakeRequested, m_dimOverlay, &QWidget::hide);
}

QWidget *SpotDeckWindow::createLoginPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(24, 16, 24, 16);
    lay->setSpacing(10);

    auto *hdrRow = new QHBoxLayout();
    auto *iconLbl = new QLabel(page);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(44, duoshared::AppId::DuoSpot));
    auto *titleLbl = new QLabel(QStringLiteral("DuoSpot  ·  Spotify"), page);
    titleLbl->setObjectName(QStringLiteral("PageTitle"));

    auto *backPlayerBtn = new QPushButton(QStringLiteral("← Player"), page);
    backPlayerBtn->setMinimumHeight(44);
    connect(backPlayerBtn, &QPushButton::clicked, this, [this]() {
        resetSecretVisibility();
        if (m_cfg.hasSession()) {
            m_rootStack->setCurrentIndex(1);
            syncOskUiState();
        }
    });
    m_signOutBtn = new QPushButton(QStringLiteral("Sign Out"), page);
    m_signOutBtn->setMinimumHeight(44);
    connect(m_signOutBtn, &QPushButton::clicked, this, [this]() {
        if (m_audio) m_audio->stop();
        m_mediaLoaded = false;
        m_playing = false;
        m_usingConnectPlayback = false;
        m_queue.clear();
        m_queueIdx = -1;
        m_cfg.accessToken.clear();
        m_cfg.refreshToken.clear();
        m_cfg.tokenExpiresAtEpoch = 0;
        m_cfg.userDisplayName.clear();
        SpotConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
        if (m_tokenEdit) m_tokenEdit->clear();
        if (m_stage) m_stage->setHeaderUserText({});
        resetSecretVisibility();
        updateAuthButtonsUi();
        m_loginStepStack->setCurrentIndex(0);
    });

    auto *quitBtn = new QPushButton(QStringLiteral("Quit"), page);
    quitBtn->setMinimumHeight(44);
    connect(quitBtn, &QPushButton::clicked, this, &SpotDeckWindow::quitRequested);

    hdrRow->addWidget(iconLbl);
    hdrRow->addWidget(titleLbl, 1);
    hdrRow->addWidget(backPlayerBtn);
    hdrRow->addWidget(m_signOutBtn);
    hdrRow->addWidget(quitBtn);
    lay->addLayout(hdrRow);

    m_loginStepStack = new QStackedWidget(page);
    lay->addWidget(m_loginStepStack, 1);

    // Step 0: API Endpoint ONLY (auto HTTP/HTTPS probe)
    auto *step0 = new QFrame(page);
    step0->setObjectName(QStringLiteral("CardFrame"));
    auto *s0Lay = new QVBoxLayout(step0);
    s0Lay->setContentsMargins(20, 16, 20, 16);
    s0Lay->setSpacing(10);

    auto *s0Title = new QLabel(QStringLiteral("Spotify Server"), step0);
    s0Title->setObjectName(QStringLiteral("SectionHeading"));
    auto *s0Hint = new QLabel(QStringLiteral("Server address"), step0);
    s0Hint->setObjectName(QStringLiteral("SecondaryText"));
    s0Hint->setWordWrap(true);

    m_apiEdit = new QLineEdit(step0);
    m_apiEdit->setPlaceholderText(QStringLiteral("api.spotify.com/v1"));
    m_apiEdit->setText(m_cfg.apiBaseUrl);
    m_apiEdit->setMinimumHeight(46);
    connect(m_apiEdit, &QLineEdit::returnPressed, this, &SpotDeckWindow::onProbeClicked);

    m_probeStatusLabel = new QLabel(step0);
    m_probeStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_probeStatusLabel->setWordWrap(true);

    auto *s0Btns = new QHBoxLayout();
    m_probeBtn = new QPushButton(QStringLiteral("Continue →"), step0);
    m_probeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_probeBtn->setMinimumHeight(48);
    connect(m_probeBtn, &QPushButton::clicked, this, &SpotDeckWindow::onProbeClicked);

    m_step0OskBtn = new QPushButton(QStringLiteral("⌨"), step0);
    m_step0OskBtn->setMinimumSize(54, 48);
    connect(m_step0OskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_apiEdit;
        m_apiEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    s0Btns->addWidget(m_probeBtn, 1);
    s0Btns->addWidget(m_step0OskBtn);

    s0Lay->addWidget(s0Title);
    s0Lay->addWidget(s0Hint);
    s0Lay->addWidget(m_apiEdit);
    s0Lay->addWidget(m_probeStatusLabel);
    s0Lay->addStretch(1);
    s0Lay->addLayout(s0Btns);
    m_loginStepStack->addWidget(step0);

    // Step 1: OAuth2 PKCE + Token fallback in QScrollArea (keeps inputs accessible under OSK)
    auto *step1Scroll = new QScrollArea(page);
    step1Scroll->setFrameShape(QFrame::NoFrame);
    step1Scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(step1Scroll);

    auto *step1 = new QFrame(step1Scroll);
    step1->setObjectName(QStringLiteral("CardFrame"));
    auto *s1Lay = new QVBoxLayout(step1);
    s1Lay->setContentsMargins(18, 14, 18, 14);
    s1Lay->setSpacing(8);

    auto *s1Top = new QHBoxLayout();
    auto *backBtn = new QPushButton(QStringLiteral("← Back"), step1);
    backBtn->setMinimumHeight(42);
    connect(backBtn, &QPushButton::clicked, this, [this]() {
        if (m_client) {
            m_client->cancelOAuthPkce();
            m_client->cancelPendingProbe();
        }
        resetSecretVisibility();
        m_loginErrorLabel->hide();
        if (m_cancelOAuthBtn) m_cancelOAuthBtn->hide();
        m_loginStepStack->setCurrentIndex(0);
        syncOskUiState();
    });
    m_step1ApiLabel = new QLabel(step1);
    m_step1ApiLabel->setObjectName(QStringLiteral("AccentText"));
    s1Top->addWidget(backBtn);
    s1Top->addWidget(m_step1ApiLabel, 1);

    // Browser Sign-In section
    m_clientIdEdit = new QLineEdit(step1);
    m_clientIdEdit->setPlaceholderText(QStringLiteral("Client ID"));
    m_clientIdEdit->setText(m_cfg.clientId);
    m_clientIdEdit->setMinimumHeight(42);
    connect(m_clientIdEdit, &QLineEdit::returnPressed, this, &SpotDeckWindow::onStartOAuthPkceClicked);

    auto *oauthRow = new QHBoxLayout();
    m_oauthBtn = new QPushButton(QStringLiteral("Sign In with Browser"), step1);
    m_oauthBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_oauthBtn->setMinimumHeight(44);
    connect(m_oauthBtn, &QPushButton::clicked, this, &SpotDeckWindow::onStartOAuthPkceClicked);

    m_cancelOAuthBtn = new QPushButton(QStringLiteral("Cancel"), step1);
    m_cancelOAuthBtn->setMinimumHeight(44);
    m_cancelOAuthBtn->hide();
    connect(m_cancelOAuthBtn, &QPushButton::clicked, this, [this]() {
        if (m_client) m_client->cancelOAuthPkce();
        m_oauthBtn->setEnabled(true);
        m_cancelOAuthBtn->hide();
        m_probeStatusLabel->clear();
        syncOskUiState();
    });
    oauthRow->addWidget(m_oauthBtn, 1);
    oauthRow->addWidget(m_cancelOAuthBtn);

    // Direct Token fallback
    auto *tokRow = new QHBoxLayout();
    m_tokenEdit = new QLineEdit(step1);
    m_tokenEdit->setPlaceholderText(QStringLiteral("Access Token"));
    m_tokenEdit->setEchoMode(QLineEdit::Password);
    m_tokenEdit->setText(m_cfg.accessToken);
    m_tokenEdit->setMinimumHeight(42);
    connect(m_tokenEdit, &QLineEdit::returnPressed, this, &SpotDeckWindow::onVerifyTokenClicked);

    m_showTokenBtn = new QPushButton(QStringLiteral("Show"), step1);
    m_showTokenBtn->setCheckable(true);
    m_showTokenBtn->setMinimumHeight(42);
    connect(m_showTokenBtn, &QPushButton::toggled, this, [this](bool vis) {
        m_tokenEdit->setEchoMode(vis ? QLineEdit::Normal : QLineEdit::Password);
        m_showTokenBtn->setText(vis ? QStringLiteral("Hide") : QStringLiteral("Show"));
        syncOskUiState();
    });
    tokRow->addWidget(m_tokenEdit, 1);
    tokRow->addWidget(m_showTokenBtn);

    m_mirrorOskCheck = new QCheckBox(QStringLiteral("Show controls on top while typing"), step1);
    m_mirrorOskCheck->setChecked(m_cfg.mirrorOskToTop);
    connect(m_mirrorOskCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.mirrorOskToTop = on;
        SpotConfigStore::saveConfig(m_cfg);
        syncOskUiState();
    });

    auto *s1Btns = new QHBoxLayout();
    m_signInBtn = new QPushButton(QStringLiteral("Sign In"), step1);
    m_signInBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_signInBtn->setMinimumHeight(46);
    connect(m_signInBtn, &QPushButton::clicked, this, &SpotDeckWindow::onVerifyTokenClicked);

    auto *aboutBtn = new QPushButton(QStringLiteral("About DuoSpot"), step1);
    aboutBtn->setMinimumHeight(46);
    connect(aboutBtn, &QPushButton::clicked, this, [this]() {
        QDialog dlg(this);
        dlg.setWindowTitle(QStringLiteral("About DuoSpot"));
        dlg.setModal(true);
        dlg.resize(680, 440);
        dlg.setStyleSheet(duoshared::duoAppStyleSheet(
            duoshared::parseThemeMode(m_cfg.themeMode), duoshared::AppId::DuoSpot));
        auto *dLay = new QVBoxLayout(&dlg);
        dLay->setContentsMargins(18, 16, 18, 14);
        dLay->setSpacing(10);

        auto *hdr = new QLabel(QStringLiteral("DuoSpot v%1").arg(QStringLiteral(DUOSPOT_VERSION)), &dlg);
        hdr->setObjectName(QStringLiteral("PageTitle"));
        auto *summary = new QLabel(
            QStringLiteral("Dual-screen Spotify music browser and remote playback controller."), &dlg);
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
                "• Audio Engine: libmpv2 preview playback over PipeWire / ALSA\n"
                "• Remote Control: Spotify Connect Web API with OAuth2 PKCE (127.0.0.1 loopback) & librespot bridge support\n"
                "• Display Routing: Wayland dual-screen (DSI-1 Library + DP-1 Player)\n"
                "• Power & Input: Lid-closed background audio keep-awake, Cinema Dim, gamepad navigation"),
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

    m_step1OskBtn = new QPushButton(QStringLiteral("⌨"), step1);
    m_step1OskBtn->setMinimumSize(54, 46);
    connect(m_step1OskBtn, &QPushButton::clicked, this, [this]() {
        if (m_activeInput != m_clientIdEdit && m_activeInput != m_tokenEdit)
            m_activeInput = m_tokenEdit;
        m_activeInput->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    s1Btns->addWidget(m_signInBtn, 1);
    s1Btns->addWidget(aboutBtn);
    s1Btns->addWidget(m_step1OskBtn);

    s1Lay->addLayout(s1Top);
    s1Lay->addWidget(m_clientIdEdit);
    s1Lay->addLayout(oauthRow);
    s1Lay->addLayout(tokRow);
    s1Lay->addWidget(m_mirrorOskCheck);
    s1Lay->addLayout(s1Btns);
    step1Scroll->setWidget(step1);
    m_loginStepStack->addWidget(step1Scroll);

    m_loginErrorLabel = new QLabel(page);
    m_loginErrorLabel->setObjectName(QStringLiteral("ErrorText"));
    m_loginErrorLabel->setWordWrap(true);
    m_loginErrorLabel->hide();
    lay->addWidget(m_loginErrorLabel);

    return page;
}

QWidget *SpotDeckWindow::createPlayerPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(14, 10, 14, 12);
    lay->setSpacing(9);

    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(8);

    m_searchEdit = new QLineEdit(page);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search Spotify tracks..."));
    m_searchEdit->setMinimumHeight(46);
    auto runSearch = [this]() {
        duoshared::DuoOskWatcher::hideOsk();
        if (m_loadingBar) m_loadingBar->show();
        if (m_stage) m_stage->setLoading(true, QStringLiteral("Searching Spotify..."));
        m_client->searchTracks(m_searchEdit->text());
        syncOskUiState();
    };
    connect(m_searchEdit, &QLineEdit::returnPressed, this, runSearch);

    m_searchBtn = new QPushButton(QStringLiteral("Search"), page);
    m_searchBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_searchBtn->setMinimumHeight(46);
    connect(m_searchBtn, &QPushButton::clicked, this, runSearch);

    m_playerOskBtn = new QPushButton(QStringLiteral("⌨"), page);
    m_playerOskBtn->setMinimumSize(48, 46);
    connect(m_playerOskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_searchEdit;
        m_searchEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    m_accountBtn = new QPushButton(QStringLiteral("Settings"), page);
    m_accountBtn->setMinimumHeight(46);
    connect(m_accountBtn, &QPushButton::clicked, this, [this]() {
        duoshared::DuoOskWatcher::hideOsk();
        resetSecretVisibility();
        updateAuthButtonsUi();
        m_loginErrorLabel->hide();
        m_rootStack->setCurrentIndex(0);
        m_loginStepStack->setCurrentIndex(m_cfg.hasSession() ? 1 : 0);
        syncOskUiState();
    });

    m_themeBtn = new QPushButton(QStringLiteral("Theme"), page);
    m_themeBtn->setMinimumHeight(46);
    connect(m_themeBtn, &QPushButton::clicked, this, [this]() {
        const auto cur = duoshared::parseThemeMode(m_cfg.themeMode);
        const auto next = (cur == duoshared::ThemeMode::Amoled) ? duoshared::ThemeMode::Midnight : duoshared::ThemeMode::Amoled;
        m_cfg.themeMode = duoshared::themeModeKey(next);
        SpotConfigStore::saveConfig(m_cfg);
        applyTheme(next);
    });

    topRow->addWidget(m_searchEdit, 1);
    topRow->addWidget(m_searchBtn);
    topRow->addWidget(m_playerOskBtn);
    topRow->addWidget(m_accountBtn);
    topRow->addWidget(m_themeBtn);
    lay->addLayout(topRow);

    m_loadingBar = duoshared::createLoadingBar(page);
    lay->addWidget(m_loadingBar);

    // Active Player Card
    auto *playerCard = new QFrame(page);
    playerCard->setObjectName(QStringLiteral("CardFrame"));
    auto *pcLay = new QHBoxLayout(playerCard);
    pcLay->setContentsMargins(16, 12, 16, 12);
    pcLay->setSpacing(14);

    m_artLabel = new QLabel(playerCard);
    m_artLabel->setFixedSize(kDeckArtSize, kDeckArtSize);
    m_artLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(kDeckArtSize, duoshared::AppId::DuoSpot));
    pcLay->addWidget(m_artLabel);

    auto *metaCol = new QVBoxLayout();
    metaCol->setSpacing(6);
    m_titleLabel = new QLabel(QStringLiteral("Ready"), playerCard);
    m_titleLabel->setObjectName(QStringLiteral("PageTitle"));
    m_titleLabel->setWordWrap(true);
    m_artistLabel = new QLabel(QStringLiteral("No track selected"), playerCard);
    m_artistLabel->setObjectName(QStringLiteral("AccentText"));
    m_statusLabel = new QLabel(QStringLiteral("Ready"), playerCard);
    m_statusLabel->setObjectName(QStringLiteral("SecondaryText"));

    auto *devRow = new QHBoxLayout();
    auto *devLbl = new QLabel(QStringLiteral("Output:"), playerCard);
    devLbl->setObjectName(QStringLiteral("SecondaryText"));
    m_deviceCombo = new QComboBox(playerCard);
    m_deviceCombo->addItem(QStringLiteral("This Device"), QStringLiteral("__local__"));
    duoshared::enableTouchCombo(m_deviceCombo);
    connect(m_deviceCombo, &QComboBox::currentIndexChanged, this, [this]() {
        const QString devId = m_deviceCombo->currentData().toString();
        m_cfg.preferredDeviceId = devId;
        m_cfg.useConnectControl = (!devId.isEmpty() && devId != QLatin1String("__local__"));
        SpotConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
        if (m_cfg.useConnectControl) {
            if (m_audio) m_audio->stop();
            m_usingConnectPlayback = true;
            if (m_client) {
                m_client->transferPlayback(devId, m_playing);
                QTimer::singleShot(450, m_client, &SpotClient::fetchPlayerState);
            }
            m_statusLabel->setText(QStringLiteral("Playback transferred"));
        } else {
            m_usingConnectPlayback = false;
            if (m_mediaLoaded && m_playing && m_queueIdx >= 0 && m_queueIdx < m_queue.size())
                playTrack(m_queue.at(m_queueIdx));
        }
    });

    m_refreshDevicesBtn = new QPushButton(QStringLiteral("Refresh"), playerCard);
    m_refreshDevicesBtn->setMinimumHeight(44);
    connect(m_refreshDevicesBtn, &QPushButton::clicked, this, [this]() {
        if (m_client) m_client->fetchDevices();
    });

    devRow->addWidget(devLbl);
    devRow->addWidget(m_deviceCombo, 1);
    devRow->addWidget(m_refreshDevicesBtn);

    metaCol->addWidget(m_titleLabel);
    metaCol->addWidget(m_artistLabel);
    metaCol->addWidget(m_statusLabel);
    metaCol->addLayout(devRow);
    pcLay->addLayout(metaCol, 1);
    lay->addWidget(playerCard, 1);

    // Seek Bar
    auto *seekRow = new QHBoxLayout();
    m_posLabel = new QLabel(QStringLiteral("00:00"), page);
    m_posLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_seekSlider = new duoshared::TouchSlider(Qt::Horizontal, page);
    m_seekSlider->setRange(0, 100);
    m_durLabel = new QLabel(QStringLiteral("00:00"), page);
    m_durLabel->setObjectName(QStringLiteral("SecondaryText"));
    connect(m_seekSlider, &QSlider::sliderPressed, this, [this]() { m_userScrubbing = true; });
    connect(m_seekSlider, &QSlider::sliderMoved, this, [this](int val) {
        m_posLabel->setText(duoshared::formatDuration(static_cast<double>(val)));
    });
    connect(m_seekSlider, &QSlider::sliderReleased, this, [this]() {
        m_userScrubbing = false;
        seekActive(static_cast<double>(m_seekSlider->value()));
    });
    seekRow->addWidget(m_posLabel);
    seekRow->addWidget(m_seekSlider, 1);
    seekRow->addWidget(m_durLabel);
    lay->addLayout(seekRow);

    // Transport Controls
    auto *transRow = new QHBoxLayout();
    transRow->setSpacing(10);

    m_shuffleBtn = new QPushButton(QStringLiteral("Shuffle"), page);
    m_shuffleBtn->setCheckable(true);
    m_shuffleBtn->setChecked(m_cfg.shuffle);
    m_shuffleBtn->setMinimumHeight(62);
    connect(m_shuffleBtn, &QPushButton::clicked, this, [this](bool on) {
        m_cfg.shuffle = on;
        SpotConfigStore::saveConfig(m_cfg);
        const QString devId = m_deviceCombo ? m_deviceCombo->currentData().toString() : QString();
        if (m_cfg.useConnectControl && !devId.isEmpty() && devId != QLatin1String("__local__")) {
            m_client->sendConnectCommand(QStringLiteral("PUT"),
                                         QStringLiteral("/me/player/shuffle?state=%1").arg(on ? QStringLiteral("true") : QStringLiteral("false")));
        }
    });

    m_prevBtn = new QPushButton(QStringLiteral("⏮  Prev"), page);
    m_prevBtn->setMinimumHeight(72);
    connect(m_prevBtn, &QPushButton::clicked, this, [this]() { stepQueue(-1); });

    m_playPauseBtn = new QPushButton(page);
    m_playPauseBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_playPauseBtn->setMinimumHeight(64);
    setPlayPauseButtonState(false);
    connect(m_playPauseBtn, &QPushButton::clicked, this, [this]() {
        if ((!m_mediaLoaded || m_queueIdx < 0) && !m_queue.isEmpty()) {
            const int startIdx = (m_queueIdx >= 0 && m_queueIdx < m_queue.size()) ? m_queueIdx : 0;
            playQueue(m_queue, startIdx);
            return;
        }
        m_playing = !m_playing;
        setPlayPauseButtonState(m_playing);
        if (!m_usingConnectPlayback && m_audio)
            m_audio->setPaused(!m_playing);
        const QString devId = m_deviceCombo ? m_deviceCombo->currentData().toString() : QString();
        if (m_usingConnectPlayback || (m_cfg.useConnectControl && !devId.isEmpty() && devId != QLatin1String("__local__"))) {
            m_client->sendConnectCommand(QStringLiteral("PUT"),
                                         m_playing ? QStringLiteral("/me/player/play") : QStringLiteral("/me/player/pause"));
        }
        syncAudioPowerFlag();
    });

    m_stopBtn = new QPushButton(page);
    m_stopBtn->setObjectName(QStringLiteral("DangerButton"));
    m_stopBtn->setIcon(duoshared::transportIcon(QStringLiteral("stop"), 18));
    m_stopBtn->setIconSize(QSize(18, 18));
    m_stopBtn->setMinimumSize(58, 64);
    connect(m_stopBtn, &QPushButton::clicked, this, &SpotDeckWindow::stopPlayback);

    m_nextBtn = new QPushButton(QStringLiteral("Next  ⏭"), page);
    m_nextBtn->setMinimumHeight(64);
    connect(m_nextBtn, &QPushButton::clicked, this, [this]() { stepQueue(+1); });

    m_repeatBtn = new QPushButton(QStringLiteral("Repeat"), page);
    m_repeatBtn->setCheckable(true);
    m_repeatBtn->setChecked(m_cfg.repeatTrack);
    m_repeatBtn->setMinimumHeight(58);
    connect(m_repeatBtn, &QPushButton::clicked, this, [this](bool on) {
        m_cfg.repeatTrack = on;
        SpotConfigStore::saveConfig(m_cfg);
        const QString devId = m_deviceCombo ? m_deviceCombo->currentData().toString() : QString();
        if (m_cfg.useConnectControl && !devId.isEmpty() && devId != QLatin1String("__local__")) {
            m_client->sendConnectCommand(QStringLiteral("PUT"),
                                         QStringLiteral("/me/player/repeat?state=%1").arg(on ? QStringLiteral("track") : QStringLiteral("off")));
        }
    });

    transRow->addWidget(m_shuffleBtn);
    transRow->addWidget(m_prevBtn, 1);
    transRow->addWidget(m_playPauseBtn, 2);
    transRow->addWidget(m_stopBtn);
    transRow->addWidget(m_nextBtn, 1);
    transRow->addWidget(m_repeatBtn);
    lay->addLayout(transRow);

    // Volume + Background Play + Cinema Dim
    auto *volRow = new QHBoxLayout();
    volRow->setSpacing(6);
    auto *volDown = new QPushButton(QStringLiteral("Vol -"), page);
    volDown->setMinimumHeight(46);
    connect(volDown, &QPushButton::clicked, this, [this]() { m_volSlider->setValue(std::max(0, m_cfg.volume - 10)); });

    m_volSlider = new duoshared::TouchSlider(Qt::Horizontal, page);
    m_volSlider->setRange(0, 100);
    m_volSlider->setValue(m_cfg.volume);
    connect(m_volSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.volume = val;
        if (m_audio) m_audio->setVolume(val);
        m_volLabel->setText(val == 0 ? QStringLiteral("Muted") : QStringLiteral("%1%").arg(val));
        m_volDebounceTimer->start();
    });

    auto *volUp = new QPushButton(QStringLiteral("Vol +"), page);
    volUp->setMinimumHeight(46);
    connect(volUp, &QPushButton::clicked, this, [this]() { m_volSlider->setValue(std::min(100, m_cfg.volume + 10)); });

    m_volLabel = new QLabel(m_cfg.volume == 0 ? QStringLiteral("Muted") : QStringLiteral("%1%").arg(m_cfg.volume), page);
    m_volLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_volLabel->setMinimumWidth(46);

    m_bgPlayBtn = new QPushButton(QStringLiteral("🌙 Bg"), page);
    m_bgPlayBtn->setMinimumHeight(46);
    connect(m_bgPlayBtn, &QPushButton::clicked, this, [this]() {
        const QString title = m_titleLabel ? m_titleLabel->text() : QString();
        if (duoshared::enterBackgroundAudioPlay(QStringLiteral("DuoSpot"), title, m_stage, this, true))
            syncAudioPowerFlag();
    });

    m_dimBtn = new QPushButton(QStringLiteral("Cinema Dim"), page);
    m_dimBtn->setMinimumHeight(46);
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

void SpotDeckWindow::resetSecretVisibility() {
    if (m_showTokenBtn) {
        QSignalBlocker b(m_showTokenBtn);
        m_showTokenBtn->setChecked(false);
        m_showTokenBtn->setText(QStringLiteral("Show"));
    }
    if (m_tokenEdit)
        m_tokenEdit->setEchoMode(QLineEdit::Password);
}

void SpotDeckWindow::updateAuthButtonsUi() {
    if (m_signOutBtn)
        m_signOutBtn->setVisible(m_cfg.hasSession());
}

void SpotDeckWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoSpot));
    if (m_stage) m_stage->applyTheme(mode);
}

void SpotDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    m_lastDualScreen = assignment.dualScreen;
    if (m_stage) {
        m_stage->setHeaderUserText(duoshared::readDeviceTelemetry(
            {assignment.dualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
    }
}

void SpotDeckWindow::setPlayPauseButtonState(bool playing) {
    if (!m_playPauseBtn)
        return;
    m_playPauseBtn->setIcon(duoshared::transportIcon(playing ? QStringLiteral("pause") : QStringLiteral("play"), 18));
    m_playPauseBtn->setIconSize(QSize(18, 18));
    m_playPauseBtn->setText(playing ? QStringLiteral("  Pause") : QStringLiteral("  Play"));
}

void SpotDeckWindow::stopPlayback() {
    m_mediaLoaded = false;
    m_playing = false;
    if (m_audio) m_audio->stop();
    if (m_usingConnectPlayback && m_client)
        m_client->sendConnectCommand(QStringLiteral("PUT"), QStringLiteral("/me/player/pause"));
    m_usingConnectPlayback = false;
    if (m_dimOverlay && m_dimOverlay->isVisible())
        m_dimOverlay->hide();
    setPlayPauseButtonState(false);
    if (m_posLabel) m_posLabel->setText(QStringLiteral("00:00"));
    if (m_durLabel) m_durLabel->setText(QStringLiteral("00:00"));
    if (m_seekSlider) {
        QSignalBlocker sb(m_seekSlider);
        m_seekSlider->setValue(0);
    }
    if (m_statusLabel)
        m_statusLabel->setText(QStringLiteral("Stopped"));
    syncAudioPowerFlag();
}

void SpotDeckWindow::updateDimDetails() {
    if (!m_dimOverlay)
        return;
    const double pos = m_usingConnectPlayback ? m_connectPositionSec : (m_audio ? m_audio->position() : 0.0);
    const double dur = m_usingConnectPlayback ? m_connectDurationSec : (m_audio ? m_audio->duration() : 0.0);
    const QString title = m_titleLabel ? m_titleLabel->text() : QString();
    const QString artist = m_artistLabel ? m_artistLabel->text() : QString();
    const QString dev = m_deviceCombo ? m_deviceCombo->currentText() : QStringLiteral("Local");
    const QString trackInfo = QStringLiteral("Track %1 / %2 · %3")
                                  .arg(std::max(1, m_queueIdx + 1))
                                  .arg(std::max(1, static_cast<int>(m_queue.size())))
                                  .arg(dev);
    m_dimOverlay->setMediaDetails(title, artist, trackInfo, true);
    m_dimOverlay->updateStatus(pos, dur, {});
}

void SpotDeckWindow::syncAudioPowerFlag() {
    const bool localAudioPlaying = m_mediaLoaded && m_playing && !m_usingConnectPlayback;
    duoshared::syncAudioKeepAwakePid(localAudioPlaying);
}

void SpotDeckWindow::autoConnectSavedSession() {
    if (!m_cfg.hasSession())
        return;
    m_client->setConfig(m_cfg);
    if (!m_cfg.userDisplayName.isEmpty() && m_stage)
        m_stage->setHeaderUserText(duoshared::readDeviceTelemetry({m_cfg.userDisplayName}));
    updateAuthButtonsUi();
    m_rootStack->setCurrentIndex(1);
    loadLibraryData();
}

void SpotDeckWindow::onProbeClicked() {
    m_loginErrorLabel->hide();
    m_probeStatusLabel->setText(QStringLiteral("Connecting…"));
    m_probeBtn->setEnabled(false);
    m_client->probeEndpoint(m_apiEdit->text());
}

void SpotDeckWindow::onEndpointProbed(bool ok, const QString &resolvedUrl, const QString &message) {
    m_probeBtn->setEnabled(true);
    if (!ok) {
        m_probeStatusLabel->clear();
        m_loginErrorLabel->setText(message);
        m_loginErrorLabel->show();
        syncOskUiState();
        return;
    }
    m_cfg.apiBaseUrl = resolvedUrl;
    m_apiEdit->setText(resolvedUrl);
    m_step1ApiLabel->setText(resolvedUrl);
    m_probeStatusLabel->setText(message);
    m_loginStepStack->setCurrentIndex(1);
    syncOskUiState();
}

void SpotDeckWindow::onStartOAuthPkceClicked() {
    m_loginErrorLabel->hide();
    m_cfg.mirrorOskToTop = m_mirrorOskCheck->isChecked();
    m_cfg.clientId = m_clientIdEdit->text().trimmed();
    m_oauthBtn->setEnabled(false);
    m_client->setConfig(m_cfg);
    m_client->startOAuthPkce(m_apiEdit->text(), m_clientIdEdit->text());
}

void SpotDeckWindow::onVerifyTokenClicked() {
    m_loginErrorLabel->hide();
    m_cfg.mirrorOskToTop = m_mirrorOskCheck->isChecked();
    if (m_tokenEdit->text().trimmed() != m_cfg.accessToken) {
        m_cfg.refreshToken.clear();
        m_cfg.tokenExpiresAtEpoch = 0;
        m_client->setConfig(m_cfg);
    }
    m_signInBtn->setEnabled(false);
    m_client->verifyToken(m_apiEdit->text(), m_tokenEdit->text());
}

void SpotDeckWindow::onAuthenticated(bool ok, const QString &displayName, const QString &error) {
    m_signInBtn->setEnabled(true);
    m_oauthBtn->setEnabled(true);
    if (m_cancelOAuthBtn) m_cancelOAuthBtn->hide();
    if (!ok) {
        m_loginErrorLabel->setText(error);
        m_loginErrorLabel->show();
        syncOskUiState();
        return;
    }
    m_cfg = m_client->config();
    if (m_tokenEdit) m_tokenEdit->setText(m_cfg.accessToken);
    if (m_clientIdEdit) m_clientIdEdit->setText(m_cfg.clientId);
    if (m_stage)
        m_stage->setHeaderUserText(duoshared::readDeviceTelemetry({displayName}));
    resetSecretVisibility();
    updateAuthButtonsUi();
    duoshared::DuoOskWatcher::hideOsk();
    m_rootStack->setCurrentIndex(1);
    loadLibraryData();
    syncOskUiState();
}

void SpotDeckWindow::loadLibraryData() {
    if (m_stage) m_stage->setLoading(true, QStringLiteral("Loading Spotify library..."));
    m_client->fetchPlaylists();
    m_client->fetchSavedAlbums();
    m_client->fetchDevices();
}

void SpotDeckWindow::onPlaylistsLoaded(bool ok, const QVector<SpotPlaylist> &playlists, const QString &error) {
    if (m_stage) m_stage->setLoading(false);
    if (!ok) {
        if (m_stage) m_stage->setStatusMessage(QStringLiteral("Playlist error: %1").arg(error));
        return;
    }
    if (m_stage)
        m_stage->setPlaylists(playlists);
}

void SpotDeckWindow::onTracksLoaded(const QString &sourceTag, bool ok, const QVector<SpotTrack> &tracks, const QString &error) {
    if (m_loadingBar) m_loadingBar->hide();
    if (m_stage) m_stage->setLoading(false);
    if (!ok) {
        m_statusLabel->setText(QStringLiteral("Error: %1").arg(error));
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

void SpotDeckWindow::onDevicesLoaded(bool ok, const QVector<SpotDevice> &devices, const QString &) {
    if (!ok)
        return;
    m_devices = devices;
    QSignalBlocker b(m_deviceCombo);
    QString prev = m_cfg.preferredDeviceId;
    m_deviceCombo->clear();
    m_deviceCombo->addItem(QStringLiteral("This Device"), QStringLiteral("__local__"));
    QString activeId;
    for (const auto &d : m_devices) {
        m_deviceCombo->addItem(QStringLiteral("%1 (%2)").arg(d.name, d.type), d.id);
        if (d.isActive && activeId.isEmpty())
            activeId = d.id;
    }
    if (prev.isEmpty() && m_cfg.useConnectControl && !activeId.isEmpty()) {
        prev = activeId;
        m_cfg.preferredDeviceId = prev;
        SpotConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
    }
    const int idx = m_deviceCombo->findData(prev);
    if (idx >= 0) m_deviceCombo->setCurrentIndex(idx);
}

void SpotDeckWindow::onPlayerStateLoaded(bool ok, const SpotPlayerState &st, const QString &) {
    if (!ok || !st.hasActivePlayback)
        return;
    if (!m_usingConnectPlayback && m_mediaLoaded)
        return;

    m_usingConnectPlayback = true;
    m_mediaLoaded = true;
    m_playing = st.isPlaying;
    m_connectPositionSec = st.progressSeconds;
    if (st.durationSeconds > 0.5)
        m_connectDurationSec = st.durationSeconds;

    setPlayPauseButtonState(m_playing);
    m_posLabel->setText(duoshared::formatDuration(m_connectPositionSec));
    m_durLabel->setText(duoshared::formatDuration(m_connectDurationSec));
    if (!m_userScrubbing) {
        QSignalBlocker sb(m_seekSlider);
        m_seekSlider->setRange(0, std::max(1, static_cast<int>(m_connectDurationSec)));
        m_seekSlider->setValue(static_cast<int>(m_connectPositionSec));
    }
    if (m_dimOverlay && m_dimOverlay->isVisible())
        updateDimDetails();

    {
        QSignalBlocker b1(m_shuffleBtn);
        m_shuffleBtn->setChecked(st.shuffleState);
        QSignalBlocker b2(m_repeatBtn);
        m_repeatBtn->setChecked(st.repeatState != QLatin1String("off") && !st.repeatState.isEmpty());
    }

    if (!st.track.id.isEmpty() && st.track.id != m_connectTrackId) {
        m_connectTrackId = st.track.id;
        m_expectedArtKey = st.track.id;
        m_titleLabel->setText(st.track.displayTitle());
        m_artistLabel->setText(st.track.album.isEmpty() ? st.track.artist
                                                        : (st.track.artist + QStringLiteral(" · ") + st.track.album));
        if (!st.track.artworkUrl.isEmpty() && m_client)
            m_client->requestArtwork(st.track.id, st.track.artworkUrl);

        for (int i = 0; i < m_queue.size(); ++i) {
            if (m_queue.at(i).id == st.track.id) {
                m_queueIdx = i;
                if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
                break;
            }
        }
    }
    if (!st.deviceName.isEmpty())
        m_statusLabel->setText(QStringLiteral("Playing on %1").arg(st.deviceName));
}

void SpotDeckWindow::onConnectResult(const QString &action, bool ok, const QString &error) {
    if (!ok && !error.isEmpty())
        m_statusLabel->setText(QStringLiteral("Connect %1: %2").arg(action, error));
}

void SpotDeckWindow::playQueue(const QVector<SpotTrack> &queue, int startIndex) {
    if (queue.isEmpty())
        return;
    m_queue = queue;
    m_queueIdx = std::clamp(startIndex, 0, static_cast<int>(m_queue.size()) - 1);
    if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
    playTrack(m_queue.at(m_queueIdx));
}

void SpotDeckWindow::playTrack(const SpotTrack &track) {
    m_expectedArtKey = track.id;
    m_connectTrackId = track.id;
    m_mediaLoaded = true;
    m_playing = true;
    setPlayPauseButtonState(true);
    updateNowPlayingCard();

    const QString devId = m_deviceCombo ? m_deviceCombo->currentData().toString() : QString();
    const bool useConnect = m_cfg.useConnectControl && !devId.isEmpty() && devId != QLatin1String("__local__");

    if (useConnect && !track.uri.isEmpty()) {
        QJsonArray uris;
        int offsetPos = 0;
        const int startWin = std::max(0, m_queueIdx - 5);
        const int endWin = std::min<int>(m_queue.size(), startWin + 40);
        for (int i = startWin; i < endWin; ++i) {
            if (!m_queue.at(i).uri.isEmpty()) {
                if (i == m_queueIdx)
                    offsetPos = uris.size();
                uris.append(m_queue.at(i).uri);
            }
        }
        if (uris.isEmpty()) {
            uris.append(track.uri);
            offsetPos = 0;
        }
        QJsonObject body;
        body.insert(QStringLiteral("uris"), uris);
        QJsonObject offsetObj;
        offsetObj.insert(QStringLiteral("position"), offsetPos);
        body.insert(QStringLiteral("offset"), offsetObj);
        m_client->sendConnectCommand(QStringLiteral("PUT"),
                                     QStringLiteral("/me/player/play"),
                                     QJsonDocument(body).toJson(QJsonDocument::Compact));
    }

    const QUrl prevUrl(track.previewUrl);
    const QUrl apiUrl(m_cfg.apiBaseUrl);
    const bool sameOrigin = !prevUrl.isRelative() &&
                            prevUrl.scheme() == apiUrl.scheme() &&
                            prevUrl.host() == apiUrl.host() &&
                            prevUrl.port() == apiUrl.port();

    if (!useConnect && !track.previewUrl.isEmpty()) {
        m_usingConnectPlayback = false;
        m_audio->loadTrack(track.previewUrl, 0.0, sameOrigin ? m_cfg.accessToken : QString());
        m_statusLabel->setText(QStringLiteral("Playing preview"));
    } else if (useConnect) {
        m_usingConnectPlayback = true;
        if (m_audio) m_audio->stop();
        m_connectPositionSec = 0.0;
        m_connectDurationSec = track.durationSeconds;
        m_posLabel->setText(duoshared::formatDuration(0.0));
        m_durLabel->setText(duoshared::formatDuration(m_connectDurationSec));
        QSignalBlocker sb(m_seekSlider);
        m_seekSlider->setRange(0, std::max(1, static_cast<int>(m_connectDurationSec)));
        m_seekSlider->setValue(0);
        m_statusLabel->setText(QStringLiteral("Playing on remote device"));
        QTimer::singleShot(500, m_client, &SpotClient::fetchPlayerState);
    } else {
        m_usingConnectPlayback = false;
        if (m_audio) m_audio->stop();
        m_playing = false;
        setPlayPauseButtonState(false);
        m_statusLabel->setText(QStringLiteral("Select a playback device"));
    }
    syncAudioPowerFlag();
}

void SpotDeckWindow::onArtworkReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (cacheKey == m_expectedArtKey && !pixmap.isNull())
        m_artLabel->setPixmap(duoshared::roundedCoverPixmap(pixmap, kDeckArtSize, 12));
}

void SpotDeckWindow::updateNowPlayingCard() {
    if (m_queueIdx < 0 || m_queueIdx >= m_queue.size())
        return;
    const SpotTrack &t = m_queue.at(m_queueIdx);
    m_expectedArtKey = t.id;
    m_titleLabel->setText(t.displayTitle());
    m_artistLabel->setText(t.album.isEmpty() ? t.artist : (t.artist + QStringLiteral(" · ") + t.album));
    m_artLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(kDeckArtSize, duoshared::AppId::DuoSpot));
    if (!t.artworkUrl.isEmpty())
        m_client->requestArtwork(t.id, t.artworkUrl);
}

void SpotDeckWindow::seekActive(double seconds) {
    const double target = std::max(0.0, seconds);
    const QString devId = m_deviceCombo ? m_deviceCombo->currentData().toString() : QString();
    if (m_usingConnectPlayback) {
        m_connectPositionSec = target;
        m_posLabel->setText(duoshared::formatDuration(target));
        if (!m_userScrubbing) {
            QSignalBlocker sb(m_seekSlider);
            m_seekSlider->setValue(static_cast<int>(target));
        }
    } else if (m_audio) {
        m_audio->seekAbsolute(target);
    }
    if (m_cfg.useConnectControl && !devId.isEmpty() && devId != QLatin1String("__local__")) {
        m_client->sendConnectCommand(QStringLiteral("PUT"),
                                     QStringLiteral("/me/player/seek?position_ms=%1").arg(static_cast<qint64>(target * 1000.0)));
    }
}

void SpotDeckWindow::stepQueue(int delta) {
    if (m_queue.isEmpty()) {
        const QString devId = m_deviceCombo ? m_deviceCombo->currentData().toString() : QString();
        if (m_cfg.useConnectControl && !devId.isEmpty() && devId != QLatin1String("__local__")) {
            m_client->sendConnectCommand(QStringLiteral("POST"),
                                         delta >= 0 ? QStringLiteral("/me/player/next") : QStringLiteral("/me/player/previous"));
            QTimer::singleShot(450, m_client, &SpotClient::fetchPlayerState);
        }
        return;
    }
    if (m_cfg.shuffle && m_queue.size() > 1 && delta > 0) {
        int next = m_queueIdx;
        while (next == m_queueIdx)
            next = QRandomGenerator::global()->bounded(static_cast<int>(m_queue.size()));
        m_queueIdx = next;
    } else {
        m_queueIdx = (m_queueIdx + delta + m_queue.size()) % m_queue.size();
    }
    if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
    playTrack(m_queue.at(m_queueIdx));
}

void SpotDeckWindow::syncOskUiState() {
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

void SpotDeckWindow::onGamepadButton(int button) {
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
        const double cur = m_usingConnectPlayback ? m_connectPositionSec : m_audio->position();
        seekActive(std::max(0.0, cur - 10.0));
    } else if (b == B::R2) {
        const double cur = m_usingConnectPlayback ? m_connectPositionSec : m_audio->position();
        seekActive(cur + 10.0);
    } else if (b == B::Select || b == B::West) {
        if (m_stage) m_stage->toggleSplitPaneFocus();
    } else if (b == B::DpadUp && m_stage) {
        m_stage->moveCursor(-1);
    } else if (b == B::DpadDown && m_stage) {
        m_stage->moveCursor(+1);
    } else if (b == B::East && m_stage) {
        m_stage->activateCursor();
    }
}

} // namespace duospot
