#include "stage_window.h"
#include "jellyfin_client.h"
#include "mpv_widget.h"

#include <QCloseEvent>
#include <QDBusInterface>
#include <QDBusReply>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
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

void ShowcaseWidget::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.fillRect(rect(), QColor(9, 12, 18));

    if (!m_backdrop.isNull()) {
        const QPixmap scaled = m_backdrop.scaled(size(),
                                                 Qt::KeepAspectRatioByExpanding,
                                                 Qt::SmoothTransformation);
        const int x = (width() - scaled.width()) / 2;
        const int y = (height() - scaled.height()) / 2;
        p.drawPixmap(x, y, scaled);
    }

    QLinearGradient hGrad(0, 0, width(), 0);
    hGrad.setColorAt(0.0, QColor(9, 12, 18, 245));
    hGrad.setColorAt(0.45, QColor(9, 12, 18, 210));
    hGrad.setColorAt(1.0, QColor(9, 12, 18, 125));
    p.fillRect(rect(), hGrad);

    QLinearGradient vGrad(0, 0, 0, height());
    vGrad.setColorAt(0.0, QColor(9, 12, 18, 110));
    vGrad.setColorAt(0.6, QColor(9, 12, 18, 40));
    vGrad.setColorAt(1.0, QColor(9, 12, 18, 235));
    p.fillRect(rect(), vGrad);
}

StageWindow::StageWindow(JellyfinClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    setWindowTitle(QStringLiteral("DuoFin Stage"));
    setStyleSheet(QStringLiteral("StageWindow { background-color: #090C12; color: #F1F5F9; }"));

    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);

    m_stack = new QStackedWidget(this);
    root->addWidget(m_stack);

    // Page 0: Welcome / Ambient Stage
    m_welcomePage = new QWidget(this);
    m_welcomePage->setStyleSheet(QStringLiteral(
        "background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 #090C12, stop:1 #111927);"));
    auto *wLay = new QVBoxLayout(m_welcomePage);
    wLay->setAlignment(Qt::AlignCenter);
    wLay->setSpacing(14);

    auto *brand = new QLabel(QStringLiteral("DUOFIN"), m_welcomePage);
    brand->setAlignment(Qt::AlignCenter);
    brand->setStyleSheet(QStringLiteral(
        "font-size: 56px; font-weight: 800; letter-spacing: 10px; color: #38BDF8; background: transparent;"));

    auto *tag = new QLabel(QStringLiteral("Dual-Screen Cinema for Retroid Pocket Duo Lite"), m_welcomePage);
    tag->setAlignment(Qt::AlignCenter);
    tag->setStyleSheet(QStringLiteral("font-size: 20px; color: #CBD5E1; background: transparent;"));

    m_welcomeStatus = new QLabel(QStringLiteral("Sign in or start Quick Connect on the bottom screen"), m_welcomePage);
    m_welcomeStatus->setAlignment(Qt::AlignCenter);
    m_welcomeStatus->setStyleSheet(QStringLiteral("font-size: 15px; color: #64748B; background: transparent;"));

    wLay->addWidget(brand);
    wLay->addWidget(tag);
    wLay->addWidget(m_welcomeStatus);
    m_stack->addWidget(m_welcomePage);

    // Page 1: Media Showcase Stage
    m_showcasePage = new ShowcaseWidget(this);
    auto *sLay = new QHBoxLayout(m_showcasePage);
    sLay->setContentsMargins(52, 48, 52, 48);
    sLay->setSpacing(40);

    m_posterLabel = new QLabel(m_showcasePage);
    m_posterLabel->setFixedSize(230, 345);
    m_posterLabel->setAlignment(Qt::AlignCenter);
    m_posterLabel->setStyleSheet(QStringLiteral(
        "background-color: #151C28; border: 1px solid #263143; border-radius: 14px;"
        "font-size: 16px; color: #64748B;"));
    sLay->addWidget(m_posterLabel, 0, Qt::AlignVCenter);

    auto *infoCol = new QVBoxLayout();
    infoCol->setSpacing(12);
    infoCol->setAlignment(Qt::AlignVCenter);

    m_subtitleLabel = new QLabel(m_showcasePage);
    m_subtitleLabel->setStyleSheet(QStringLiteral(
        "font-size: 15px; font-weight: 600; color: #38BDF8; text-transform: uppercase; letter-spacing: 1px;"));
    m_subtitleLabel->setWordWrap(true);

    m_titleLabel = new QLabel(m_showcasePage);
    m_titleLabel->setStyleSheet(QStringLiteral("font-size: 36px; font-weight: 800; color: #F8FAFC;"));
    m_titleLabel->setWordWrap(true);

    m_metaLabel = new QLabel(m_showcasePage);
    m_metaLabel->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 600; color: #CBD5E1;"));
    m_metaLabel->setWordWrap(true);

    m_genresLabel = new QLabel(m_showcasePage);
    m_genresLabel->setStyleSheet(QStringLiteral("font-size: 14px; color: #94A3B8;"));
    m_genresLabel->setWordWrap(true);

    m_overviewLabel = new QLabel(m_showcasePage);
    m_overviewLabel->setStyleSheet(QStringLiteral("font-size: 16px; color: #E2E8F0; line-height: 1.45;"));
    m_overviewLabel->setWordWrap(true);
    m_overviewLabel->setMaximumHeight(220);

    auto *progRow = new QHBoxLayout();
    progRow->setSpacing(12);
    m_resumeBar = new QProgressBar(m_showcasePage);
    m_resumeBar->setRange(0, 1000);
    m_resumeBar->setTextVisible(false);
    m_resumeBar->setFixedHeight(7);
    m_resumeBar->setMaximumWidth(420);
    m_resumeBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: rgba(255,255,255,0.16); border-radius: 3px; border: none; }"
        "QProgressBar::chunk { background-color: #38BDF8; border-radius: 3px; }"));
    m_resumeText = new QLabel(m_showcasePage);
    m_resumeText->setStyleSheet(QStringLiteral("font-size: 13px; color: #38BDF8; font-weight: 600;"));
    progRow->addWidget(m_resumeBar, 1);
    progRow->addWidget(m_resumeText);

    infoCol->addWidget(m_subtitleLabel);
    infoCol->addWidget(m_titleLabel);
    infoCol->addWidget(m_metaLabel);
    infoCol->addWidget(m_genresLabel);
    infoCol->addWidget(m_overviewLabel);
    infoCol->addLayout(progRow);
    sLay->addLayout(infoCol, 1);
    m_stack->addWidget(m_showcasePage);

    // Page 2: Edge-to-Edge libmpv Playback Stage
    m_mpv = new MpvWidget(this);
    m_stack->addWidget(m_mpv);

    m_stack->setCurrentIndex(0);

    if (m_client) {
        connect(m_client, &JellyfinClient::imageReady, this, &StageWindow::onImageReady);
    }
}

