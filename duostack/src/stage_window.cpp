#include "stage_window.h"
#include "duo_osk.h"
#include "jellyfin_client.h"
#include "mpv_widget.h"

#include <QCloseEvent>
#include <QDBusInterface>
#include <QDBusReply>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QStackedWidget>
#include <QVBoxLayout>

namespace duofin {

ShowcaseWidget::ShowcaseWidget(QWidget *parent) : QWidget(parent) {}

void ShowcaseWidget::setBackdrop(const QPixmap &backdrop) {
    m_backdrop = backdrop;
    update();
}

void ShowcaseWidget::clearBackdrop() {
    m_backdrop = QPixmap();
    update();
}

void ShowcaseWidget::setAmoled(bool amoled) {
    m_amoled = amoled;
    update();
}

void ShowcaseWidget::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QColor base = m_amoled ? QColor(0, 0, 0) : QColor(9, 12, 18);
    p.fillRect(rect(), base);

    if (!m_backdrop.isNull()) {
        const QPixmap scaled = m_backdrop.scaled(size(),
                                                 Qt::KeepAspectRatioByExpanding,
                                                 Qt::SmoothTransformation);
        const int x = (width() - scaled.width()) / 2;
        const int y = (height() - scaled.height()) / 2;
        p.drawPixmap(x, y, scaled);
    }

    QLinearGradient hGrad(0, 0, width(), 0);
    hGrad.setColorAt(0.0, QColor(base.red(), base.green(), base.blue(), 248));
    hGrad.setColorAt(0.45, QColor(base.red(), base.green(), base.blue(), 215));
    hGrad.setColorAt(1.0, QColor(base.red(), base.green(), base.blue(), 130));
    p.fillRect(rect(), hGrad);

    QLinearGradient vGrad(0, 0, 0, height());
    vGrad.setColorAt(0.0, QColor(base.red(), base.green(), base.blue(), 115));
    vGrad.setColorAt(0.6, QColor(base.red(), base.green(), base.blue(), 45));
    vGrad.setColorAt(1.0, QColor(base.red(), base.green(), base.blue(), 240));
    p.fillRect(rect(), vGrad);
}

