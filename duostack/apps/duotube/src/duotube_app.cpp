#include "duotube_app.h"
#include "duo_gamepad.h"
#include "duo_haptics.h"
#include "duo_icon.h"
#include "duo_mpv_audio.h"
#include "duo_osk.h"
#include "duo_power.h"
#include "duo_stage_gestures.h"
#include "duo_system_audio.h"
#include "duo_ui.h"
#include "tube_client.h"
#include "tube_config.h"
#include "tube_sink_client.h"
#include "tube_video_widget.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QEvent>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>

#ifdef __linux__
#include <unistd.h>
#endif

namespace duotube {

namespace {

constexpr int kDeckThumbW = 144;
constexpr int kDeckThumbH = 81;
constexpr int kSubRowAllFeed = 0;
constexpr int kSubRowFavoritesOnly = 1;
constexpr int kSubRowChannelOffset = 2;

enum TrackItemRole {
    RoleTrackId = Qt::UserRole + 10,
    RoleTitle,
    RoleArtist,
    RoleDurationSec,
    RoleViews,
    RolePublished,
    RoleIsFavorite,
    RoleIsShort,
    RoleQueuePrefix,
    RoleThumbnailPixmap,
};

QString formatViewsCompact(qint64 views) {
    if (views < 0)
        return {};
    if (views >= 1000000000LL)
        return QStringLiteral("%1B views").arg(views / 1000000000.0, 0, 'f', 1);
    if (views >= 1000000LL)
        return QStringLiteral("%1M views").arg(views / 1000000.0, 0, 'f', 1);
    if (views >= 1000LL)
        return QStringLiteral("%1K views").arg(views / 1000.0, 0, 'f', views >= 100000 ? 0 : 1);
    return QStringLiteral("%1 views").arg(views);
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

TubeChannel channelFromTrack(const TubeTrack &t) {
    TubeChannel ch;
    ch.id = resolvedChannelId(t);
    ch.name = t.artist.trimmed().isEmpty() ? ch.id : t.artist.trimmed();
    ch.url = t.channelUrl.trimmed().isEmpty() ? (QStringLiteral("/channel/") + ch.id) : t.channelUrl.trimmed();
    ch.addedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
    return ch;
}

int qualityComboIndex(int maxH, bool allow1080p60) {
    if (maxH <= 360) return 3;
    if (maxH <= 480) return 2;
    if (maxH <= 720) return 1;
    return allow1080p60 ? 4 : 0;
}

void qualityFromComboIndex(int idx, int &maxH, bool &allow1080p60) {
    allow1080p60 = false;
    switch (idx) {
    case 0: maxH = 1080; allow1080p60 = false; break; // 1080p Auto (1080p30 / 720p60)
    case 1: maxH = 720; break;
    case 2: maxH = 480; break;
    case 3: maxH = 360; break;
    case 4: maxH = 1080; allow1080p60 = true; break;  // 1080p60 (High CPU)
    default: maxH = 1080; break;
    }
}

int hwdecComboIndex(const QString &mode) {
    const QString m = normalizeHwdecMode(mode);
    if (m == QLatin1String("v4l2m2m-copy")) return 1;
    if (m == QLatin1String("no")) return 2;
    return 0;
}

QString hwdecFromComboIndex(int idx) {
    if (idx == 1) return QStringLiteral("v4l2m2m-copy");
    if (idx == 2) return QStringLiteral("no");
    return QStringLiteral("auto");
}

int backendComboIndex(const QString &mode) {
    const auto m = parseBackendMode(mode);
    if (m == TubeBackendMode::Auto) return 1;
    if (m == TubeBackendMode::Piped) return 2;
    return 0;
}

QString backendFromComboIndex(int idx) {
    if (idx == 1) return QStringLiteral("auto");
    if (idx == 2) return QStringLiteral("piped");
    return QStringLiteral("builtin");
}

int viewModeComboIndex(const QString &mode) {
    const QString m = normalizeViewMode(mode);
    if (m == QLatin1String("two_col")) return 1;
    if (m == QLatin1String("compact")) return 2;
    return 0;
}

QString viewModeFromComboIndex(int idx) {
    if (idx == 1) return QStringLiteral("two_col");
    if (idx == 2) return QStringLiteral("compact");
    return QStringLiteral("cards");
}

} // namespace

// ---------------------------------------------------------------------------
// Custom Multi-View Delegate (Cards / 2-Col / Compact with 16:9 Rounded Thumbs)
// ---------------------------------------------------------------------------

class TubeTrackDelegate : public QStyledItemDelegate {
public:
    explicit TubeTrackDelegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) {}

    void setViewMode(TubeStageWindow::ViewMode mode, bool splitPane) {
        m_mode = mode;
        m_splitPane = splitPane;
    }
    void setCardSize(const QSize &sz) { m_cardSize = sz; }
    void setThemeMode(duoshared::ThemeMode mode) { m_theme = mode; }
    void setShowBadges(bool show) { m_showBadges = show; }

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        Q_UNUSED(index);
        if (m_mode == TubeStageWindow::ViewCards) {
            if (m_cardSize.isValid())
                return m_cardSize;
            return m_splitPane ? QSize(276, 212) : QSize(284, 214);
        }
        if (m_mode == TubeStageWindow::ViewTwoCol) {
            if (m_cardSize.isValid())
                return m_cardSize;
            return m_splitPane ? QSize(415, 104) : QSize(566, 106);
        }
        return QSize(option.rect.width() > 100 ? option.rect.width() : 800, 62);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::SmoothPixmapTransform, true);

        const bool selected = (option.state & QStyle::State_Selected) != 0;
        const bool hovered = (option.state & QStyle::State_MouseOver) != 0;
        const bool softDark = (m_theme == duoshared::ThemeMode::SoftDark);

        const QColor cardBg = selected
                                  ? QColor(244, 63, 94, 48)
                                  : (hovered ? (softDark ? QColor(42, 47, 62) : QColor(36, 48, 70))
                                             : (softDark ? QColor(31, 36, 48) : QColor(24, 34, 52)));
        const QColor borderCol = selected ? QColor(244, 63, 94) : (softDark ? QColor(56, 64, 82) : QColor(44, 58, 82));
        const QColor titleCol(241, 245, 249);
        const QColor subCol(148, 163, 184);
        const QColor favGold(250, 204, 21);

        const QRectF r = QRectF(option.rect).adjusted(3.0, 3.0, -3.0, -3.0);
        QPainterPath cardPath;
        cardPath.addRoundedRect(r, 10.0, 10.0);
        painter->fillPath(cardPath, cardBg);
        painter->setPen(QPen(borderCol, selected ? 2.0 : 1.0));
        painter->drawPath(cardPath);

        const QString prefix = index.data(RoleQueuePrefix).toString();
        const QString title = prefix + index.data(RoleTitle).toString();
        const QString artist = index.data(RoleArtist).toString();
        const double dur = index.data(RoleDurationSec).toDouble();
        const qint64 views = index.data(RoleViews).toLongLong();
        const QString published = index.data(RolePublished).toString();
        const bool isFav = index.data(RoleIsFavorite).toBool();
        const bool isShort = index.data(RoleIsShort).toBool();
        const QPixmap thumb = qvariant_cast<QPixmap>(index.data(RoleThumbnailPixmap));

        auto drawThumb = [&](const QRectF &tr, qreal radius) {
            QPainterPath tp;
            tp.addRoundedRect(tr, radius, radius);
            painter->save();
            painter->setClipPath(tp);
            if (!thumb.isNull()) {
                const QSize targetSz = tr.size().toSize();
                const QPixmap scaled = thumb.scaled(targetSz, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                const int sx = std::max(0, (scaled.width() - targetSz.width()) / 2);
                const int sy = std::max(0, (scaled.height() - targetSz.height()) / 2);
                painter->drawPixmap(tr.toRect(), scaled, QRect(sx, sy, targetSz.width(), targetSz.height()));
            } else {
                painter->fillRect(tr, QColor(15, 23, 42));
                painter->setPen(QColor(244, 63, 94, 180));
                QFont pf = painter->font();
                pf.setPixelSize(18);
                painter->setFont(pf);
                painter->drawText(tr, Qt::AlignCenter, QStringLiteral("▶"));
            }
            painter->restore();

            if (m_showBadges) {
                if (isFav) {
                    const QRectF favRect(tr.left() + 6.0, tr.top() + 6.0, 24.0, 20.0);
                    painter->setPen(Qt::NoPen);
                    painter->setBrush(QColor(15, 23, 42, 215));
                    painter->drawRoundedRect(favRect, 6.0, 6.0);
                    QFont ff = painter->font();
                    ff.setPixelSize(12);
                    ff.setBold(true);
                    painter->setFont(ff);
                    painter->setPen(favGold);
                    painter->drawText(favRect, Qt::AlignCenter, QStringLiteral("★"));
                }
                const QString badgeTxt = isShort
                                             ? QStringLiteral("SHORT")
                                             : (dur > 0.5 ? duoshared::formatDuration(dur) : QString());
                if (!badgeTxt.isEmpty()) {
                    QFont bf = painter->font();
                    bf.setPixelSize(11);
                    bf.setBold(true);
                    painter->setFont(bf);
                    const QFontMetrics fm(bf);
                    const qreal bw = fm.horizontalAdvance(badgeTxt) + 10.0;
                    const qreal bh = 18.0;
                    const QRectF br(tr.right() - bw - 5.0, tr.bottom() - bh - 5.0, bw, bh);
                    painter->setPen(Qt::NoPen);
                    painter->setBrush(QColor(8, 12, 22, 220));
                    painter->drawRoundedRect(br, 5.0, 5.0);
                    painter->setPen(QColor(248, 250, 252));
                    painter->drawText(br, Qt::AlignCenter, badgeTxt);
                }
            }
        };

        QStringList metaParts;
        if (!artist.isEmpty()) metaParts.append(artist);
        if (m_showBadges) {
            const QString vs = formatViewsCompact(views);
            if (!vs.isEmpty()) metaParts.append(vs);
            else if (!published.isEmpty()) metaParts.append(published);
        }
        const QString metaLine = metaParts.join(QStringLiteral(" · "));

        if (m_mode == TubeStageWindow::ViewCards) {
            const qreal pad = 7.0;
            const qreal tw = r.width() - pad * 2.0;
            const qreal th = std::round(tw * 9.0 / 16.0);
            const QRectF tr(r.left() + pad, r.top() + pad, tw, std::min(th, r.height() - 68.0));
            drawThumb(tr, 8.0);

            QFont tf = painter->font();
            tf.setPixelSize(13);
            tf.setBold(true);
            painter->setFont(tf);
            painter->setPen(titleCol);
            const QRectF titleRect(r.left() + pad, tr.bottom() + 6.0, tw, 36.0);
            painter->save();
            painter->setClipRect(titleRect);
            painter->drawText(titleRect, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, title);
            painter->restore();

            QFont mf = painter->font();
            mf.setPixelSize(11);
            mf.setBold(false);
            painter->setFont(mf);
            painter->setPen(subCol);
            const QFontMetrics mfm(mf);
            const QRectF metaRect(r.left() + pad, r.bottom() - 20.0, tw, 16.0);
            painter->drawText(metaRect, Qt::AlignLeft | Qt::AlignVCenter,
                              mfm.elidedText(metaLine, Qt::ElideRight, static_cast<int>(tw)));
        } else if (m_mode == TubeStageWindow::ViewTwoCol) {
            const qreal pad = 7.0;
            const qreal th = r.height() - pad * 2.0;
            const qreal tw = std::round(th * 16.0 / 9.0);
            const QRectF tr(r.left() + pad, r.top() + pad, tw, th);
            drawThumb(tr, 7.0);

            const qreal tx = tr.right() + 10.0;
            const qreal textW = std::max(40.0, r.right() - tx - pad);
            QFont tf = painter->font();
            tf.setPixelSize(14);
            tf.setBold(true);
            painter->setFont(tf);
            painter->setPen(titleCol);
            const QRectF titleRect(tx, r.top() + 8.0, textW, 38.0);
            painter->save();
            painter->setClipRect(titleRect);
            painter->drawText(titleRect, Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, title);
            painter->restore();

            QFont af = painter->font();
            af.setPixelSize(12);
            af.setBold(true);
            painter->setFont(af);
            painter->setPen(isFav ? favGold : QColor(244, 63, 94));
            const QFontMetrics afm(af);
            const QString chanText = isFav ? (QStringLiteral("★ ") + artist) : artist;
            painter->drawText(QRectF(tx, r.bottom() - 38.0, textW, 18.0), Qt::AlignLeft | Qt::AlignVCenter,
                              afm.elidedText(chanText, Qt::ElideRight, static_cast<int>(textW)));

            QStringList sub2;
            if (m_showBadges) {
                const QString vs = formatViewsCompact(views);
                if (!vs.isEmpty()) sub2.append(vs);
                if (!published.isEmpty()) sub2.append(published);
            }
            if (!sub2.isEmpty()) {
                QFont sf = painter->font();
                sf.setPixelSize(11);
                painter->setFont(sf);
                painter->setPen(subCol);
                painter->drawText(QRectF(tx, r.bottom() - 20.0, textW, 16.0), Qt::AlignLeft | Qt::AlignVCenter,
                                  sub2.join(QStringLiteral(" · ")));
            }
        } else {
            // Compact list row
            const qreal pad = 5.0;
            const qreal th = r.height() - pad * 2.0;
            const qreal tw = std::round(th * 16.0 / 9.0);
            const QRectF tr(r.left() + pad + 2.0, r.top() + pad, tw, th);
            drawThumb(tr, 6.0);

            const qreal tx = tr.right() + 10.0;
            const qreal rightColW = 140.0;
            const qreal textW = std::max(60.0, r.right() - tx - rightColW - 10.0);

            QFont tf = painter->font();
            tf.setPixelSize(14);
            tf.setBold(true);
            painter->setFont(tf);
            painter->setPen(titleCol);
            const QFontMetrics tfm(tf);
            painter->drawText(QRectF(tx, r.top() + 7.0, textW, 22.0), Qt::AlignLeft | Qt::AlignVCenter,
                              tfm.elidedText(title, Qt::ElideRight, static_cast<int>(textW)));

            QFont mf = painter->font();
            mf.setPixelSize(12);
            painter->setFont(mf);
            painter->setPen(isFav ? favGold : subCol);
            const QFontMetrics mfm(mf);
            const QString chanLine = isFav ? (QStringLiteral("★ ") + artist) : artist;
            painter->drawText(QRectF(tx, r.bottom() - 24.0, textW, 18.0), Qt::AlignLeft | Qt::AlignVCenter,
                              mfm.elidedText(chanLine, Qt::ElideRight, static_cast<int>(textW)));

            if (m_showBadges) {
                QStringList rightParts;
                if (dur > 0.5) rightParts.append(duoshared::formatDuration(dur));
                const QString vs = formatViewsCompact(views);
                if (!vs.isEmpty()) rightParts.append(vs);
                painter->setPen(subCol);
                painter->drawText(QRectF(r.right() - rightColW - 8.0, r.top(), rightColW, r.height()),
                                  Qt::AlignRight | Qt::AlignVCenter,
                                  rightParts.join(QStringLiteral("\n")));
            }
        }

        painter->restore();
    }

private:
    TubeStageWindow::ViewMode m_mode = TubeStageWindow::ViewCards;
    bool m_splitPane = false;
    QSize m_cardSize;
    duoshared::ThemeMode m_theme = duoshared::ThemeMode::Midnight;
    bool m_showBadges = true;
};

// ---------------------------------------------------------------------------
// TubeStageWindow (Top Screen DSI-1 1200x675 — Multi-View Library + Video Stage)
// ---------------------------------------------------------------------------

TubeStageWindow::TubeStageWindow(TubeClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoTube Library"));

    m_cfg = m_client ? m_client->config() : TubeConfigStore::loadConfig();
    m_swipeGesturesEnabled = m_cfg.swipeGesturesEnabled;
    buildUi();
    applyConfig(m_cfg);
    applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));

    if (m_client)
        connect(m_client, &TubeClient::artworkReady, this, &TubeStageWindow::onArtworkReady);
}

