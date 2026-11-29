#pragma once

#include "duo_screen_router.h"
#include "duo_theme.h"
#include "tube_models.h"

#include <QVector>
#include <QWidget>

class QCheckBox;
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

namespace duotube {

class TubeClient;

class TubeStageWindow : public QWidget {
    Q_OBJECT
    friend class DuoTubeSelfTest;
public:
    enum StageTab {
        TabHome = 0,
        TabPlaylists = 1,
        TabSearch = 2,
        TabQueue = 3,
    };

    explicit TubeStageWindow(TubeClient *client, QWidget *parent = nullptr);

    void applyTheme(duoshared::ThemeMode mode);
    void switchTab(int tabIdx);
    void moveCursor(int delta);
    void activateCursor();

    void setTracksForSource(const QString &sourceTag, const QVector<TubeTrack> &tracks);
    void setPlaylists(const QVector<TubePlaylist> &playlists);
    void setQueue(const QVector<TubeTrack> &queue, int currentIdx);
    void setStatusMessage(const QString &msg);
    void setHeaderUserText(const QString &text);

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
    void trackPlayRequested(const duotube::TubeTrack &track, const QVector<duotube::TubeTrack> &contextList, int index);
    void addToQueueRequested(const duotube::TubeTrack &track);
    void queueIndexRequested(int index);
    void playlistRequested(const QString &playlistId);
    void refreshHomeRequested();
    void refreshPlaylistsRequested();
    void focusSearchRequested();
    void setupRequested();
    void themeToggleRequested();
    void quitRequested();

private:
    TubeClient *m_client = nullptr;
    QStackedWidget *m_rootStack = nullptr;
    duoshared::DuoHeaderBar *m_header = nullptr;
    QStackedWidget *m_tabStack = nullptr;
    duoshared::DuoKeyboardMirrorWidget *m_kbdMirror = nullptr;
    int m_preMirrorIdx = 0;

    // Lists
    QListWidget *m_homeList = nullptr;
    QListWidget *m_playlistsList = nullptr;
    QListWidget *m_playlistTracksList = nullptr;
    QListWidget *m_searchList = nullptr;
    QListWidget *m_queueList = nullptr;
    QLabel *m_bannerLabel = nullptr;

    QVector<TubeTrack> m_homeTracks;
    QVector<TubePlaylist> m_playlists;
    QVector<TubeTrack> m_playlistTracks;
    QVector<TubeTrack> m_searchTracks;
    QVector<TubeTrack> m_queue;
    int m_currentQueueIdx = -1;

    void buildUi();
    void populateTrackList(QListWidget *lw, const QVector<TubeTrack> &tracks);
};

class TubeDeckWindow : public QWidget {
    Q_OBJECT
    friend class DuoTubeSelfTest;
public:
    explicit TubeDeckWindow(TubeClient *client, TubeStageWindow *stage, QWidget *parent = nullptr);

    void playQueue(const QVector<TubeTrack> &queue, int startIndex);
    void playTrack(const TubeTrack &track);

public Q_SLOTS:
    void onScreensChanged(const duoshared::ScreenAssignment &assignment);
    void autoConnectSavedSession();

Q_SIGNALS:
    void quitRequested();

private Q_SLOTS:
    void onProbeClicked();
    void onServerProbed(bool ok, const QString &resolvedUrl, const QString &message);
    void onEnterYtDlpClicked();
    void onCompleteStep1Clicked();
    void onTracksLoaded(const QString &sourceTag, bool ok, const QVector<duotube::TubeTrack> &tracks, const QString &error);
    void onPlaylistsLoaded(bool ok, const QVector<duotube::TubePlaylist> &playlists, const QString &error);
    void onStreamResolved(const duotube::TubeTrack &track, bool ok, const QString &streamUrl, const QString &error);
    void onArtworkReady(const QString &cacheKey, const QPixmap &pixmap);

private:
    TubeClient *m_client = nullptr;
    TubeStageWindow *m_stage = nullptr;
    TubeConfig m_cfg;

    QStackedWidget *m_rootStack = nullptr;
    QStackedWidget *m_setupStepStack = nullptr;
    duoshared::DuoMpvAudio *m_audio = nullptr;
    duoshared::CinemaDimOverlay *m_dimOverlay = nullptr;
    duoshared::DuoGamepad *m_gamepad = nullptr;
    duoshared::DuoOskWatcher *m_oskWatcher = nullptr;
    QLineEdit *m_activeInput = nullptr;

    // Setup step 0 (Server ONLY) & step 1 (Prefs)
    QLineEdit *m_serverEdit = nullptr;
    QPushButton *m_probeBtn = nullptr;
    QPushButton *m_ytdlpDirectBtn = nullptr;
    QPushButton *m_step0OskBtn = nullptr;
    QLabel *m_setupStatusLabel = nullptr;

    QLabel *m_step1BackendLabel = nullptr;
    QLineEdit *m_profileEdit = nullptr;
    QLineEdit *m_regionEdit = nullptr;
    QCheckBox *m_mirrorOskCheck = nullptr;
    QPushButton *m_finishSetupBtn = nullptr;

    // Player Page
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_searchBtn = nullptr;
    QPushButton *m_playerOskBtn = nullptr;
    QPushButton *m_setupOpenBtn = nullptr;
    QPushButton *m_themeBtn = nullptr;

    QLabel *m_artLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_artistLabel = nullptr;
    QLabel *m_statusLabel = nullptr;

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

    QVector<TubeTrack> m_queue;
    int m_queueIdx = -1;
    QString m_expectedArtKey;

    void buildUi();
    QWidget *createSetupPage();
    QWidget *createPlayerPage();
    void applyTheme(duoshared::ThemeMode mode);
    void loadInitialLibrary();
    void updateNowPlayingCard();
    void stepQueue(int delta);
    void syncOskUiState();
    void onGamepadButton(int button);
};

} // namespace duotube