StageWindow::StageWindow(JellyfinClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    setWindowTitle(QStringLiteral("DuoFin Stage"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);

    m_stack = new QStackedWidget(this);
    root->addWidget(m_stack);

    // Page 0: Welcome / Ambient Stage
    m_welcomePage = new QWidget(this);
    m_welcomePage->setObjectName(QStringLiteral("WelcomePage"));
    auto *wLay = new QVBoxLayout(m_welcomePage);
    wLay->setAlignment(Qt::AlignCenter);
    wLay->setSpacing(14);

    auto *emblem = new QLabel(m_welcomePage);
    emblem->setAlignment(Qt::AlignCenter);
    emblem->setPixmap(renderAppIconPixmap(96));

    auto *brand = new QLabel(QStringLiteral("DUOFIN"), m_welcomePage);
    brand->setObjectName(QStringLiteral("WelcomeBrand"));
    brand->setAlignment(Qt::AlignCenter);

    auto *tag = new QLabel(QStringLiteral("Dual-Screen Cinema for Retroid Pocket Duo Lite"), m_welcomePage);
    tag->setObjectName(QStringLiteral("WelcomeTag"));
    tag->setAlignment(Qt::AlignCenter);

    m_welcomeStatus = new QLabel(QStringLiteral("Sign in or start Quick Connect on the bottom screen"), m_welcomePage);
    m_welcomeStatus->setObjectName(QStringLiteral("WelcomeStatus"));
    m_welcomeStatus->setAlignment(Qt::AlignCenter);

    wLay->addWidget(emblem);
    wLay->addWidget(brand);
    wLay->addWidget(tag);
    wLay->addWidget(m_welcomeStatus);
    m_stack->addWidget(m_welcomePage);

    // Page 1: Media Showcase Stage
    m_showcasePage = new ShowcaseWidget(this);
    auto *sLay = new QHBoxLayout(m_showcasePage);
    sLay->setContentsMargins(52, 36, 52, 36);
    sLay->setSpacing(44);

    m_posterLabel = new QLabel(m_showcasePage);
    m_posterLabel->setObjectName(QStringLiteral("PosterFrame"));
    m_posterLabel->setFixedSize(260, 390);
    m_posterLabel->setAlignment(Qt::AlignCenter);
    m_posterLabel->setWordWrap(true);
    sLay->addWidget(m_posterLabel, 0, Qt::AlignVCenter);

    // Wrap the right-side text column in an Expanding QWidget with explicit top/bottom stretches.
    // Avoid QVBoxLayout::setAlignment(AlignVCenter) directly inside QHBoxLayout, which collapses
    // horizontal expansion on short titles and crushes wrapped text into a narrow column.
    m_infoWrap = new QWidget(m_showcasePage);
    m_infoWrap->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_infoWrap->setStyleSheet(QStringLiteral("background: transparent;"));
    auto *infoCol = new QVBoxLayout(m_infoWrap);
    infoCol->setContentsMargins(0, 0, 0, 0);
    infoCol->setSpacing(10);

    m_subtitleLabel = new QLabel(m_infoWrap);
    m_subtitleLabel->setObjectName(QStringLiteral("ShowcaseSubtitle"));
    m_subtitleLabel->setWordWrap(true);
    m_subtitleLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_subtitleLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    m_titleLabel = new QLabel(m_infoWrap);
    m_titleLabel->setObjectName(QStringLiteral("ShowcaseTitle"));
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_titleLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    m_metaLabel = new QLabel(m_infoWrap);
    m_metaLabel->setObjectName(QStringLiteral("ShowcaseMeta"));
    m_metaLabel->setWordWrap(true);
    m_metaLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_metaLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    m_genresLabel = new QLabel(m_infoWrap);
    m_genresLabel->setObjectName(QStringLiteral("ShowcaseGenres"));
    m_genresLabel->setWordWrap(true);
    m_genresLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_genresLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);

    m_overviewLabel = new QLabel(m_infoWrap);
    m_overviewLabel->setObjectName(QStringLiteral("ShowcaseOverview"));
    m_overviewLabel->setWordWrap(true);
    m_overviewLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_overviewLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    m_overviewLabel->setMaximumHeight(360);

    auto *progRow = new QHBoxLayout();
    progRow->setSpacing(12);
    m_resumeBar = new QProgressBar(m_infoWrap);
    m_resumeBar->setObjectName(QStringLiteral("ShowcaseResumeBar"));
    m_resumeBar->setRange(0, 1000);
    m_resumeBar->setTextVisible(false);
    m_resumeBar->setFixedHeight(8);
    m_resumeBar->setMaximumWidth(460);
    m_resumeText = new QLabel(m_infoWrap);
    m_resumeText->setObjectName(QStringLiteral("ShowcaseResumeText"));
    progRow->addWidget(m_resumeBar, 1);
    progRow->addWidget(m_resumeText);
    progRow->addStretch(1);

    infoCol->addStretch(1);
    infoCol->addWidget(m_subtitleLabel);
    infoCol->addWidget(m_titleLabel);
    infoCol->addWidget(m_metaLabel);
    infoCol->addWidget(m_genresLabel);
    infoCol->addWidget(m_overviewLabel);
    infoCol->addLayout(progRow);
    infoCol->addStretch(1);
    sLay->addWidget(m_infoWrap, 1);
    m_stack->addWidget(m_showcasePage);

    // Page 2: Edge-to-Edge libmpv Playback Stage
    m_mpv = new MpvWidget(this);
    m_stack->addWidget(m_mpv);

    // Page 3: Interactive Full-Deck Host while Bottom-Screen OSK is Open
    m_deckHostPage = new QWidget(this);
    m_deckHostPage->setObjectName(QStringLiteral("DeckRoot"));
    auto *hostLay = new QVBoxLayout(m_deckHostPage);
    hostLay->setContentsMargins(16, 10, 16, 10);
    hostLay->setSpacing(8);

    auto *dockBanner = new QFrame(m_deckHostPage);
    dockBanner->setObjectName(QStringLiteral("StickyMiniBar"));
    auto *banLay = new QHBoxLayout(dockBanner);
    banLay->setContentsMargins(12, 5, 12, 5);
    banLay->setSpacing(10);
    auto *banLbl = new QLabel(
        QStringLiteral("⌨ Keyboard active on bottom screen — tap any input box or button directly here"),
        dockBanner);
    banLbl->setObjectName(QStringLiteral("AccentText"));
    auto *hideKbdBtn = new QPushButton(QStringLiteral("Hide ⌨"), dockBanner);
    hideKbdBtn->setObjectName(QStringLiteral("CompactPill"));
    hideKbdBtn->setMinimumWidth(96);
    connect(hideKbdBtn, &QPushButton::clicked, this, []() {
        duoshared::DuoOskWatcher::hideOsk();
    });
    banLay->addWidget(banLbl, 1);
    banLay->addWidget(hideKbdBtn);
    hostLay->addWidget(dockBanner);

    m_deckHostSlot = new QVBoxLayout();
    m_deckHostSlot->setContentsMargins(0, 0, 0, 0);
    hostLay->addLayout(m_deckHostSlot, 1);
    m_stack->addWidget(m_deckHostPage);

    m_stack->setCurrentIndex(0);
    applyTheme(ThemeMode::Amoled);

    if (m_client) {
        connect(m_client, &JellyfinClient::imageReady, this, &StageWindow::onImageReady);
    }
}