void TubeStageWindow::buildUi() {
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);

    m_rootStack = new QStackedWidget(this);
    outer->addWidget(m_rootStack);

    // Page 0: Main Widescreen Browser on DSI-1 (single compact top row, zero bottom bar, maximum video area)
    auto *mainPage = new QWidget(this);
    mainPage->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(mainPage);
    lay->setContentsMargins(8, 5, 8, 5);
    lay->setSpacing(4);

    m_header = new duoshared::DuoHeaderBar(mainPage);
    m_header->setCompactHeight(36);
    m_header->setUserText({});
    m_header->addTab(TabHome, QStringLiteral("Home"));
    m_header->addTab(TabSubs, QStringLiteral("Subscriptions"));
    m_header->addTab(TabPlaylists, QStringLiteral("Playlists"));
    m_header->addTab(TabSearch, QStringLiteral("Search"));
    m_header->addTab(TabQueue, QStringLiteral("Queue"));
    m_header->setActiveTab(TabHome);
    connect(m_header, &duoshared::DuoHeaderBar::tabSelected, this, &TubeStageWindow::switchTab);
    connect(m_header, &duoshared::DuoHeaderBar::themeToggleClicked, this, &TubeStageWindow::themeToggleRequested);
    connect(m_header, &duoshared::DuoHeaderBar::quitClicked, this, &TubeStageWindow::quitRequested);

    // Compact Home topic selector + icon view-mode pills integrated right into the SINGLE top row!
    m_topicCombo = new QComboBox(m_header);
    m_topicCombo->setFixedHeight(36);
    m_topicCombo->setMinimumWidth(116);
    m_topicCombo->setMaximumWidth(160);
    connect(m_topicCombo, &QComboBox::activated, this, [this](int idx) {
        if (idx >= 0 && m_topicCombo) {
            const QString label = m_topicCombo->itemText(idx).trimmed();
            if (!label.isEmpty() && label.compare(m_activeHomeTopic, Qt::CaseInsensitive) != 0) {
                m_activeHomeTopic = label;
                Q_EMIT homeTopicSelected(label);
            }
        }
    });
    m_header->addRightWidget(m_topicCombo);

    m_viewCardsBtn = new QPushButton(QStringLiteral("⊞"), m_header);
    m_viewTwoColBtn = new QPushButton(QStringLiteral("▤"), m_header);
    m_viewCompactBtn = new QPushButton(QStringLiteral("☰"), m_header);
    m_viewCardsBtn->setToolTip(QStringLiteral("Cards view"));
    m_viewTwoColBtn->setToolTip(QStringLiteral("2-Column view"));
    m_viewCompactBtn->setToolTip(QStringLiteral("List view"));
    for (QPushButton *b : {m_viewCardsBtn, m_viewTwoColBtn, m_viewCompactBtn}) {
        b->setCheckable(true);
        b->setFixedSize(38, 36);
        b->setStyleSheet(QStringLiteral("QPushButton { padding: 0px; font-size: 15px; }"));
        m_header->addRightWidget(b);
    }
    connect(m_viewCardsBtn, &QPushButton::clicked, this, [this]() { setViewMode(QStringLiteral("cards"), true); });
    connect(m_viewTwoColBtn, &QPushButton::clicked, this, [this]() { setViewMode(QStringLiteral("two_col"), true); });
    connect(m_viewCompactBtn, &QPushButton::clicked, this, [this]() { setViewMode(QStringLiteral("compact"), true); });

    lay->addWidget(m_header);

    // Keep legacy status label & topic-chip container hidden/off-layout so zero extra top rows burn space
    m_bannerLabel = new QLabel(QStringLiteral("Home"), mainPage);
    m_bannerLabel->hide();
    m_topicChipScroll = nullptr;
    m_topicChipHost = nullptr;
    m_topicChipLayout = nullptr;

    m_loadingBar = duoshared::createLoadingBar(mainPage);
    lay->addWidget(m_loadingBar);

    m_tabStack = new QStackedWidget(mainPage);
    lay->addWidget(m_tabStack, 1);

    const QColor tubeAccent(duoshared::appBrand(duoshared::AppId::DuoTube).accentHex);

    auto makeTrackList = [](QWidget *p, TubeTrackDelegate *&delOut) {
        auto *lw = new QListWidget(p);
        delOut = new TubeTrackDelegate(lw);
        lw->setItemDelegate(delOut);
        lw->setUniformItemSizes(true);
        lw->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        lw->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        duoshared::enableTouchScroll(lw);
        return lw;
    };

    // -----------------------------------------------------------------------
    // Tab 0: Home (Dismissible Setup Banner + Topic Chip Strip + Multi-View)
    // -----------------------------------------------------------------------
    auto *homePage = new QWidget(mainPage);
    auto *homeLay = new QVBoxLayout(homePage);
    homeLay->setContentsMargins(0, 0, 0, 0);
    homeLay->setSpacing(6);

    // One-time dismissible Home Feed setup banner
    m_homeSetupCard = new QFrame(homePage);
    m_homeSetupCard->setObjectName(QStringLiteral("CardFrame"));
    auto *hsLay = new QVBoxLayout(m_homeSetupCard);
    hsLay->setContentsMargins(14, 10, 14, 10);
    hsLay->setSpacing(6);

    auto *hsTop = new QHBoxLayout();
    auto *hsTitle = new QLabel(QStringLiteral("Personalize Your Home Feed"), m_homeSetupCard);
    hsTitle->setObjectName(QStringLiteral("SectionHeading"));
    m_setupIncludeSubsCheck = new QCheckBox(QStringLiteral("Include Subscriptions"), m_homeSetupCard);
    m_setupIncludeSubsCheck->setChecked(m_cfg.homeIncludeSubscriptions);
    auto *hsSaveBtn = new QPushButton(QStringLiteral("Save Home Feed"), m_homeSetupCard);
    hsSaveBtn->setObjectName(QStringLiteral("PrimaryButton"));
    hsSaveBtn->setMinimumHeight(36);
    auto *hsDismissBtn = new QPushButton(QStringLiteral("Dismiss"), m_homeSetupCard);
    hsDismissBtn->setMinimumHeight(36);
    hsTop->addWidget(hsTitle);
    hsTop->addWidget(m_setupIncludeSubsCheck);
    hsTop->addStretch(1);
    hsTop->addWidget(hsSaveBtn);
    hsTop->addWidget(hsDismissBtn);
    hsLay->addLayout(hsTop);

    auto *hsTopicsGrid = new QGridLayout();
    hsTopicsGrid->setSpacing(6);
    const QStringList allTopics = TubeClient::availableHomeTopics();
    for (int i = 0; i < allTopics.size(); ++i) {
        auto *cb = new QCheckBox(allTopics.at(i), m_homeSetupCard);
        cb->setChecked(m_cfg.homeTopics.contains(allTopics.at(i), Qt::CaseInsensitive));
        m_setupTopicChecks.append(cb);
        hsTopicsGrid->addWidget(cb, i / 5, i % 5);
    }
    hsLay->addLayout(hsTopicsGrid);

    connect(hsSaveBtn, &QPushButton::clicked, this, [this]() {
        QStringList chosen;
        for (QCheckBox *cb : m_setupTopicChecks) {
            if (cb && cb->isChecked())
                chosen.append(cb->text());
        }
        if (chosen.isEmpty())
            chosen = {QStringLiteral("Trending"), QStringLiteral("Tech"), QStringLiteral("Gaming")};
        m_homeSetupCard->hide();
        Q_EMIT homeSetupSaved(chosen, m_setupIncludeSubsCheck->isChecked());
    });
    connect(hsDismissBtn, &QPushButton::clicked, this, [this]() {
        m_homeSetupCard->hide();
        Q_EMIT homeSetupDismissed();
    });
    m_homeSetupCard->hide();

    m_homeList = makeTrackList(homePage, m_homeDelegate);
    connect(m_homeList, &QListWidget::currentRowChanged, this, [this](int r) {
        if (r >= 0 && r < m_homeTracks.size())
            updateSelectedTrackPreview(m_homeTracks.at(r), m_homeTracks, r);
    });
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
    homeLay->addWidget(m_homeList, 1);
    m_tabStack->addWidget(homePage);

    // -----------------------------------------------------------------------
    // Tab 1: Subscriptions (★ Favorites pinned + All Feed + Channel Search & Quick-Add)
    // -----------------------------------------------------------------------
    auto *subsPage = new QWidget(mainPage);
    auto *subsLay = new QHBoxLayout(subsPage);
    subsLay->setContentsMargins(0, 0, 0, 0);
    subsLay->setSpacing(8);

    auto *subsLeftWidget = new QWidget(subsPage);
    subsLeftWidget->setFixedWidth(264);
    auto *subsLeftCol = new QVBoxLayout(subsLeftWidget);
    subsLeftCol->setContentsMargins(0, 0, 0, 0);
    subsLeftCol->setSpacing(5);

    auto *addChanRow = new QHBoxLayout();
    addChanRow->setSpacing(5);
    m_addChannelEdit = new QLineEdit(subsLeftWidget);
    m_addChannelEdit->setPlaceholderText(QStringLiteral("Search channels or @handle..."));
    m_addChannelEdit->setMinimumHeight(36);
    m_addChannelBtn = new QPushButton(QStringLiteral("🔍 Find"), subsLeftWidget);
    m_addChannelBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_addChannelBtn->setMinimumHeight(36);
    auto doAddOrSearchChan = [this]() {
        const QString txt = m_addChannelEdit->text().trimmed();
        if (txt.isEmpty())
            return;
        const bool isDirect = txt.startsWith(QLatin1Char('@')) ||
                              txt.startsWith(QLatin1String("UC")) ||
                              txt.contains(QLatin1String("youtube.com"), Qt::CaseInsensitive) ||
                              txt.contains(QLatin1String("youtu.be"), Qt::CaseInsensitive) ||
                              txt.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) ||
                              txt.startsWith(QLatin1String("https://"), Qt::CaseInsensitive);
        if (isDirect) {
            Q_EMIT addChannelHandleRequested(txt);
            m_addChannelEdit->clear();
        } else {
            Q_EMIT channelSearchInSubsRequested(txt);
        }
    };
    connect(m_addChannelEdit, &QLineEdit::returnPressed, this, doAddOrSearchChan);
    connect(m_addChannelBtn, &QPushButton::clicked, this, doAddOrSearchChan);
    addChanRow->addWidget(m_addChannelEdit, 1);
    addChanRow->addWidget(m_addChannelBtn);
    subsLeftCol->addLayout(addChanRow);

    m_subsList = new QListWidget(subsLeftWidget);
    m_subsList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    duoshared::enableTouchScroll(m_subsList);
    subsLeftCol->addWidget(m_subsList, 1);

    auto *subManageRow = new QHBoxLayout();
    subManageRow->setSpacing(5);
    m_favSubBtn = new QPushButton(QStringLiteral("☆ Favorite"), subsLeftWidget);
    m_favSubBtn->setMinimumHeight(36);
    m_favSubBtn->setEnabled(false);
    connect(m_favSubBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_subsList->currentRow();
        const int cIdx = r - kSubRowChannelOffset;
        if (cIdx >= 0 && cIdx < m_subs.size())
            Q_EMIT channelFavoriteToggleRequested(m_subs.at(cIdx));
    });
    m_unsubTabBtn = new QPushButton(QStringLiteral("✕ Unsub"), subsLeftWidget);
    m_unsubTabBtn->setMinimumHeight(36);
    m_unsubTabBtn->setEnabled(false);
    connect(m_unsubTabBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_subsList->currentRow();
        const int cIdx = r - kSubRowChannelOffset;
        if (cIdx >= 0 && cIdx < m_subs.size())
            Q_EMIT unsubscribeRequested(m_subs.at(cIdx).id);
    });
    subManageRow->addWidget(m_favSubBtn, 1);
    subManageRow->addWidget(m_unsubTabBtn);
    subsLeftCol->addLayout(subManageRow);

    // Right pane stack: Page 0 = Subscribed videos feed, Page 1 = Inline Channel Search results
    m_subsRightStack = new QStackedWidget(subsPage);

    auto *subsVideosPage = new QWidget(m_subsRightStack);
    auto *subsRightCol = new QVBoxLayout(subsVideosPage);
    subsRightCol->setContentsMargins(0, 0, 0, 0);
    subsRightCol->setSpacing(4);

    m_subVideosList = makeTrackList(subsVideosPage, m_subVideosDelegate);
    subsRightCol->addWidget(m_subVideosList, 1);

    m_loadMoreChannelBtn = new QPushButton(QStringLiteral("Load More (30)"), subsVideosPage);
    m_loadMoreChannelBtn->setFixedHeight(32);
    m_loadMoreChannelBtn->hide();
    connect(m_loadMoreChannelBtn, &QPushButton::clicked, this, [this]() {
        if (!m_activeSingleChannelId.isEmpty())
            Q_EMIT channelVideosRequested(m_activeSingleChannelId, true);
    });
    subsRightCol->addWidget(m_loadMoreChannelBtn, 0, Qt::AlignRight);
    m_subsRightStack->addWidget(subsVideosPage);

    auto *subsSearchPage = new QWidget(m_subsRightStack);
    auto *subsSearchLay = new QVBoxLayout(subsSearchPage);
    subsSearchLay->setContentsMargins(0, 0, 0, 0);
    subsSearchLay->setSpacing(5);
    auto *ssBar = new QHBoxLayout();
    ssBar->setSpacing(6);
    m_subSearchHeaderLbl = new QLabel(QStringLiteral("Channel Search"), subsSearchPage);
    m_subSearchHeaderLbl->setObjectName(QStringLiteral("SectionHeading"));
    m_subSearchHeaderLbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_subSearchHeaderLbl->setMinimumWidth(0);
    auto *ssBackBtn = new QPushButton(QStringLiteral("✕ Back to Feed"), subsSearchPage);
    ssBackBtn->setMinimumHeight(32);
    connect(ssBackBtn, &QPushButton::clicked, this, &TubeStageWindow::clearSubChannelSearch);
    ssBar->addWidget(m_subSearchHeaderLbl, 1);
    ssBar->addWidget(ssBackBtn);
    subsSearchLay->addLayout(ssBar);

    m_subChannelSearchList = new QListWidget(subsSearchPage);
    m_subChannelSearchList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    duoshared::enableTouchScroll(m_subChannelSearchList);
    subsSearchLay->addWidget(m_subChannelSearchList, 1);
    m_subsRightStack->addWidget(subsSearchPage);
    m_subsRightStack->setCurrentIndex(0);

    auto loadSubRow = [this](int r, bool forceReload = false) {
        if (m_subsRightStack)
            m_subsRightStack->setCurrentIndex(0);
        if (r < 0)
            return;
        if (!forceReload && r == m_lastLoadedSubRow && !m_subTracks.isEmpty())
            return;
        m_lastLoadedSubRow = r;
        m_subTracks.clear();
        m_subVideosList->clear();
        if (r == kSubRowAllFeed) {
            m_activeSingleChannelId.clear();
            m_loadMoreChannelBtn->hide();
            m_favSubBtn->setEnabled(false);
            m_unsubTabBtn->setEnabled(false);
            if (!m_subs.isEmpty())
                Q_EMIT subscriptionsFeedRequested(false);
            return;
        }
        if (r == kSubRowFavoritesOnly) {
            m_activeSingleChannelId.clear();
            m_loadMoreChannelBtn->hide();
            m_favSubBtn->setEnabled(false);
            m_unsubTabBtn->setEnabled(false);
            if (!m_subs.isEmpty())
                Q_EMIT subscriptionsFeedRequested(true);
            return;
        }
        const int cIdx = r - kSubRowChannelOffset;
        if (cIdx >= 0 && cIdx < m_subs.size()) {
            const TubeChannel &ch = m_subs.at(cIdx);
            m_activeSingleChannelId = ch.id;
            m_loadMoreChannelBtn->show();
            m_favSubBtn->setEnabled(true);
            m_favSubBtn->setText(ch.favorite ? QStringLiteral("★ Favorited") : QStringLiteral("☆ Favorite"));
            m_unsubTabBtn->setEnabled(true);
            Q_EMIT channelVideosRequested(ch.id, false);
        }
    };
    connect(m_subsList, &QListWidget::currentRowChanged, this, [loadSubRow](int r) {
        loadSubRow(r, false);
    });
    connect(m_subsList, &QListWidget::itemClicked, this, [this, loadSubRow](QListWidgetItem *item) {
        const bool wasOnSearch = m_subsRightStack && m_subsRightStack->currentIndex() != 0;
        if (m_subsRightStack)
            m_subsRightStack->setCurrentIndex(0);
        const int r = m_subsList->row(item);
        const bool force = wasOnSearch || r == kSubRowAllFeed || r == kSubRowFavoritesOnly || m_subTracks.isEmpty();
        loadSubRow(r, force);
    });
    connect(m_subVideosList, &QListWidget::currentRowChanged, this, [this](int r) {
        if (r >= 0 && r < m_subTracks.size())
            updateSelectedTrackPreview(m_subTracks.at(r), m_subTracks, r);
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

    subsLay->addWidget(subsLeftWidget);
    subsLay->addWidget(m_subsRightStack, 1);
    m_tabStack->addWidget(subsPage);

    // -----------------------------------------------------------------------
    // Tab 2: Playlists
    // -----------------------------------------------------------------------
    auto *plPage = new QWidget(mainPage);
    auto *plLay = new QHBoxLayout(plPage);
    plLay->setContentsMargins(0, 0, 0, 0);
    plLay->setSpacing(10);

    auto *plLeftWidget = new QWidget(plPage);
    plLeftWidget->setFixedWidth(264);
    auto *plLeftCol = new QVBoxLayout(plLeftWidget);
    plLeftCol->setContentsMargins(0, 0, 0, 0);
    plLeftCol->setSpacing(6);

    m_playlistInput = new QLineEdit(plLeftWidget);
    m_playlistInput->setPlaceholderText(QStringLiteral("Name or playlist ID..."));
    m_playlistInput->setMinimumHeight(40);
    auto *plBtnRow = new QHBoxLayout();
    plBtnRow->setSpacing(6);
    auto *savePlBtn = new QPushButton(QStringLiteral("+ Save Q"), plLeftWidget);
    auto *importPlBtn = new QPushButton(QStringLiteral("Import ID"), plLeftWidget);
    auto *delPlBtn = new QPushButton(QStringLiteral("Del"), plLeftWidget);
    savePlBtn->setMinimumHeight(40);
    importPlBtn->setMinimumHeight(40);
    delPlBtn->setMinimumHeight(40);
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

    m_playlistsList = new QListWidget(plLeftWidget);
    m_playlistsList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    duoshared::enableTouchScroll(m_playlistsList);

    m_playlistTracksList = makeTrackList(plPage, m_playlistTracksDelegate);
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
    connect(m_playlistTracksList, &QListWidget::currentRowChanged, this, [this](int r) {
        if (r >= 0 && r < m_playlistTracks.size())
            updateSelectedTrackPreview(m_playlistTracks.at(r), m_playlistTracks, r);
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
    plLay->addWidget(plLeftWidget);
    plLay->addWidget(m_playlistTracksList, 1);
    m_tabStack->addWidget(plPage);

    // -----------------------------------------------------------------------
    // Tab 3: Search (Videos | Channels Segmented Toggle!)
    // -----------------------------------------------------------------------
    auto *searchPage = new QWidget(mainPage);
    auto *sLay = new QVBoxLayout(searchPage);
    sLay->setContentsMargins(0, 0, 0, 0);
    sLay->setSpacing(6);

    auto *sToggleRow = new QHBoxLayout();
    sToggleRow->setSpacing(6);
    m_searchVideosModeBtn = new QPushButton(QStringLiteral("Videos"), searchPage);
    m_searchChannelsModeBtn = new QPushButton(QStringLiteral("Channels"), searchPage);
    m_searchVideosModeBtn->setCheckable(true);
    m_searchChannelsModeBtn->setCheckable(true);
    m_searchVideosModeBtn->setChecked(true);
    m_searchVideosModeBtn->setMinimumHeight(36);
    m_searchChannelsModeBtn->setMinimumHeight(36);
    connect(m_searchVideosModeBtn, &QPushButton::clicked, this, [this]() {
        setSearchModeChannels(false);
        Q_EMIT searchModeChanged(false);
    });
    connect(m_searchChannelsModeBtn, &QPushButton::clicked, this, [this]() {
        setSearchModeChannels(true);
        Q_EMIT searchModeChanged(true);
    });
    sToggleRow->addWidget(m_searchVideosModeBtn);
    sToggleRow->addWidget(m_searchChannelsModeBtn);
    sToggleRow->addStretch(1);
    sLay->addLayout(sToggleRow);

    m_searchModeStack = new QStackedWidget(searchPage);
    m_searchList = makeTrackList(searchPage, m_searchDelegate);
    connect(m_searchList, &QListWidget::currentRowChanged, this, [this](int r) {
        if (r >= 0 && r < m_searchTracks.size())
            updateSelectedTrackPreview(m_searchTracks.at(r), m_searchTracks, r);
    });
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
    m_searchModeStack->addWidget(m_searchList);

    m_searchChannelsList = new QListWidget(searchPage);
    m_searchChannelsList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    duoshared::enableTouchScroll(m_searchChannelsList);
    m_searchModeStack->addWidget(m_searchChannelsList);

    sLay->addWidget(m_searchModeStack, 1);
    m_tabStack->addWidget(searchPage);

    // -----------------------------------------------------------------------
    // Tab 4: Queue
    // -----------------------------------------------------------------------
    auto *queuePage = new QWidget(mainPage);
    auto *qLay = new QVBoxLayout(queuePage);
    qLay->setContentsMargins(0, 0, 0, 0);
    qLay->setSpacing(6);
    auto *qBar = new QHBoxLayout();
    auto *qRemBtn = new QPushButton(QStringLiteral("Remove Selected"), queuePage);
    auto *qClearBtn = new QPushButton(QStringLiteral("Clear Queue"), queuePage);
    qRemBtn->setMinimumHeight(38);
    qClearBtn->setMinimumHeight(38);
    connect(qRemBtn, &QPushButton::clicked, this, [this]() {
        const int r = m_queueList->currentRow();
        if (r >= 0 && r < m_queue.size())
            Q_EMIT queueRemoveRequested(r);
    });
    connect(qClearBtn, &QPushButton::clicked, this, &TubeStageWindow::queueClearRequested);
    qBar->addWidget(qRemBtn);
    qBar->addWidget(qClearBtn);
    qBar->addStretch(1);

    m_queueList = makeTrackList(queuePage, m_queueDelegate);
    connect(m_queueList, &QListWidget::currentRowChanged, this, [this](int r) {
        if (r >= 0 && r < m_queue.size())
            updateSelectedTrackPreview(m_queue.at(r), m_queue, r);
    });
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

    // Bottom selected-video bar removed from DSI-1 to maximize video card real estate;
    // keep hidden off-layout so helper methods remain null-safe.
    m_actionPreviewBar = new QFrame(mainPage);
    m_actionPreviewBar->hide();
    m_previewTitleLbl = nullptr;
    m_previewPlayBtn = nullptr;
    m_previewQueueBtn = nullptr;
    m_previewSubBtn = nullptr;
    m_previewFavBtn = nullptr;

    m_rootStack->addWidget(mainPage);

    // Page 1: Interactive Top-Screen OSK Dock Host
    m_oskDockHost = new duoshared::DuoOskDockHost(duoshared::AppId::DuoTube, this);
    m_rootStack->addWidget(m_oskDockHost);

    // Page 2: Edge-to-Edge libmpv2 OpenGLES Video Stage
    m_videoWidget = new TubeVideoWidget(this);
    m_rootStack->addWidget(m_videoWidget);

    m_videoGestures = new duoshared::DuoStageGestureFilter(
        this, m_videoWidget, duoshared::DuoStageGestureFilter::Mode::FullSplit, this);
    m_videoGestures->setAccentColor(tubeAccent);
    m_videoGestures->setEnabledCallback([this]() { return m_swipeGesturesEnabled && isShowingVideo(); });
    connect(m_videoGestures, &duoshared::DuoStageGestureFilter::volumeRequested,
            this, &TubeStageWindow::gestureVolumeRequested);
    connect(m_videoGestures, &duoshared::DuoStageGestureFilter::brightnessChanged,
            this, [this](int pct) {
                if (m_videoBrightSlider) {
                    QSignalBlocker b(m_videoBrightSlider);
                    m_videoBrightSlider->setValue(std::clamp(pct, 1, 100));
                }
                if (m_videoBrightLabel)
                    m_videoBrightLabel->setText(QStringLiteral("%1%").arg(std::clamp(pct, 1, 100)));
                Q_EMIT gestureBrightnessChanged(pct);
            });
    connect(m_videoGestures, &duoshared::DuoStageGestureFilter::surfaceTapped,
            this, &TubeStageWindow::toggleVideoHudOverlay);

    // On-screen translucent Video HUD Overlay (tap video -> Top Brightness slider + quick transport, DuoFin style)
    m_videoHudOverlay = new QFrame(this);
    m_videoHudOverlay->setObjectName(QStringLiteral("VideoHudOverlay"));
    m_videoHudOverlay->setStyleSheet(QStringLiteral(
        "#VideoHudOverlay { background: rgba(10, 14, 24, 218); border: 1px solid rgba(255,255,255,38); border-radius: 16px; }"));
    auto *vhLay = new QHBoxLayout(m_videoHudOverlay);
    vhLay->setContentsMargins(12, 8, 12, 8);
    vhLay->setSpacing(8);

    m_videoHudLibraryBtn = new QPushButton(QStringLiteral("← Library"), m_videoHudOverlay);
    m_videoHudBackBtn = new QPushButton(QStringLiteral("-10s"), m_videoHudOverlay);
    m_videoHudPlayBtn = new QPushButton(QStringLiteral("⏸ Pause"), m_videoHudOverlay);
    m_videoHudPlayBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_videoHudFwdBtn = new QPushButton(QStringLiteral("+10s"), m_videoHudOverlay);
    for (QPushButton *b : {m_videoHudLibraryBtn, m_videoHudBackBtn, m_videoHudPlayBtn, m_videoHudFwdBtn})
        b->setFixedHeight(36);

    auto *vhSunLbl = new QLabel(QStringLiteral("☀"), m_videoHudOverlay);
    vhSunLbl->setStyleSheet(QStringLiteral("font-size: 16px; color: #F8FAFC; background: transparent;"));
    const int initTopBright = duoshared::DuoStageGestureFilter::readTopScreenBrightnessPercent();
    m_videoBrightSlider = new duoshared::TouchSlider(Qt::Horizontal, m_videoHudOverlay);
    m_videoBrightSlider->setRange(1, 100);
    m_videoBrightSlider->setValue(initTopBright);
    m_videoBrightSlider->setMinimumWidth(180);
    m_videoBrightLabel = new QLabel(QStringLiteral("%1%").arg(initTopBright), m_videoHudOverlay);
    m_videoBrightLabel->setStyleSheet(QStringLiteral("color: #CBD5E1; font-weight: bold; min-width: 40px; background: transparent;"));

    m_videoHudHideTimer = new QTimer(this);
    m_videoHudHideTimer->setSingleShot(true);
    m_videoHudHideTimer->setInterval(3600);
    connect(m_videoHudHideTimer, &QTimer::timeout, this, [this]() {
        if (m_videoHudOverlay)
            m_videoHudOverlay->hide();
    });

    connect(m_videoHudLibraryBtn, &QPushButton::clicked, this, [this]() {
        if (m_videoHudOverlay) m_videoHudOverlay->hide();
        Q_EMIT videoHudLibraryRequested();
    });
    connect(m_videoHudBackBtn, &QPushButton::clicked, this, [this]() {
        m_videoHudHideTimer->start();
        Q_EMIT videoHudSeekRelativeRequested(-10.0);
    });
    connect(m_videoHudPlayBtn, &QPushButton::clicked, this, [this]() {
        m_videoHudHideTimer->start();
        Q_EMIT videoHudPlayPauseRequested();
    });
    connect(m_videoHudFwdBtn, &QPushButton::clicked, this, [this]() {
        m_videoHudHideTimer->start();
        Q_EMIT videoHudSeekRelativeRequested(10.0);
    });
    connect(m_videoBrightSlider, &QSlider::valueChanged, this, [this](int val) {
        if (m_videoHudHideTimer) m_videoHudHideTimer->start();
        if (m_videoBrightLabel) m_videoBrightLabel->setText(QStringLiteral("%1%").arg(val));
        duoshared::DuoStageGestureFilter::writeTopScreenBrightnessPercent(val);
        Q_EMIT gestureBrightnessChanged(val);
    });

    vhLay->addWidget(m_videoHudLibraryBtn);
    vhLay->addWidget(m_videoHudBackBtn);
    vhLay->addWidget(m_videoHudPlayBtn);
    vhLay->addWidget(m_videoHudFwdBtn);
    vhLay->addSpacing(8);
    vhLay->addWidget(vhSunLbl);
    vhLay->addWidget(m_videoBrightSlider, 1);
    vhLay->addWidget(m_videoBrightLabel);
    m_videoHudOverlay->hide();

    m_browserGestures = new duoshared::DuoStageGestureFilter(
        this, m_tabStack, duoshared::DuoStageGestureFilter::Mode::EdgeStrips, this);
    m_browserGestures->setAccentColor(tubeAccent);
    m_browserGestures->setEnabledCallback([this]() {
        return m_swipeGesturesEnabled && m_rootStack && m_rootStack->currentIndex() == 0;
    });
    connect(m_browserGestures, &duoshared::DuoStageGestureFilter::volumeRequested,
            this, &TubeStageWindow::gestureVolumeRequested);
    connect(m_browserGestures, &duoshared::DuoStageGestureFilter::brightnessChanged,
            this, &TubeStageWindow::gestureBrightnessChanged);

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

void TubeStageWindow::applyConfig(const TubeConfig &cfg) {
    m_cfg = cfg;
    m_swipeGesturesEnabled = cfg.swipeGesturesEnabled;
    if (m_homeSetupCard)
        m_homeSetupCard->hide();
    if (m_setupIncludeSubsCheck)
        m_setupIncludeSubsCheck->setChecked(cfg.homeIncludeSubscriptions);
    for (QCheckBox *cb : m_setupTopicChecks) {
        if (cb)
            cb->setChecked(cfg.homeTopics.contains(cb->text(), Qt::CaseInsensitive));
    }
    for (TubeTrackDelegate *del : {m_homeDelegate, m_subVideosDelegate, m_playlistTracksDelegate, m_searchDelegate, m_queueDelegate}) {
        if (del)
            del->setShowBadges(cfg.showMetadataBadges);
    }
    setViewMode(cfg.libraryViewMode, false);
    rebuildHomeTopicChips();
}

void TubeStageWindow::rebuildHomeTopicChips() {
    QStringList chips;
    chips.append(QStringLiteral("All"));
    if (m_cfg.homeIncludeSubscriptions || !m_subs.isEmpty())
        chips.append(QStringLiteral("Subscriptions"));
    for (const QString &t : m_cfg.homeTopics) {
        if (!t.trimmed().isEmpty() && !chips.contains(t.trimmed(), Qt::CaseInsensitive))
            chips.append(t.trimmed());
    }
    for (const QString &kw : m_cfg.homeCustomKeywords) {
        if (!kw.trimmed().isEmpty() && !chips.contains(kw.trimmed(), Qt::CaseInsensitive))
            chips.append(kw.trimmed());
    }

    if (!chips.contains(m_activeHomeTopic, Qt::CaseInsensitive))
        m_activeHomeTopic = QStringLiteral("All");

    if (m_topicCombo) {
        QSignalBlocker b(m_topicCombo);
        m_topicCombo->clear();
        m_topicCombo->addItems(chips);
        int selIdx = 0;
        for (int i = 0; i < chips.size(); ++i) {
            if (chips.at(i).compare(m_activeHomeTopic, Qt::CaseInsensitive) == 0) {
                selIdx = i;
                break;
            }
        }
        m_topicCombo->setCurrentIndex(selIdx);
    }
}

void TubeStageWindow::setViewMode(const QString &modeKey, bool notify) {
    const QString norm = normalizeViewMode(modeKey);
    if (norm == QLatin1String("two_col")) m_viewMode = ViewTwoCol;
    else if (norm == QLatin1String("compact")) m_viewMode = ViewCompact;
    else m_viewMode = ViewCards;

    if (m_viewCardsBtn) m_viewCardsBtn->setChecked(m_viewMode == ViewCards);
    if (m_viewTwoColBtn) m_viewTwoColBtn->setChecked(m_viewMode == ViewTwoCol);
    if (m_viewCompactBtn) m_viewCompactBtn->setChecked(m_viewMode == ViewCompact);

    applyViewModeToAllLists();
    if (notify)
        Q_EMIT viewModeChanged(norm);
}

QString TubeStageWindow::currentViewModeKey() const {
    if (m_viewMode == ViewTwoCol) return QStringLiteral("two_col");
    if (m_viewMode == ViewCompact) return QStringLiteral("compact");
    return QStringLiteral("cards");
}

void TubeStageWindow::configureTrackListForViewMode(QListWidget *lw, TubeTrackDelegate *del, bool splitPane) {
    if (!lw || !del)
        return;
    del->setViewMode(m_viewMode, splitPane);
    if (m_viewMode == ViewCompact) {
        del->setCardSize(QSize());
        lw->setViewMode(QListView::ListMode);
        lw->setFlow(QListView::TopToBottom);
        lw->setWrapping(false);
        lw->setSpacing(3);
        lw->setGridSize(QSize());
    } else {
        lw->setViewMode(QListView::IconMode);
        lw->setFlow(QListView::LeftToRight);
        lw->setWrapping(true);
        lw->setResizeMode(QListView::Adjust);
        lw->setMovement(QListView::Static);
        lw->setSpacing(0);

        // Compute exact responsive card width from the actual viewport/window width so cards NEVER
        // clip on the right edge and 4 full columns (2 full rows = 8 cards) fit cleanly on 1200x675 DSI-1!
        const int fallbackWinW = (width() > 300) ? width() : 1200;
        const int fallbackAvail = splitPane ? (fallbackWinW - 264 - 44) : (fallbackWinW - 36);
        const bool sbVisible = lw->verticalScrollBar() && lw->verticalScrollBar()->isVisible();
        const int vpW = (lw->viewport() && lw->viewport()->width() > 240)
                            ? lw->viewport()->width()
                            : fallbackAvail;
        // Always reserve vertical scrollbar width + frame padding so populating 40 items never wraps 4 cols -> 3!
        const int reserve = sbVisible ? 10 : 34;
        const int usableW = std::max(260, vpW - reserve);

        QSize sz;
        if (m_viewMode == ViewCards) {
            const int cols = splitPane ? 3 : 4;
            const int cw = std::clamp(usableW / cols, 220, 300);
            const int ch = splitPane ? 206 : 210;
            sz = QSize(cw, ch);
        } else {
            const int cols = 2;
            const int cw = std::clamp(usableW / cols, 320, 620);
            sz = QSize(cw, 102);
        }
        del->setCardSize(sz);
        lw->setGridSize(sz);
    }
    lw->doItemsLayout();
    lw->viewport()->update();
}

void TubeStageWindow::applyViewModeToAllLists() {
    configureTrackListForViewMode(m_homeList, m_homeDelegate, false);
    configureTrackListForViewMode(m_subVideosList, m_subVideosDelegate, true);
    configureTrackListForViewMode(m_playlistTracksList, m_playlistTracksDelegate, true);
    configureTrackListForViewMode(m_searchList, m_searchDelegate, false);
    configureTrackListForViewMode(m_queueList, m_queueDelegate, false);
}

void TubeStageWindow::applyTheme(duoshared::ThemeMode mode) {
    m_themeMode = mode;
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoTube));
    if (m_header) m_header->setThemeMode(mode);
    if (m_oskDockHost) m_oskDockHost->applyTheme(mode);
    for (TubeTrackDelegate *del : {m_homeDelegate, m_subVideosDelegate, m_playlistTracksDelegate, m_searchDelegate, m_queueDelegate}) {
        if (del)
            del->setThemeMode(mode);
    }
    for (QListWidget *lw : {m_homeList, m_subVideosList, m_playlistTracksList, m_searchList, m_queueList}) {
        if (lw)
            lw->viewport()->update();
    }
}

void TubeStageWindow::updateSubBarForTab(int tabIdx) {
    const bool isHome = (tabIdx == TabHome);
    if (m_topicCombo)
        m_topicCombo->setVisible(isHome);
}

void TubeStageWindow::switchTab(int tabIdx) {
    m_tabStack->setCurrentIndex(tabIdx);
    m_header->setActiveTab(tabIdx);
    updateSubBarForTab(tabIdx);
    if (m_rootStack->currentIndex() != 1)
        m_rootStack->setCurrentIndex(0);
    applyViewModeToAllLists();
    if (tabIdx == TabSubs && !m_subs.isEmpty() && m_subTracks.isEmpty()) {
        if (m_subsRightStack && m_subsRightStack->currentIndex() == 0) {
            const int cur = m_subsList ? m_subsList->currentRow() : kSubRowAllFeed;
            m_lastLoadedSubRow = -1;
            if (cur == kSubRowFavoritesOnly) {
                Q_EMIT subscriptionsFeedRequested(true);
            } else if (cur >= kSubRowChannelOffset && (cur - kSubRowChannelOffset) < m_subs.size()) {
                Q_EMIT channelVideosRequested(m_subs.at(cur - kSubRowChannelOffset).id, false);
            } else {
                if (m_subsList) {
                    QSignalBlocker b(m_subsList);
                    m_subsList->setCurrentRow(kSubRowAllFeed);
                }
                m_lastLoadedSubRow = kSubRowAllFeed;
                Q_EMIT subscriptionsFeedRequested(false);
            }
        }
    }
}

void TubeStageWindow::showVideoStage() {
    if (!m_rootStack)
        return;
    if (m_videoHudOverlay)
        m_videoHudOverlay->hide();
    if (m_rootStack->currentIndex() == 1)
        m_preMirrorIdx = 2;
    else
        m_rootStack->setCurrentIndex(2);
}

void TubeStageWindow::showLibraryStage() {
    if (!m_rootStack)
        return;
    if (m_videoHudOverlay)
        m_videoHudOverlay->hide();
    hideScrubPreview();
    hideNextUpCountdown();
    if (m_rootStack->currentIndex() == 1)
        m_preMirrorIdx = 0;
    else
        m_rootStack->setCurrentIndex(0);
}

void TubeStageWindow::setVideoHudPaused(bool paused) {
    if (m_videoHudPlayBtn)
        m_videoHudPlayBtn->setText(paused ? QStringLiteral("▶ Play") : QStringLiteral("⏸ Pause"));
}

void TubeStageWindow::positionVideoHudOverlay() {
    if (!m_videoHudOverlay)
        return;
    const int hudW = std::clamp(width() - 96, 520, 860);
    const int hudH = 56;
    const int x = std::max(16, (width() - hudW) / 2);
    const int y = std::max(16, height() - hudH - 22);
    m_videoHudOverlay->setGeometry(x, y, hudW, hudH);
}

void TubeStageWindow::toggleVideoHudOverlay() {
    if (!m_videoHudOverlay || !isShowingVideo() || m_hardwareSinkActive)
        return;
    if (m_videoHudOverlay->isVisible()) {
        m_videoHudOverlay->hide();
        if (m_videoHudHideTimer) m_videoHudHideTimer->stop();
        return;
    }
    const int curBright = duoshared::DuoStageGestureFilter::readTopScreenBrightnessPercent();
    if (m_videoBrightSlider) {
        QSignalBlocker b(m_videoBrightSlider);
        m_videoBrightSlider->setValue(curBright);
    }
    if (m_videoBrightLabel)
        m_videoBrightLabel->setText(QStringLiteral("%1%").arg(curBright));
    positionVideoHudOverlay();
    m_videoHudOverlay->show();
    m_videoHudOverlay->raise();
    if (m_videoHudHideTimer)
        m_videoHudHideTimer->start();
}

void TubeStageWindow::enterHardwareSinkMode() {
    hideScrubPreview();
    hideNextUpCountdown();
    if (m_videoWidget)
        m_videoWidget->releaseSurfaceResources();
    m_hardwareSinkActive = true;
    hide();
}

void TubeStageWindow::exitHardwareSinkMode(bool dualScreen) {
    const bool wasSink = m_hardwareSinkActive;
    m_hardwareSinkActive = false;
    showLibraryStage();
    if (wasSink || !isVisible()) {
        if (dualScreen) {
            const auto assign = duoshared::DuoScreenRouter::detectScreens();
            if (assign.topScreen) {
                winId();
                if (auto *wh = windowHandle())
                    wh->setScreen(assign.topScreen);
                setGeometry(assign.topScreen->geometry());
            }
            showFullScreen();
        } else {
            show();
        }
        raise();
    }
}

bool TubeStageWindow::isShowingVideo() const {
    return m_hardwareSinkActive || (m_rootStack && m_rootStack->currentIndex() == 2);
}

void TubeStageWindow::setSwipeGesturesEnabled(bool enabled) {
    m_swipeGesturesEnabled = enabled;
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

QListWidget *TubeStageWindow::activeTrackList() const {
    switch (m_tabStack->currentIndex()) {
    case TabHome: return m_homeList;
    case TabSubs: return (m_focusLeftSplitPane || m_subVideosList->count() == 0) ? m_subsList : m_subVideosList;
    case TabPlaylists: return (m_focusLeftSplitPane || m_playlistTracksList->count() == 0) ? m_playlistsList : m_playlistTracksList;
    case TabSearch: return m_searchChannelsMode ? m_searchChannelsList : m_searchList;
    case TabQueue: return m_queueList;
    default: return nullptr;
    }
}

void TubeStageWindow::moveCursor(int delta) {
    QListWidget *lw = activeTrackList();
    if (!lw || lw->count() == 0)
        return;
    const int cur = std::max(0, lw->currentRow());
    const int next = std::clamp(cur + delta, 0, lw->count() - 1);
    lw->setCurrentRow(next);
}

void TubeStageWindow::activateCursor() {
    QListWidget *lw = activeTrackList();
    if (lw && lw->currentItem())
        Q_EMIT lw->itemActivated(lw->currentItem());
}

void TubeStageWindow::populateTrackList(QListWidget *lw, const QVector<TubeTrack> &tracks, bool showQueueIndex) {
    lw->clear();
    for (int i = 0; i < tracks.size(); ++i) {
        const auto &t = tracks.at(i);
        const QString cid = resolvedChannelId(t);
        const bool isFav = TubeConfigStore::isChannelFavorited(m_subs, cid);
        const QString prefix = showQueueIndex
                                   ? ((i == m_currentQueueIdx) ? QStringLiteral("▶ ") : QStringLiteral("%1. ").arg(i + 1))
                                   : QString();

        auto *it = new QListWidgetItem(t.displayTitle(), lw);
        it->setData(RoleTrackId, t.id);
        it->setData(RoleTitle, t.displayTitle());
        it->setData(RoleArtist, t.artist);
        it->setData(RoleDurationSec, t.durationSeconds);
        it->setData(RoleViews, t.views);
        it->setData(RolePublished, t.publishedText);
        it->setData(RoleIsFavorite, isFav);
        it->setData(RoleIsShort, t.isShort);
        it->setData(RoleQueuePrefix, prefix);

        if (m_artCache.contains(t.id))
            it->setData(RoleThumbnailPixmap, m_artCache.value(t.id));
        else if (m_client && !t.artworkUrl.isEmpty())
            m_client->requestArtwork(t.id, t.artworkUrl);
    }
    if (lw->count() > 0)
        lw->setCurrentRow(0);
}

void TubeStageWindow::refreshFavoriteStarsOnLists() {
    auto refreshList = [this](QListWidget *lw, const QVector<TubeTrack> &tracks) {
        if (!lw) return;
        for (int i = 0; i < tracks.size() && i < lw->count(); ++i) {
            const QString cid = resolvedChannelId(tracks.at(i));
            lw->item(i)->setData(RoleIsFavorite, TubeConfigStore::isChannelFavorited(m_subs, cid));
        }
        lw->viewport()->update();
    };
    refreshList(m_homeList, m_homeTracks);
    refreshList(m_subVideosList, m_subTracks);
    refreshList(m_playlistTracksList, m_playlistTracks);
    refreshList(m_searchList, m_searchTracks);
    refreshList(m_queueList, m_queue);
    refreshActionPreviewButtons();
    if (!m_searchChannels.isEmpty())
        populateChannelSearchList();
    if (!m_subSearchChannels.isEmpty() && m_subChannelSearchList)
        populateChannelListWidget(m_subChannelSearchList, m_subSearchChannels);
}

void TubeStageWindow::updateSelectedTrackPreview(const TubeTrack &t, const QVector<TubeTrack> &ctx, int idx) {
    m_selectedTrack = t;
    m_selectedTrackContext = ctx;
    m_selectedTrackIdx = idx;
    if (m_previewTitleLbl) {
        const QString txt = t.artist.isEmpty()
                                ? t.displayTitle()
                                : QStringLiteral("%1  ·  %2").arg(t.displayTitle(), t.artist);
        m_previewTitleLbl->setText(txt);
    }
    refreshActionPreviewButtons();
    if (m_client && !t.id.isEmpty())
        m_client->prefetchTracks({t}, m_cfg.musicOnlyMode);
}

void TubeStageWindow::refreshActionPreviewButtons() {
    const bool hasTrack = !m_selectedTrack.id.isEmpty();
    if (m_previewPlayBtn) m_previewPlayBtn->setEnabled(hasTrack);
    if (m_previewQueueBtn) m_previewQueueBtn->setEnabled(hasTrack);

    const QString cid = hasTrack ? resolvedChannelId(m_selectedTrack) : QString();
    const bool hasChan = !cid.isEmpty();
    const bool isSub = hasChan && TubeConfigStore::isChannelSubscribed(m_subs, cid);
    const bool isFav = hasChan && TubeConfigStore::isChannelFavorited(m_subs, cid);

    if (m_previewSubBtn) {
        m_previewSubBtn->setEnabled(hasChan);
        m_previewSubBtn->setText(isSub ? QStringLiteral("✓ Subbed") : QStringLiteral("+ Sub"));
    }
    if (m_previewFavBtn) {
        m_previewFavBtn->setEnabled(hasChan);
        m_previewFavBtn->setText(isFav ? QStringLiteral("★ Fav") : QStringLiteral("☆ Fav"));
    }
}

void TubeStageWindow::setSearchModeChannels(bool channelsMode) {
    m_searchChannelsMode = channelsMode;
    if (m_searchVideosModeBtn) m_searchVideosModeBtn->setChecked(!channelsMode);
    if (m_searchChannelsModeBtn) m_searchChannelsModeBtn->setChecked(channelsMode);
    if (m_searchModeStack) m_searchModeStack->setCurrentIndex(channelsMode ? 1 : 0);
}

void TubeStageWindow::setSearchChannels(const QVector<TubeChannel> &channels) {
    m_searchChannels = channels;
    populateChannelSearchList();
    setSearchModeChannels(true);
    if (!isShowingVideo())
        switchTab(TabSearch);
    m_bannerLabel->setText(QStringLiteral("Channel Search: %1 creators").arg(channels.size()));
}

void TubeStageWindow::setSubSearchChannels(const QString &query, const QVector<TubeChannel> &channels) {
    m_subSearchQuery = query;
    m_subSearchChannels = channels;
    if (m_subSearchHeaderLbl) {
        m_subSearchHeaderLbl->setText(
            channels.isEmpty()
                ? QStringLiteral("No channels found for \"%1\"").arg(query)
                : QStringLiteral("Channels matching \"%1\" (%2)").arg(query).arg(channels.size()));
    }
    populateChannelListWidget(m_subChannelSearchList, m_subSearchChannels);
    if (m_subsRightStack)
        m_subsRightStack->setCurrentIndex(1);
    if (!isShowingVideo())
        switchTab(TabSubs);
    m_bannerLabel->setText(QStringLiteral("Subscriptions · Found %1 channels").arg(channels.size()));
}

void TubeStageWindow::clearSubChannelSearch() {
    m_subSearchQuery.clear();
    m_subSearchChannels.clear();
    if (m_subsRightStack)
        m_subsRightStack->setCurrentIndex(0);
    if (!m_subs.isEmpty() && m_subTracks.isEmpty()) {
        m_lastLoadedSubRow = kSubRowAllFeed;
        if (m_subsList) {
            QSignalBlocker b(m_subsList);
            m_subsList->setCurrentRow(kSubRowAllFeed);
        }
        Q_EMIT subscriptionsFeedRequested(false);
    }
}

void TubeStageWindow::populateChannelSearchList() {
    populateChannelListWidget(m_searchChannelsList, m_searchChannels);
}

void TubeStageWindow::populateChannelListWidget(QListWidget *lw, const QVector<TubeChannel> &channels) {
    if (!lw)
        return;
    lw->clear();
    QVector<QPair<QString, QString>> pendingAvatars;
    for (const TubeChannel &ch : channels) {
        auto *item = new QListWidgetItem(lw);
        item->setSizeHint(QSize(0, 68));

        auto *row = new QFrame(lw);
        row->setObjectName(QStringLiteral("CardFrame"));
        auto *rLay = new QHBoxLayout(row);
        rLay->setContentsMargins(10, 6, 10, 6);
        rLay->setSpacing(10);

        auto *ava = new QLabel(row);
        ava->setFixedSize(44, 44);
        const QString artKey = QStringLiteral("ch_") + ch.id;
        ava->setObjectName(artKey);
        if (m_artCache.contains(artKey))
            ava->setPixmap(duoshared::roundedCoverPixmap(m_artCache.value(artKey), 44, 22));
        else {
            ava->setPixmap(duoshared::renderDualScreenAppIconPixmap(44, duoshared::AppId::DuoTube));
            if (m_client && !ch.avatarUrl.isEmpty())
                pendingAvatars.append({artKey, ch.avatarUrl});
        }

        auto *meta = new QVBoxLayout();
        meta->setSpacing(2);
        auto *nameLbl = new QLabel(ch.name, row);
        nameLbl->setObjectName(QStringLiteral("ActionSummary"));
        nameLbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        nameLbl->setMinimumWidth(0);
        QStringList subParts;
        if (!ch.handle.isEmpty()) subParts.append(ch.handle);
        if (!ch.subscriberText.isEmpty()) subParts.append(ch.subscriberText);
        auto *subLbl = new QLabel(subParts.isEmpty() ? ch.id : subParts.join(QStringLiteral(" · ")), row);
        subLbl->setObjectName(QStringLiteral("SecondaryText"));
        subLbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        subLbl->setMinimumWidth(0);
        meta->addWidget(nameLbl);
        meta->addWidget(subLbl);

        const bool isSub = TubeConfigStore::isChannelSubscribed(m_subs, ch.id);
        const bool isFav = TubeConfigStore::isChannelFavorited(m_subs, ch.id);

        auto *subBtn = new QPushButton(isSub ? QStringLiteral("✓ Subbed") : QStringLiteral("+ Sub"), row);
        if (!isSub)
            subBtn->setObjectName(QStringLiteral("PrimaryButton"));
        subBtn->setFixedHeight(36);
        connect(subBtn, &QPushButton::clicked, this, [this, ch]() {
            Q_EMIT channelSubscribeToggleRequested(ch);
        });

        auto *favBtn = new QPushButton(isFav ? QStringLiteral("★ Fav") : QStringLiteral("☆ Fav"), row);
        favBtn->setFixedHeight(36);
        connect(favBtn, &QPushButton::clicked, this, [this, ch]() {
            Q_EMIT channelFavoriteToggleRequested(ch);
        });

        auto *openBtn = new QPushButton(QStringLiteral("Videos"), row);
        openBtn->setFixedHeight(36);
        connect(openBtn, &QPushButton::clicked, this, [this, ch]() {
            if (m_subsRightStack)
                m_subsRightStack->setCurrentIndex(0);
            switchTab(TabSubs);
            Q_EMIT channelVideosRequested(ch.id, false);
        });

        rLay->addWidget(ava);
        rLay->addLayout(meta, 1);
        rLay->addWidget(subBtn);
        rLay->addWidget(favBtn);
        rLay->addWidget(openBtn);
        lw->setItemWidget(item, row);
    }
    if (m_client) {
        for (const auto &req : pendingAvatars)
            m_client->requestArtwork(req.first, req.second);
    }
}

void TubeStageWindow::setTracksForSource(const QString &sourceTag, const QVector<TubeTrack> &tracks) {
    if (sourceTag == QLatin1String("search")) {
        m_searchTracks = tracks;
        populateTrackList(m_searchList, m_searchTracks);
        setSearchModeChannels(false);
        if (!isShowingVideo())
            switchTab(TabSearch);
        m_bannerLabel->setText(QStringLiteral("Search Results: %1 videos").arg(tracks.size()));
    } else if (sourceTag == QLatin1String("playlist")) {
        m_playlistTracks = tracks;
        populateTrackList(m_playlistTracksList, m_playlistTracks);
        m_bannerLabel->setText(QStringLiteral("Playlist: %1 videos").arg(tracks.size()));
    } else if (sourceTag == QLatin1String("channel") || sourceTag == QLatin1String("subs_feed")) {
        m_subTracks = tracks;
        populateTrackList(m_subVideosList, m_subTracks);
        m_bannerLabel->setText(sourceTag == QLatin1String("subs_feed")
                                   ? QStringLiteral("Subscriptions Feed: %1 videos").arg(tracks.size())
                                   : QStringLiteral("Channel Uploads: %1 videos").arg(tracks.size()));
    } else {
        m_homeTracks = tracks;
        populateTrackList(m_homeList, m_homeTracks);
        m_bannerLabel->setText(QStringLiteral("Home (%1): %2 videos").arg(m_activeHomeTopic).arg(tracks.size()));
    }
}

void TubeStageWindow::setRelatedTracks(const QVector<TubeTrack> &related) {
    m_relatedTracks = related;
}

void TubeStageWindow::showRelatedInSearchTab() {
    if (m_relatedTracks.isEmpty()) {
        showToast(QStringLiteral("No related videos loaded yet"), 1800);
        return;
    }
    m_searchTracks = m_relatedTracks;
    populateTrackList(m_searchList, m_searchTracks);
    setSearchModeChannels(false);
    showLibraryStage();
    switchTab(TabSearch);
    m_bannerLabel->setText(QStringLiteral("Related Videos: %1 items").arg(m_relatedTracks.size()));
}

void TubeStageWindow::setPlaylists(const QVector<TubePlaylist> &playlists) {
    m_playlists = playlists;
    m_lastLoadedPlRow = -1;
    m_playlistsList->clear();
    for (const auto &pl : m_playlists) {
        auto *it = new QListWidgetItem(duoshared::placeholderCoverIcon(40, 6),
                                       QStringLiteral("%1 (%2)").arg(pl.name).arg(pl.trackCount),
                                       m_playlistsList);
        it->setSizeHint(QSize(0, 56));
        if (m_client && !pl.thumbnailUrl.isEmpty())
            m_client->requestArtwork(pl.id, pl.thumbnailUrl);
    }
    if (!m_playlists.isEmpty())
        m_playlistsList->setCurrentRow(0);
}

void TubeStageWindow::setSubscriptions(const QVector<TubeChannel> &subs) {
    m_subs = subs;
    TubeConfigStore::sortSubscriptions(m_subs);
    const int prevRow = m_subsList ? m_subsList->currentRow() : -1;
    const bool onSearchPage = m_subsRightStack && m_subsRightStack->currentIndex() == 1;
    m_lastLoadedSubRow = -1;
    {
        QSignalBlocker b(m_subsList);
        m_subsList->clear();

        // Pinned aggregate feed rows at top
        auto *allItem = new QListWidgetItem(QStringLiteral("All Channels (%1)").arg(m_subs.size()), m_subsList);
        allItem->setSizeHint(QSize(0, 46));

        int favCount = 0;
        for (const auto &ch : m_subs) {
            if (ch.favorite) ++favCount;
        }
        auto *favItem = new QListWidgetItem(QStringLiteral("★ Favorites (%1)").arg(favCount), m_subsList);
        favItem->setSizeHint(QSize(0, 46));

        for (const auto &ch : m_subs) {
            const QString label = ch.favorite ? (QStringLiteral("★ ") + ch.name) : ch.name;
            auto *it = new QListWidgetItem(label, m_subsList);
            it->setSizeHint(QSize(0, 46));
        }

        if (!m_subs.isEmpty()) {
            const int target = (prevRow >= 0 && prevRow < m_subsList->count()) ? prevRow : kSubRowAllFeed;
            m_subsList->setCurrentRow(target);
        }
    }

    if (m_subs.isEmpty()) {
        m_subVideosList->clear();
        m_subTracks.clear();
        if (m_favSubBtn) m_favSubBtn->setEnabled(false);
        if (m_unsubTabBtn) m_unsubTabBtn->setEnabled(false);
    } else if (!onSearchPage && m_tabStack && m_tabStack->currentIndex() == TabSubs) {
        const int cur = m_subsList->currentRow();
        m_lastLoadedSubRow = cur;
        if (cur == kSubRowFavoritesOnly) {
            Q_EMIT subscriptionsFeedRequested(true);
        } else if (cur >= kSubRowChannelOffset && (cur - kSubRowChannelOffset) < m_subs.size()) {
            const TubeChannel &ch = m_subs.at(cur - kSubRowChannelOffset);
            m_activeSingleChannelId = ch.id;
            if (m_loadMoreChannelBtn) m_loadMoreChannelBtn->show();
            if (m_favSubBtn) {
                m_favSubBtn->setEnabled(true);
                m_favSubBtn->setText(ch.favorite ? QStringLiteral("★ Favorited") : QStringLiteral("☆ Favorite"));
            }
            if (m_unsubTabBtn) m_unsubTabBtn->setEnabled(true);
            Q_EMIT channelVideosRequested(ch.id, false);
        } else {
            m_activeSingleChannelId.clear();
            if (m_loadMoreChannelBtn) m_loadMoreChannelBtn->hide();
            if (m_favSubBtn) m_favSubBtn->setEnabled(false);
            if (m_unsubTabBtn) m_unsubTabBtn->setEnabled(false);
            Q_EMIT subscriptionsFeedRequested(false);
        }
    } else if (onSearchPage) {
        // Keep inline channel search visible while refreshing its +Sub/★Fav button labels
        // and invalidate cached aggregate feed so clicking All Channels / Back reloads immediately.
        m_subTracks.clear();
        populateChannelListWidget(m_subChannelSearchList, m_subSearchChannels);
    }

    rebuildHomeTopicChips();
    refreshFavoriteStarsOnLists();
}

void TubeStageWindow::setQueue(const QVector<TubeTrack> &queue, int currentIdx) {
    m_queue = queue;
    m_currentQueueIdx = currentIdx;
    populateTrackList(m_queueList, m_queue, true);
    if (m_currentQueueIdx >= 0 && m_currentQueueIdx < m_queueList->count())
        m_queueList->setCurrentRow(m_currentQueueIdx);
}

void TubeStageWindow::closeEvent(QCloseEvent *event) {
    Q_EMIT windowClosing();
    QWidget::closeEvent(event);
}

void TubeStageWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    applyViewModeToAllLists();
    positionVideoHudOverlay();
}

void TubeStageWindow::setStatusMessage(const QString &msg) {
    if (m_bannerLabel)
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
    if (m_toastPill)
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
    m_artCache.insert(cacheKey, pixmap);
    auto updateList = [&](QListWidget *lw, const QVector<TubeTrack> &tracks) {
        if (!lw) return;
        for (int i = 0; i < tracks.size() && i < lw->count(); ++i) {
            if (tracks.at(i).id == cacheKey) {
                lw->item(i)->setData(RoleThumbnailPixmap, pixmap);
                lw->viewport()->update();
            }
        }
    };
    updateList(m_homeList, m_homeTracks);
    updateList(m_subVideosList, m_subTracks);
    updateList(m_playlistTracksList, m_playlistTracks);
    updateList(m_searchList, m_searchTracks);
    updateList(m_queueList, m_queue);

    const QIcon plIcon(duoshared::roundedCoverPixmap(pixmap, 40, 6));
    for (int i = 0; i < m_playlists.size() && i < m_playlistsList->count(); ++i) {
        if (m_playlists.at(i).id == cacheKey)
            m_playlistsList->item(i)->setIcon(plIcon);
    }
    if (cacheKey.startsWith(QLatin1String("ch_"))) {
        const QPixmap rounded = duoshared::roundedCoverPixmap(pixmap, 44, 22);
        auto patchAvatars = [&](QListWidget *lw) {
            if (!lw) return;
            for (int i = 0; i < lw->count(); ++i) {
                if (QWidget *w = lw->itemWidget(lw->item(i))) {
                    if (auto *ava = w->findChild<QLabel *>(cacheKey))
                        ava->setPixmap(rounded);
                }
            }
        };
        patchAvatars(m_searchChannelsList);
        patchAvatars(m_subChannelSearchList);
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
// TubeDeckWindow (Bottom Screen DP-1 800x520 — Decluttered Mini Player + 2-Col Settings Hub)
// ---------------------------------------------------------------------------

TubeDeckWindow::TubeDeckWindow(TubeClient *client, TubeStageWindow *stage, QWidget *parent)
    : QWidget(parent), m_client(client), m_stage(stage) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoTube Player"));

    m_cfg = m_client ? m_client->config() : TubeConfigStore::loadConfig();
    m_subs = TubeConfigStore::loadSubscriptions();
    m_playlists = TubeConfigStore::loadPlaylists();

    // Read live OS system volume so DuoTube stays 100% unified with PipeWire/WirePlumber
    // while keeping internal libmpv2 / GStreamer audio pipelines at 100% unity!
    m_cfg.volume = duoshared::SystemAudio::readVolumePercent(m_cfg.volume);

    m_audio = new duoshared::DuoMpvAudio(this);
    m_audio->setVolume(100);
    m_video = m_stage ? m_stage->videoWidget() : nullptr;
    if (m_video) {
        m_video->setVolume(100);
        m_video->setHwdec(m_cfg.hwdecMode);
    }
    m_sink = new TubeSinkClient(this);

#ifdef __linux__
    CPU_ZERO(&m_savedCpuSet);
    if (::sched_getaffinity(0, sizeof(m_savedCpuSet), &m_savedCpuSet) == 0)
        m_hasSavedCpuSet = true;
#endif

    buildUi();
    syncSettingsUiFromConfig();
    applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));
    updateModeUiState();

    if (qApp) {
        qApp->installEventFilter(this);
        connect(qApp, &QCoreApplication::aboutToQuit, this, [this]() {
            if (m_sink)
                m_sink->shutdown();
            setLittleCoreAffinity(false);
        });
    }

    m_deckIdleFreezeTimer = new QTimer(this);
    m_deckIdleFreezeTimer->setSingleShot(true);
    m_deckIdleFreezeTimer->setInterval(m_idleFreezeTimeoutMs);
    connect(m_deckIdleFreezeTimer, &QTimer::timeout, this, &TubeDeckWindow::enterDeckFrozenState);

    m_sponsorWakeTimer = new QTimer(this);
    m_sponsorWakeTimer->setSingleShot(true);
    connect(m_sponsorWakeTimer, &QTimer::timeout, this, [this]() {
        if (!m_mediaLoaded || !m_cfg.sponsorBlockEnabled)
            return;
        if (m_usingHardwareSink && m_sink && m_deckFrozen) {
            // Wake sink briefly to receive exact STATE and skip the SponsorBlock segment, then re-freeze
            exitDeckFrozenState();
            scheduleDeckIdleFreeze();
        }
        checkSponsorSegmentsAt(m_playingVideo, activePosition());
    });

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
    for (QLineEdit *le : {m_searchEdit, m_cfgCustomKeywordsEdit, m_cfgRegionEdit,
                          m_cfgServerUrlEdit, m_cfgPoTokenEdit, m_cfgCookiesEdit}) {
        if (le)
            connect(le, &QLineEdit::textChanged, this, [this]() { syncOskUiState(); });
    }
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable()) {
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

    m_volWriteTimer = new QTimer(this);
    m_volWriteTimer->setSingleShot(true);
    m_volWriteTimer->setInterval(35);
    connect(m_volWriteTimer, &QTimer::timeout, this, [this]() {
        if (m_pendingSysVol >= 0) {
            const int v = m_pendingSysVol;
            m_pendingSysVol = -1;
            duoshared::SystemAudio::writeVolumePercent(v, false);
        }
    });

    m_sysVolSyncTimer = new QTimer(this);
    m_sysVolSyncTimer->setInterval(1500);
    connect(m_sysVolSyncTimer, &QTimer::timeout, this, [this]() {
        if (!m_deckFrozen && isVisible() && (!m_volSlider || !m_volSlider->isSliderDown()))
            syncVolumeFromSystem();
    });
    m_sysVolSyncTimer->start();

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

    if (m_sink) {
        connect(m_sink, &TubeSinkClient::positionChanged, this, [this](double sec) {
            if (m_usingHardwareSink)
                onPlaybackPositionTick(true, sec);
        });
        connect(m_sink, &TubeSinkClient::durationChanged, this, [this](double dur) {
            if (m_usingHardwareSink)
                onPlaybackDurationTick(true, dur);
        });
        connect(m_sink, &TubeSinkClient::pauseChanged, this, [this](bool paused) {
            if (m_usingHardwareSink)
                onPlaybackPauseTick(true, paused);
        });
        connect(m_sink, &TubeSinkClient::telemetryChanged, this, [this]() {
            if (m_usingHardwareSink)
                updateVideoTelemetryLabel();
        });
        connect(m_sink, &TubeSinkClient::playbackEnded, this, [this]() {
            if (m_usingHardwareSink)
                onPlaybackEndTick(true);
        });
        connect(m_sink, &TubeSinkClient::playbackError, this, [this](const QString &code, const QString &msg) {
            if (m_usingHardwareSink && code != QLatin1String("UNSUPPORTED_CODEC") && code != QLatin1String("LOAD_FAILED"))
                m_statusLabel->setText(QStringLiteral("Sink error: %1").arg(msg));
        });
        connect(m_sink, &TubeSinkClient::fallbackRequired, this, [this](const QString &reason) {
            if (m_usingHardwareSink)
                fallbackFromHardwareSinkToMpv(reason);
        });
    }

    if (m_video) {
        connect(m_video, &TubeVideoWidget::positionChanged, this,
                [this](double sec) { onPlaybackPositionTick(true, sec); });
        connect(m_video, &TubeVideoWidget::durationChanged, this,
                [this](double dur) { onPlaybackDurationTick(true, dur); });
        connect(m_video, &TubeVideoWidget::pauseChanged, this,
                [this](bool paused) { onPlaybackPauseTick(true, paused); });
        connect(m_video, &TubeVideoWidget::videoSizeChanged, this, [this](int, int) {
            updateVideoTelemetryLabel();
        });
        connect(m_video, &TubeVideoWidget::telemetryChanged, this, [this]() {
            updateVideoTelemetryLabel();
        });
        connect(m_video, &TubeVideoWidget::playbackEnded, this,
                [this]() { onPlaybackEndTick(true); });
        connect(m_video, &TubeVideoWidget::playbackError, this, [this](const QString &msg) {
            if (!m_playingVideo)
                return;
            // Automatic silent yt-dlp fallback if InnerTube IOS direct URL hits HTTP 403/expiry
            // (allow up to 20s / before 2s played so FFmpeg reconnect attempts never miss the fallback!)
            if (m_lastResolvedWasInnerTube && !m_retriedViaYtDlp &&
                ((m_playStartClock.isValid() && m_playStartClock.elapsed() < 20000) || activePosition() < 2.0) &&
                m_queueIdx >= 0 && m_queueIdx < m_queue.size() && m_client) {
                m_retriedViaYtDlp = true;
                m_statusLabel->setText(QStringLiteral("Switching to fallback extractor…"));
                m_client->resolveStream(m_queue.at(m_queueIdx), m_cfg.musicOnlyMode, true);
                return;
            }
            m_statusLabel->setText(QStringLiteral("Video error: %1").arg(msg));
        });
    }

    if (m_client) {
        connect(m_client, &TubeClient::serverProbed, this, &TubeDeckWindow::onServerProbed);
        connect(m_client, &TubeClient::upstreamStatusReady, this, &TubeDeckWindow::onUpstreamStatusReady);
        connect(m_client, &TubeClient::upstreamUpdateFinished, this, &TubeDeckWindow::onUpstreamUpdateFinished);
        connect(m_client, &TubeClient::tracksLoaded, this, &TubeDeckWindow::onTracksLoaded);
        connect(m_client, &TubeClient::channelsLoaded, this, &TubeDeckWindow::onChannelsLoaded);
        connect(m_client, &TubeClient::channelResolved, this, &TubeDeckWindow::onChannelResolved);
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
        connect(m_client, &TubeClient::videoExtrasLoaded, this, &TubeDeckWindow::onVideoExtrasLoaded);
        connect(m_client, &TubeClient::sponsorSegmentsLoaded, this, &TubeDeckWindow::onSponsorSegmentsLoaded);
        connect(m_client, &TubeClient::artworkReady, this, &TubeDeckWindow::onArtworkReady);
    }

    if (m_stage) {
        connect(m_stage, &TubeStageWindow::trackPlayRequested, this,
                [this](const TubeTrack &, const QVector<TubeTrack> &ctx, int idx) { playQueue(ctx, idx); });
        connect(m_stage, &TubeStageWindow::trackAppendQueueRequested, this, [this](const TubeTrack &t) {
            m_queue.append(t);
            if (m_queueIdx < 0)
                m_queueIdx = 0;
            TubeConfigStore::saveQueue(m_queue, m_queueIdx);
            if (m_stage) {
                m_stage->setQueue(m_queue, m_queueIdx);
                m_stage->showToast(QStringLiteral("Added to Queue: %1").arg(t.displayTitle()), 1800);
            }
        });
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
                stopPlayback();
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
            stopPlayback();
            if (m_stage)
                m_stage->setQueue({}, -1);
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
            if (m_client) m_client->fetchPlaylistTracks(id, true);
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
        connect(m_stage, &TubeStageWindow::channelVideosRequested, this, [this](const QString &cid, bool forceInnerTube) {
            if (m_stage) m_stage->setLoading(true, QStringLiteral("Loading channel uploads..."));
            if (m_client) m_client->fetchChannelVideos(cid, forceInnerTube);
        });
        connect(m_stage, &TubeStageWindow::subscriptionsFeedRequested, this, [this](bool favoritesOnly) {
            QVector<TubeChannel> target;
            for (const auto &ch : m_subs) {
                if (!favoritesOnly || ch.favorite)
                    target.append(ch);
            }
            if (target.isEmpty()) {
                if (m_stage) m_stage->setTracksForSource(QStringLiteral("subs_feed"), {});
                return;
            }
            if (m_stage) {
                m_stage->setLoading(true, favoritesOnly ? QStringLiteral("Loading favorite channels...")
                                                        : QStringLiteral("Loading subscriptions feed..."));
            }
            if (m_client) m_client->fetchSubscriptionsFeed(target, QStringLiteral("subs_feed"));
        });
        connect(m_stage, &TubeStageWindow::addChannelHandleRequested, this, [this](const QString &raw) {
            if (m_stage) m_stage->setLoading(true, QStringLiteral("Resolving channel %1...").arg(raw));
            if (m_client) m_client->resolveChannelHandle(raw);
        });
        connect(m_stage, &TubeStageWindow::channelSearchInSubsRequested, this, [this](const QString &query) {
            const QString q = query.trimmed();
            if (q.isEmpty() || !m_client)
                return;
            duoshared::DuoOskWatcher::hideOsk();
            m_subInlineSearchPending = true;
            m_subInlineSearchQuery = q;
            if (m_loadingBar) m_loadingBar->show();
            if (m_stage) m_stage->setLoading(true, QStringLiteral("Searching channels for \"%1\"...").arg(q));
            m_client->searchChannels(q);
        });
        connect(m_stage, &TubeStageWindow::channelSubscribeToggleRequested, this, &TubeDeckWindow::toggleSubscribeChannel);
        connect(m_stage, &TubeStageWindow::channelFavoriteToggleRequested, this, &TubeDeckWindow::toggleFavoriteChannel);
        connect(m_stage, &TubeStageWindow::unsubscribeRequested, this, [this](const QString &cid) {
            for (int i = 0; i < m_subs.size(); ++i) {
                if (m_subs[i].id == cid) {
                    m_subs.removeAt(i);
                    break;
                }
            }
            TubeConfigStore::saveSubscriptions(m_subs);
            if (m_stage) m_stage->setSubscriptions(m_subs);
            updateSubscribeAndFavoriteButtons();
        });
        connect(m_stage, &TubeStageWindow::homeTopicSelected, this, [this](const QString &topic) {
            m_activeHomeTopic = topic;
            refreshHomeFeed();
        });
        connect(m_stage, &TubeStageWindow::homeSetupSaved, this, [this](const QStringList &topics, bool includeSubs) {
            m_cfg.homeConfigured = true;
            m_cfg.homeTopics = topics;
            m_cfg.homeIncludeSubscriptions = includeSubs;
            TubeConfigStore::saveConfig(m_cfg);
            if (m_client) m_client->setConfig(m_cfg);
            if (m_stage) m_stage->applyConfig(m_cfg);
            syncSettingsUiFromConfig();
            m_activeHomeTopic = QStringLiteral("All");
            refreshHomeFeed();
        });
        connect(m_stage, &TubeStageWindow::homeSetupDismissed, this, [this]() {
            m_cfg.homeConfigured = true;
            TubeConfigStore::saveConfig(m_cfg);
            if (m_client) m_client->setConfig(m_cfg);
        });
        connect(m_stage, &TubeStageWindow::viewModeChanged, this, [this](const QString &modeKey) {
            m_cfg.libraryViewMode = normalizeViewMode(modeKey);
            TubeConfigStore::saveConfig(m_cfg);
            if (m_cfgViewModeCombo) {
                QSignalBlocker b(m_cfgViewModeCombo);
                m_cfgViewModeCombo->setCurrentIndex(viewModeComboIndex(m_cfg.libraryViewMode));
            }
        });
        connect(m_stage, &TubeStageWindow::searchModeChanged, this, [this](bool channelsMode) {
            if (m_searchModeBtn) {
                QSignalBlocker b(m_searchModeBtn);
                m_searchModeBtn->setChecked(channelsMode);
                m_searchModeBtn->setText(channelsMode ? QStringLiteral("Channels") : QStringLiteral("Videos"));
            }
            const QString q = m_searchEdit ? m_searchEdit->text().trimmed() : QString();
            if (!q.isEmpty() && m_client) {
                m_subInlineSearchPending = false;
                if (m_loadingBar) m_loadingBar->show();
                if (m_stage) m_stage->setLoading(true, channelsMode ? QStringLiteral("Searching channels...")
                                                                    : QStringLiteral("Searching videos..."));
                if (channelsMode)
                    m_client->searchChannels(q);
                else
                    m_client->searchTracks(q);
            }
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
        connect(m_stage, &TubeStageWindow::gestureVolumeRequested, this, [this](int pct) {
            if (m_volSlider)
                m_volSlider->setValue(std::clamp(pct, 0, duoshared::SystemAudio::kBoostMaxPercent));
        });
        connect(m_stage, &TubeStageWindow::videoHudPlayPauseRequested, this, [this]() {
            toggleActivePause();
        });
        connect(m_stage, &TubeStageWindow::videoHudSeekRelativeRequested, this, [this](double deltaSec) {
            seekActive(activePosition() + deltaSec);
        });
        connect(m_stage, &TubeStageWindow::videoHudLibraryRequested, this, [this]() {
            if (m_stage) {
                m_stage->showLibraryStage();
                updateModeUiState();
            }
        });
        if (auto *gf = m_stage->videoGestureFilter()) {
            gf->setVolumeGetter([this]() { return duoshared::SystemAudio::readVolumePercent(m_cfg.volume); });
        }
        connect(m_stage, &TubeStageWindow::themeToggleRequested, this, [this]() {
            const auto next = duoshared::toggleThemeMode(duoshared::parseThemeMode(m_cfg.themeMode));
            m_cfg.themeMode = duoshared::themeModeKey(next);
            TubeConfigStore::saveConfig(m_cfg);
            applyTheme(next);
            if (m_cfgThemeCombo) {
                QSignalBlocker b(m_cfgThemeCombo);
                m_cfgThemeCombo->setCurrentIndex(next == duoshared::ThemeMode::SoftDark ? 1 : 0);
            }
        });
        connect(m_stage, &TubeStageWindow::quitRequested, this, &TubeDeckWindow::quitRequested);

        m_stage->setSubscriptions(m_subs);
        m_stage->setPlaylists(m_playlists);
    }
}

TubeDeckWindow::~TubeDeckWindow() {
    if (qApp)
        qApp->removeEventFilter(this);
    if (m_deckIdleFreezeTimer)
        m_deckIdleFreezeTimer->stop();
    if (m_sponsorWakeTimer)
        m_sponsorWakeTimer->stop();
    if (m_sink)
        m_sink->shutdown();
    setLittleCoreAffinity(false);
}

void TubeDeckWindow::setIdleFreezeTimeoutMs(int ms) {
    m_idleFreezeTimeoutMs = std::max(50, ms);
    if (m_deckIdleFreezeTimer)
        m_deckIdleFreezeTimer->setInterval(m_idleFreezeTimeoutMs);
}

bool TubeDeckWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event) {
        bool userEvent = false;
        switch (event->type()) {
        case QEvent::TouchBegin:
        case QEvent::TouchUpdate:
        case QEvent::TouchEnd:
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonRelease:
        case QEvent::Wheel:
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
            userEvent = true;
            break;
        case QEvent::MouseMove: {
            auto *me = static_cast<QMouseEvent *>(event);
            userEvent = (me->buttons() != Qt::NoButton);
            break;
        }
        default:
            break;
        }
        if (userEvent) {
            if (auto *w = qobject_cast<QWidget *>(watched)) {
                if (w == this || isAncestorOf(w))
                    noteUserDeckInteraction();
            } else if (watched == windowHandle()) {
                noteUserDeckInteraction();
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void TubeDeckWindow::closeEvent(QCloseEvent *event) {
    if (m_stage && m_stage->isDeckDocked())
        m_stage->undockInteractiveDeck(m_outerLayout, this);
    if (m_dimOverlay)
        m_dimOverlay->restoreBacklightIfDimmed();
    stopPlayback();
    if (m_sink)
        m_sink->shutdown();
    setLittleCoreAffinity(false);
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
    m_rootStack->addWidget(createPlayerPage());      // Page 0: Decluttered Mini Player Deck
    m_rootStack->addWidget(createSettingsHubPage()); // Page 1: 2-Column Grouped Settings Hub
    m_rootStack->setCurrentIndex(0);
    m_outerLayout->addWidget(m_rootStack, 1);

    m_dimOverlay = new duoshared::CinemaDimOverlay(this);
    m_dimOverlay->setAccentColor(duoshared::appBrand(duoshared::AppId::DuoTube).accentHex);
    m_dimOverlay->setHoldToUnlock(m_cfg.dimHoldToUnlock);
    m_dimOverlay->setDimBottomBacklight(m_cfg.dimBottomBacklight);
    m_dimOverlay->hide();
    connect(m_dimOverlay, &duoshared::CinemaDimOverlay::wakeRequested, this, [this]() {
        if (m_dimOverlay)
            m_dimOverlay->hide();
        scheduleDeckIdleFreeze();
    });
}

// ---------------------------------------------------------------------------
// Page 0: Decluttered 4-Row Mini Player Deck (DP-1 800x520)
// ---------------------------------------------------------------------------

QWidget *TubeDeckWindow::createPlayerPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(12, 8, 12, 8);
    lay->setSpacing(6);

    // Row 1: Compact Search + Library/Video + Settings (NO theme/server/quality clutter!)
    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(6);

    m_searchEdit = new QLineEdit(page);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search videos or channels..."));
    m_searchEdit->setMinimumHeight(42);
    auto submitSearch = [this]() {
        duoshared::DuoOskWatcher::hideOsk();
        const QString q = m_searchEdit->text().trimmed();
        if (q.isEmpty() || !m_client)
            return;
        if (m_usingHardwareSink)
            stopHardwareSinkAndRestoreStage();
        if (m_loadingBar) m_loadingBar->show();
        m_subInlineSearchPending = false;
        const bool chanMode = (m_searchModeBtn && m_searchModeBtn->isChecked()) ||
                              (m_stage && m_stage->isSearchModeChannels());
        if (m_stage) {
            m_stage->setSearchModeChannels(chanMode);
            m_stage->showLibraryStage();
            m_stage->switchTab(TubeStageWindow::TabSearch);
            m_stage->setLoading(true, chanMode ? QStringLiteral("Searching channels...")
                                               : QStringLiteral("Searching videos..."));
        }
        if (chanMode)
            m_client->searchChannels(q);
        else
            m_client->searchTracks(q);
    };
    connect(m_searchEdit, &QLineEdit::returnPressed, this, submitSearch);

    m_searchModeBtn = new QPushButton(QStringLiteral("Videos"), page);
    m_searchModeBtn->setCheckable(true);
    m_searchModeBtn->setChecked(false);
    m_searchModeBtn->setMinimumHeight(42);
    connect(m_searchModeBtn, &QPushButton::toggled, this, [this](bool chanMode) {
        m_searchModeBtn->setText(chanMode ? QStringLiteral("Channels") : QStringLiteral("Videos"));
        if (m_stage)
            m_stage->setSearchModeChannels(chanMode);
    });

    m_searchBtn = new QPushButton(QStringLiteral("Search"), page);
    m_searchBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_searchBtn->setMinimumHeight(42);
    connect(m_searchBtn, &QPushButton::clicked, this, submitSearch);

    m_playerOskBtn = new QPushButton(QStringLiteral("⌨"), page);
    m_playerOskBtn->setMinimumSize(44, 42);
    connect(m_playerOskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_searchEdit;
        m_searchEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    m_stageToggleBtn = new QPushButton(QStringLiteral("Library"), page);
    m_stageToggleBtn->setMinimumHeight(42);
    connect(m_stageToggleBtn, &QPushButton::clicked, this, [this]() {
        if (!m_stage || m_stage->isDeckDocked())
            return;
        if (m_usingHardwareSink && m_sinkVideoVisible) {
            // Rec #4: Cleanly STOP duotube-sink and instantaneously re-show TubeStageWindow on DSI-1
            stopHardwareSinkAndRestoreStage();
            return;
        }
        if (m_stage->isShowingVideo()) {
            m_stage->showLibraryStage();
            m_stageToggleBtn->setText(QStringLiteral("Video"));
        } else if (m_playingVideo) {
            m_stage->showVideoStage();
            m_stageToggleBtn->setText(QStringLiteral("Library"));
        } else {
            m_stage->switchTab(TubeStageWindow::TabHome);
        }
    });

    m_settingsOpenBtn = new QPushButton(QStringLiteral("⚙"), page);
    m_settingsOpenBtn->setToolTip(QStringLiteral("Settings"));
    m_settingsOpenBtn->setMinimumSize(44, 42);
    connect(m_settingsOpenBtn, &QPushButton::clicked, this, [this]() {
        // NEVER stops active playback!
        openSettingsHub(0);
    });

    topRow->addWidget(m_searchEdit, 1);
    topRow->addWidget(m_searchModeBtn);
    topRow->addWidget(m_searchBtn);
    topRow->addWidget(m_playerOskBtn);
    topRow->addWidget(m_stageToggleBtn);
    topRow->addWidget(m_settingsOpenBtn);
    lay->addLayout(topRow);

    m_loadingBar = duoshared::createLoadingBar(page);
    lay->addWidget(m_loadingBar);

    // Row 2: Now Playing Hero Card (16:9 thumb + Title + Channel + +Sub / ★Fav + Active tools)
    auto *playerCard = new QFrame(page);
    playerCard->setObjectName(QStringLiteral("CardFrame"));
    auto *pcLay = new QHBoxLayout(playerCard);
    pcLay->setContentsMargins(12, 10, 12, 10);
    pcLay->setSpacing(12);

    m_artLabel = new QLabel(playerCard);
    m_artLabel->setFixedSize(kDeckThumbW, kDeckThumbH);
    m_artLabel->setAlignment(Qt::AlignCenter);
    m_artLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(72, duoshared::AppId::DuoTube));
    pcLay->addWidget(m_artLabel);

    auto *metaCol = new QVBoxLayout();
    metaCol->setSpacing(4);
    m_titleLabel = new QLabel(QStringLiteral("Ready"), playerCard);
    m_titleLabel->setObjectName(QStringLiteral("PlayTitle"));
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setMaximumHeight(46);
    m_titleLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_titleLabel->setMinimumWidth(0);

    auto *chanRow = new QHBoxLayout();
    chanRow->setSpacing(6);
    m_artistLabel = new QLabel(QStringLiteral("Select a video from Top Screen"), playerCard);
    m_artistLabel->setObjectName(QStringLiteral("AccentText"));
    m_artistLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_artistLabel->setMinimumWidth(0);
    m_subscribeBtn = new QPushButton(QStringLiteral("+ Sub"), playerCard);
    m_subscribeBtn->setMinimumHeight(36);
    m_subscribeBtn->setEnabled(false);
    connect(m_subscribeBtn, &QPushButton::clicked, this, &TubeDeckWindow::onToggleSubscribe);

    m_favoriteBtn = new QPushButton(QStringLiteral("☆ Fav"), playerCard);
    m_favoriteBtn->setMinimumHeight(36);
    m_favoriteBtn->setEnabled(false);
    connect(m_favoriteBtn, &QPushButton::clicked, this, &TubeDeckWindow::onToggleFavorite);

    chanRow->addWidget(m_artistLabel, 1);
    chanRow->addWidget(m_subscribeBtn);
    chanRow->addWidget(m_favoriteBtn);

    auto *toolsRow = new QHBoxLayout();
    toolsRow->setSpacing(6);
    m_statusLabel = new QLabel(QStringLiteral("Ready"), playerCard);
    m_statusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_statusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_statusLabel->setMinimumWidth(0);

    m_speedBtn = new QPushButton(QStringLiteral("1.0x"), playerCard);
    m_speedBtn->setMinimumHeight(36);
    connect(m_speedBtn, &QPushButton::clicked, this, [this]() {
        double next = 1.0;
        if (m_playbackSpeed < 1.15) next = 1.25;
        else if (m_playbackSpeed < 1.40) next = 1.5;
        else if (m_playbackSpeed < 1.85) next = 2.0;
        else next = 1.0;
        setActiveSpeed(next);
    });

    m_chapterCombo = new QComboBox(playerCard);
    m_chapterCombo->setMinimumHeight(36);
    m_chapterCombo->setMaximumWidth(140);
    duoshared::enableTouchCombo(m_chapterCombo);
    m_chapterCombo->hide();
    connect(m_chapterCombo, qOverload<int>(&QComboBox::activated), this, [this](int idx) {
        if (idx >= 0 && idx < m_chapters.size())
            seekActive(m_chapters.at(idx).startSeconds);
    });

    m_queueQuickBtn = new QPushButton(QStringLiteral("Queue"), playerCard);
    m_queueQuickBtn->setMinimumHeight(36);
    connect(m_queueQuickBtn, &QPushButton::clicked, this, [this]() {
        if (m_usingHardwareSink)
            stopHardwareSinkAndRestoreStage();
        if (m_stage) {
            m_stage->showLibraryStage();
            m_stage->switchTab(TubeStageWindow::TabQueue);
            updateModeUiState();
        }
    });

    m_relatedQuickBtn = new QPushButton(QStringLiteral("Related"), playerCard);
    m_relatedQuickBtn->setMinimumHeight(36);
    connect(m_relatedQuickBtn, &QPushButton::clicked, this, [this]() {
        if (m_usingHardwareSink)
            stopHardwareSinkAndRestoreStage();
        if (m_stage) {
            m_stage->showRelatedInSearchTab();
            updateModeUiState();
        }
    });

    toolsRow->addWidget(m_statusLabel, 1);
    toolsRow->addWidget(m_speedBtn);
    toolsRow->addWidget(m_chapterCombo);
    toolsRow->addWidget(m_queueQuickBtn);
    toolsRow->addWidget(m_relatedQuickBtn);

    metaCol->addWidget(m_titleLabel);
    metaCol->addLayout(chanRow);
    metaCol->addLayout(toolsRow);
    pcLay->addLayout(metaCol, 1);
    lay->addWidget(playerCard, 1);

    // Row 3: Timeline Seek Bar + Ergonomic Transport (-10s | Prev | Play/Pause | Next | +10s | Stop)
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
        scheduleDeckIdleFreeze();
    });
    seekRow->addWidget(m_posLabel);
    seekRow->addWidget(m_seekSlider, 1);
    seekRow->addWidget(m_durLabel);
    lay->addLayout(seekRow);

    auto *transRow = new QHBoxLayout();
    transRow->setSpacing(6);

    m_seekBackBtn = new QPushButton(QStringLiteral("-10s"), page);
    m_seekBackBtn->setObjectName(QStringLiteral("TransportButton"));
    m_seekBackBtn->setMinimumHeight(54);
    connect(m_seekBackBtn, &QPushButton::clicked, this, [this]() {
        seekActive(std::max(0.0, activePosition() - 10.0));
    });

    m_prevBtn = new QPushButton(QStringLiteral("⏮ Prev"), page);
    m_prevBtn->setObjectName(QStringLiteral("TransportButton"));
    m_prevBtn->setMinimumHeight(54);
    connect(m_prevBtn, &QPushButton::clicked, this, [this]() { stepQueue(-1); });

    m_playPauseBtn = new QPushButton(page);
    m_playPauseBtn->setObjectName(QStringLiteral("TransportPlayButton"));
    m_playPauseBtn->setMinimumHeight(56);
    setPlayPauseButtonState(true);
    connect(m_playPauseBtn, &QPushButton::clicked, this, [this]() {
        if ((!m_mediaLoaded || m_queueIdx < 0) && !m_queue.isEmpty())
            playQueue(m_queue, (m_queueIdx >= 0 && m_queueIdx < m_queue.size()) ? m_queueIdx : 0);
        else
            toggleActivePause();
    });

    m_nextBtn = new QPushButton(QStringLiteral("Next ⏭"), page);
    m_nextBtn->setObjectName(QStringLiteral("TransportButton"));
    m_nextBtn->setMinimumHeight(54);
    connect(m_nextBtn, &QPushButton::clicked, this, [this]() { stepQueue(+1); });

    m_seekFwdBtn = new QPushButton(QStringLiteral("+10s"), page);
    m_seekFwdBtn->setObjectName(QStringLiteral("TransportButton"));
    m_seekFwdBtn->setMinimumHeight(54);
    connect(m_seekFwdBtn, &QPushButton::clicked, this, [this]() {
        seekActive(activePosition() + 10.0);
    });

    m_stopBtn = new QPushButton(page);
    m_stopBtn->setObjectName(QStringLiteral("DangerButton"));
    m_stopBtn->setIcon(duoshared::transportIcon(QStringLiteral("stop"), 18));
    m_stopBtn->setIconSize(QSize(18, 18));
    m_stopBtn->setMinimumSize(54, 54);
    connect(m_stopBtn, &QPushButton::clicked, this, &TubeDeckWindow::stopPlayback);

    transRow->addWidget(m_seekBackBtn);
    transRow->addWidget(m_prevBtn, 1);
    transRow->addWidget(m_playPauseBtn, 2);
    transRow->addWidget(m_nextBtn, 1);
    transRow->addWidget(m_seekFwdBtn);
    transRow->addWidget(m_stopBtn);
    lay->addLayout(transRow);

    // Row 4: Unified OS System Volume (0..125%, synced with PipeWire) + Shuffle / Repeat / Bg / Cinema Dim
    // (Top-screen brightness lives directly on the top video screen overlay & swipe gesture, matching DuoFin!)
    auto *volRow = new QHBoxLayout();
    volRow->setSpacing(6);
    auto *volDown = new QPushButton(QStringLiteral("🔊-"), page);
    volDown->setMinimumSize(44, 42);
    connect(volDown, &QPushButton::clicked, this, [this]() {
        const int cur = m_volSlider ? m_volSlider->value() : m_cfg.volume;
        m_volSlider->setValue(std::max(0, cur - 5));
    });

    m_volSlider = new duoshared::TouchSlider(Qt::Horizontal, page);
    m_volSlider->setRange(0, duoshared::SystemAudio::kBoostMaxPercent);
    m_volSlider->setValue(std::clamp(m_cfg.volume, 0, duoshared::SystemAudio::kBoostMaxPercent));
    connect(m_volSlider, &QSlider::valueChanged, this, [this](int val) {
        m_cfg.volume = val;
        setActiveVolume(val);
        updateVolumeLabel(val);
    });

    auto *volUp = new QPushButton(QStringLiteral("🔊+"), page);
    volUp->setMinimumSize(44, 42);
    connect(volUp, &QPushButton::clicked, this, [this]() {
        const int cur = m_volSlider ? m_volSlider->value() : m_cfg.volume;
        const int cap = (cur >= 100) ? duoshared::SystemAudio::kBoostMaxPercent : 100;
        m_volSlider->setValue(std::min(cap, cur + 5));
    });

    m_volLabel = new QLabel(page);
    m_volLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_volLabel->setMinimumWidth(48);
    updateVolumeLabel(m_cfg.volume);

    m_shuffleBtn = new QPushButton(QStringLiteral("🔀"), page);
    m_shuffleBtn->setCheckable(true);
    m_shuffleBtn->setChecked(m_cfg.shuffle);
    m_shuffleBtn->setMinimumSize(44, 42);
    connect(m_shuffleBtn, &QPushButton::clicked, this, [this](bool on) {
        m_cfg.shuffle = on;
        TubeConfigStore::saveConfig(m_cfg);
    });

    m_repeatBtn = new QPushButton(QStringLiteral("🔁"), page);
    m_repeatBtn->setCheckable(true);
    m_repeatBtn->setChecked(m_cfg.repeatOne);
    m_repeatBtn->setMinimumSize(44, 42);
    connect(m_repeatBtn, &QPushButton::clicked, this, [this](bool on) {
        m_cfg.repeatOne = on;
        TubeConfigStore::saveConfig(m_cfg);
    });

    m_bgPlayBtn = new QPushButton(QStringLiteral("🎵 Bg"), page);
    m_bgPlayBtn->setMinimumHeight(42);
    connect(m_bgPlayBtn, &QPushButton::clicked, this, [this]() {
        const QString title = (m_queueIdx >= 0 && m_queueIdx < m_queue.size())
                                  ? m_queue.at(m_queueIdx).displayTitle()
                                  : QString();
        if (duoshared::enterBackgroundAudioPlay(QStringLiteral("DuoTube"), title, m_stage, this, true)) {
            if (m_usingHardwareSink && m_sink && m_mediaLoaded) {
                m_sinkVideoVisible = false;
                m_sink->setVideoEnabled(false);
                updateVideoTelemetryLabel();
                syncPowerFlags();
            } else {
                if (!m_cfg.musicOnlyMode && m_mediaLoaded)
                    onToggleMusicOnly(true);
                syncPowerFlags();
            }
        }
    });

    m_dimBtn = new QPushButton(QStringLiteral("🌙 Dim"), page);
    m_dimBtn->setMinimumHeight(42);
    connect(m_dimBtn, &QPushButton::clicked, this, [this]() {
        exitDeckFrozenState();
        updateDimDetails();
        m_dimOverlay->setGeometry(rect());
        m_dimOverlay->show();
        m_dimOverlay->raise();
    });

    volRow->addWidget(volDown);
    volRow->addWidget(m_volSlider, 1);
    volRow->addWidget(volUp);
    volRow->addWidget(m_volLabel);
    volRow->addWidget(m_shuffleBtn);
    volRow->addWidget(m_repeatBtn);
    volRow->addWidget(m_bgPlayBtn);
    volRow->addWidget(m_dimBtn);
    lay->addLayout(volRow);

    return page;
}

// ---------------------------------------------------------------------------
// Page 1: 2-Column Grouped Settings Hub (800x520, Zero Clipping, Zero Playback Stop)
// ---------------------------------------------------------------------------

QWidget *TubeDeckWindow::createSettingsHubPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *outer = new QVBoxLayout(page);
    outer->setContentsMargins(12, 10, 12, 10);
    outer->setSpacing(8);

    // Top Header
    auto *hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(8);
    m_settingsBackBtn = new QPushButton(QStringLiteral("← Back to Player"), page);
    m_settingsBackBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_settingsBackBtn->setMinimumHeight(42);
    connect(m_settingsBackBtn, &QPushButton::clicked, this, &TubeDeckWindow::closeSettingsHub);

    auto *hdrTitle = new QLabel(QStringLiteral("DuoTube Settings"), page);
    hdrTitle->setObjectName(QStringLiteral("PageTitle"));

    auto *quitBtn = new QPushButton(QStringLiteral("Quit"), page);
    quitBtn->setObjectName(QStringLiteral("DangerButton"));
    quitBtn->setMinimumHeight(42);
    connect(quitBtn, &QPushButton::clicked, this, &TubeDeckWindow::quitRequested);

    hdrRow->addWidget(m_settingsBackBtn);
    hdrRow->addWidget(hdrTitle, 1);
    hdrRow->addWidget(quitBtn);
    outer->addLayout(hdrRow);

    // 2-Column Body: Left Category Rail (192px) + Right Scrollable Detail Stack
    auto *body = new QHBoxLayout();
    body->setSpacing(10);

    auto *navFrame = new QFrame(page);
    navFrame->setObjectName(QStringLiteral("CardFrame"));
    navFrame->setFixedWidth(196);
    auto *navLay = new QVBoxLayout(navFrame);
    navLay->setContentsMargins(8, 8, 8, 8);
    navLay->setSpacing(6);

    m_settingsNavGroup = new QButtonGroup(this);
    m_settingsNavGroup->setExclusive(true);

    const QStringList navLabels = {
        QStringLiteral("Home Feed"),
        QStringLiteral("Playback && Video"),
        QStringLiteral("Sources && Engine"),
        QStringLiteral("Appearance"),
        QStringLiteral("Controls"),
        QStringLiteral("About"),
    };
    for (int i = 0; i < navLabels.size(); ++i) {
        auto *btn = new QPushButton(navLabels.at(i), navFrame);
        btn->setCheckable(true);
        btn->setChecked(i == 0);
        btn->setMinimumHeight(46);
        m_settingsNavGroup->addButton(btn, i);
        m_settingsNavBtns.append(btn);
        navLay->addWidget(btn);
    }
    navLay->addStretch(1);

    m_settingsDetailStack = new QStackedWidget(page);
    connect(m_settingsNavGroup, &QButtonGroup::idClicked, this, [this](int idx) {
        if (m_settingsDetailStack)
            m_settingsDetailStack->setCurrentIndex(idx);
        if (idx == 2 && m_client)
            m_client->checkUpstreamStatus();
    });

    auto makeScrollPane = [page](QVBoxLayout *&contentLayOut) -> QScrollArea * {
        auto *sa = new QScrollArea(page);
        sa->setWidgetResizable(true);
        sa->setFrameShape(QFrame::NoFrame);
        sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        sa->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        duoshared::enableTouchScroll(sa);
        auto *card = new QFrame(sa);
        card->setObjectName(QStringLiteral("CardFrame"));
        contentLayOut = new QVBoxLayout(card);
        contentLayOut->setContentsMargins(14, 12, 14, 12);
        contentLayOut->setSpacing(10);
        sa->setWidget(card);
        return sa;
    };

    // ---------------- Pane 0: Home Feed ----------------
    QVBoxLayout *p0 = nullptr;
    QScrollArea *sa0 = makeScrollPane(p0);
    auto *h0 = new QLabel(QStringLiteral("Home Feed Personalization"), sa0);
    h0->setObjectName(QStringLiteral("SectionHeading"));
    p0->addWidget(h0);

    m_cfgIncludeSubsCheck = new QCheckBox(QStringLiteral("Include Subscribed Channels in Home"), sa0);
    m_cfgPrioritizeFavCheck = new QCheckBox(QStringLiteral("Prioritize Favorite Channels First"), sa0);
    m_cfgHideShortsCheck = new QCheckBox(QStringLiteral("Hide YouTube Shorts"), sa0);
    p0->addWidget(m_cfgIncludeSubsCheck);
    p0->addWidget(m_cfgPrioritizeFavCheck);
    p0->addWidget(m_cfgHideShortsCheck);

    auto *topicsLbl = new QLabel(QStringLiteral("Home Topics"), sa0);
    topicsLbl->setObjectName(QStringLiteral("SectionHeading"));
    p0->addWidget(topicsLbl);

    auto *tGrid = new QGridLayout();
    tGrid->setSpacing(8);
    const QStringList allTopics = TubeClient::availableHomeTopics();
    for (int i = 0; i < allTopics.size(); ++i) {
        const QString t = allTopics.at(i);
        auto *cb = new QCheckBox(t, sa0);
        m_cfgTopicChecks.insert(t, cb);
        tGrid->addWidget(cb, i / 2, i % 2);
    }
    p0->addLayout(tGrid);

    auto *kwLbl = new QLabel(QStringLiteral("Custom Topic Keywords (comma-separated)"), sa0);
    kwLbl->setObjectName(QStringLiteral("SecondaryText"));
    auto *kwRow = new QHBoxLayout();
    m_cfgCustomKeywordsEdit = new QLineEdit(sa0);
    m_cfgCustomKeywordsEdit->setPlaceholderText(QStringLiteral("linux, retro handhelds, synthwave"));
    auto *kwOsk = new QPushButton(QStringLiteral("⌨"), sa0);
    kwOsk->setMinimumSize(46, 40);
    connect(kwOsk, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_cfgCustomKeywordsEdit;
        m_cfgCustomKeywordsEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    kwRow->addWidget(m_cfgCustomKeywordsEdit, 1);
    kwRow->addWidget(kwOsk);
    p0->addWidget(kwLbl);
    p0->addLayout(kwRow);

    m_cfgApplyHomeBtn = new QPushButton(QStringLiteral("Apply && Refresh Home"), sa0);
    m_cfgApplyHomeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_cfgApplyHomeBtn->setMinimumHeight(44);
    connect(m_cfgApplyHomeBtn, &QPushButton::clicked, this, [this]() {
        m_cfg.homeConfigured = true;
        m_cfg.homeIncludeSubscriptions = m_cfgIncludeSubsCheck->isChecked();
        m_cfg.homePrioritizeFavorites = m_cfgPrioritizeFavCheck->isChecked();
        m_cfg.homeHideShorts = m_cfgHideShortsCheck->isChecked();
        QStringList chosen;
        for (const QString &t : TubeClient::availableHomeTopics()) {
            if (auto *cb = m_cfgTopicChecks.value(t); cb && cb->isChecked())
                chosen.append(t);
        }
        m_cfg.homeTopics = chosen;
        QStringList kws;
        for (const QString &tok : m_cfgCustomKeywordsEdit->text().split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            if (!tok.trimmed().isEmpty())
                kws.append(tok.trimmed());
        }
        m_cfg.homeCustomKeywords = kws;
        TubeConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
        if (m_stage) m_stage->applyConfig(m_cfg);
        m_activeHomeTopic = QStringLiteral("All");
        refreshHomeFeed();
    });
    p0->addWidget(m_cfgApplyHomeBtn);
    p0->addStretch(1);
    m_settingsDetailStack->addWidget(sa0);

    // ---------------- Pane 1: Playback & Video ----------------
    QVBoxLayout *p1 = nullptr;
    QScrollArea *sa1 = makeScrollPane(p1);
    auto *h1 = new QLabel(QStringLiteral("Playback & Video"), sa1);
    h1->setObjectName(QStringLiteral("SectionHeading"));
    p1->addWidget(h1);

    auto *qRow = new QHBoxLayout();
    auto *qLbl = new QLabel(QStringLiteral("Max Resolution"), sa1);
    m_cfgQualityCombo = new QComboBox(sa1);
    m_cfgQualityCombo->addItems({
        QStringLiteral("1080p Auto (1080p30 / 720p60)"),
        QStringLiteral("720p60"),
        QStringLiteral("480p"),
        QStringLiteral("360p"),
        QStringLiteral("1080p60 (High CPU)"),
    });
    duoshared::enableTouchCombo(m_cfgQualityCombo);
    connect(m_cfgQualityCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        int h = 1080;
        bool allow60 = false;
        qualityFromComboIndex(idx, h, allow60);
        if (h == m_cfg.maxVideoHeight && allow60 == m_cfg.allow1080p60)
            return;
        m_cfg.maxVideoHeight = h;
        m_cfg.allow1080p60 = allow60;
        TubeConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
        if (!m_cfg.musicOnlyMode && m_mediaLoaded && m_queueIdx >= 0 && m_queueIdx < m_queue.size())
            playTrack(m_queue.at(m_queueIdx), activePosition(), activeIsPaused());
    });
    qRow->addWidget(qLbl);
    qRow->addWidget(m_cfgQualityCombo, 1);
    p1->addLayout(qRow);

    auto *hwRow = new QHBoxLayout();
    auto *hwLbl = new QLabel(QStringLiteral("Hardware Decode"), sa1);
    m_cfgHwdecCombo = new QComboBox(sa1);
    m_cfgHwdecCombo->addItems({
        QStringLiteral("Auto (Venus HW)"),
        QStringLiteral("Force Venus HW"),
        QStringLiteral("Software CPU"),
    });
    duoshared::enableTouchCombo(m_cfgHwdecCombo);
    connect(m_cfgHwdecCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        m_cfg.hwdecMode = hwdecFromComboIndex(idx);
        TubeConfigStore::saveConfig(m_cfg);
        if (m_video) m_video->setHwdec(m_cfg.hwdecMode);
    });
    hwRow->addWidget(hwLbl);
    hwRow->addWidget(m_cfgHwdecCombo, 1);
    p1->addLayout(hwRow);

    m_cfgHardwareSinkCheck = new QCheckBox(
        QStringLiteral("Ultra-Low-Power Hardware Sink (Zero-Copy Venus)"), sa1);
    connect(m_cfgHardwareSinkCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (m_cfg.useHardwareSink == on)
            return;
        m_cfg.useHardwareSink = on;
        TubeConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
        if (!m_cfg.musicOnlyMode && m_mediaLoaded && m_queueIdx >= 0 && m_queueIdx < m_queue.size()) {
            playTrack(m_queue.at(m_queueIdx), activePosition(), activeIsPaused());
        } else if (!on && m_usingHardwareSink) {
            stopHardwareSinkAndRestoreStage();
        }
        updateVideoTelemetryLabel();
    });

    m_cfgFreezeDeckCheck = new QCheckBox(
        QStringLiteral("Freeze Bottom Deck When Idle (Zero Wakeups)"), sa1);
    connect(m_cfgFreezeDeckCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (m_cfg.freezeDeckWhenIdle == on)
            return;
        m_cfg.freezeDeckWhenIdle = on;
        TubeConfigStore::saveConfig(m_cfg);
        if (!on) {
            exitDeckFrozenState();
        } else {
            scheduleDeckIdleFreeze();
        }
    });

    m_cfgSinkTelemetryLbl = new QLabel(
        m_sink ? m_sink->detailedTelemetrySummary() : QStringLiteral("Hardware Sink ready"), sa1);
    m_cfgSinkTelemetryLbl->setObjectName(QStringLiteral("SecondaryText"));
    m_cfgSinkTelemetryLbl->setWordWrap(true);

    m_cfgAudioOnlyCheck = new QCheckBox(QStringLiteral("Audio-Only Mode (Music Mode)"), sa1);
    connect(m_cfgAudioOnlyCheck, &QCheckBox::toggled, this, &TubeDeckWindow::onToggleMusicOnly);

    m_cfgSponsorBlockCheck = new QCheckBox(QStringLiteral("SponsorBlock Auto-Skip"), sa1);
    connect(m_cfgSponsorBlockCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.sponsorBlockEnabled = on;
        TubeConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
        if (on && m_mediaLoaded && m_queueIdx >= 0 && m_queueIdx < m_queue.size() && m_client)
            m_client->fetchSponsorSegments(m_queue.at(m_queueIdx).id);
        else if (!on) {
            m_sponsorSegs.clear();
            m_skippedSegs.clear();
        }
    });

    m_cfgSponsorExtrasCheck = new QCheckBox(QStringLiteral("Skip Self-Promo / Music Off-Topic"), sa1);
    connect(m_cfgSponsorExtrasCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.sponsorBlockSkipExtras = on;
        TubeConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
    });

    m_cfgAutoPlayNextCheck = new QCheckBox(QStringLiteral("Auto-Play Next in Queue"), sa1);
    connect(m_cfgAutoPlayNextCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.autoPlayNext = on;
        TubeConfigStore::saveConfig(m_cfg);
    });

    m_cfgBgLidPlayCheck = new QCheckBox(QStringLiteral("Background Lid-Closed Play"), sa1);
    connect(m_cfgBgLidPlayCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.bgLidClosedPlay = on;
        TubeConfigStore::saveConfig(m_cfg);
        syncPowerFlags();
    });

    auto *regRow = new QHBoxLayout();
    auto *regLbl = new QLabel(QStringLiteral("Region Code"), sa1);
    m_cfgRegionEdit = new QLineEdit(sa1);
    m_cfgRegionEdit->setMaximumWidth(120);
    m_cfgRegionEdit->setPlaceholderText(QStringLiteral("US"));
    connect(m_cfgRegionEdit, &QLineEdit::editingFinished, this, [this]() {
        const QString r = m_cfgRegionEdit->text().trimmed().toUpper();
        m_cfg.region = r.isEmpty() ? QStringLiteral("US") : r;
        TubeConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
    });
    regRow->addWidget(regLbl);
    regRow->addWidget(m_cfgRegionEdit);
    regRow->addStretch(1);

    p1->addWidget(m_cfgHardwareSinkCheck);
    p1->addWidget(m_cfgFreezeDeckCheck);
    p1->addWidget(m_cfgSinkTelemetryLbl);
    p1->addWidget(m_cfgAudioOnlyCheck);
    p1->addWidget(m_cfgSponsorBlockCheck);
    p1->addWidget(m_cfgSponsorExtrasCheck);
    p1->addWidget(m_cfgAutoPlayNextCheck);
    p1->addWidget(m_cfgBgLidPlayCheck);
    p1->addLayout(regRow);
    p1->addStretch(1);
    m_settingsDetailStack->addWidget(sa1);

    // ---------------- Pane 2: Sources & Engine ----------------
    QVBoxLayout *p2 = nullptr;
    QScrollArea *sa2 = makeScrollPane(p2);
    auto *h2 = new QLabel(QStringLiteral("Sources & Engine"), sa2);
    h2->setObjectName(QStringLiteral("SectionHeading"));
    p2->addWidget(h2);

    auto *mRow = new QHBoxLayout();
    auto *mLbl = new QLabel(QStringLiteral("Engine Mode"), sa2);
    m_cfgBackendModeCombo = new QComboBox(sa2);
    m_cfgBackendModeCombo->addItems({
        QStringLiteral("Built-In (Recommended)"),
        QStringLiteral("Hybrid (Built-In + Custom Server)"),
        QStringLiteral("Custom Server (Piped / Invidious)"),
    });
    duoshared::enableTouchCombo(m_cfgBackendModeCombo);
    connect(m_cfgBackendModeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        m_cfg.backendMode = backendFromComboIndex(idx);
        TubeConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
    });
    mRow->addWidget(mLbl);
    mRow->addWidget(m_cfgBackendModeCombo, 1);
    p2->addLayout(mRow);

    auto *engRow = new QHBoxLayout();
    m_cfgEngineStatusLbl = new QLabel(QStringLiteral("InnerTube + RSS: Active  ·  yt-dlp fallback: ready"), sa2);
    m_cfgEngineStatusLbl->setObjectName(QStringLiteral("SecondaryText"));
    m_cfgEngineStatusLbl->setWordWrap(true);
    m_cfgUpdateEngineBtn = new QPushButton(QStringLiteral("↻ Update yt-dlp"), sa2);
    m_cfgUpdateEngineBtn->setMinimumHeight(40);
    m_cfgUpdateEngineBtn->setEnabled(TubeClient::isYtDlpAvailable());
    connect(m_cfgUpdateEngineBtn, &QPushButton::clicked, this, [this]() {
        if (!m_client) return;
        m_cfgUpdateEngineBtn->setEnabled(false);
        m_cfgEngineStatusLbl->setText(QStringLiteral("Updating yt-dlp engine…"));
        m_client->updateUpstreamBackend();
    });
    engRow->addWidget(m_cfgEngineStatusLbl, 1);
    engRow->addWidget(m_cfgUpdateEngineBtn);
    p2->addLayout(engRow);

    auto *srvLbl = new QLabel(QStringLiteral("Optional Piped / Invidious Server URL"), sa2);
    srvLbl->setObjectName(QStringLiteral("SecondaryText"));
    auto *srvRow = new QHBoxLayout();
    m_cfgServerUrlEdit = new QLineEdit(sa2);
    m_cfgServerUrlEdit->setPlaceholderText(QStringLiteral("https://piped.example.com"));
    m_cfgProbeServerBtn = new QPushButton(QStringLiteral("Test"), sa2);
    m_cfgProbeServerBtn->setMinimumHeight(40);
    connect(m_cfgProbeServerBtn, &QPushButton::clicked, this, &TubeDeckWindow::onProbeClicked);
    auto *srvOsk = new QPushButton(QStringLiteral("⌨"), sa2);
    srvOsk->setMinimumSize(46, 40);
    connect(srvOsk, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_cfgServerUrlEdit;
        m_cfgServerUrlEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    srvRow->addWidget(m_cfgServerUrlEdit, 1);
    srvRow->addWidget(m_cfgProbeServerBtn);
    srvRow->addWidget(srvOsk);
    p2->addWidget(srvLbl);
    p2->addLayout(srvRow);

    m_cfgServerStatusLbl = new QLabel(sa2);
    m_cfgServerStatusLbl->setObjectName(QStringLiteral("SecondaryText"));
    m_cfgServerStatusLbl->setWordWrap(true);
    p2->addWidget(m_cfgServerStatusLbl);

    m_cfgAutoFailoverCheck = new QCheckBox(QStringLiteral("Automatic Failover to Built-In Engine"), sa2);
    connect(m_cfgAutoFailoverCheck, &QCheckBox::toggled, this, [this](bool on) {
        if (on && parseBackendMode(m_cfg.backendMode) == TubeBackendMode::Piped)
            m_cfg.backendMode = QStringLiteral("auto");
        TubeConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
        if (m_cfgBackendModeCombo) {
            QSignalBlocker b(m_cfgBackendModeCombo);
            m_cfgBackendModeCombo->setCurrentIndex(backendComboIndex(m_cfg.backendMode));
        }
    });
    p2->addWidget(m_cfgAutoFailoverCheck);

    auto *potRow = new QHBoxLayout();
    potRow->addWidget(new QLabel(QStringLiteral("PO-Token URL"), sa2));
    m_cfgPoTokenEdit = new QLineEdit(sa2);
    connect(m_cfgPoTokenEdit, &QLineEdit::editingFinished, this, [this]() {
        m_cfg.poTokenServer = m_cfgPoTokenEdit->text().trimmed();
        TubeConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
    });
    potRow->addWidget(m_cfgPoTokenEdit, 1);
    p2->addLayout(potRow);

    auto *ckRow = new QHBoxLayout();
    ckRow->addWidget(new QLabel(QStringLiteral("Cookies Path"), sa2));
    m_cfgCookiesEdit = new QLineEdit(sa2);
    m_cfgCookiesEdit->setPlaceholderText(QStringLiteral("Optional Netscape cookies.txt"));
    connect(m_cfgCookiesEdit, &QLineEdit::editingFinished, this, [this]() {
        m_cfg.cookiesFile = m_cfgCookiesEdit->text().trimmed();
        TubeConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
    });
    ckRow->addWidget(m_cfgCookiesEdit, 1);
    p2->addLayout(ckRow);
    p2->addStretch(1);
    m_settingsDetailStack->addWidget(sa2);

    // ---------------- Pane 3: Appearance ----------------
    QVBoxLayout *p3 = nullptr;
    QScrollArea *sa3 = makeScrollPane(p3);
    auto *h3 = new QLabel(QStringLiteral("Appearance"), sa3);
    h3->setObjectName(QStringLiteral("SectionHeading"));
    p3->addWidget(h3);

    auto *thRow = new QHBoxLayout();
    thRow->addWidget(new QLabel(QStringLiteral("Theme"), sa3));
    m_cfgThemeCombo = new QComboBox(sa3);
    m_cfgThemeCombo->addItems({QStringLiteral("Midnight Slate"), QStringLiteral("Soft Dark")});
    duoshared::enableTouchCombo(m_cfgThemeCombo);
    connect(m_cfgThemeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        const auto next = (idx == 1) ? duoshared::ThemeMode::SoftDark : duoshared::ThemeMode::Midnight;
        m_cfg.themeMode = duoshared::themeModeKey(next);
        TubeConfigStore::saveConfig(m_cfg);
        applyTheme(next);
    });
    thRow->addWidget(m_cfgThemeCombo, 1);
    p3->addLayout(thRow);

    auto *vmRow = new QHBoxLayout();
    vmRow->addWidget(new QLabel(QStringLiteral("Default View Mode"), sa3));
    m_cfgViewModeCombo = new QComboBox(sa3);
    m_cfgViewModeCombo->addItems({QStringLiteral("Cards (Widescreen Grid)"),
                                  QStringLiteral("2-Column"),
                                  QStringLiteral("Compact List")});
    duoshared::enableTouchCombo(m_cfgViewModeCombo);
    connect(m_cfgViewModeCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int idx) {
        m_cfg.libraryViewMode = viewModeFromComboIndex(idx);
        TubeConfigStore::saveConfig(m_cfg);
        if (m_stage) m_stage->setViewMode(m_cfg.libraryViewMode, false);
    });
    vmRow->addWidget(m_cfgViewModeCombo, 1);
    p3->addLayout(vmRow);

    m_cfgShowBadgesCheck = new QCheckBox(QStringLiteral("Show Duration and View Badges"), sa3);
    connect(m_cfgShowBadgesCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.showMetadataBadges = on;
        TubeConfigStore::saveConfig(m_cfg);
        if (m_stage) m_stage->applyConfig(m_cfg);
    });

    m_cfgShowCodecBadgeCheck = new QCheckBox(QStringLiteral("Show Live Codec and Hardware Badge"), sa3);
    connect(m_cfgShowCodecBadgeCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.showCodecBadge = on;
        TubeConfigStore::saveConfig(m_cfg);
        updateVideoTelemetryLabel();
    });

    p3->addWidget(m_cfgShowBadgesCheck);
    p3->addWidget(m_cfgShowCodecBadgeCheck);
    p3->addStretch(1);
    m_settingsDetailStack->addWidget(sa3);

    // ---------------- Pane 4: Controls ----------------
    QVBoxLayout *p4 = nullptr;
    QScrollArea *sa4 = makeScrollPane(p4);
    auto *h4 = new QLabel(QStringLiteral("Controls & Maintenance"), sa4);
    h4->setObjectName(QStringLiteral("SectionHeading"));
    p4->addWidget(h4);

    m_cfgMirrorOskCheck = new QCheckBox(QStringLiteral("Mirror Typing to Top Screen (OSK)"), sa4);
    connect(m_cfgMirrorOskCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.mirrorOskToTop = on;
        TubeConfigStore::saveConfig(m_cfg);
        syncOskUiState();
    });

    m_cfgSwipeGesturesCheck = new QCheckBox(QStringLiteral("Swipe Volume and Brightness on Top Screen"), sa4);
    connect(m_cfgSwipeGesturesCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.swipeGesturesEnabled = on;
        TubeConfigStore::saveConfig(m_cfg);
        if (m_stage) m_stage->setSwipeGesturesEnabled(on);
    });

    m_cfgDimHoldWakeCheck = new QCheckBox(QStringLiteral("Hold-to-Wake on Cinema Dim"), sa4);
    connect(m_cfgDimHoldWakeCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.dimHoldToUnlock = on;
        TubeConfigStore::saveConfig(m_cfg);
        if (m_dimOverlay) m_dimOverlay->setHoldToUnlock(on);
    });

    m_cfgDimBottomBacklightCheck = new QCheckBox(QStringLiteral("Dim Bottom Backlight in Cinema Dim"), sa4);
    connect(m_cfgDimBottomBacklightCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.dimBottomBacklight = on;
        TubeConfigStore::saveConfig(m_cfg);
        if (m_dimOverlay) m_dimOverlay->setDimBottomBacklight(on);
    });

    auto *maintRow = new QHBoxLayout();
    maintRow->setSpacing(8);
    m_cfgClearCacheBtn = new QPushButton(QStringLiteral("Clear Thumbnail Cache"), sa4);
    m_cfgClearCacheBtn->setMinimumHeight(42);
    connect(m_cfgClearCacheBtn, &QPushButton::clicked, this, [this]() {
        QDir dir(TubeConfigStore::coverCacheDir());
        for (const QString &f : dir.entryList(QDir::Files))
            dir.remove(f);
        m_cfgClearCacheBtn->setText(QStringLiteral("✓ Cache Cleared"));
        QTimer::singleShot(1800, this, [this]() {
            if (m_cfgClearCacheBtn)
                m_cfgClearCacheBtn->setText(QStringLiteral("Clear Thumbnail Cache"));
        });
    });

    m_cfgResetHomeSetupBtn = new QPushButton(QStringLiteral("Show Home Setup Card"), sa4);
    m_cfgResetHomeSetupBtn->setMinimumHeight(42);
    connect(m_cfgResetHomeSetupBtn, &QPushButton::clicked, this, [this]() {
        m_cfg.homeConfigured = false;
        TubeConfigStore::saveConfig(m_cfg);
        if (m_stage) m_stage->applyConfig(m_cfg);
    });
    maintRow->addWidget(m_cfgClearCacheBtn, 1);
    maintRow->addWidget(m_cfgResetHomeSetupBtn, 1);

    p4->addWidget(m_cfgMirrorOskCheck);
    p4->addWidget(m_cfgSwipeGesturesCheck);
    p4->addWidget(m_cfgDimHoldWakeCheck);
    p4->addWidget(m_cfgDimBottomBacklightCheck);
    p4->addLayout(maintRow);
    p4->addStretch(1);
    m_settingsDetailStack->addWidget(sa4);

    // ---------------- Pane 5: About ----------------
    QVBoxLayout *p5 = nullptr;
    QScrollArea *sa5 = makeScrollPane(p5);
    auto *aboutTitle = new QLabel(QStringLiteral("DuoTube v3 (%1)").arg(QStringLiteral(DUOTUBE_VERSION)), sa5);
    aboutTitle->setObjectName(QStringLiteral("PageTitle"));
    aboutTitle->setTextFormat(Qt::PlainText);

    auto *aboutSummary = new QLabel(
        QStringLiteral("Dual-screen YouTube video and music player built for Retroid Pocket Duo Lite."), sa5);
    aboutSummary->setObjectName(QStringLiteral("SecondaryText"));
    aboutSummary->setTextFormat(Qt::PlainText);
    aboutSummary->setWordWrap(true);

    auto *techHeading = new QLabel(QStringLiteral("Technical Details"), sa5);
    techHeading->setObjectName(QStringLiteral("SectionHeading"));
    techHeading->setTextFormat(Qt::PlainText);

    auto *techGrid = new QGridLayout();
    techGrid->setSpacing(6);
    const QList<QPair<QString, QString>> rows = {
        {QStringLiteral("Runtime"), QStringLiteral("Native Qt6 / C++20 UI + Headless Zero-Copy duotube-sink")},
        {QStringLiteral("Video Pipeline"), QStringLiteral("Zero-Copy Venus DMABUF (VP9/H.264) + libmpv2 OpenGLES Fallback")},
        {QStringLiteral("Power Architecture"), QStringLiteral("UI-Freezer Top Teardown, 3s DP-1 Idle Freeze, LITTLE-Core Pinning")},
        {QStringLiteral("Audio Pipeline"), QStringLiteral("Native 48 kHz Opus (itag 251) zero-resample + 2048-frame quantum")},
        {QStringLiteral("Upstream Engine"), QStringLiteral("Native InnerTube JSON + Parallel Atom/RSS + Hot-Updatable yt-dlp")},
        {QStringLiteral("Dual-Screen UX"), QStringLiteral("DSI-1 Multi-View Browser + Video Stage, DP-1 Mini Player + Cinema Dim")},
    };
    for (int i = 0; i < rows.size(); ++i) {
        auto *k = new QLabel(rows.at(i).first, sa5);
        k->setObjectName(QStringLiteral("AccentText"));
        k->setTextFormat(Qt::PlainText);
        auto *v = new QLabel(rows.at(i).second, sa5);
        v->setObjectName(QStringLiteral("SecondaryText"));
        v->setTextFormat(Qt::PlainText);
        v->setWordWrap(true);
        techGrid->addWidget(k, i, 0, Qt::AlignTop);
        techGrid->addWidget(v, i, 1, Qt::AlignTop);
    }
    techGrid->setColumnStretch(1, 1);

    p5->addWidget(aboutTitle);
    p5->addWidget(aboutSummary);
    p5->addWidget(techHeading);
    p5->addLayout(techGrid);
    p5->addStretch(1);
    m_settingsDetailStack->addWidget(sa5);

    body->addWidget(navFrame);
    body->addWidget(m_settingsDetailStack, 1);
    outer->addLayout(body, 1);

    return page;
}

