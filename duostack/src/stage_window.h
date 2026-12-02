#pragma once

#include "models.h"
#include "theme.h"

#include <QHash>
#include <QPixmap>
#include <QString>
#include <QWidget>

class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;
class QSlider;
class QStackedWidget;
class QTimer;
class QVBoxLayout;

namespace duofin {

class JellyfinClient;
class MpvWidget;

class ShowcaseWidget : public QWidget {
    Q_OBJECT
    friend class DuoFinSelfTest;
public:
    explicit ShowcaseWidget(QWidget *parent = nullptr);

    void setBackdrop(const QPixmap &backdrop);
    void clearBackdrop();
    void setSoftDark(bool softDark);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QPixmap m_backdrop;
    bool m_softDark = false;
};

class StageWindow : public QWidget {
    Q_OBJECT
    friend class DuoFinSelfTest;
public:
    explicit StageWindow(JellyfinClient *client, QWidget *parent = nullptr);
    ~StageWindow() override;

    MpvWidget *mpvWidget() const { return m_mpv; }

    void applyTheme(ThemeMode mode);
    void showWelcome(const QString &statusText = {});
    void showShowcaseItem(const MediaItem &item);
    void showMusicAlbum(const MediaItem &collection, const QVector<MediaItem> &tracks, bool loading = false);
    void setMusicTracks(const QString &collectionId, const QVector<MediaItem> &tracks);
    void setMusicLyrics(const QString &trackId, const QVector<LyricLine> &lines);
    void updateMusicCollectionFavorite(bool isFavorite);
    void startMusicPlayback(const PlaybackSession &session, int volume);
    void updateMusicNowPlaying(const MediaItem &track, const QString &statusText);
    void updateMusicProgress(double posSec, double durSec);
    void updateMusicPaused(bool paused);
    void updateMusicVolume(int volume, bool muted);
    void setMusicStopped();
    bool isMusicStageVisible() const;
    bool isMusicRepeatEnabled() const;
    bool isMusicShuffleEnabled() const;
    void dockInteractiveDeck(QWidget *deckContent);
    void undockInteractiveDeck(QWidget *deckContent, QVBoxLayout *returnLayout);
    bool isDeckDocked() const;
    void startPlayback(const PlaybackSession &session,
                       const QString &hwdecMode,
                       int volume,
                       double subScale);
    void stopPlayback();
    void showScrubPreview(double targetSec, double curSec, double durSec);
    void hideScrubPreview();
    void setSkipSegment(const QString &label);
    void showNextUpCountdown(const QString &title, int secondsRemaining, int totalSeconds = 5);
    void hideNextUpCountdown();

Q_SIGNALS:
    void windowClosing();
    void skipSegmentRequested();
    void nextUpPlayNowRequested();
    void nextUpCancelRequested();
    void musicTrackSelected(int trackIndex);
    void musicPlayAllRequested(bool shuffle);
    void musicPrevRequested();
    void musicPlayPauseRequested();
    void musicNextRequested();
    void musicStopRequested();
    void musicSeekRequested(double seconds);
    void musicVolumeRequested(int volume);
    void musicMuteToggled();
    void musicBackgroundPlayRequested();
    void musicCinemaDimRequested();
    void musicInstantMixRequested();
    void musicFavoriteToggled(bool favorite);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    void closeEvent(QCloseEvent *event) override;

private Q_SLOTS:
    void onImageReady(const QString &cacheKey, const QPixmap &pixmap);
    void onTrickplayTileReady(const QString &cacheKey, const QPixmap &tile);

private:
    JellyfinClient *m_client = nullptr;
    QStackedWidget *m_stack = nullptr;

    QWidget *m_welcomePage = nullptr;
    QLabel *m_welcomeStatus = nullptr;

    ShowcaseWidget *m_showcasePage = nullptr;
    QWidget *m_infoWrap = nullptr;
    QLabel *m_posterLabel = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_subtitleLabel = nullptr;
    QLabel *m_metaLabel = nullptr;
    QLabel *m_genresLabel = nullptr;
    QLabel *m_overviewLabel = nullptr;
    QProgressBar *m_resumeBar = nullptr;
    QLabel *m_resumeText = nullptr;

    MpvWidget *m_mpv = nullptr;
    QWidget *m_deckHostPage = nullptr;
    QVBoxLayout *m_deckHostSlot = nullptr;
    QWidget *m_dockedDeck = nullptr;

