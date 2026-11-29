#include "duotube_app.h"
#include "duo_gamepad.h"
#include "duo_icon.h"
#include "duo_mpv_audio.h"
#include "duo_osk.h"
#include "duo_ui.h"
#include "tube_client.h"
#include "tube_config.h"

#include <QApplication>
#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRandomGenerator>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace duotube {

namespace {

constexpr int kStageArtSize = 52;
constexpr int kDeckArtSize = 128;

QString formatTrackLine(const TubeTrack &t) {
    QStringList meta;
    if (!t.artist.isEmpty())
        meta.append(t.artist);
    if (t.durationSeconds > 0.5)
        meta.append(duoshared::formatDuration(t.durationSeconds));
    return meta.isEmpty() ? t.displayTitle() : (t.displayTitle() + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

} // namespace

// ---------------------------------------------------------------------------
// TubeStageWindow (Top Screen DSI-1 1200x675 — Library & Selection Media)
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

    // Page 0: Main Library Browser on DSI-1
    auto *mainPage = new QWidget(this);
    mainPage->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(mainPage);
    lay->setContentsMargins(20, 14, 20, 14);
    lay->setSpacing(10);

    m_header = new duoshared::DuoHeaderBar(mainPage);
    m_header->addTab(TabHome, QStringLiteral("Home"));
    m_header->addTab(TabPlaylists, QStringLiteral("Playlists"));
    m_header->addTab(TabSearch, QStringLiteral("Search Results"));
    m_header->addTab(TabQueue, QStringLiteral("Queue"));
    m_header->setActiveTab(TabHome);
    connect(m_header, &duoshared::DuoHeaderBar::tabSelected, this, &TubeStageWindow::switchTab);
    connect(m_header, &duoshared::DuoHeaderBar::themeToggleClicked, this, &TubeStageWindow::themeToggleRequested);
    connect(m_header, &duoshared::DuoHeaderBar::quitClicked, this, &TubeStageWindow::quitRequested);
    lay->addWidget(m_header);

    m_bannerLabel = new QLabel(QStringLiteral("Select music below or search from the bottom player."), mainPage);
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

    // Tab 0: Home / Trending
    m_homeList = makeList(mainPage);
    connect(m_homeList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
        const int r = m_homeList->row(item);
        if (r >= 0 && r < m_homeTracks.size())
            Q_EMIT trackPlayRequested(m_homeTracks.at(r), m_homeTracks, r);
    });
    connect(m_homeList, &QListWidget::itemClicked, this, [this](QListWidgetItem *item) {
        Q_EMIT m_homeList->itemActivated(item);
    });
    m_tabStack->addWidget(m_homeList);

    // Tab 1: Playlists (split left playlists, right playlist tracks)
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
    m_kbdMirror = new duoshared::DuoKeyboardMirrorWidget(duoshared::AppId::DuoTube, this);
    m_rootStack->addWidget(m_kbdMirror);

    m_rootStack->setCurrentIndex(0);
}

void TubeStageWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoTube));
    if (m_header) m_header->setThemeMode(mode);
    if (m_kbdMirror) m_kbdMirror->applyTheme(mode);
}

void TubeStageWindow::switchTab(int tabIdx) {
    m_tabStack->setCurrentIndex(tabIdx);
    m_header->setActiveTab(tabIdx);
}

void TubeStageWindow::moveCursor(int delta) {
    QListWidget *lw = nullptr;
    switch (m_tabStack->currentIndex()) {
    case TabHome: lw = m_homeList; break;
    case TabPlaylists: lw = m_playlistTracksList->count() > 0 ? m_playlistTracksList : m_playlistsList; break;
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
    case TabPlaylists: lw = m_playlistTracksList->count() > 0 ? m_playlistTracksList : m_playlistsList; break;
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
        switchTab(TabSearch);
        m_bannerLabel->setText(QStringLiteral("Search results: %1 tracks").arg(tracks.size()));
    } else if (sourceTag == QLatin1String("playlist")) {
        m_playlistTracks = tracks;
        populateTrackList(m_playlistTracksList, m_playlistTracks);
        m_bannerLabel->setText(QStringLiteral("Playlist loaded: %1 tracks").arg(tracks.size()));
    } else {
        m_homeTracks = tracks;
        populateTrackList(m_homeList, m_homeTracks);
        m_bannerLabel->setText(QStringLiteral("YouTube Music Home: %1 tracks").arg(tracks.size()));
    }
}