void TubeDeckWindow::syncSettingsUiFromConfig() {
    if (m_cfgIncludeSubsCheck) {
        QSignalBlocker b(m_cfgIncludeSubsCheck);
        m_cfgIncludeSubsCheck->setChecked(m_cfg.homeIncludeSubscriptions);
    }
    if (m_cfgPrioritizeFavCheck) {
        QSignalBlocker b(m_cfgPrioritizeFavCheck);
        m_cfgPrioritizeFavCheck->setChecked(m_cfg.homePrioritizeFavorites);
    }
    if (m_cfgHideShortsCheck) {
        QSignalBlocker b(m_cfgHideShortsCheck);
        m_cfgHideShortsCheck->setChecked(m_cfg.homeHideShorts);
    }
    for (auto it = m_cfgTopicChecks.begin(); it != m_cfgTopicChecks.end(); ++it) {
        QSignalBlocker b(it.value());
        it.value()->setChecked(m_cfg.homeTopics.contains(it.key(), Qt::CaseInsensitive));
    }
    if (m_cfgCustomKeywordsEdit)
        m_cfgCustomKeywordsEdit->setText(m_cfg.homeCustomKeywords.join(QStringLiteral(", ")));

    if (m_cfgQualityCombo) {
        QSignalBlocker b(m_cfgQualityCombo);
        m_cfgQualityCombo->setCurrentIndex(qualityComboIndex(m_cfg.maxVideoHeight, m_cfg.allow1080p60));
    }
    if (m_cfgHwdecCombo) {
        QSignalBlocker b(m_cfgHwdecCombo);
        m_cfgHwdecCombo->setCurrentIndex(hwdecComboIndex(m_cfg.hwdecMode));
    }
    if (m_cfgHardwareSinkCheck) {
        QSignalBlocker b(m_cfgHardwareSinkCheck);
        m_cfgHardwareSinkCheck->setChecked(m_cfg.useHardwareSink);
    }
    if (m_cfgFreezeDeckCheck) {
        QSignalBlocker b(m_cfgFreezeDeckCheck);
        m_cfgFreezeDeckCheck->setChecked(m_cfg.freezeDeckWhenIdle);
    }
    if (m_cfgSinkTelemetryLbl && m_sink) {
        m_cfgSinkTelemetryLbl->setText(m_sink->detailedTelemetrySummary());
    }
    if (m_cfgAudioOnlyCheck) {
        QSignalBlocker b(m_cfgAudioOnlyCheck);
        m_cfgAudioOnlyCheck->setChecked(m_cfg.musicOnlyMode);
    }
    if (m_cfgSponsorBlockCheck) {
        QSignalBlocker b(m_cfgSponsorBlockCheck);
        m_cfgSponsorBlockCheck->setChecked(m_cfg.sponsorBlockEnabled);
    }
    if (m_cfgSponsorExtrasCheck) {
        QSignalBlocker b(m_cfgSponsorExtrasCheck);
        m_cfgSponsorExtrasCheck->setChecked(m_cfg.sponsorBlockSkipExtras);
    }
    if (m_cfgAutoPlayNextCheck) {
        QSignalBlocker b(m_cfgAutoPlayNextCheck);
        m_cfgAutoPlayNextCheck->setChecked(m_cfg.autoPlayNext);
    }
    if (m_cfgBgLidPlayCheck) {
        QSignalBlocker b(m_cfgBgLidPlayCheck);
        m_cfgBgLidPlayCheck->setChecked(m_cfg.bgLidClosedPlay);
    }
    if (m_cfgRegionEdit)
        m_cfgRegionEdit->setText(m_cfg.region);

    if (m_cfgBackendModeCombo) {
        QSignalBlocker b(m_cfgBackendModeCombo);
        m_cfgBackendModeCombo->setCurrentIndex(backendComboIndex(m_cfg.backendMode));
    }
    if (m_cfgServerUrlEdit) {
        QStringList all;
        if (!m_cfg.serverUrl.trimmed().isEmpty()) all.append(m_cfg.serverUrl.trimmed());
        for (const QString &fb : m_cfg.fallbackServers) {
            if (!fb.trimmed().isEmpty() && !all.contains(fb.trimmed()))
                all.append(fb.trimmed());
        }
        m_cfgServerUrlEdit->setText(all.join(QStringLiteral(", ")));
    }
    if (m_cfgAutoFailoverCheck) {
        QSignalBlocker b(m_cfgAutoFailoverCheck);
        m_cfgAutoFailoverCheck->setChecked(parseBackendMode(m_cfg.backendMode) == TubeBackendMode::Auto);
    }
    if (m_cfgPoTokenEdit) m_cfgPoTokenEdit->setText(m_cfg.poTokenServer);
    if (m_cfgCookiesEdit) m_cfgCookiesEdit->setText(m_cfg.cookiesFile);

    if (m_cfgThemeCombo) {
        QSignalBlocker b(m_cfgThemeCombo);
        const auto tm = duoshared::parseThemeMode(m_cfg.themeMode);
        m_cfgThemeCombo->setCurrentIndex(tm == duoshared::ThemeMode::SoftDark ? 1 : 0);
    }
    if (m_cfgViewModeCombo) {
        QSignalBlocker b(m_cfgViewModeCombo);
        m_cfgViewModeCombo->setCurrentIndex(viewModeComboIndex(m_cfg.libraryViewMode));
    }
    if (m_cfgShowBadgesCheck) {
        QSignalBlocker b(m_cfgShowBadgesCheck);
        m_cfgShowBadgesCheck->setChecked(m_cfg.showMetadataBadges);
    }
    if (m_cfgShowCodecBadgeCheck) {
        QSignalBlocker b(m_cfgShowCodecBadgeCheck);
        m_cfgShowCodecBadgeCheck->setChecked(m_cfg.showCodecBadge);
    }

    if (m_cfgMirrorOskCheck) {
        QSignalBlocker b(m_cfgMirrorOskCheck);
        m_cfgMirrorOskCheck->setChecked(m_cfg.mirrorOskToTop);
    }
    if (m_cfgSwipeGesturesCheck) {
        QSignalBlocker b(m_cfgSwipeGesturesCheck);
        m_cfgSwipeGesturesCheck->setChecked(m_cfg.swipeGesturesEnabled);
    }
    if (m_cfgDimHoldWakeCheck) {
        QSignalBlocker b(m_cfgDimHoldWakeCheck);
        m_cfgDimHoldWakeCheck->setChecked(m_cfg.dimHoldToUnlock);
    }
    if (m_cfgDimBottomBacklightCheck) {
        QSignalBlocker b(m_cfgDimBottomBacklightCheck);
        m_cfgDimBottomBacklightCheck->setChecked(m_cfg.dimBottomBacklight);
    }
}