    // Page 4: Dedicated Top-Screen Music Stage (Album Art Left | Tracklist Right | Player Controller Bottom)
    QWidget *m_musicPage = nullptr;
    QLabel *m_musicArtLabel = nullptr;
    QLabel *m_musicAlbumTitleLabel = nullptr;
    QLabel *m_musicAlbumMetaLabel = nullptr;
    QPushButton *m_musicPlayAllBtn = nullptr;
    QPushButton *m_musicShuffleBtn = nullptr;
    QPushButton *m_musicMixBtn = nullptr;
    QPushButton *m_musicBgPlayBtn = nullptr;
    QPushButton *m_musicFavBtn = nullptr;
    QPushButton *m_musicDimBtn = nullptr;
    QLabel *m_musicTrackHeaderLabel = nullptr;
    QPushButton *m_musicLyricsBtn = nullptr;
    QStackedWidget *m_musicRightStack = nullptr;
    QListWidget *m_musicTrackList = nullptr;
    QListWidget *m_musicLyricsList = nullptr;
    QVector<LyricLine> m_musicLyrics;
    QString m_lyricsTrackId;
    int m_activeLyricRow = -1;
    QLabel *m_musicNowTitleLabel = nullptr;
    QLabel *m_musicNowSubLabel = nullptr;
    QLabel *m_musicStatePill = nullptr;
    QLabel *m_musicElapsedLabel = nullptr;
    QSlider *m_musicSeekSlider = nullptr;
    QLabel *m_musicDurationLabel = nullptr;
    QPushButton *m_musicPrevBtn = nullptr;
    QPushButton *m_musicPlayPauseBtn = nullptr;
    QPushButton *m_musicNextBtn = nullptr;
    QPushButton *m_musicStopBtn = nullptr;
    QPushButton *m_musicRepeatBtn = nullptr;
    QPushButton *m_musicMuteBtn = nullptr;
    QSlider *m_musicVolSlider = nullptr;
    QLabel *m_musicVolLabel = nullptr;
    MediaItem m_musicCollection;
    QVector<MediaItem> m_musicTracks;
    QString m_playingTrackId;
    QString m_expectedMusicArtKey;
    QString m_fallbackMusicArtKey;
    bool m_gotMusicArt = false;
    bool m_syncingMusicUi = false;

    int m_preMirrorIndex = 0;
    ThemeMode m_themeMode = ThemeMode::Midnight;

    // Top-screen video swipe gestures (Left = Volume 0..100/Mute, Right = Top Screen Brightness ONLY)
    enum class GestureMode { None, Volume, Brightness };
    QWidget *m_gestureHud = nullptr;
    QTimer *m_gestureHideTimer = nullptr;
    bool m_gestureTracking = false;
    GestureMode m_gestureMode = GestureMode::None;
    QPointF m_gestureStartPos;
    int m_gestureStartVol = 100;
    int m_gestureStartBrightPct = 70;
    int m_lastAppliedBrightPct = -1;
    QString m_topDisplayDbusPath;
    int m_topDisplayMaxBright = 10000;

    bool ensureTopDisplayBrightnessBus();
    int readTopScreenBrightnessPct();
    void setTopScreenBrightnessPct(int pct);
    void showGestureHud(const QString &iconText, const QString &labelText, int pct, bool leftSide, bool muted = false);
    void repositionVideoOverlays();

    // Top-screen video playback HUD overlays (Scrub preview + Trickplay, Skip Intro/Credits, Next Up countdown)
    QWidget *m_scrubHud = nullptr;
    TrickplayInfo m_activeTrickplay;
    QString m_activePlaybackItemId;
    QHash<QString, QPixmap> m_trickplayTiles;
    double m_lastScrubTargetSec = 0.0;
    double m_lastScrubCurSec = 0.0;
    double m_lastScrubDurSec = 0.0;
    QPixmap extractTrickplayFrame(double targetSec);
    QPushButton *m_skipSegmentBtn = nullptr;
    QWidget *m_nextUpCard = nullptr;
    QLabel *m_nextUpCountdownLabel = nullptr;
    QLabel *m_nextUpTitleLabel = nullptr;
    QProgressBar *m_nextUpProgressBar = nullptr;
    QPushButton *m_nextUpPlayNowBtn = nullptr;
    QPushButton *m_nextUpCancelBtn = nullptr;

    MediaItem m_currentItem;
    QString m_expectedPosterKey;
    QString m_fallbackPosterKey;
    QString m_expectedBackdropKey;
    QString m_fallbackBackdropKey;
    bool m_gotPoster = false;
    bool m_gotBackdrop = false;
    bool m_inhibited = false;
    unsigned int m_inhibitCookie = 0;

    void setScreenInhibited(bool inhibit);
    void refreshMusicTrackListRows();
    static QPixmap roundedPoster(const QPixmap &src, const QSize &targetSize, int radius);
};

} // namespace duofin
