#pragma once

#include "duo_screen_router.h"
#include "duo_theme.h"
#include "spot_models.h"

#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QStackedWidget;

namespace duoshared {
class DuoGamepad;
class DuoHeaderBar;
class DuoKeyboardMirrorWidget;
class DuoMpvAudio;
class DuoOskWatcher;
} // namespace duoshared

namespace duospot {

class SpotClient;

class SpotStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoSpotSelfTest;
public:
    enum StageTab {
        TabPlaylists = 0,
        TabAlbums = 1,
        TabSearch = 2,
        TabQueue = 3,
    };

    explicit SpotStageWindow(SpotClient *client, QWidget *parent = nullptr);

    void applyTheme(duoshared::ThemeMode mode);
    void switchTab(int tabIdx);
    void setHeaderUserText(const QString &text);
    void moveCursor(int delta);
    void activateCursor();

    void setPlaylists(const QVector<SpotPlaylist> &playlists);
    void setTracksForSource(const QString &sourceTag, const QVector<SpotTrack> &tracks);
    void setQueue(const QVector<SpotTrack> &queue, int currentIdx);
    void setStatusMessage(const QString &msg);

    void setKeyboardMirrorState(bool open,
                                const QString &contextTitle,
                                const QString &fieldLabel,
                                const QString &valueText,
                                bool isPassword,
                                const QString &statusText,
                                const QString &errorText = {},
                                const QStringList &contextLines = {});

public Q_SLOTS:
    void onArtworkReady(const QString &cacheKey, const QPixmap &pixmap);

Q_SIGNALS:
    void playlistRequested(const QString &playlistId);
    void trackPlayRequested(const duospot::SpotTrack &track, const QVector<duospot::SpotTrack> &contextList, int index);
    void queueIndexRequested(int index);
    void themeToggleRequested();
    void quitRequested();

private:
    SpotClient *m_client = nullptr;
    QStackedWidget *m_rootStack = nullptr;
    duoshared::DuoHeaderBar *m_header = nullptr;
    QStackedWidget *m_tabStack = nullptr;
    duoshared::DuoKeyboardMirrorWidget *m_kbdMirror = nullptr;
    int m_preMirrorIdx = 0;

    QListWidget *m_playlistsList = nullptr;
    QListWidget *m_playlistTracksList = nullptr;
    QListWidget *m_albumsList = nullptr;
    QListWidget *m_searchList = nullptr;
    QListWidget *m_queueList = nullptr;
    QLabel *m_bannerLabel = nullptr;

    QVector<SpotPlaylist> m_playlists;
    QVector<SpotTrack> m_playlistTracks;
    QVector<SpotTrack> m_albumTracks;
    QVector<SpotTrack> m_searchTracks;
    QVector<SpotTrack> m_queue;
    int m_currentQueueIdx = -1;

    void buildUi();
    void populateTrackList(QListWidget *lw, const QVector<SpotTrack> &tracks);
};

class SpotDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoSpotSelfTest;
public:
    explicit SpotDeckWindow(SpotClient *client, SpotStageWindow *stage, QWidget *parent = nullptr);

    void playQueue(const QVector<SpotTrack> &queue, int startIndex);
    void playTrack(const SpotTrack &track);

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assignment);
    void autoConnectSavedSession();

Q_SIGNALS:
    void quitRequested();

private Q_SLOTS:
    void onProbeClicked();
    void onEndpointProbed(bool ok, const QString &resolvedUrl, const QString &message);
    void onVerifyTokenClicked();
    void onAuthenticated(bool ok, const QString &displayName, const QString &error);
    void onPlaylistsLoaded(bool ok, const QVector<duospot::SpotPlaylist> &playlists, const QString &error);
    void onTracksLoaded(const QString &sourceTag, bool ok, const QVector<duospot::SpotTrack> &tracks, const QString &error);
    void onDevicesLoaded(bool ok, const QVector<duospot::SpotDevice> &devices, const QString &error);
    void onConnectResult(const QString &action, bool ok, const QString &error);
    void onArtworkReady(const QString &cacheKey, const QPixmap &pixmap);

private:
    SpotClient *m_client = nullptr;
    SpotStageWindow *m_stage = nullptr;
    SpotConfig m_cfg;

    QStackedWidget *m_rootStack = nullptr;
    QStackedWidget *m_loginStepStack = nullptr;
    duoshared::DuoMpvAudio *m_audio = nullptr;
    duoshared::CinemaDimOverlay *m_dimOverlay = nullptr;
    duoshared::DuoGamepad *m_gamepad = nullptr;
    duoshared::DuoOskWatcher *m_oskWatcher = nullptr;
    QLineEdit *m_activeInput = nullptr;

    // Login Step 0 (API Endpoint) & Step 1 (Bearer Token)
    QLineEdit *m_apiEdit = nullptr;
    QPushButton *m_probeBtn = nullptr;
    QPushButton *m_step0OskBtn = nullptr;
    QLabel *m_probeStatusLabel = nullptr;

    QLabel *m_step1ApiLabel = nullptr;
    QLineEdit *m_tokenEdit = nullptr;
    QCheckBox *m_mirrorOskCheck = nullptr;
    QPushButton *m_signInBtn = nullptr;
    QPushButton *m_step1OskBtn = nullptr;
    QLabel *m_loginErrorLabel = nullptr;

    // Player Deck
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_searchBtn = nullptr;
    QPushButton *m_playerOskBtn = nullptr;
    QPushButton *m_accountBtn = nullptr;
    QPushButton *m_themeBtn = nullptr;

    QLabel *m_artLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_artistLabel = nullptr;
    QLabel *m_statusLabel = nullptr;

    QComboBox *m_deviceCombo = nullptr;
    duoshared::TouchSlider *m_seekSlider = nullptr;
    QLabel *m_posLabel = nullptr;
    QLabel *m_durLabel = nullptr;
    bool m_userScrubbing = false;

    QPushButton *m_shuffleBtn = nullptr;
    QPushButton *m_prevBtn = nullptr;
    QPushButton *m_playPauseBtn = nullptr;
    QPushButton *m_nextBtn = nullptr;
    QPushButton *m_repeatBtn = nullptr;

    duoshared::TouchSlider *m_volSlider = nullptr;
    QLabel *m_volLabel = nullptr;
    QPushButton *m_dimBtn = nullptr;

    QVector<SpotDevice> m_devices;
    QVector<SpotTrack> m_queue;
    int m_queueIdx = -1;
    QString m_expectedArtKey;
    bool m_playing = false;

    void buildUi();
    QWidget *createLoginPage();
    QWidget *createPlayerPage();
    void applyTheme(duoshared::ThemeMode mode);
    void loadLibraryData();
    void updateNowPlayingCard();
    void stepQueue(int delta);
    void syncOskUiState();
    void onGamepadButton(int button);
};

} // namespace duospot