void TubeDeckWindow::openSettingsHub(int categoryIndex) {
    exitDeckFrozenState();
    syncSettingsUiFromConfig();
    const int idx = std::clamp(categoryIndex, 0, static_cast<int>(m_settingsNavBtns.size()) - 1);
    if (idx >= 0 && idx < m_settingsNavBtns.size())
        m_settingsNavBtns.at(idx)->setChecked(true);
    if (m_settingsDetailStack)
        m_settingsDetailStack->setCurrentIndex(idx);
    if (m_rootStack)
        m_rootStack->setCurrentIndex(1);
    if (idx == 2 && m_client)
        m_client->checkUpstreamStatus();
}

void TubeDeckWindow::closeSettingsHub() {
    duoshared::DuoOskWatcher::hideOsk();
    if (m_rootStack)
        m_rootStack->setCurrentIndex(0);
    syncOskUiState();
    scheduleDeckIdleFreeze();
}

bool TubeDeckWindow::isSettingsOpen() const {
    return m_rootStack && m_rootStack->currentIndex() == 1;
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
    if (m_playPauseBtn) {
        m_playPauseBtn->setIcon(duoshared::transportIcon(paused ? QStringLiteral("play") : QStringLiteral("pause"), 18));
        m_playPauseBtn->setIconSize(QSize(18, 18));
        m_playPauseBtn->setText(paused ? QStringLiteral("  Play") : QStringLiteral("  Pause"));
    }
    if (m_stage)
        m_stage->setVideoHudPaused(paused);
}

