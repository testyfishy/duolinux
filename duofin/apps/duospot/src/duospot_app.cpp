#include "duospot_app.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_mpv_audio.h"
#include "duo_osk.h"
#include "duo_ui.h"
#include "spot_client.h"
#include "spot_config.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSignalBlocker>
#include <QStackedWidget>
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

    m_bannerLabel = new QLabel(QStringLiteral("Browse playlists/albums or search Spotify on the bottom player."), mainPage);
    m_bannerLabel->setObjectName(QStringLiteral("SecondaryText"));
    lay->addWidget(m_bannerLabel);

    m_tabStack = new QStackedWidget(mainPage);
    lay->addWidget(m_tabStack, 1);

    auto makeList = [this](QWidget *p) {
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
    connect(m_playlistsList, &QListWidget::currentRowChanged, this, [this](int r) {
        if (r >= 0 && r < m_playlists.size())
            Q_EMIT playlistRequested(m_playlists.at(r).id);
    });
    connect(m_playlistTracksList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        const int r = m_playlistTracksList->row(item);
        if (r >= 0 && r < m_playlistTracks.size())
            Q_EMIT trackPlayRequested(m_playlistTracks.at(r), m_playlistTracks, r);
    });
    connect(m_playlistTracksList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        Q_EMIT m_playlistTracksList->itemActivated(item);
    });
    plLay->addWidget(m_playlistsList, 1);
    plLay->addWidget(m_playlistTracksList, 2);
    m_tabStack->addWidget(plPage);

    // Tab 1: Saved Albums tracks
    m_albumsList = makeList(mainPage);
    connect(m_albumsList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        const int r = m_albumsList->row(item);
        if (r >= 0 && r < m_albumTracks.size())
            Q_EMIT trackPlayRequested(m_albumTracks.at(r), m_albumTracks, r);
    });
    connect(m_albumsList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        Q_EMIT m_albumsList->itemActivated(item);
    });
    m_tabStack->addWidget(m_albumsList);

    // Tab 2: Search Results
    m_searchList = makeList(mainPage);
    connect(m_searchList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        const int r = m_searchList->row(item);
        if (r >= 0 && r < m_searchTracks.size())
            Q_EMIT trackPlayRequested(m_searchTracks.at(r), m_searchTracks, r);
    });
    connect(m_searchList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        Q_EMIT m_searchList->itemActivated(item);
    });
    m_tabStack->addWidget(m_searchList);

    // Tab 3: Queue
    m_queueList = makeList(mainPage);
    connect(m_queueList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        const int r = m_queueList->row(item);
        if (r >= 0 && r < m_queue.size())
            Q_EMIT queueIndexRequested(r);
    });
    connect(m_queueList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        Q_EMIT m_queueList->itemActivated(item);
    });
    m_tabStack->addWidget(m_queueList);

    m_rootStack->addWidget(mainPage);

    // Page 1: Top-Screen OSK Mirror
    m_kbdMirror = new duoshared::DuoKeyboardMirrorWidget(duoshared::AppId::DuoSpot, this);
    m_rootStack->addWidget(m_kbdMirror);

    m_rootStack->setCurrentIndex(0);
}

void SpotStageWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoSpot));
    if (m_header) m_header->setThemeMode(mode);
    if (m_kbdMirror) m_kbdMirror->applyTheme(mode);
}

void SpotStageWindow::switchTab(int tabIdx) {
    m_tabStack->setCurrentIndex(tabIdx);
    m_header->setActiveTab(tabIdx);
}

void SpotStageWindow::setHeaderUserText(const QString &text) {
    if (m_header)
        m_header->setUserText(text);
}