void TubeStageWindow::setPlaylists(const QVector<TubePlaylist> &playlists) {
    m_playlists = playlists;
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

void TubeStageWindow::setQueue(const QVector<TubeTrack> &queue, int currentIdx) {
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

void TubeStageWindow::setStatusMessage(const QString &msg) {
    m_bannerLabel->setText(msg);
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
    updateList(m_playlistTracksList, m_playlistTracks);
    updateList(m_searchList, m_searchTracks);
    updateList(m_queueList, m_queue);
    for (int i = 0; i < m_playlists.size() && i < m_playlistsList->count(); ++i) {
        if (m_playlists.at(i).id == cacheKey)
            m_playlistsList->item(i)->setIcon(icon);
    }
}

void TubeStageWindow::setKeyboardMirrorState(bool open,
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
// TubeDeckWindow (Bottom Screen DP-1 800x600 — Active Music Player)
// ---------------------------------------------------------------------------

TubeDeckWindow::TubeDeckWindow(TubeClient *client, TubeStageWindow *stage, QWidget *parent)
    : QWidget(parent), m_client(client), m_stage(stage) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoTube Player"));

    m_cfg = m_client ? m_client->config() : TubeConfigStore::loadConfig();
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
    for (QLineEdit *le : {m_serverEdit, m_profileEdit, m_regionEdit, m_searchEdit}) {
        if (le)
            connect(le, &QLineEdit::textChanged, this, [this]() { syncOskUiState(); });
    }
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable()) {
        if (m_step0OskBtn) m_step0OskBtn->hide();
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
            m_playPauseBtn->setText(paused ? QStringLiteral("▶  Play") : QStringLiteral("⏸  Pause"));
        });
        connect(m_audio, &duoshared::DuoMpvAudio::trackEnded, this, [this]() {
            if (m_cfg.repeatOne && m_queueIdx >= 0 && m_queueIdx < m_queue.size())
                playTrack(m_queue.at(m_queueIdx));
            else
                stepQueue(+1);
        });
        connect(m_audio, &duoshared::DuoMpvAudio::playbackError, this, [this](const QString &msg) {
            m_statusLabel->setText(QStringLiteral("Audio error: %1").arg(msg));
        });
    }

    if (m_client) {
        connect(m_client, &TubeClient::serverProbed, this, &TubeDeckWindow::onServerProbed);
        connect(m_client, &TubeClient::tracksLoaded, this, &TubeDeckWindow::onTracksLoaded);
        connect(m_client, &TubeClient::playlistsLoaded, this, &TubeDeckWindow::onPlaylistsLoaded);
        connect(m_client, &TubeClient::streamResolved, this, &TubeDeckWindow::onStreamResolved);
        connect(m_client, &TubeClient::artworkReady, this, &TubeDeckWindow::onArtworkReady);
    }

    if (m_stage) {
        connect(m_stage, &TubeStageWindow::trackPlayRequested, this,
                [this](const TubeTrack &, const QVector<TubeTrack> &ctx, int idx) { playQueue(ctx, idx); });
        connect(m_stage, &TubeStageWindow::queueIndexRequested, this,
                [this](int idx) { playQueue(m_queue, idx); });
        connect(m_stage, &TubeStageWindow::playlistRequested, m_client, &TubeClient::fetchPlaylistTracks);
        connect(m_stage, &TubeStageWindow::themeToggleRequested, m_themeBtn, &QPushButton::click);
        connect(m_stage, &TubeStageWindow::quitRequested, this, &TubeDeckWindow::quitRequested);
    }
}

void TubeDeckWindow::buildUi() {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_rootStack = new QStackedWidget(this);
    m_rootStack->addWidget(createSetupPage());
    m_rootStack->addWidget(createPlayerPage());
    outer->addWidget(m_rootStack);

    m_dimOverlay = new duoshared::CinemaDimOverlay(this);
    m_dimOverlay->setAccentColor(duoshared::appBrand(duoshared::AppId::DuoTube).accentHex);
    m_dimOverlay->hide();
    connect(m_dimOverlay, &duoshared::CinemaDimOverlay::wakeRequested, m_dimOverlay, &QWidget::hide);
}