StageWindow::~StageWindow() {
    setScreenInhibited(false);
}

void StageWindow::applyTheme(ThemeMode mode) {
    m_themeMode = mode;
    setStyleSheet(stageStyleSheet(mode));
    if (m_showcasePage)
        m_showcasePage->setAmoled(mode == ThemeMode::Amoled);
    if (m_deckHostPage)
        m_deckHostPage->setStyleSheet(deckStyleSheet(mode));
}

void StageWindow::showWelcome(const QString &statusText) {
    setScreenInhibited(false);
    if (!statusText.isEmpty())
        m_welcomeStatus->setText(statusText);
    m_preMirrorIndex = 0;
    if (m_stack->currentIndex() != 3)
        m_stack->setCurrentIndex(0);
}

void StageWindow::showShowcaseItem(const MediaItem &item) {
    if (m_stack->currentIndex() == 2)
        return;

    m_currentItem = item;
    m_preMirrorIndex = 1;
    if (m_stack->currentIndex() != 3)
        m_stack->setCurrentIndex(1);

    if (item.type == QLatin1String("Episode") && !item.seriesName.isEmpty()) {
        m_subtitleLabel->setText(QStringLiteral("%1 · Season %2 · Episode %3")
                                     .arg(item.seriesName)
                                     .arg(item.seasonNumber)
                                     .arg(item.episodeNumber));
        m_subtitleLabel->show();
    } else if (!item.type.isEmpty()) {
        m_subtitleLabel->setText(item.type);
        m_subtitleLabel->show();
    } else {
        m_subtitleLabel->hide();
    }

    m_titleLabel->setText(item.name.isEmpty() ? QStringLiteral("DuoFin") : item.name);

    QStringList meta;
    if (item.productionYear > 0)
        meta.append(QString::number(item.productionYear));
    if (item.runtimeTicks > 0)
        meta.append(QStringLiteral("%1 min").arg(std::max(1, static_cast<int>(item.runtimeSeconds() / 60.0))));
    if (!item.officialRating.isEmpty())
        meta.append(item.officialRating);
    if (item.communityRating > 0.0)
        meta.append(QStringLiteral("★ %1").arg(item.communityRating, 0, 'f', 1));
    if (!item.mediaSummary.isEmpty())
        meta.append(item.mediaSummary);
    m_metaLabel->setText(meta.join(QStringLiteral("   ·   ")));
    m_metaLabel->setVisible(!meta.isEmpty());

    if (!item.genres.isEmpty()) {
        m_genresLabel->setText(item.genres.join(QStringLiteral(", ")));
        m_genresLabel->show();
    } else {
        m_genresLabel->hide();
    }

    m_overviewLabel->setText(item.overview.isEmpty() ? QStringLiteral("No synopsis provided.") : item.overview);

    if (item.playbackPositionTicks > 0 && item.runtimeTicks > 0) {
        const int pct = std::clamp(static_cast<int>(
            (item.playbackPositionTicks * 1000LL) / item.runtimeTicks), 1, 1000);
        m_resumeBar->setValue(pct);
        m_resumeText->setText(QStringLiteral("Resume at %1 / %2")
                                  .arg(formatDuration(item.resumeSeconds()),
                                       formatDuration(item.runtimeSeconds())));
        m_resumeBar->show();
        m_resumeText->show();
    } else if (item.played) {
        m_resumeBar->setValue(1000);
        m_resumeText->setText(QStringLiteral("Watched"));
        m_resumeBar->show();
        m_resumeText->show();
    } else {
        m_resumeBar->hide();
        m_resumeText->hide();
    }

    if (item.isSquareArtworkType())
        m_posterLabel->setFixedSize(300, 300);
    else
        m_posterLabel->setFixedSize(260, 390);

    m_posterLabel->setPixmap(QPixmap());
    m_posterLabel->setText(item.name);
    m_showcasePage->clearBackdrop();
    m_expectedPosterKey.clear();
    m_fallbackPosterKey.clear();
    m_expectedBackdropKey.clear();
    m_fallbackBackdropKey.clear();
    m_gotPoster = false;
    m_gotBackdrop = false;

    if (m_client && !item.id.isEmpty()) {
        const QString posterId = item.posterTargetId();
        m_expectedPosterKey = QStringLiteral("%1_Primary_360").arg(posterId);
        m_client->requestImage(posterId, QStringLiteral("Primary"), 360);
        if (posterId != item.id && !item.primaryImageTag.isEmpty()) {
            m_fallbackPosterKey = QStringLiteral("%1_Primary_360").arg(item.id);
            m_client->requestImage(item.id, QStringLiteral("Primary"), 360);
        }

        const QString backdropId = item.backdropTargetId();
        m_expectedBackdropKey = QStringLiteral("%1_Backdrop_1280").arg(backdropId);
        m_client->requestImage(backdropId, QStringLiteral("Backdrop"), 1280);
        if (backdropId != item.id && item.type == QLatin1String("Episode") && !item.primaryImageTag.isEmpty()) {
            m_fallbackBackdropKey = QStringLiteral("%1_Primary_1280").arg(item.id);
            m_client->requestImage(item.id, QStringLiteral("Primary"), 1280);
        }
    }
}