void TubeDeckWindow::startNextUpCountdown(int targetIdx) {
    if (!m_cfg.autoPlayNext || targetIdx < 0 || targetIdx >= m_queue.size() || !m_stage || !m_nextUpTimer)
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
    exitDeckFrozenState();
    m_mediaLoaded = false;
    m_playingVideo = false;
    m_usingHardwareSink = false;
    m_sinkVideoVisible = false;
    m_pendingStartSeconds = 0.0;
    m_pendingStartPaused = false;
    setLittleCoreAffinity(false);
    if (m_loadingBar) m_loadingBar->hide();
    if (m_sink) m_sink->stop();
    if (m_video) m_video->stop();
    if (m_audio) m_audio->stop();
    if (m_stage) m_stage->exitHardwareSinkMode(m_lastDualScreen);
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
    if (m_cfgSinkTelemetryLbl && m_sink)
        m_cfgSinkTelemetryLbl->setText(m_sink->detailedTelemetrySummary());
    syncPowerFlags();
    updateModeUiState();
}

void TubeDeckWindow::updateVideoTelemetryLabel() {
    if (m_cfgSinkTelemetryLbl && m_sink)
        m_cfgSinkTelemetryLbl->setText(m_sink->detailedTelemetrySummary());
    if (m_deckFrozen)
        return; // Zero Qt repaints while DP-1 is in Touch-Gated Frozen State!
    if (!m_playingVideo || !m_statusLabel)
        return;
    if (!m_cfg.showCodecBadge) {
        m_statusLabel->setText(QStringLiteral("Playing Video"));
        return;
    }
    if (m_usingHardwareSink && m_sink) {
        const QString badge = m_sink->telemetryBadge();
        if (!badge.isEmpty())
            m_statusLabel->setText(badge);
        return;
    }
    if (m_video) {
        const QString badge = m_video->telemetryBadge();
        if (!badge.isEmpty())
            m_statusLabel->setText(badge);
    }
}