QWidget *TubeDeckWindow::createSetupPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(24, 18, 24, 18);
    lay->setSpacing(12);

    auto *hdrRow = new QHBoxLayout();
    auto *iconLbl = new QLabel(page);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(44, duoshared::AppId::DuoTube));
    auto *titleLbl = new QLabel(QStringLiteral("DuoTube  ·  YouTube Music"), page);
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

    // Step 0: Server/Backend ONLY (Piped/Invidious URL auto-probe OR local yt-dlp)
    auto *step0 = new QFrame(page);
    step0->setObjectName(QStringLiteral("CardFrame"));
    auto *s0Lay = new QVBoxLayout(step0);
    s0Lay->setContentsMargins(20, 18, 20, 18);
    s0Lay->setSpacing(12);

    auto *s0Title = new QLabel(QStringLiteral("Step 1 of 2  ·  YouTube Music Source"), step0);
    s0Title->setObjectName(QStringLiteral("SectionLabel"));
    auto *s0Hint = new QLabel(QStringLiteral("Enter a Piped / Invidious instance (HTTP & HTTPS probed automatically), or use local yt-dlp directly."), step0);
    s0Hint->setObjectName(QStringLiteral("SecondaryText"));
    s0Hint->setWordWrap(true);

    m_serverEdit = new QLineEdit(step0);
    m_serverEdit->setPlaceholderText(QStringLiteral("pipedapi.example.com or 192.168.1.50:8080"));
    m_serverEdit->setText(m_cfg.serverUrl);
    m_serverEdit->setMinimumHeight(48);
    connect(m_serverEdit, &QLineEdit::returnPressed, this, &TubeDeckWindow::onProbeClicked);

    m_setupStatusLabel = new QLabel(step0);
    m_setupStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_setupStatusLabel->setWordWrap(true);

    auto *s0Btns = new QHBoxLayout();
    m_probeBtn = new QPushButton(QStringLiteral("Check Server →"), step0);
    m_probeBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_probeBtn->setMinimumHeight(50);
    connect(m_probeBtn, &QPushButton::clicked, this, &TubeDeckWindow::onProbeClicked);

    m_ytdlpDirectBtn = new QPushButton(TubeClient::isYtDlpAvailable()
                                           ? QStringLiteral("Use Local yt-dlp")
                                           : QStringLiteral("yt-dlp Mode"),
                                       step0);
    m_ytdlpDirectBtn->setMinimumHeight(50);
    connect(m_ytdlpDirectBtn, &QPushButton::clicked, this, &TubeDeckWindow::onEnterYtDlpClicked);

    m_step0OskBtn = new QPushButton(QStringLiteral("⌨"), step0);
    m_step0OskBtn->setMinimumSize(54, 50);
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
    s0Lay->addWidget(m_setupStatusLabel);
    s0Lay->addStretch(1);
    s0Lay->addLayout(s0Btns);
    m_setupStepStack->addWidget(step0);

    // Step 1: Preferences & Enter Player
    auto *step1 = new QFrame(page);
    step1->setObjectName(QStringLiteral("CardFrame"));
    auto *s1Lay = new QVBoxLayout(step1);
    s1Lay->setContentsMargins(20, 16, 20, 16);
    s1Lay->setSpacing(10);

    auto *s1Top = new QHBoxLayout();
    auto *backBtn = new QPushButton(QStringLiteral("← Back"), step1);
    backBtn->setMinimumHeight(44);
    connect(backBtn, &QPushButton::clicked, this, [this]() {
        m_setupStepStack->setCurrentIndex(0);
        syncOskUiState();
    });
    m_step1BackendLabel = new QLabel(step1);
    m_step1BackendLabel->setObjectName(QStringLiteral("AccentText"));
    s1Top->addWidget(backBtn);
    s1Top->addWidget(m_step1BackendLabel, 1);

    m_profileEdit = new QLineEdit(step1);
    m_profileEdit->setPlaceholderText(QStringLiteral("Profile label (optional)"));
    m_profileEdit->setText(m_cfg.profileLabel);
    m_profileEdit->setMinimumHeight(46);

    m_regionEdit = new QLineEdit(step1);
    m_regionEdit->setPlaceholderText(QStringLiteral("Region code (e.g. US)"));
    m_regionEdit->setText(m_cfg.region);
    m_regionEdit->setMinimumHeight(46);

    m_mirrorOskCheck = new QCheckBox(QStringLiteral("Mirror bottom on-screen keyboard to top screen"), step1);
    m_mirrorOskCheck->setChecked(m_cfg.mirrorOskToTop);
    connect(m_mirrorOskCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.mirrorOskToTop = on;
        TubeConfigStore::saveConfig(m_cfg);
        syncOskUiState();
    });

    m_finishSetupBtn = new QPushButton(QStringLiteral("Open YouTube Music"), step1);
    m_finishSetupBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_finishSetupBtn->setMinimumHeight(52);
    connect(m_finishSetupBtn, &QPushButton::clicked, this, &TubeDeckWindow::onCompleteStep1Clicked);

    s1Lay->addLayout(s1Top);
    s1Lay->addWidget(m_profileEdit);
    s1Lay->addWidget(m_regionEdit);
    s1Lay->addWidget(m_mirrorOskCheck);
    s1Lay->addStretch(1);
    s1Lay->addWidget(m_finishSetupBtn);
    m_setupStepStack->addWidget(step1);

    return page;
}