void StageWindow::dockInteractiveDeck(QWidget *deckContent) {
    if (!deckContent || !m_deckHostPage || !m_deckHostSlot)
        return;
    if (m_stack->currentIndex() == 2)
        return;
    if (m_stack->currentIndex() != 3)
        m_preMirrorIndex = m_stack->currentIndex();
    if (m_dockedDeck != deckContent) {
        m_dockedDeck = deckContent;
        deckContent->setParent(m_deckHostPage);
        m_deckHostSlot->addWidget(deckContent, 1);
        deckContent->show();
    }
    m_stack->setCurrentIndex(3);
    raise();
    activateWindow();
}

void StageWindow::undockInteractiveDeck(QWidget *deckContent, QVBoxLayout *returnLayout) {
    if (m_dockedDeck && m_deckHostSlot) {
        m_deckHostSlot->removeWidget(m_dockedDeck);
        if (returnLayout && returnLayout->parentWidget()) {
            m_dockedDeck->setParent(returnLayout->parentWidget());
            returnLayout->addWidget(m_dockedDeck, 1);
            m_dockedDeck->show();
        }
        m_dockedDeck = nullptr;
    } else if (deckContent && returnLayout && returnLayout->parentWidget() && deckContent->parentWidget() != returnLayout->parentWidget()) {
        deckContent->setParent(returnLayout->parentWidget());
        returnLayout->addWidget(deckContent, 1);
        deckContent->show();
    }
    if (m_stack->currentIndex() == 3) {
        const int restore = (m_preMirrorIndex == 1 && !m_currentItem.id.isEmpty()) ? 1 : 0;
        m_stack->setCurrentIndex(restore);
    }
}