void TubeDeckWindow::updateDimDetails() {
    if (!m_dimOverlay)
        return;
    const QString title = m_titleLabel ? m_titleLabel->text() : QString();
    const QString artist = m_artistLabel ? m_artistLabel->text() : QString();
    QString badge;
    if (m_usingHardwareSink && m_sink)
        badge = m_sink->telemetryBadge();
    else if (m_playingVideo && m_video)
        badge = m_video->telemetryBadge();
    if (badge.isEmpty()) {
        badge = m_playingVideo ? QStringLiteral("Video %1p").arg(m_cfg.maxVideoHeight)
                               : QStringLiteral("Audio Only");
    }
    const QString modeStr = QStringLiteral("%1 · %2x").arg(badge).arg(m_playbackSpeed, 0, 'f', 2);
    m_dimOverlay->setMediaDetails(title, artist, modeStr, true);
    m_dimOverlay->updateStatus(activePosition(), activeDuration(), {});
}

void TubeDeckWindow::syncPowerFlags() {
    const bool sinkAudioOnly = m_usingHardwareSink && m_mediaLoaded && !m_sinkVideoVisible;
    const bool playingAudio = m_cfg.bgLidClosedPlay && m_mediaLoaded && (!m_playingVideo || sinkAudioOnly) && !activeIsPaused();
    const bool playingVid = m_mediaLoaded && m_playingVideo && !sinkAudioOnly && !activeIsPaused();
    duoshared::syncAudioKeepAwakePid(playingAudio);
    if (m_screenInhibitor)
        m_screenInhibitor->setInhibited(playingVid, QStringLiteral("DuoTube video playback"));
}