void SpotStageWindow::moveCursor(int delta) {
    QListWidget *lw = nullptr;
    switch (m_tabStack->currentIndex()) {
    case TabPlaylists: lw = m_playlistTracksList->count() > 0 ? m_playlistTracksList : m_playlistsList; break;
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
    case TabPlaylists: lw = m_playlistTracksList->count() > 0 ? m_playlistTracksList : m_playlistsList; break;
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
        const QString prefix = (i == m_currentQueueIdx) ? QStringLiteral("▶  ") : QStringLiteral("%1. ").arg(i + 1);
        auto *it = new QListWidgetItem(duoshared::placeholderCoverIcon(kStageArtSize, 8),
                                       prefix + formatTrackLine(m_queue.at(i)),
                                       m_queueList);
        it->setSizeHint(QSize(0, 64));
    }
    if (m_currentQueueIdx >= 0 && m_currentQueueIdx < m_queueList->count())
        m_queueList->setCurrentRow(m_currentQueueIdx);
}

void SpotStageWindow::setStatusMessage(const QString &msg) {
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

void SpotStageWindow::setKeyboardMirrorState(bool open,
                                             const QString &contextTitle,
                                             const QString &fieldLabel,
                                             const QString &valueText,
                                             bool isPassword,
                                             const QString &statusText,
                                             const QString &errorText,
                                             const QStringList &contextLines) {
    if (open) {
        if (m_rootStack->currentIndex() != 1)
            m_preMirrorIdx = m_rootStack->currentIndex();
        m_kbdMirror->setMirrorState(contextTitle, fieldLabel, valueText, isPassword, statusText, errorText, contextLines);
        m_rootStack->setCurrentIndex(1);
    } else if (m_rootStack->currentIndex() == 1) {
        m_rootStack->setCurrentIndex(m_preMirrorIdx);
    }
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

    buildUi();
    applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));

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
    for (QLineEdit *le : {m_apiEdit, m_tokenEdit, m_searchEdit}) {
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
            m_posLabel->setText(duoshared::formatDuration(sec));
            if (!m_userScrubbing) {
                QSignalBlocker b(m_seekSlider);
                m_seekSlider->setValue(static_cast<int>(sec));
            }
            if (m_dimOverlay->isVisible())
                m_dimOverlay->updateStatus(sec, m_audio->duration(), m_titleLabel->text());
        });
        connect(m_audio, &duoshared::DuoMpvAudio::durationChanged, this, [this](double dur) {
            m_durLabel->setText(duoshared::formatDuration(dur));
            QSignalBlocker b(m_seekSlider);
            m_seekSlider->setRange(0, std::max(1, static_cast<int>(dur)));
        });
        connect(m_audio, &duoshared::DuoMpvAudio::pauseChanged, this, [this](bool paused) {
            m_playing = !paused;
            m_playPauseBtn->setText(paused ? QStringLiteral("▶  Play") : QStringLiteral("⏸  Pause"));
        });
        connect(m_audio, &duoshared::DuoMpvAudio::trackEnded, this, [this]() {
            if (m_cfg.repeatTrack && m_queueIdx >= 0 && m_queueIdx < m_queue.size())
                playTrack(m_queue.at(m_queueIdx));
            else
                stepQueue(+1);
        });
    }

    if (m_client) {
        connect(m_client, &SpotClient::endpointProbed, this, &SpotDeckWindow::onEndpointProbed);
        connect(m_client, &SpotClient::authenticated, this, &SpotDeckWindow::onAuthenticated);
        connect(m_client, &SpotClient::playlistsLoaded, this, &SpotDeckWindow::onPlaylistsLoaded);
        connect(m_client, &SpotClient::tracksLoaded, this, &SpotDeckWindow::onTracksLoaded);
        connect(m_client, &SpotClient::devicesLoaded, this, &SpotDeckWindow::onDevicesLoaded);
        connect(m_client, &SpotClient::connectCommandResult, this, &SpotDeckWindow::onConnectResult);
        connect(m_client, &SpotClient::artworkReady, this, &SpotDeckWindow::onArtworkReady);
    }

    if (m_stage) {
        connect(m_stage, &SpotStageWindow::playlistRequested, m_client, &SpotClient::fetchPlaylistTracks);
        connect(m_stage, &SpotStageWindow::trackPlayRequested, this,
                [this](const SpotTrack &, const QVector<SpotTrack> &ctx, int idx) { playQueue(ctx, idx); });
        connect(m_stage, &SpotStageWindow::queueIndexRequested, this,
                [this](int idx) { playQueue(m_queue, idx); });
        connect(m_stage, &SpotStageWindow::themeToggleRequested, m_themeBtn, &QPushButton::click);
        connect(m_stage, &SpotStageWindow::quitRequested, this, &SpotDeckWindow::quitRequested);
    }
}

