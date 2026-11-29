#pragma once

#include "models.h"
#include "theme.h"

#include <QPixmap>
#include <QString>
#include <QWidget>

class QLabel;
class QProgressBar;
class QStackedWidget;

namespace duoshared {
class DuoKeyboardMirrorWidget;
} // namespace duoshared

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
    void setAmoled(bool amoled);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QPixmap m_backdrop;
    bool m_amoled = true;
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
    void showKeyboardMirror(const QString &contextTitle,
                            const QString &fieldLabel,
                            const QString &valueText,
                            bool isPassword,
                            const QString &statusText,
                            const QString &errorText = {},
                            const QStringList &contextLines = {});
    void hideKeyboardMirror();
    void startPlayback(const PlaybackSession &session,
                       const QString &hwdecMode,
                       int volume,
                       double subScale);
    void stopPlayback();

Q_SIGNALS:
    void windowClosing();

protected:
    void closeEvent(QCloseEvent *event) override;

private Q_SLOTS:
    void onImageReady(const QString &cacheKey, const QPixmap &pixmap);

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
    duoshared::DuoKeyboardMirrorWidget *m_kbdMirror = nullptr;
    int m_preMirrorIndex = 0;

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
    static QPixmap roundedPoster(const QPixmap &src, const QSize &targetSize, int radius);
};

} // namespace duofin