void TubeDeckWindow::updateModeUiState() {
    if (m_stageToggleBtn) {
        if (m_cfg.musicOnlyMode)
            m_stageToggleBtn->setText(QStringLiteral("Library"));
        else if ((m_usingHardwareSink && m_sinkVideoVisible) || (m_stage && m_stage->isShowingVideo()))
            m_stageToggleBtn->setText(QStringLiteral("Library"));
        else
            m_stageToggleBtn->setText(m_playingVideo ? QStringLiteral("Video") : QStringLiteral("Library"));
    }
    if (m_searchEdit) {
        m_searchEdit->setPlaceholderText(m_cfg.musicOnlyMode
                                             ? QStringLiteral("Search songs, artists, or channels...")
                                             : QStringLiteral("Search videos or channels..."));
    }
}

double TubeDeckWindow::activePosition() const {
    if (m_usingHardwareSink && m_sink)
        return m_sink->position();
    return (m_playingVideo && m_video) ? m_video->position() : (m_audio ? m_audio->position() : 0.0);
}

double TubeDeckWindow::activeDuration() const {
    if (m_usingHardwareSink && m_sink)
        return m_sink->duration();
    return (m_playingVideo && m_video) ? m_video->duration() : (m_audio ? m_audio->duration() : 0.0);
}

bool TubeDeckWindow::activeIsPaused() const {
    if (m_usingHardwareSink && m_sink)
        return m_sink->isPaused();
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
    if (m_usingHardwareSink && m_sink)
        m_sink->seekAbsolute(target);
    else if (m_playingVideo && m_video)
        m_video->seekAbsolute(target);
    else if (m_audio)
        m_audio->seekAbsolute(target);
    scheduleNextSponsorWake();
}

void TubeDeckWindow::toggleActivePause() {
    if (m_usingHardwareSink && m_sink)
        m_sink->togglePause();
    else if (m_playingVideo && m_video)
        m_video->togglePause();
    else if (m_audio)
        m_audio->togglePause();
}

void TubeDeckWindow::setActiveVolume(int val) {
    // Unify DuoTube directly with main OS PipeWire/WirePlumber volume (keep players at 100% unity!)
    if (m_sink && m_usingHardwareSink) m_sink->setVolume(100);
    if (m_audio) m_audio->setVolume(100);
    if (m_video) m_video->setVolume(100);

    m_pendingSysVol = std::clamp(val, 0, duoshared::SystemAudio::kBoostMaxPercent);
    if (m_volWriteTimer)
        m_volWriteTimer->start();
    else
        duoshared::SystemAudio::writeVolumePercent(m_pendingSysVol, false);
}

void TubeDeckWindow::syncVolumeFromSystem() {
    const int sysVol = duoshared::SystemAudio::readVolumePercent(m_cfg.volume);
    if (sysVol == m_cfg.volume && m_volSlider && m_volSlider->value() == sysVol)
        return;
    m_cfg.volume = sysVol;
    if (m_volSlider) {
        QSignalBlocker b(m_volSlider);
        m_volSlider->setValue(sysVol);
    }
    updateVolumeLabel(sysVol);
}

void TubeDeckWindow::updateVolumeLabel(int val) {
    if (!m_volLabel)
        return;
    if (val <= 0) {
        m_volLabel->setText(QStringLiteral("Mute"));
        m_volLabel->setStyleSheet(QString());
    } else if (val > 100) {
        m_volLabel->setText(QStringLiteral("%1%★").arg(val));
        m_volLabel->setStyleSheet(QStringLiteral("color: #F59E0B; font-weight: bold;"));
    } else {
        m_volLabel->setText(QStringLiteral("%1%").arg(val));
        m_volLabel->setStyleSheet(QString());
    }
}

void TubeDeckWindow::setActiveSpeed(double speed) {
    m_playbackSpeed = speed;
    if (m_speedBtn)
        m_speedBtn->setText(QStringLiteral("%1x").arg(speed, 0, 'f', speed == 1.0 || speed == 2.0 ? 1 : 2));
    if (m_sink && m_usingHardwareSink) m_sink->setSpeed(speed);
    if (m_audio) m_audio->setSpeed(speed);
    if (m_video) m_video->setSpeed(speed);
}