void SpotDeckWindow::buildUi() {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_rootStack = new QStackedWidget(this);
    m_rootStack->addWidget(createLoginPage());
    m_rootStack->addWidget(createPlayerPage());
    outer->addWidget(m_rootStack);

    m_dimOverlay = new duoshared::CinemaDimOverlay(this);
    m_dimOverlay->setAccentColor(duoshared::appBrand(duoshared::AppId::DuoSpot).accentHex);
    m_dimOverlay->hide();
    connect(m_dimOverlay, &duoshared::CinemaDimOverlay::wakeRequested, m_dimOverlay, &QWidget::hide);
}

QWidget *SpotDeckWindow::createLoginPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(24, 18, 24, 18);
    lay->setSpacing(12);

    auto *hdrRow = new QHBoxLayout();
    auto *iconLbl = new QLabel(page);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(44, duoshared::AppId::DuoSpot));
    auto *titleLbl = new QLabel(QStringLiteral("DuoSpot  ·  Spotify"), page);
    titleLbl->setObjectName(QStringLiteral("PageTitle"));
    auto *quitBtn = new QPushButton(QStringLiteral("Quit"), page);
    quitBtn->setMinimumHeight(46);
    connect(quitBtn, &QPushButton::clicked, this, &SpotDeckWindow::quitRequested);
    hdrRow->addWidget(iconLbl);
    hdrRow->addWidget(titleLbl, 1);
    hdrRow->addWidget(quitBtn);
    lay->addLayout(hdrRow);

    m_loginStepStack = new QStackedWidget(page);
    lay->addWidget(m_loginStepStack, 1);

    // Step 0: API Endpoint ONLY (auto HTTP/HTTPS probe)
    auto *step0 = new QFrame(page);
    step0->setObjectName(QStringLiteral("CardFrame"));
    auto *s0Lay = new QVBoxLayout(step0);
    s0Lay->setContentsMargins(20, 18, 20, 18);
    s0Lay->setSpacing(12);

    auto *s0Title = new QLabel(QStringLiteral("Step 1 of 2  ·  Spotify API Endpoint"), step0);
    s0Title->setObjectName(QStringLiteral("SectionLabel"));
    auto *s0Hint = new QLabel(QStringLiteral("Use api.spotify.com/v1 or a local Connect/librespot bridge (HTTP & HTTPS probed automatically)."), step0);
    s0Hint->setObjectName(QStringLiteral("SecondaryText"));
    s0Hint->setWordWrap(true);

    m_apiEdit = new QLineEdit(step0);
    m_apiEdit->setPlaceholderText(QStringLiteral("https://api.spotify.com/v1 or host:port"));
    m_apiEdit->setText(m_cfg.apiBaseUrl);
    m_apiEdit->setMinimumHeight(48);
    connect(m_apiEdit, &QLineEdit::returnPressed, this, &SpotDeckWindow::onProbeClicked);

    m_probeStatusLabel = new QLabel(step0);
    m_probeStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_probeStatusLabel->setWordWrap(true);

    auto *s0Btns = new QHBoxLayout();
    m_probeBtn = new QPushButton(QStringLiteral("Check Endpoint →"), step0);
    m_probeBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_probeBtn->setMinimumHeight(50);
    connect(m_probeBtn, &QPushButton::clicked, this, &SpotDeckWindow::onProbeClicked);

    m_step0OskBtn = new QPushButton(QStringLiteral("⌨"), step0);
    m_step0OskBtn->setMinimumSize(54, 50);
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

    // Step 1: OAuth Bearer Token + OSK Mirror Pref
    auto *step1 = new QFrame(page);
    step1->setObjectName(QStringLiteral("CardFrame"));
    auto *s1Lay = new QVBoxLayout(step1);
    s1Lay->setContentsMargins(20, 16, 20, 16);
    s1Lay->setSpacing(10);

    auto *s1Top = new QHBoxLayout();
    auto *backBtn = new QPushButton(QStringLiteral("← Back"), step1);
    backBtn->setMinimumHeight(44);
    connect(backBtn, &QPushButton::clicked, this, [this]() {
        m_loginStepStack->setCurrentIndex(0);
        syncOskUiState();
    });
    m_step1ApiLabel = new QLabel(step1);
    m_step1ApiLabel->setObjectName(QStringLiteral("AccentText"));
    s1Top->addWidget(backBtn);
    s1Top->addWidget(m_step1ApiLabel, 1);

    m_tokenEdit = new QLineEdit(step1);
    m_tokenEdit->setPlaceholderText(QStringLiteral("Spotify OAuth Bearer Token"));
    m_tokenEdit->setEchoMode(QLineEdit::Password);
    m_tokenEdit->setText(m_cfg.accessToken);
    m_tokenEdit->setMinimumHeight(46);
    connect(m_tokenEdit, &QLineEdit::returnPressed, this, &SpotDeckWindow::onVerifyTokenClicked);

    m_mirrorOskCheck = new QCheckBox(QStringLiteral("Mirror bottom on-screen keyboard to top screen"), step1);
    m_mirrorOskCheck->setChecked(m_cfg.mirrorOskToTop);
    connect(m_mirrorOskCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.mirrorOskToTop = on;
        SpotConfigStore::saveConfig(m_cfg);
        syncOskUiState();
    });

    auto *s1Btns = new QHBoxLayout();
    m_signInBtn = new QPushButton(QStringLiteral("Connect Spotify"), step1);
    m_signInBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_signInBtn->setMinimumHeight(50);
    connect(m_signInBtn, &QPushButton::clicked, this, &SpotDeckWindow::onVerifyTokenClicked);

    m_step1OskBtn = new QPushButton(QStringLiteral("⌨"), step1);
    m_step1OskBtn->setMinimumSize(54, 50);
    connect(m_step1OskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_tokenEdit;
        m_tokenEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    s1Btns->addWidget(m_signInBtn, 1);
    s1Btns->addWidget(m_step1OskBtn);

    s1Lay->addLayout(s1Top);
    s1Lay->addWidget(m_tokenEdit);
    s1Lay->addWidget(m_mirrorOskCheck);
    s1Lay->addStretch(1);
    s1Lay->addLayout(s1Btns);
    m_loginStepStack->addWidget(step1);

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
    connect(m_searchEdit, &QLineEdit::returnPressed, this, [this]() {
        m_client->searchTracks(m_searchEdit->text());
    });

    m_searchBtn = new QPushButton(QStringLiteral("Search"), page);
    m_searchBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_searchBtn->setMinimumHeight(46);
    connect(m_searchBtn, &QPushButton::clicked, this, [this]() {
        m_client->searchTracks(m_searchEdit->text());
    });

    m_playerOskBtn = new QPushButton(QStringLiteral("⌨"), page);
    m_playerOskBtn->setMinimumSize(48, 46);
    connect(m_playerOskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_searchEdit;
        m_searchEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    m_accountBtn = new QPushButton(QStringLiteral("Account"), page);
    m_accountBtn->setMinimumHeight(46);
    connect(m_accountBtn, &QPushButton::clicked, this, [this]() {
        m_rootStack->setCurrentIndex(0);
        m_loginStepStack->setCurrentIndex(0);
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
    m_titleLabel = new QLabel(QStringLiteral("Ready to Play"), playerCard);
    m_titleLabel->setObjectName(QStringLiteral("PageTitle"));
    m_titleLabel->setWordWrap(true);
    m_artistLabel = new QLabel(QStringLiteral("Pick a playlist, album, or track on the top display"), playerCard);
    m_artistLabel->setObjectName(QStringLiteral("AccentText"));
    m_statusLabel = new QLabel(QStringLiteral("Spotify Connect + libmpv2 ready"), playerCard);
    m_statusLabel->setObjectName(QStringLiteral("SecondaryText"));

    auto *devRow = new QHBoxLayout();
    auto *devLbl = new QLabel(QStringLiteral("Output:"), playerCard);
    devLbl->setObjectName(QStringLiteral("SecondaryText"));
    m_deviceCombo = new QComboBox(playerCard);
    m_deviceCombo->addItem(QStringLiteral("Local Preview / libmpv2"), QStringLiteral("__local__"));
    duoshared::enableTouchCombo(m_deviceCombo);
    connect(m_deviceCombo, &QComboBox::currentIndexChanged, this, [this]() {
        m_cfg.preferredDeviceId = m_deviceCombo->currentData().toString();
        SpotConfigStore::saveConfig(m_cfg);
    });
    devRow->addWidget(devLbl);
    devRow->addWidget(m_deviceCombo, 1);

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
    connect(m_seekSlider, &QSlider::sliderReleased, this, [this]() {
        m_userScrubbing = false;
        const int sec = m_seekSlider->value();
        m_audio->seekAbsolute(static_cast<double>(sec));
        m_client->sendConnectCommand(QStringLiteral("PUT"),
                                     QStringLiteral("/me/player/seek?position_ms=%1").arg(sec * 1000));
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
        m_client->sendConnectCommand(QStringLiteral("PUT"),
                                     QStringLiteral("/me/player/shuffle?state=%1").arg(on ? QStringLiteral("true") : QStringLiteral("false")));
    });

    m_prevBtn = new QPushButton(QStringLiteral("⏮  Prev"), page);
    m_prevBtn->setMinimumHeight(72);
    connect(m_prevBtn, &QPushButton::clicked, this, [this]() { stepQueue(-1); });

    m_playPauseBtn = new QPushButton(QStringLiteral("▶  Play"), page);
    m_playPauseBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_playPauseBtn->setMinimumHeight(72);
    connect(m_playPauseBtn, &QPushButton::clicked, this, [this]() {
        if (m_queueIdx < 0 && !m_queue.isEmpty()) {
            playQueue(m_queue, 0);
            return;
        }
        m_playing = !m_playing;
        m_playPauseBtn->setText(m_playing ? QStringLiteral("⏸  Pause") : QStringLiteral("▶  Play"));
        m_audio->setPaused(!m_playing);
        m_client->sendConnectCommand(QStringLiteral("PUT"),
                                     m_playing ? QStringLiteral("/me/player/play") : QStringLiteral("/me/player/pause"));
    });

    m_nextBtn = new QPushButton(QStringLiteral("Next  ⏭"), page);
    m_nextBtn->setMinimumHeight(72);
    connect(m_nextBtn, &QPushButton::clicked, this, [this]() { stepQueue(+1); });

    m_repeatBtn = new QPushButton(QStringLiteral("Repeat"), page);
    m_repeatBtn->setCheckable(true);
    m_repeatBtn->setChecked(m_cfg.repeatTrack);
    m_repeatBtn->setMinimumHeight(62);
    connect(m_repeatBtn, &QPushButton::clicked, this, [this](bool on) {
        m_cfg.repeatTrack = on;
        SpotConfigStore::saveConfig(m_cfg);
        m_client->sendConnectCommand(QStringLiteral("PUT"),
                                     QStringLiteral("/me/player/repeat?state=%1").arg(on ? QStringLiteral("track") : QStringLiteral("off")));
    });

    transRow->addWidget(m_shuffleBtn);
    transRow->addWidget(m_prevBtn, 1);
    transRow->addWidget(m_playPauseBtn, 2);
    transRow->addWidget(m_nextBtn, 1);
    transRow->addWidget(m_repeatBtn);
    lay->addLayout(transRow);

    // Volume + CinemaDim
    auto *volRow = new QHBoxLayout();
    volRow->setSpacing(10);
    auto *volDown = new QPushButton(QStringLiteral("Vol -"), page);
    volDown->setMinimumHeight(46);
    connect(volDown, &QPushButton::clicked, this, [this]() { m_volSlider->setValue(std::max(0, m_cfg.volume - 10)); });

    m_volSlider = new duoshared::TouchSlider(Qt::Horizontal, page);
    m_volSlider->setRange(0, 100);
    m_volSlider->setValue(m_cfg.volume);
    connect(m_volSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.volume = val;
        m_audio->setVolume(val);
        m_volLabel->setText(QStringLiteral("Vol %1%").arg(val));
        SpotConfigStore::saveConfig(m_cfg);
        m_client->sendConnectCommand(QStringLiteral("PUT"),
                                     QStringLiteral("/me/player/volume?volume_percent=%1").arg(val));
    });

    auto *volUp = new QPushButton(QStringLiteral("Vol +"), page);
    volUp->setMinimumHeight(46);
    connect(volUp, &QPushButton::clicked, this, [this]() { m_volSlider->setValue(std::min(100, m_cfg.volume + 10)); });

    m_volLabel = new QLabel(QStringLiteral("Vol %1%").arg(m_cfg.volume), page);
    m_volLabel->setObjectName(QStringLiteral("SecondaryText"));

    m_dimBtn = new QPushButton(QStringLiteral("Cinema Dim"), page);
    m_dimBtn->setMinimumHeight(46);
    connect(m_dimBtn, &QPushButton::clicked, this, [this]() {
        m_dimOverlay->updateStatus(m_audio->position(), m_audio->duration(), m_titleLabel->text());
        m_dimOverlay->setGeometry(rect());
        m_dimOverlay->show();
        m_dimOverlay->raise();
    });

    volRow->addWidget(volDown);
    volRow->addWidget(m_volSlider, 1);
    volRow->addWidget(volUp);
    volRow->addWidget(m_volLabel);
    volRow->addWidget(m_dimBtn);
    lay->addLayout(volRow);

    return page;
}

void SpotDeckWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoSpot));
    if (m_stage) m_stage->applyTheme(mode);
}

void SpotDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    if (m_stage) {
        m_stage->setHeaderUserText(duoshared::readDeviceTelemetry(
            {assignment.dualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
    }
}

void SpotDeckWindow::autoConnectSavedSession() {
    if (!m_cfg.hasSession())
        return;
    m_client->setConfig(m_cfg);
    m_rootStack->setCurrentIndex(1);
    loadLibraryData();
}

void SpotDeckWindow::onProbeClicked() {
    m_loginErrorLabel->hide();
    m_probeStatusLabel->setText(QStringLiteral("Probing HTTP & HTTPS..."));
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
    m_step1ApiLabel->setText(QStringLiteral("API: %1").arg(resolvedUrl));
    m_probeStatusLabel->setText(message);
    m_loginStepStack->setCurrentIndex(1);
    syncOskUiState();
}

void SpotDeckWindow::onVerifyTokenClicked() {
    m_loginErrorLabel->hide();
    m_cfg.mirrorOskToTop = m_mirrorOskCheck->isChecked();
    m_signInBtn->setEnabled(false);
    m_client->verifyToken(m_apiEdit->text(), m_tokenEdit->text());
}

void SpotDeckWindow::onAuthenticated(bool ok, const QString &displayName, const QString &error) {
    m_signInBtn->setEnabled(true);
    if (!ok) {
        m_loginErrorLabel->setText(error);
        m_loginErrorLabel->show();
        syncOskUiState();
        return;
    }
    m_cfg = m_client->config();
    if (m_stage)
        m_stage->setHeaderUserText(duoshared::readDeviceTelemetry({displayName}));
    duoshared::DuoOskWatcher::hideOsk();
    m_rootStack->setCurrentIndex(1);
    loadLibraryData();
    syncOskUiState();
}

void SpotDeckWindow::loadLibraryData() {
    m_client->fetchPlaylists();
    m_client->fetchSavedAlbums();
    m_client->fetchDevices();
}

void SpotDeckWindow::onPlaylistsLoaded(bool ok, const QVector<SpotPlaylist> &playlists, const QString &error) {
    if (!ok) {
        if (m_stage) m_stage->setStatusMessage(QStringLiteral("Playlist error: %1").arg(error));
        return;
    }
    if (m_stage) {
        m_stage->setPlaylists(playlists);
        if (!playlists.isEmpty())
            m_client->fetchPlaylistTracks(playlists.first().id);
    }
}

void SpotDeckWindow::onTracksLoaded(const QString &sourceTag, bool ok, const QVector<SpotTrack> &tracks, const QString &error) {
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
    const QString prev = m_cfg.preferredDeviceId;
    m_deviceCombo->clear();
    m_deviceCombo->addItem(QStringLiteral("Local Preview / libmpv2"), QStringLiteral("__local__"));
    for (const auto &d : m_devices) {
        m_deviceCombo->addItem(QStringLiteral("%1 (%2)").arg(d.name, d.type), d.id);
    }
    const int idx = m_deviceCombo->findData(prev);
    if (idx >= 0) m_deviceCombo->setCurrentIndex(idx);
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
    m_playing = true;
    m_playPauseBtn->setText(QStringLiteral("⏸  Pause"));
    updateNowPlayingCard();

    if (!track.uri.isEmpty()) {
        QJsonObject body;
        QJsonArray uris;
        uris.append(track.uri);
        body.insert(QStringLiteral("uris"), uris);
        QString path = QStringLiteral("/me/player/play");
        const QString devId = m_deviceCombo->currentData().toString();
        if (!devId.isEmpty() && devId != QLatin1String("__local__"))
            path += QStringLiteral("?device_id=") + QString::fromUtf8(QUrl::toPercentEncoding(devId));
        m_client->sendConnectCommand(QStringLiteral("PUT"), path, QJsonDocument(body).toJson(QJsonDocument::Compact));
    }

    if (!track.previewUrl.isEmpty()) {
        m_audio->loadTrack(track.previewUrl, 0.0, m_cfg.accessToken);
        m_statusLabel->setText(QStringLiteral("Playing stream + Spotify Connect synced"));
    } else {
        m_statusLabel->setText(QStringLiteral("Dispatched playback to Spotify Connect"));
    }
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

void SpotDeckWindow::stepQueue(int delta) {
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
    if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
    playTrack(m_queue.at(m_queueIdx));
}

void SpotDeckWindow::syncOskUiState() {
    if (!m_stage)
        return;
    const bool open = m_cfg.mirrorOskToTop && m_oskWatcher && m_oskWatcher->isKeyboardOpen();
    if (!open) {
        m_stage->setKeyboardMirrorState(false, {}, {}, {}, false, {});
        return;
    }
    QString field = QStringLiteral("Search Spotify");
    QString val = m_searchEdit ? m_searchEdit->text() : QString();
    bool isPass = false;
    if (m_activeInput == m_apiEdit) {
        field = QStringLiteral("Spotify API / Bridge URL");
        val = m_apiEdit->text();
    } else if (m_activeInput == m_tokenEdit) {
        field = QStringLiteral("Spotify OAuth Bearer Token");
        val = m_tokenEdit->text();
        isPass = true;
    }
    m_stage->setKeyboardMirrorState(
        true,
        QStringLiteral("DuoSpot Keyboard Mirror"),
        field,
        val,
        isPass,
        m_probeStatusLabel ? m_probeStatusLabel->text() : QString(),
        m_loginErrorLabel && m_loginErrorLabel->isVisible() ? m_loginErrorLabel->text() : QString(),
        {QStringLiteral("Spotify Connect + libmpv2 preview supported")});
}

void SpotDeckWindow::onGamepadButton(int button) {
    using B = duoshared::DuoGamepad::Button;
    const auto b = static_cast<B>(button);
    if (b == B::Start || b == B::South) {
        m_playPauseBtn->click();
    } else if (b == B::L1) {
        stepQueue(-1);
    } else if (b == B::R1) {
        stepQueue(+1);
    } else if (b == B::DpadUp && m_stage) {
        m_stage->moveCursor(-1);
    } else if (b == B::DpadDown && m_stage) {
        m_stage->moveCursor(+1);
    } else if (b == B::East && m_stage) {
        m_stage->activateCursor();
    }
}

} // namespace duospot