bool StageWindow::isDeckDocked() const {
    return m_dockedDeck != nullptr && m_stack && m_stack->currentIndex() == 3;
}

void StageWindow::startPlayback(const PlaybackSession &session,
                                const QString &hwdecMode,
                                int volume,
                                double subScale) {
    if (!session.item.id.isEmpty())
        m_currentItem = session.item;
    m_stack->setCurrentIndex(2);
    m_mpv->setHttpAuthHeader(session.isLocalTest ? QString() : session.authHeader);
    m_mpv->setHwdec(hwdecMode);
    m_mpv->setVolume(volume);
    m_mpv->setSubScale(subScale);

    QVector<StreamTrack> extSubs;
    for (const auto &st : session.subtitleTracks) {
        if (st.isExternal && !st.deliveryUrl.isEmpty())
            extSubs.append(st);
    }

    m_mpv->loadMedia(session.streamUrl, session.startPositionSec, extSubs);
    setScreenInhibited(true);
}

void StageWindow::stopPlayback() {
    m_mpv->stop();
    setScreenInhibited(false);
    if (!m_currentItem.id.isEmpty() && m_currentItem.id != QLatin1String("local-test"))
        showShowcaseItem(m_currentItem);
    else
        showWelcome(QStringLiteral("Playback stopped"));
}

void StageWindow::onImageReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (cacheKey == m_expectedPosterKey) {
        m_gotPoster = true;
        m_posterLabel->setText(QString());
        m_posterLabel->setPixmap(roundedPoster(pixmap, m_posterLabel->size(), 12));
    } else if (!m_gotPoster && !m_fallbackPosterKey.isEmpty() && cacheKey == m_fallbackPosterKey) {
        m_posterLabel->setText(QString());
        m_posterLabel->setPixmap(roundedPoster(pixmap, m_posterLabel->size(), 12));
    } else if (cacheKey == m_expectedBackdropKey) {
        m_gotBackdrop = true;
        m_showcasePage->setBackdrop(pixmap);
    } else if (!m_gotBackdrop && !m_fallbackBackdropKey.isEmpty() && cacheKey == m_fallbackBackdropKey) {
        m_showcasePage->setBackdrop(pixmap);
    }
}

QPixmap StageWindow::roundedPoster(const QPixmap &src, const QSize &targetSize, int radius) {
    if (src.isNull())
        return {};
    const QPixmap scaled = src.scaled(targetSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QPixmap dst(targetSize);
    dst.fill(Qt::transparent);
    QPainter p(&dst);
    p.setRenderHint(QPainter::Antialiasing, true);
    QPainterPath path;
    path.addRoundedRect(QRectF(0, 0, targetSize.width(), targetSize.height()), radius, radius);
    p.setClipPath(path);
    const int sx = (scaled.width() - targetSize.width()) / 2;
    const int sy = (scaled.height() - targetSize.height()) / 2;
    p.drawPixmap(-sx, -sy, scaled);
    return dst;
}

void StageWindow::setScreenInhibited(bool inhibit) {
    if (inhibit == m_inhibited)
        return;
    QDBusInterface iface(QStringLiteral("org.freedesktop.ScreenSaver"),
                         QStringLiteral("/ScreenSaver"),
                         QStringLiteral("org.freedesktop.ScreenSaver"),
                         QDBusConnection::sessionBus());
    if (!iface.isValid())
        return;

    if (inhibit) {
        QDBusReply<unsigned int> reply = iface.call(QStringLiteral("Inhibit"),
                                                    QStringLiteral("DuoFin"),
                                                    QStringLiteral("Video playback"));
        if (reply.isValid()) {
            m_inhibitCookie = reply.value();
            m_inhibited = true;
        }
    } else {
        if (m_inhibitCookie != 0)
            iface.asyncCall(QStringLiteral("UnInhibit"), m_inhibitCookie);
        m_inhibitCookie = 0;
        m_inhibited = false;
    }
}

void StageWindow::closeEvent(QCloseEvent *event) {
    setScreenInhibited(false);
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

} // namespace duofin