void TubeDeckWindow::checkSponsorSegmentsAt(bool fromVideo, double sec) {
    if (!m_cfg.sponsorBlockEnabled)
        return;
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
            if (!m_deckFrozen && m_statusLabel) {
                m_statusLabel->setText(QStringLiteral("Skipped %1 (%2 → %3)").arg(cat, startStr, endStr));
                QTimer::singleShot(2800, this, &TubeDeckWindow::updateVideoTelemetryLabel);
            }
            if (m_stage && m_playingVideo && !m_usingHardwareSink) {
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

void TubeDeckWindow::onPlaybackPositionTick(bool fromVideo, double sec) {
    if (fromVideo != m_playingVideo)
        return;

    // Rec #3: Touch-Gated DP-1 Zero-Commit Freeze — suppress ALL Qt repaints while frozen!
    if (!m_deckFrozen) {
        ++m_positionUiUpdateCount;
        m_posLabel->setText(duoshared::formatDuration(sec));
        if (!m_userScrubbing) {
            QSignalBlocker b(m_seekSlider);
            m_seekSlider->setValue(static_cast<int>(sec));
        }
        if (m_dimOverlay && m_dimOverlay->isVisible())
            updateDimDetails();
    }

    checkSponsorSegmentsAt(fromVideo, sec);
}

void TubeDeckWindow::onPlaybackDurationTick(bool fromVideo, double dur) {
    if (fromVideo != m_playingVideo)
        return;
    if (!m_deckFrozen) {
        m_durLabel->setText(duoshared::formatDuration(dur));
        QSignalBlocker b(m_seekSlider);
        m_seekSlider->setRange(0, std::max(1, static_cast<int>(dur)));
    }
}

void TubeDeckWindow::onPlaybackPauseTick(bool fromVideo, bool paused) {
    if (fromVideo != m_playingVideo)
        return;
    if (paused) {
        exitDeckFrozenState();
    } else {
        scheduleDeckIdleFreeze();
    }
    setPlayPauseButtonState(paused);
    syncPowerFlags();
}

void TubeDeckWindow::onPlaybackEndTick(bool fromVideo) {
    if (fromVideo != m_playingVideo)
        return;
    exitDeckFrozenState();
    if (m_cfg.repeatOne && m_queueIdx >= 0 && m_queueIdx < m_queue.size()) {
        playTrack(m_queue.at(m_queueIdx));
        return;
    }
    if (!m_cfg.autoPlayNext || m_queue.size() <= 1) {
        stopPlayback();
        return;
    }
    if (fromVideo && !m_usingHardwareSink && m_queue.size() > 1 && m_stage && m_stage->isShowingVideo()) {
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
    if (m_client)
        m_client->setConfig(m_cfg);
    if (m_rootStack)
        m_rootStack->setCurrentIndex(0);
    loadInitialLibrary();
}

void TubeDeckWindow::onProbeClicked() {
    if (!m_cfgServerUrlEdit || !m_client)
        return;
    if (m_cfgServerStatusLbl) m_cfgServerStatusLbl->setText(QStringLiteral("Testing connection…"));
    if (m_cfgProbeServerBtn) m_cfgProbeServerBtn->setEnabled(false);
    m_client->probeServer(m_cfgServerUrlEdit->text());
}

void TubeDeckWindow::onServerProbed(bool ok, const QString &resolvedUrl, const QString &detectedFlavor, const QString &message) {
    if (m_cfgProbeServerBtn) m_cfgProbeServerBtn->setEnabled(true);
    if (m_cfgServerStatusLbl) m_cfgServerStatusLbl->setText(message);
    if (!ok)
        return;

    QStringList fallbacks;
    const QStringList rawEntries = m_cfgServerUrlEdit->text().split(QRegularExpression(QStringLiteral("[,;\\r\\n]+")), Qt::SkipEmptyParts);
    for (int i = 1; i < rawEntries.size(); ++i) {
        QString fb = rawEntries.at(i).trimmed();
        if (!fb.isEmpty() && !fb.contains(QLatin1String("://")))
            fb.prepend(QStringLiteral("https://"));
        while (fb.endsWith(QLatin1Char('/')))
            fb.chop(1);
        if (!fb.isEmpty() && fb != resolvedUrl && !fallbacks.contains(fb))
            fallbacks.append(fb);
    }

    m_cfg.apiFlavor = detectedFlavor.isEmpty() ? QStringLiteral("piped") : detectedFlavor;
    m_cfg.serverUrl = resolvedUrl;
    m_cfg.fallbackServers = fallbacks;
    if (parseBackendMode(m_cfg.backendMode) == TubeBackendMode::Builtin)
        m_cfg.backendMode = QStringLiteral("auto");
    TubeConfigStore::saveConfig(m_cfg);
    if (m_client) m_client->setConfig(m_cfg);
    syncSettingsUiFromConfig();
}

void TubeDeckWindow::onUpstreamStatusReady(const TubeUpstreamStatus &status) {
    if (m_cfgEngineStatusLbl) {
        m_cfgEngineStatusLbl->setText(QStringLiteral("InnerTube + RSS: Active  ·  %1").arg(status.summaryLine()));
    }
    if (m_cfgUpdateEngineBtn)
        m_cfgUpdateEngineBtn->setEnabled(status.available || TubeClient::isYtDlpAvailable());
}

void TubeDeckWindow::onUpstreamUpdateFinished(bool ok, const QString &message, const QString &) {
    if (m_cfgUpdateEngineBtn)
        m_cfgUpdateEngineBtn->setEnabled(true);
    if (m_cfgEngineStatusLbl)
        m_cfgEngineStatusLbl->setText(ok ? QStringLiteral("✓ %1").arg(message) : QStringLiteral("Update failed: %1").arg(message));
}

void TubeDeckWindow::refreshHomeFeed() {
    if (!m_client)
        return;
    if (m_stage) m_stage->setLoading(true, QStringLiteral("Loading Home (%1)...").arg(m_activeHomeTopic));
    m_client->fetchHomeFeed(m_subs, m_activeHomeTopic);
}

void TubeDeckWindow::loadInitialLibrary() {
    m_playlists = TubeConfigStore::loadPlaylists();
    if (m_stage)
        m_stage->setPlaylists(m_playlists);
    refreshHomeFeed();
    if (m_client) {
        m_client->fetchPlaylists();
        // Pre-warm the persistent Python yt-dlp + deno worker in the background while user browses Home
        // so the ~3.8s zipapp import is already done (0 ms cold penalty) on the first video click.
        QTimer::singleShot(400, m_client, &TubeClient::checkUpstreamStatus);
    }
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
    if (m_client && !tracks.isEmpty()) {
        // Speculatively pre-resolve the top 3 visible cards so clicking plays in milliseconds!
        m_client->prefetchTracks(tracks.mid(0, 3), m_cfg.musicOnlyMode);
    }
    if (m_queue.isEmpty() && !tracks.isEmpty()) {
        m_queue = tracks;
        m_queueIdx = 0;
        if (m_stage) m_stage->setQueue(m_queue, m_queueIdx);
        updateNowPlayingCard();
    }
}

void TubeDeckWindow::onChannelsLoaded(const QString &, bool ok, const QVector<TubeChannel> &channels, const QString &error) {
    if (m_loadingBar) m_loadingBar->hide();
    if (m_stage) m_stage->setLoading(false);
    const bool inlineSubs = m_subInlineSearchPending;
    const QString inlineQuery = m_subInlineSearchQuery;
    m_subInlineSearchPending = false;
    if (!ok) {
        if (m_stage) m_stage->setStatusMessage(QStringLiteral("Channel search error: %1").arg(error));
        return;
    }
    if (m_stage) {
        if (inlineSubs)
            m_stage->setSubSearchChannels(inlineQuery, channels);
        else
            m_stage->setSearchChannels(channels);
    }
}

void TubeDeckWindow::onChannelResolved(bool ok, const TubeChannel &channel, const QString &error) {
    if (m_stage) m_stage->setLoading(false);
    if (!ok || channel.id.isEmpty()) {
        if (m_stage) m_stage->setStatusMessage(error.isEmpty() ? QStringLiteral("Channel lookup failed") : error);
        return;
    }
    if (!TubeConfigStore::isChannelSubscribed(m_subs, channel.id)) {
        m_subs.append(channel);
        TubeConfigStore::saveSubscriptions(m_subs);
        if (m_stage) {
            m_stage->setSubscriptions(m_subs);
            m_stage->showToast(QStringLiteral("Subscribed to %1").arg(channel.name), 2000);
        }
        updateSubscribeAndFavoriteButtons();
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
    m_lastResolvedWasInnerTube = false;
    m_retriedViaYtDlp = false;
    m_sponsorSegs.clear();
    m_skippedSegs.clear();
    m_chapters.clear();
    m_relatedTracks.clear();
    if (m_chapterCombo) m_chapterCombo->hide();
    updateNowPlayingCard();
    if (m_loadingBar) m_loadingBar->show();
    m_statusLabel->setText(m_cfg.musicOnlyMode
                               ? QStringLiteral("Loading audio…")
                               : QStringLiteral("Loading video (%1p)…").arg(m_cfg.maxVideoHeight));
    if (!track.artworkUrl.isEmpty() && m_client)
        m_client->requestArtwork(track.id, track.artworkUrl);
    if (m_client)
        m_client->resolveStream(track, m_cfg.musicOnlyMode, false);
}

void TubeDeckWindow::onPlaybackResolved(const ResolvedPlayback &pb, bool ok, const QString &error) {
    if (m_loadingBar) m_loadingBar->hide();
    if (!ok) {
        exitDeckFrozenState();
        m_mediaLoaded = false;
        m_usingHardwareSink = false;
        m_sinkVideoVisible = false;
        m_pendingStartSeconds = 0.0;
        m_pendingStartPaused = false;
        setLittleCoreAffinity(false);
        if (m_sink) m_sink->stop();
        if (m_audio) m_audio->stop();
        if (m_video) m_video->stop();
        m_playingVideo = false;
        if (m_stage) m_stage->exitHardwareSinkMode(m_lastDualScreen);
        setPlayPauseButtonState(true);
        m_statusLabel->setText(QStringLiteral("Stream error: %1").arg(error));
        syncPowerFlags();
        updateModeUiState();
        return;
    }

    m_lastResolvedPlayback = pb;
    m_lastResolvedWasInnerTube = pb.providerTag.contains(QLatin1String("InnerTube"), Qt::CaseInsensitive);
    m_playStartClock.restart();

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
    m_relatedTracks = pb.related;
    if (m_stage) m_stage->setRelatedTracks(m_relatedTracks);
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

    const bool wantHwSink = pb.isVideo && !m_cfg.musicOnlyMode && m_cfg.useHardwareSink &&
                            m_sink && m_sink->isAvailable() &&
                            TubeSinkClient::isCodecHardwareSupported(pb.videoCodec);
    if (wantHwSink) {
        startHardwareSinkPlayback(pb, startSec, startPaused);
    } else if (pb.isVideo && m_video && !m_cfg.musicOnlyMode) {
        startMpvVideoPlayback(pb, startSec, startPaused);
    } else {
        startMpvAudioPlayback(pb, startSec, startPaused);
    }

    if (m_cfg.sponsorBlockEnabled && m_client)
        m_client->fetchSponsorSegments(pb.track.id);
    // Speculatively pre-resolve the next track in queue so pressing Next / Auto-Next is instant!
    if (m_client && m_queue.size() > 1 && m_queueIdx >= 0) {
        const int nextIdx = (m_queueIdx + 1) % m_queue.size();
        if (nextIdx != m_queueIdx)
            m_client->prefetchTracks({m_queue.at(nextIdx)}, m_cfg.musicOnlyMode);
    }
}

void TubeDeckWindow::startHardwareSinkPlayback(const ResolvedPlayback &pb, double startSec, bool startPaused) {
    exitDeckFrozenState();
    if (m_audio) m_audio->stop();
    m_usingHardwareSink = true;
    m_playingVideo = true;
    m_mediaLoaded = true;

    const bool oskOpen = m_cfg.mirrorOskToTop && m_oskWatcher && m_oskWatcher->isKeyboardOpen();
    m_sinkVideoVisible = !oskOpen;
    if (m_stage && m_sinkVideoVisible) {
        // Rec #4: Destroy libmpv GL context + 10.5 MB AR30 framebuffer and hide TubeStageWindow completely!
        m_stage->enterHardwareSinkMode();
    } else if (m_video) {
        m_video->releaseSurfaceResources();
    }

    SinkLoadRequest req;
    req.videoUrl = pb.primaryUrl;
    req.audioUrl = pb.separateAudioUrl;
    req.headers = pb.httpHeaders;
    req.startSec = startSec;
    req.paused = startPaused;
    req.volumePercent = 100;
    req.speed = m_playbackSpeed;
    req.audioOnly = !m_sinkVideoVisible;
    req.videoCodec = pb.videoCodec;
    req.audioCodec = pb.audioCodec.isEmpty() ? QStringLiteral("opus") : pb.audioCodec;
    req.width = pb.videoWidth;
    req.height = pb.videoHeight;
    req.fps = pb.videoFps;
    m_sink->loadMedia(req);

    // Rec #3: Confine duotube-ui to LITTLE cores 0-3 during active duotube-sink playback
    setLittleCoreAffinity(true);

    setPlayPauseButtonState(startPaused);
    updateVideoTelemetryLabel();
    if (m_statusLabel && m_statusLabel->text().isEmpty())
        m_statusLabel->setText(QStringLiteral("Venus DMABUF"));
    syncPowerFlags();
    updateModeUiState();
    scheduleDeckIdleFreeze();
}

void TubeDeckWindow::startMpvVideoPlayback(const ResolvedPlayback &pb, double startSec, bool startPaused) {
    exitDeckFrozenState();
    if (m_sink && m_usingHardwareSink)
        m_sink->stop();
    m_usingHardwareSink = false;
    m_sinkVideoVisible = false;
    setLittleCoreAffinity(false);

    if (m_audio) m_audio->stop();
    m_playingVideo = true;
    m_mediaLoaded = true;
    if (m_stage) {
        if (m_stage->isHardwareSinkActive() || !m_stage->isVisible())
            m_stage->exitHardwareSinkMode(m_lastDualScreen);
        if (!m_cfg.mirrorOskToTop || !m_oskWatcher || !m_oskWatcher->isKeyboardOpen())
            m_stage->showVideoStage();
    }
    if (m_video) {
        m_video->setVolume(100);
        m_video->setSpeed(m_playbackSpeed);
        m_video->setHwdec(m_cfg.hwdecMode);
        m_video->loadMedia(pb.primaryUrl, pb.separateAudioUrl, startSec, pb.httpHeaders,
                           pb.videoWidth, pb.videoHeight, pb.videoFps, pb.videoCodec);
        if (startPaused)
            m_video->setPaused(true);
    }
    if (m_statusLabel)
        m_statusLabel->setText(QStringLiteral("Playing Video"));
    setPlayPauseButtonState(startPaused);
    syncPowerFlags();
    updateModeUiState();
    scheduleDeckIdleFreeze();
}

void TubeDeckWindow::startMpvAudioPlayback(const ResolvedPlayback &pb, double startSec, bool startPaused) {
    exitDeckFrozenState();
    if (m_sink && m_usingHardwareSink)
        m_sink->stop();
    m_usingHardwareSink = false;
    m_sinkVideoVisible = false;
    setLittleCoreAffinity(false);

    if (m_video) m_video->stop();
    m_playingVideo = false;
    m_mediaLoaded = true;
    if (m_stage) {
        if (m_stage->isHardwareSinkActive() || !m_stage->isVisible())
            m_stage->exitHardwareSinkMode(m_lastDualScreen);
        if (!m_cfg.mirrorOskToTop || !m_oskWatcher || !m_oskWatcher->isKeyboardOpen())
            m_stage->showLibraryStage();
    }
    if (m_audio) {
        m_audio->setVolume(100);
        m_audio->setSpeed(m_playbackSpeed);
        m_audio->loadTrack(pb.primaryUrl, startSec, {}, pb.httpHeaders);
        if (startPaused)
            m_audio->setPaused(true);
    }
    if (m_statusLabel)
        m_statusLabel->setText(QStringLiteral("Audio Only"));
    setPlayPauseButtonState(startPaused);
    syncPowerFlags();
    updateModeUiState();
    scheduleDeckIdleFreeze();
}

void TubeDeckWindow::fallbackFromHardwareSinkToMpv(const QString &reason) {
    const double resumePos = m_sink ? m_sink->position() : 0.0;
    const bool wasPaused = m_sink ? m_sink->isPaused() : false;
    if (m_sink && m_sink->isConnected())
        m_sink->stop();
    m_usingHardwareSink = false;
    m_sinkVideoVisible = false;
    setLittleCoreAffinity(false);
    if (m_stage)
        m_stage->exitHardwareSinkMode(m_lastDualScreen);

    if (!m_lastResolvedPlayback.primaryUrl.isEmpty() && m_video && !m_cfg.musicOnlyMode) {
        startMpvVideoPlayback(m_lastResolvedPlayback, resumePos, wasPaused);
        if (m_statusLabel && !reason.isEmpty())
            m_statusLabel->setText(QStringLiteral("libmpv fallback"));
    } else {
        stopPlayback();
    }
}

void TubeDeckWindow::stopHardwareSinkAndRestoreStage() {
    exitDeckFrozenState();
    if (m_sink)
        m_sink->stop();
    m_usingHardwareSink = false;
    m_sinkVideoVisible = false;
    m_playingVideo = false;
    m_mediaLoaded = false;
    setLittleCoreAffinity(false);
    if (m_stage)
        m_stage->exitHardwareSinkMode(m_lastDualScreen);
    setPlayPauseButtonState(true);
    if (m_statusLabel)
        m_statusLabel->setText(QStringLiteral("Browsing Library"));
    if (m_cfgSinkTelemetryLbl && m_sink)
        m_cfgSinkTelemetryLbl->setText(m_sink->detailedTelemetrySummary());
    syncPowerFlags();
    updateModeUiState();
}

void TubeDeckWindow::noteUserDeckInteraction() {
    if (m_deckFrozen)
        exitDeckFrozenState();
    scheduleDeckIdleFreeze();
}

void TubeDeckWindow::scheduleDeckIdleFreeze() {
    if (!m_deckIdleFreezeTimer)
        return;
    m_deckIdleFreezeTimer->stop();
    if (!m_usingHardwareSink || !m_cfg.freezeDeckWhenIdle || !m_mediaLoaded || activeIsPaused() ||
        m_userScrubbing || isSettingsOpen() ||
        (m_dimOverlay && m_dimOverlay->isVisible())) {
        return;
    }
    if (!m_deckFrozen)
        m_deckIdleFreezeTimer->start(m_idleFreezeTimeoutMs);
}

void TubeDeckWindow::enterDeckFrozenState() {
    if (m_deckFrozen || !m_usingHardwareSink || !m_cfg.freezeDeckWhenIdle || !m_mediaLoaded ||
        activeIsPaused() || m_userScrubbing || isSettingsOpen() ||
        (m_dimOverlay && m_dimOverlay->isVisible())) {
        return;
    }
    // Rec #3: Enter DP-1 Zero-Commit Frozen State — 100% normal user brightness,
    // ZERO Qt repaints, ZERO Wayland commits on DP-1, ZERO 4 Hz socket wakeups!
    m_deckFrozen = true;
    if (m_dimClockTimer)
        m_dimClockTimer->stop();
    if (m_usingHardwareSink && m_sink)
        m_sink->setUiFrozen(true);
    scheduleNextSponsorWake();
}

void TubeDeckWindow::exitDeckFrozenState() {
    if (m_deckIdleFreezeTimer)
        m_deckIdleFreezeTimer->stop();
    if (m_sponsorWakeTimer)
        m_sponsorWakeTimer->stop();
    if (!m_deckFrozen)
        return;
    m_deckFrozen = false;
    if (m_dimClockTimer && !m_dimClockTimer->isActive())
        m_dimClockTimer->start();
    if (m_usingHardwareSink && m_sink)
        m_sink->setUiFrozen(false);

    // Immediately snap seekbar & timestamp to current playback position
    const double curPos = activePosition();
    const double curDur = activeDuration();
    if (m_posLabel)
        m_posLabel->setText(duoshared::formatDuration(curPos));
    if (m_durLabel && curDur > 0.0)
        m_durLabel->setText(duoshared::formatDuration(curDur));
    if (m_seekSlider && !m_userScrubbing) {
        QSignalBlocker b(m_seekSlider);
        if (curDur > 0.0)
            m_seekSlider->setRange(0, std::max(1, static_cast<int>(curDur)));
        m_seekSlider->setValue(static_cast<int>(curPos));
    }
    ++m_positionUiUpdateCount;
    updateVideoTelemetryLabel();
}

void TubeDeckWindow::scheduleNextSponsorWake() {
    if (!m_sponsorWakeTimer)
        return;
    m_sponsorWakeTimer->stop();
    if (!m_deckFrozen || !m_cfg.sponsorBlockEnabled || m_sponsorSegs.isEmpty() || !m_mediaLoaded || activeIsPaused())
        return;
    const double curPos = activePosition();
    const double spd = std::max(0.25, m_playbackSpeed);
    double nearestSec = -1.0;
    for (int i = 0; i < m_sponsorSegs.size(); ++i) {
        if (m_skippedSegs.contains(i))
            continue;
        const auto &seg = m_sponsorSegs.at(i);
        if (seg.endSec <= curPos + 0.3)
            continue;
        const double delta = std::max(0.05, (seg.startSec - curPos) / spd);
        if (nearestSec < 0.0 || delta < nearestSec)
            nearestSec = delta;
    }
    if (nearestSec >= 0.0)
        m_sponsorWakeTimer->start(static_cast<int>(std::lround(nearestSec * 1000.0)));
}

void TubeDeckWindow::setLittleCoreAffinity(bool littleOnly) {
#ifdef __linux__
    if (m_littleAffinityActive == littleOnly)
        return;
    const long ncpu = ::sysconf(_SC_NPROCESSORS_CONF);
    if (ncpu < 8) {
        m_littleAffinityActive = littleOnly;
        return;
    }
    if (littleOnly) {
        cpu_set_t mask;
        CPU_ZERO(&mask);
        for (int cpu = 0; cpu < 4; ++cpu)
            CPU_SET(cpu, &mask);
        if (::sched_setaffinity(0, sizeof(mask), &mask) == 0)
            m_littleAffinityActive = true;
    } else if (m_hasSavedCpuSet) {
        if (::sched_setaffinity(0, sizeof(m_savedCpuSet), &m_savedCpuSet) == 0)
            m_littleAffinityActive = false;
    } else {
        m_littleAffinityActive = false;
    }
#else
    m_littleAffinityActive = littleOnly;
#endif
}

void TubeDeckWindow::onVideoExtrasLoaded(const QString &videoId,
                                         const QVector<TubeChapter> &chapters,
                                         const QVector<TubeTrack> &related) {
    if (m_queueIdx < 0 || m_queueIdx >= m_queue.size() || m_queue.at(m_queueIdx).id != videoId)
        return;
    if (!chapters.isEmpty() && m_chapters.isEmpty()) {
        m_chapters = chapters;
        m_chapterCombo->clear();
        for (const auto &ch : m_chapters)
            m_chapterCombo->addItem(QStringLiteral("%1 (%2)").arg(ch.title, duoshared::formatDuration(ch.startSeconds)));
        m_chapterCombo->show();
    }
    if (!related.isEmpty()) {
        m_relatedTracks = related;
        if (m_stage) m_stage->setRelatedTracks(m_relatedTracks);
    }
}

void TubeDeckWindow::onSponsorSegmentsLoaded(const QString &videoId, const QVector<TubeSponsorSegment> &segments) {
    if (m_queueIdx >= 0 && m_queueIdx < m_queue.size() && m_queue.at(m_queueIdx).id == videoId) {
        m_sponsorSegs = segments;
        m_skippedSegs.clear();
        scheduleNextSponsorWake();
    }
}

void TubeDeckWindow::onArtworkReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (cacheKey == m_expectedArtKey && !pixmap.isNull())
        m_artLabel->setPixmap(duoshared::roundedCoverPixmap(pixmap, QSize(kDeckThumbW, kDeckThumbH), 8));
}

void TubeDeckWindow::updateNowPlayingCard() {
    if (m_queueIdx < 0 || m_queueIdx >= m_queue.size())
        return;
    const TubeTrack &t = m_queue.at(m_queueIdx);
    m_expectedArtKey = t.id;
    m_titleLabel->setText(t.displayTitle());
    m_artistLabel->setText(t.artist.isEmpty() ? QStringLiteral("YouTube") : t.artist);
    m_artLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(72, duoshared::AppId::DuoTube));
    if (!t.artworkUrl.isEmpty() && m_client)
        m_client->requestArtwork(t.id, t.artworkUrl);
    updateSubscribeAndFavoriteButtons();
}

void TubeDeckWindow::updateSubscribeAndFavoriteButtons() {
    if (m_queueIdx < 0 || m_queueIdx >= m_queue.size()) {
        if (m_subscribeBtn) m_subscribeBtn->setEnabled(false);
        if (m_favoriteBtn) m_favoriteBtn->setEnabled(false);
        return;
    }
    const QString cid = resolvedChannelId(m_queue.at(m_queueIdx));
    const bool hasChan = !cid.isEmpty();
    const bool isSub = hasChan && TubeConfigStore::isChannelSubscribed(m_subs, cid);
    const bool isFav = hasChan && TubeConfigStore::isChannelFavorited(m_subs, cid);
    if (m_subscribeBtn) {
        m_subscribeBtn->setEnabled(hasChan);
        m_subscribeBtn->setText(isSub ? QStringLiteral("✓ Sub") : QStringLiteral("+ Sub"));
    }
    if (m_favoriteBtn) {
        m_favoriteBtn->setEnabled(hasChan);
        m_favoriteBtn->setText(isFav ? QStringLiteral("★ Fav") : QStringLiteral("☆ Fav"));
    }
}

void TubeDeckWindow::toggleSubscribeChannel(const TubeChannel &ch) {
    if (ch.id.isEmpty())
        return;
    for (int i = 0; i < m_subs.size(); ++i) {
        if (m_subs[i].id.compare(ch.id, Qt::CaseInsensitive) == 0) {
            m_subs.removeAt(i);
            TubeConfigStore::saveSubscriptions(m_subs);
            if (m_stage) m_stage->setSubscriptions(m_subs);
            updateSubscribeAndFavoriteButtons();
            return;
        }
    }
    TubeChannel added = ch;
    if (added.name.isEmpty()) added.name = added.id;
    if (added.addedAtEpochMs <= 0) added.addedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
    m_subs.append(added);
    TubeConfigStore::saveSubscriptions(m_subs);
    if (m_stage) m_stage->setSubscriptions(m_subs);
    updateSubscribeAndFavoriteButtons();
}

void TubeDeckWindow::toggleFavoriteChannel(const TubeChannel &ch) {
    if (ch.id.isEmpty())
        return;
    if (!TubeConfigStore::isChannelSubscribed(m_subs, ch.id)) {
        // Favoriting a channel automatically subscribes + pins it as ★ Favorite!
        TubeChannel added = ch;
        if (added.name.isEmpty()) added.name = added.id;
        added.favorite = true;
        if (added.addedAtEpochMs <= 0) added.addedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
        m_subs.append(added);
    } else {
        TubeConfigStore::toggleChannelFavorite(m_subs, ch.id);
    }
    TubeConfigStore::saveSubscriptions(m_subs);
    if (m_stage) m_stage->setSubscriptions(m_subs);
    updateSubscribeAndFavoriteButtons();
}

void TubeDeckWindow::onToggleSubscribe() {
    if (m_queueIdx < 0 || m_queueIdx >= m_queue.size())
        return;
    toggleSubscribeChannel(channelFromTrack(m_queue.at(m_queueIdx)));
}

void TubeDeckWindow::onToggleFavorite() {
    if (m_queueIdx < 0 || m_queueIdx >= m_queue.size())
        return;
    toggleFavoriteChannel(channelFromTrack(m_queue.at(m_queueIdx)));
}

void TubeDeckWindow::onToggleMusicOnly(bool enabled) {
    if (m_cfg.musicOnlyMode == enabled)
        return;
    cancelNextUpCountdown();
    m_cfg.musicOnlyMode = enabled;
    TubeConfigStore::saveConfig(m_cfg);
    if (m_client) m_client->setConfig(m_cfg);
    if (m_cfgAudioOnlyCheck) {
        QSignalBlocker b(m_cfgAudioOnlyCheck);
        m_cfgAudioOnlyCheck->setChecked(enabled);
    }
    updateModeUiState();

    if (m_usingHardwareSink && m_sink && m_mediaLoaded) {
        // Seamless audio-only toggle via VIDEO_ENABLE on duotube-sink (zero re-resolve!)
        m_sinkVideoVisible = !enabled;
        m_sink->setVideoEnabled(!enabled);
        if (enabled) {
            if (m_stage) m_stage->exitHardwareSinkMode(m_lastDualScreen);
        } else {
            const bool oskOpen = m_cfg.mirrorOskToTop && m_oskWatcher && m_oskWatcher->isKeyboardOpen();
            if (!oskOpen && m_stage)
                m_stage->enterHardwareSinkMode();
        }
        updateVideoTelemetryLabel();
        syncPowerFlags();
        updateModeUiState();
        refreshHomeFeed();
        return;
    }

    if (m_mediaLoaded && m_queueIdx >= 0 && m_queueIdx < m_queue.size()) {
        playTrack(m_queue.at(m_queueIdx), activePosition(), activeIsPaused());
    } else if (enabled && m_stage && (!m_cfg.mirrorOskToTop || !m_oskWatcher || !m_oskWatcher->isKeyboardOpen())) {
        m_stage->showLibraryStage();
    }
    refreshHomeFeed();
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
        if (m_usingHardwareSink && m_sinkVideoVisible && m_sink) {
            m_sink->setVideoEnabled(false);
            m_stage->exitHardwareSinkMode(m_lastDualScreen);
        }
        if (!m_stage->isDeckDocked()) {
            m_stage->dockInteractiveDeck(m_rootStack);
            if (m_oskPlaceholder)
                m_oskPlaceholder->show();
        }
    } else if (m_stage->isDeckDocked()) {
        if (m_oskPlaceholder)
            m_oskPlaceholder->hide();
        m_stage->undockInteractiveDeck(m_outerLayout, this);
        if (m_usingHardwareSink && m_sinkVideoVisible && m_sink) {
            m_stage->enterHardwareSinkMode();
            m_sink->setVideoEnabled(true);
        }
    }
}

void TubeDeckWindow::onGamepadButton(int button) {
    noteUserDeckInteraction();
    using B = duoshared::DuoGamepad::Button;
    const auto b = static_cast<B>(button);
    if (isSettingsOpen()) {
        if (b == B::East)
            closeSettingsHub();
        return;
    }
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