QWidget *TubeDeckWindow::createPlayerPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(14, 10, 14, 12);
    lay->setSpacing(10);

    // Search + Source Bar (bottom screen input triggers OSK mirror onto top)
    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(8);

    m_searchEdit = new QLineEdit(page);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search songs, artists, albums..."));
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

    m_setupOpenBtn = new QPushButton(QStringLiteral("Source"), page);
    m_setupOpenBtn->setMinimumHeight(46);
    connect(m_setupOpenBtn, &QPushButton::clicked, this, [this]() {
        m_rootStack->setCurrentIndex(0);
        m_setupStepStack->setCurrentIndex(0);
    });

    m_themeBtn = new QPushButton(QStringLiteral("Theme"), page);
    m_themeBtn->setMinimumHeight(46);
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

    // Active Player Card
    auto *playerCard = new QFrame(page);
    playerCard->setObjectName(QStringLiteral("CardFrame"));
    auto *pcLay = new QHBoxLayout(playerCard);
    pcLay->setContentsMargins(16, 14, 16, 14);
    pcLay->setSpacing(16);

    m_artLabel = new QLabel(playerCard);
    m_artLabel->setFixedSize(kDeckArtSize, kDeckArtSize);
    m_artLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(kDeckArtSize, duoshared::AppId::DuoTube));
    pcLay->addWidget(m_artLabel);

    auto *metaCol = new QVBoxLayout();
    metaCol->setSpacing(6);
    m_titleLabel = new QLabel(QStringLiteral("Ready to Play"), playerCard);
    m_titleLabel->setObjectName(QStringLiteral("PageTitle"));
    m_titleLabel->setWordWrap(true);
    m_artistLabel = new QLabel(QStringLiteral("Pick a track or playlist on the top display"), playerCard);
    m_artistLabel->setObjectName(QStringLiteral("AccentText"));
    m_statusLabel = new QLabel(QStringLiteral("libmpv2 audio idle"), playerCard);
    m_statusLabel->setObjectName(QStringLiteral("SecondaryText"));
    metaCol->addStretch(1);
    metaCol->addWidget(m_titleLabel);
    metaCol->addWidget(m_artistLabel);
    metaCol->addWidget(m_statusLabel);
    metaCol->addStretch(1);
    pcLay->addLayout(metaCol, 1);
    lay->addWidget(playerCard, 1);

    // Timeline Seek Bar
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
        m_audio->seekAbsolute(static_cast<double>(m_seekSlider->value()));
    });
    seekRow->addWidget(m_posLabel);
    seekRow->addWidget(m_seekSlider, 1);
    seekRow->addWidget(m_durLabel);
    lay->addLayout(seekRow);

    // Big Transport Controls
    auto *transRow = new QHBoxLayout();
    transRow->setSpacing(10);

    m_shuffleBtn = new QPushButton(QStringLiteral("Shuffle"), page);
    m_shuffleBtn->setCheckable(true);
    m_shuffleBtn->setChecked(m_cfg.shuffle);
    m_shuffleBtn->setMinimumHeight(64);
    connect(m_shuffleBtn, &QPushButton::clicked, this, [this](bool on) {
        m_cfg.shuffle = on;
        TubeConfigStore::saveConfig(m_cfg);
    });

    m_prevBtn = new QPushButton(QStringLiteral("⏮  Prev"), page);
    m_prevBtn->setMinimumHeight(74);
    connect(m_prevBtn, &QPushButton::clicked, this, [this]() { stepQueue(-1); });

    m_playPauseBtn = new QPushButton(QStringLiteral("▶  Play"), page);
    m_playPauseBtn->setObjectName(QStringLiteral("PrimaryBtn"));
    m_playPauseBtn->setMinimumHeight(74);
    connect(m_playPauseBtn, &QPushButton::clicked, this, [this]() {
        if (m_queueIdx < 0 && !m_queue.isEmpty())
            playQueue(m_queue, 0);
        else
            m_audio->togglePause();
    });

    m_nextBtn = new QPushButton(QStringLiteral("Next  ⏭"), page);
    m_nextBtn->setMinimumHeight(74);
    connect(m_nextBtn, &QPushButton::clicked, this, [this]() { stepQueue(+1); });

    m_repeatBtn = new QPushButton(QStringLiteral("Repeat"), page);
    m_repeatBtn->setCheckable(true);
    m_repeatBtn->setChecked(m_cfg.repeatOne);
    m_repeatBtn->setMinimumHeight(64);
    connect(m_repeatBtn, &QPushButton::clicked, this, [this](bool on) {
        m_cfg.repeatOne = on;
        TubeConfigStore::saveConfig(m_cfg);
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
    volDown->setMinimumHeight(48);
    connect(volDown, &QPushButton::clicked, this, [this]() { m_volSlider->setValue(std::max(0, m_cfg.volume - 10)); });

    m_volSlider = new duoshared::TouchSlider(Qt::Horizontal, page);
    m_volSlider->setRange(0, 100);
    m_volSlider->setValue(m_cfg.volume);
    connect(m_volSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.volume = val;
        m_audio->setVolume(val);
        m_volLabel->setText(QStringLiteral("Vol %1%").arg(val));
        TubeConfigStore::saveConfig(m_cfg);
    });

    auto *volUp = new QPushButton(QStringLiteral("Vol +"), page);
    volUp->setMinimumHeight(48);
    connect(volUp, &QPushButton::clicked, this, [this]() { m_volSlider->setValue(std::min(100, m_cfg.volume + 10)); });

    m_volLabel = new QLabel(QStringLiteral("Vol %1%").arg(m_cfg.volume), page);
    m_volLabel->setObjectName(QStringLiteral("SecondaryText"));

    m_dimBtn = new QPushButton(QStringLiteral("Cinema Dim"), page);
    m_dimBtn->setMinimumHeight(48);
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

void TubeDeckWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoTube));
    if (m_stage) m_stage->applyTheme(mode);
}

void TubeDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    if (m_stage) {
        m_stage->setHeaderUserText(duoshared::readDeviceTelemetry(
            {assignment.dualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
    }
}

void TubeDeckWindow::autoConnectSavedSession() {
    if (!m_cfg.hasSession())
        return;
    m_client->setConfig(m_cfg);
    m_rootStack->setCurrentIndex(1);
    loadInitialLibrary();
}

void TubeDeckWindow::onProbeClicked() {
    m_setupStatusLabel->setText(QStringLiteral("Probing HTTP & HTTPS..."));
    m_probeBtn->setEnabled(false);
    m_client->probeServer(m_serverEdit->text());
}

void TubeDeckWindow::onServerProbed(bool ok, const QString &resolvedUrl, const QString &message) {
    m_probeBtn->setEnabled(true);
    m_setupStatusLabel->setText(message);
    if (!ok) {
        syncOskUiState();
        return;
    }
    m_cfg.backendMode = QStringLiteral("piped");
    m_cfg.serverUrl = resolvedUrl;
    m_serverEdit->setText(resolvedUrl);
    m_step1BackendLabel->setText(QStringLiteral("Piped / Invidious: %1").arg(resolvedUrl));
    m_setupStepStack->setCurrentIndex(1);
    syncOskUiState();
}

void TubeDeckWindow::onEnterYtDlpClicked() {
    m_cfg.backendMode = QStringLiteral("ytdlp");
    m_cfg.serverUrl.clear();
    m_step1BackendLabel->setText(QStringLiteral("Local yt-dlp Extractor (no server required)"));
    m_setupStepStack->setCurrentIndex(1);
    syncOskUiState();
}

void TubeDeckWindow::onCompleteStep1Clicked() {
    m_cfg.profileLabel = m_profileEdit->text().trimmed().isEmpty() ? QStringLiteral("YouTube Music") : m_profileEdit->text().trimmed();
    m_cfg.region = m_regionEdit->text().trimmed().isEmpty() ? QStringLiteral("US") : m_regionEdit->text().trimmed().toUpper();
    m_cfg.mirrorOskToTop = m_mirrorOskCheck->isChecked();
    TubeConfigStore::saveConfig(m_cfg);
    m_client->setConfig(m_cfg);

    duoshared::DuoOskWatcher::hideOsk();
    m_rootStack->setCurrentIndex(1);
    loadInitialLibrary();
    syncOskUiState();
}

void TubeDeckWindow::loadInitialLibrary() {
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
    if (!ok) {
        if (m_stage) m_stage->setStatusMessage(QStringLiteral("Playlist error: %1").arg(error));
        return;
    }
    if (m_stage)
        m_stage->setPlaylists(playlists);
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

void TubeDeckWindow::playTrack(const TubeTrack &track) {
    m_expectedArtKey = track.id;
    updateNowPlayingCard();
    m_statusLabel->setText(QStringLiteral("Resolving audio stream..."));
    if (!track.artworkUrl.isEmpty())
        m_client->requestArtwork(track.id, track.artworkUrl);
    m_client->resolveAudioStream(track);
}

void TubeDeckWindow::onStreamResolved(const TubeTrack &track, bool ok, const QString &streamUrl, const QString &error) {
    if (!ok) {
        m_statusLabel->setText(QStringLiteral("Stream error: %1").arg(error));
        return;
    }
    m_statusLabel->setText(QStringLiteral("Playing via libmpv2 (%1)")
                               .arg(parseBackendMode(m_cfg.backendMode) == TubeBackendMode::YtDlp
                                        ? QStringLiteral("yt-dlp")
                                        : QStringLiteral("Piped")));
    m_audio->loadTrack(streamUrl, 0.0);
    if (m_queueIdx >= 0 && m_queueIdx < m_queue.size() && m_queue.at(m_queueIdx).id == track.id) {
        m_queue[m_queueIdx].streamUrl = streamUrl;
    }
}

void TubeDeckWindow::onArtworkReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (cacheKey == m_expectedArtKey && !pixmap.isNull())
        m_artLabel->setPixmap(duoshared::roundedCoverPixmap(pixmap, kDeckArtSize, 12));
}

void TubeDeckWindow::updateNowPlayingCard() {
    if (m_queueIdx < 0 || m_queueIdx >= m_queue.size())
        return;
    const TubeTrack &t = m_queue.at(m_queueIdx);
    m_expectedArtKey = t.id;
    m_titleLabel->setText(t.displayTitle());
    m_artistLabel->setText(t.artist.isEmpty() ? QStringLiteral("YouTube Music") : t.artist);
    m_artLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(kDeckArtSize, duoshared::AppId::DuoTube));
    if (!t.artworkUrl.isEmpty())
        m_client->requestArtwork(t.id, t.artworkUrl);
}

void TubeDeckWindow::stepQueue(int delta) {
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
    if (!m_stage)
        return;
    const bool open = m_cfg.mirrorOskToTop && m_oskWatcher && m_oskWatcher->isKeyboardOpen();
    if (!open) {
        m_stage->setKeyboardMirrorState(false, {}, {}, {}, false, {});
        return;
    }
    QString field = QStringLiteral("Search Music");
    QString val = m_searchEdit ? m_searchEdit->text() : QString();
    if (m_activeInput == m_serverEdit) {
        field = QStringLiteral("Piped / Invidious Instance URL");
        val = m_serverEdit->text();
    } else if (m_activeInput == m_profileEdit) {
        field = QStringLiteral("Profile Label");
        val = m_profileEdit->text();
    } else if (m_activeInput == m_regionEdit) {
        field = QStringLiteral("Region Code");
        val = m_regionEdit->text();
    }
    m_stage->setKeyboardMirrorState(
        true,
        QStringLiteral("DuoTube Keyboard Mirror"),
        field,
        val,
        false,
        m_setupStatusLabel ? m_setupStatusLabel->text() : QString(),
        {},
        {QStringLiteral("Top library automatically returns when the keyboard closes")});
}

void TubeDeckWindow::onGamepadButton(int button) {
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

} // namespace duotube