StageWindow::~StageWindow() {
    setScreenInhibited(false);
}

void StageWindow::showWelcome(const QString &statusText) {
    setScreenInhibited(false);
    if (!statusText.isEmpty())
        m_welcomeStatus->setText(statusText);
    m_stack->setCurrentIndex(0);
}

void StageWindow::showShowcaseItem(const MediaItem &item) {
    if (m_stack->currentIndex() == 2)
        return;

    m_currentItem = item;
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

    m_posterLabel->setPixmap(QPixmap());
    m_posterLabel->setText(item.name);
    m_showcasePage->clearBackdrop();

    if (m_client && !item.id.isEmpty()) {
        const QString posterId = item.posterTargetId();
        m_expectedPosterKey = QStringLiteral("%1_Primary_360").arg(posterId);
        m_client->requestImage(posterId, QStringLiteral("Primary"), 360);

        const QString backdropId = !item.backdropImageTag.isEmpty()
                                       ? item.id
                                       : (!item.seriesId.isEmpty() ? item.seriesId : item.id);
        m_expectedBackdropKey = QStringLiteral("%1_Backdrop_1280").arg(backdropId);
        m_client->requestImage(backdropId, QStringLiteral("Backdrop"), 1280);
    }
}

void StageWindow::startPlayback(const PlaybackSession &session,
                                const QString &hwdecMode,
                                int volume,
                                double subScale) {
    m_stack->setCurrentIndex(2);
    m_mpv->setHwdec(hwdecMode);
    m_mpv->setVolume(volume);
    m_mpv->setSubScale(subScale);

    QStringList extSubs;
    for (const auto &st : session.subtitleTracks) {
        if (st.isExternal && !st.deliveryUrl.isEmpty())
            extSubs.append(st.deliveryUrl);
    }

    m_mpv->loadMedia(session.streamUrl, session.startPositionSec, extSubs);
    setScreenInhibited(true);
}

void StageWindow::stopPlayback() {
    m_mpv->stop();
    setScreenInhibited(false);
    if (!m_currentItem.id.isEmpty())
        showShowcaseItem(m_currentItem);
    else
        m_stack->setCurrentIndex(1);
}

void StageWindow::onImageReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (cacheKey == m_expectedPosterKey) {
        m_posterLabel->setText(QString());
        m_posterLabel->setPixmap(roundedPoster(pixmap, m_posterLabel->size(), 12));
    } else if (cacheKey == m_expectedBackdropKey) {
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
