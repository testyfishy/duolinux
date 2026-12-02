#include "duomanga_app.h"
#include "duo_dark_trackpad.h"
#include "duo_gamepad.h"
#include "duo_haptics.h"
#include "duo_icon.h"
#include "duo_osk.h"
#include "duo_paths.h"
#include "duo_power.h"
#include "duo_stage_gestures.h"
#include "duo_ui.h"
#include "kavita_client.h"
#include "kavita_config.h"
#include "manga_loupe_widget.h"
#include "mangayomi_engine.h"
#include "suwayomi_client.h"

#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace duomanga {

namespace {

constexpr int kListCoverW = 46;
constexpr int kListCoverH = 64;
constexpr int kStageIdleCoverW = 210;
constexpr int kStageIdleCoverH = 290;

constexpr int kBrowserRoleTitle = Qt::UserRole + 100;
constexpr int kBrowserRoleSubtitle = Qt::UserRole + 101;
constexpr int kBrowserRoleInLibrary = Qt::UserRole + 102;
constexpr int kBrowserRoleOfflineCount = Qt::UserRole + 103;
constexpr int kBrowserRoleTotalChapters = Qt::UserRole + 104;
constexpr int kBrowserRoleBroken = Qt::UserRole + 105;
constexpr int kBrowserRoleBrokenReason = Qt::UserRole + 106;
constexpr int kBrowserRoleHasCovers = Qt::UserRole + 107;

void applyBrightVerticalScrollbar(QAbstractScrollArea *area) {
    if (!area)
        return;
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    if (QScrollBar *vsb = area->verticalScrollBar()) {
        vsb->setStyleSheet(QStringLiteral(
            "QScrollBar:vertical {"
            "  background: #161E2B;"
            "  width: 24px;"
            "  margin: 2px;"
            "  border-radius: 10px;"
            "  border: 1px solid #334155;"
            "}"
            "QScrollBar::handle:vertical {"
            "  background: #A855F7;"
            "  min-height: 52px;"
            "  border-radius: 8px;"
            "  border: 2px solid #E9D5FF;"
            "}"
            "QScrollBar::handle:vertical:hover, QScrollBar::handle:vertical:pressed {"
            "  background: #C084FC;"
            "  border: 2px solid #FFFFFF;"
            "}"
            "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical {"
            "  height: 0px;"
            "  background: none;"
            "}"
            "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical {"
            "  background: none;"
            "}"));
    }
}

void constrainComboBox(QComboBox *cb, int minChars = 8) {
    if (!cb)
        return;
    cb->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    cb->setMinimumContentsLength(minChars);
    cb->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    duoshared::enableTouchCombo(cb);
}

void constrainListWidget(QListWidget *lw) {
    if (!lw)
        return;
    lw->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    lw->setTextElideMode(Qt::ElideRight);
    lw->setWordWrap(true);
    lw->setUniformItemSizes(false);
    duoshared::enableTouchScroll(lw);
}

void constrainLabel(QLabel *lbl) {
    if (!lbl)
        return;
    lbl->setWordWrap(true);
    lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
}

void constrainBodyLabel(QLabel *lbl) {
    if (!lbl)
        return;
    lbl->setWordWrap(true);
    lbl->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
}

MangaBrowserViewMode parseBrowserViewMode(const QString &mode) {
    const QString m = mode.trimmed().toLower();
    if (m == QLatin1String("cards"))
        return MangaBrowserViewMode::Cards;
    if (m == QLatin1String("compact"))
        return MangaBrowserViewMode::Compact;
    return MangaBrowserViewMode::List;
}

QString browserViewModeKey(MangaBrowserViewMode mode) {
    switch (mode) {
    case MangaBrowserViewMode::Cards: return QStringLiteral("cards");
    case MangaBrowserViewMode::Compact: return QStringLiteral("compact");
    case MangaBrowserViewMode::List: return QStringLiteral("list");
    }
    return QStringLiteral("cards");
}

QString elideClean(const QString &raw, int maxChars) {
    const QString s = raw.simplified();
    if (maxChars <= 3 || s.size() <= maxChars)
        return s;
    const QString slice = s.left(maxChars - 1);
    const int sp = slice.lastIndexOf(QLatin1Char(' '));
    const QString base = (sp >= (maxChars * 2) / 3) ? slice.left(sp).trimmed() : slice.trimmed();
    return base + QStringLiteral("…");
}

QString formatCompactRepoName(const QString &url) {
    const QUrl u(url);
    if (!u.isValid() || u.host().isEmpty())
        return url.left(42);
    const QStringList segs = u.path().split(QLatin1Char('/'), Qt::SkipEmptyParts);
    if (segs.size() >= 2 && (u.host().contains(QLatin1String("github")) || u.host().contains(QLatin1String("gitlab"))))
        return QStringLiteral("%1/%2 · %3").arg(segs.at(0), segs.at(1), segs.last());
    if (!segs.isEmpty())
        return QStringLiteral("%1 · %2").arg(u.host(), segs.last());
    return u.host();
}

QString makeLibraryId(const QString &name) {
    QString slug;
    for (const QChar c : name.toLower()) {
        if (c.isLetterOrNumber())
            slug.append(c);
        else if (!slug.isEmpty() && slug.back() != QLatin1Char('_'))
            slug.append(QLatin1Char('_'));
    }
    if (slug.isEmpty())
        slug = QStringLiteral("lib");
    return QStringLiteral("lib_%1_%2").arg(slug.left(18), QUuid::createUuid().toString(QUuid::Id128).left(6));
}

QString seriesCoverCacheKey(const KavitaSeries &s) {
    if (!s.externalBackend.isEmpty())
        return QStringLiteral("ext_%1").arg(s.externalUniqueKey());
    return QStringLiteral("series_%1").arg(s.id > 0 ? QString::number(s.id) : s.seriesMetaKey());
}

QColor canvasBackgroundColor(const QString &canvasTheme) {
    const QString k = canvasTheme.trimmed().toLower();
    if (k == QLatin1String("midnight") || k == QLatin1String("black") ||
        k == QLatin1String("amoled") || k == QLatin1String("pure_black") ||
        k == QLatin1String("amoled_black"))
        return QColor(15, 23, 42);
    if (k == QLatin1String("paper") || k == QLatin1String("white"))
        return QColor(250, 249, 246);
    return QColor(24, 28, 36);
}

QString formatSeriesSubtitle(const KavitaSeries &s, int offlineCount = 0) {
    QStringList meta;
    if (!s.externalSourceName.isEmpty())
        meta.append(s.externalSourceName);
    else if (!s.libraryName.isEmpty())
        meta.append(s.libraryName);
    if (!s.author.isEmpty())
        meta.append(s.author);
    if (!s.status.isEmpty() && s.status.compare(QLatin1String("Unknown"), Qt::CaseInsensitive) != 0)
        meta.append(s.status);
    if (s.totalChapters > 0)
        meta.append(QStringLiteral("%1 ch").arg(s.totalChapters));
    else if (s.pages > 0) {
        if (s.pagesRead > 0)
            meta.append(QStringLiteral("%1/%2p").arg(s.pagesRead).arg(s.pages));
        else
            meta.append(QStringLiteral("%1 pages").arg(s.pages));
    }
    if (s.unreadCount > 0)
        meta.append(QStringLiteral("%1 unread").arg(s.unreadCount));
    if (offlineCount > 0)
        meta.append(QStringLiteral("%1 offline").arg(offlineCount));
    if (!s.tags.isEmpty()) {
        QStringList shown;
        for (const QString &t : s.tags) {
            if (t.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0 && s.favorite)
                continue;
            shown.append(QStringLiteral("#") + t);
            if (shown.size() >= 3)
                break;
        }
        if (!shown.isEmpty())
            meta.append(shown.join(QLatin1Char(' ')));
    }
    return meta.join(QStringLiteral(" · "));
}

QString formatSeriesRowLine(const KavitaSeries &s, int offlineCount = 0) {
    QString title = s.displayTitle();
    if (s.favorite)
        title = QStringLiteral("★ ") + title;
    const QString sub = formatSeriesSubtitle(s, offlineCount);
    return sub.isEmpty() ? title : (title + QLatin1Char('\n') + sub);
}

QString formatChapterSubtitle(const KavitaChapter &ch) {
    QStringList meta;
    if (!ch.seriesTitle.isEmpty())
        meta.append(ch.seriesTitle);
    if (ch.pages > 0) {
        meta.append(QStringLiteral("%1/%2p").arg(std::min(ch.pagesRead, ch.pages)).arg(ch.pages));
        if (ch.pagesRead >= ch.pages)
            meta.append(QStringLiteral("✓ Read"));
    } else if (ch.pagesRead > 0) {
        meta.append(QStringLiteral("Page %1").arg(ch.pagesRead));
    }
    if (ch.isDownloadedOffline)
        meta.append(QStringLiteral("Offline"));
    return meta.join(QStringLiteral(" · "));
}

QString formatChapterTitle(const KavitaChapter &ch) {
    if (ch.pages > 0 && ch.pagesRead >= ch.pages)
        return QStringLiteral("✓ ") + ch.displayTitle();
    return ch.displayTitle();
}

QString formatExtensionRow(const MangaExtensionMeta &e) {
    QStringList meta;
    if (!e.lang.isEmpty())
        meta.append(e.lang.toUpper());
    if (!e.version.isEmpty())
        meta.append(QStringLiteral("v") + e.version);
    if (e.hasUpdate)
        meta.append(QStringLiteral("Update Available"));
    else if (e.installed)
        meta.append(QStringLiteral("Installed ✓"));
    if (e.isNsfw)
        meta.append(QStringLiteral("18+"));
    return e.name + QLatin1Char('\n') + meta.join(QStringLiteral(" · "));
}

double parseChapterNumberValue(const KavitaChapter &ch) {
    bool ok = false;
    const double direct = ch.number.trimmed().toDouble(&ok);
    if (ok && direct >= 0.0)
        return direct;
    static const QRegularExpression re(QStringLiteral("(?:ch(?:apter|\\.)?\\s*|#)(\\d+(?:\\.\\d+)?)"),
                                       QRegularExpression::CaseInsensitiveOption);
    const auto m = re.match(ch.title);
    if (m.hasMatch())
        return m.captured(1).toDouble();
    static const QRegularExpression anyNum(QStringLiteral("(\\d+(?:\\.\\d+)?)"));
    const auto m2 = anyNum.match(ch.title);
    if (m2.hasMatch())
        return m2.captured(1).toDouble();
    return -1.0;
}

// ---------------------------------------------------------------------------
// Cover Badges (Exact DuoRead Parity: Sapphire ✓ Library, Emerald ✓ Offline, Red ✕)
// ---------------------------------------------------------------------------

QPixmap applyLibraryBadgePixmap(const QPixmap &base) {
    if (base.isNull())
        return base;
    QPixmap dst = base.copy();
    QPainter p(&dst);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    if (dst.width() < 76) {
        const int sz = std::clamp(dst.width() / 4, 9, 13);
        const QRectF dot(3, 3, sz, sz);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(11, 15, 23, 225));
        p.drawEllipse(dot.adjusted(-1.2, -1.2, 1.2, 1.2));
        p.setBrush(QColor(2, 132, 199));
        p.drawEllipse(dot);
        p.setPen(QPen(QColor(56, 189, 248), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(dot);
        return dst;
    }

    const QString label = QStringLiteral("✓ Library");
    QFont f = p.font();
    f.setFamily(QStringLiteral("Noto Sans"));
    f.setBold(true);
    f.setPixelSize(11);
    p.setFont(f);
    const QFontMetrics fm(f);
    const int tw = fm.horizontalAdvance(label);
    const int th = fm.height();
    const int bw = std::min(dst.width() - 40, tw + 14);
    const int bh = th + 6;
    const QRectF pill(4, 4, bw, bh);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(11, 15, 23, 210));
    p.drawRoundedRect(pill.adjusted(-1.0, -1.0, 1.0, 1.0), (bh + 2) / 2.0, (bh + 2) / 2.0);
    p.setPen(QPen(QColor(56, 189, 248, 235), 1.2));
    p.setBrush(QColor(2, 132, 199, 244));
    p.drawRoundedRect(pill, bh / 2.0, bh / 2.0);
    p.setPen(QColor(255, 255, 255));
    p.drawText(pill, Qt::AlignCenter, label);
    return dst;
}

QPixmap applyOfflineBadgePixmap(const QPixmap &base, int offlineCount, int totalChapters) {
    if (base.isNull() || offlineCount <= 0)
        return base;
    QPixmap dst = base.copy();
    QPainter p(&dst);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    if (dst.width() < 42) {
        const int sz = std::clamp(dst.width() / 3, 8, 12);
        const QRectF dot(dst.width() - sz - 2, dst.height() - sz - 2, sz, sz);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(11, 15, 23, 225));
        p.drawEllipse(dot.adjusted(-1.0, -1.0, 1.0, 1.0));
        p.setBrush(QColor(16, 185, 129));
        p.drawEllipse(dot);
        return dst;
    }

    const QString label = (totalChapters <= 0 || offlineCount >= totalChapters)
                              ? QStringLiteral("✓ Offline")
                              : QStringLiteral("⬇ %1 ch").arg(offlineCount);
    QFont f = p.font();
    f.setFamily(QStringLiteral("Noto Sans"));
    f.setBold(true);
    f.setPixelSize(dst.width() >= 90 ? 11 : 9);
    p.setFont(f);
    const QFontMetrics fm(f);
    const int tw = fm.horizontalAdvance(label);
    const int th = fm.height();
    const int padX = dst.width() >= 90 ? 6 : 4;
    const int padY = dst.width() >= 90 ? 3 : 2;
    const int bw = std::min(dst.width() - 6, tw + padX * 2);
    const int bh = th + padY * 2;
    const QRectF pill(dst.width() - bw - 4, dst.height() - bh - 4, bw, bh);

    p.setPen(QPen(QColor(11, 15, 23, 220), 1.5));
    p.setBrush(QColor(5, 150, 105, 240));
    p.drawRoundedRect(pill, bh / 2.0, bh / 2.0);
    p.setPen(QColor(255, 255, 255));
    p.drawText(pill, Qt::AlignCenter, label);
    return dst;
}

QPixmap applyBrokenBadgePixmap(const QPixmap &base) {
    if (base.isNull())
        return base;
    QPixmap dst = base.copy();
    QPainter p(&dst);
    p.setRenderHint(QPainter::Antialiasing, true);
    const int minDim = std::min(dst.width(), dst.height());
    const int badgeSize = std::clamp(minDim / 3, 14, 30);
    const int pad = std::max(2, badgeSize / 8);
    const QRectF r(dst.width() - badgeSize - pad, pad, badgeSize, badgeSize);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(11, 15, 23, 225));
    p.drawEllipse(r.adjusted(-1.5, -1.5, 1.5, 1.5));
    p.setBrush(QColor(239, 68, 68));
    p.drawEllipse(r);
    const qreal inset = badgeSize * 0.28;
    QPen xPen(QColor(255, 255, 255), std::max(1.8, badgeSize * 0.13), Qt::SolidLine, Qt::RoundCap);
    p.setPen(xPen);
    p.drawLine(QPointF(r.left() + inset, r.top() + inset), QPointF(r.right() - inset, r.bottom() - inset));
    p.drawLine(QPointF(r.right() - inset, r.top() + inset), QPointF(r.left() + inset, r.bottom() - inset));
    return dst;
}

QPixmap applyCoverBadges(const QPixmap &base, bool broken, int offlineCount, int totalChapters, bool inLibrary = false) {
    QPixmap out = base;
    if (inLibrary)
        out = applyLibraryBadgePixmap(out);
    if (offlineCount > 0)
        out = applyOfflineBadgePixmap(out, offlineCount, totalChapters);
    if (broken)
        out = applyBrokenBadgePixmap(out);
    return out;
}

class MangaBrowserDelegate final : public QStyledItemDelegate {
public:
    explicit MangaBrowserDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent) {}

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        const auto *lv = qobject_cast<const QListView *>(option.widget);
        const bool isCards = (lv && lv->viewMode() == QListView::IconMode);
        const bool hasCovers = index.data(kBrowserRoleHasCovers).toBool();
        const bool inLibrary = index.data(kBrowserRoleInLibrary).toBool();
        const int offlineCount = index.data(kBrowserRoleOfflineCount).toInt();
        const int totalChapters = index.data(kBrowserRoleTotalChapters).toInt();
        const bool broken = index.data(kBrowserRoleBroken).toBool();

        if (isCards || (!hasCovers && !inLibrary && offlineCount <= 0 && !broken)) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }

        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);

        QStyleOptionViewItem bgOpt(opt);
        bgOpt.text.clear();
        bgOpt.icon = QIcon();
        bgOpt.features &= ~(QStyleOptionViewItem::HasDisplay | QStyleOptionViewItem::HasDecoration);
        const QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &bgOpt, painter, opt.widget);

        painter->save();
        painter->setRenderHint(QPainter::Antialiasing, true);
        painter->setRenderHint(QPainter::TextAntialiasing, true);

        const QRect rowRect = opt.rect;
        const bool isCompact = (rowRect.height() <= 56);
        int textLeft = rowRect.left() + 10;

        if (!opt.icon.isNull() && opt.decorationSize.isValid() && !opt.decorationSize.isEmpty()) {
            const QSize icSz = opt.decorationSize;
            const int iy = rowRect.top() + (rowRect.height() - icSz.height()) / 2;
            const QRect icRect(textLeft, iy, icSz.width(), icSz.height());
            opt.icon.paint(painter, icRect, Qt::AlignCenter,
                           (opt.state & QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled,
                           (opt.state & QStyle::State_Selected) ? QIcon::On : QIcon::Off);
            textLeft = icRect.right() + 12;
        }

        struct PillSpec {
            QString text;
            QColor bg;
            QColor border;
            QColor fg;
        };
        QVector<PillSpec> pills;
        if (inLibrary) {
            pills.append(PillSpec{
                QStringLiteral("✓ Library"),
                QColor(2, 132, 199),
                QColor(56, 189, 248),
                QColor(255, 255, 255)});
        }
        if (offlineCount > 0) {
            const QString offLabel = (totalChapters <= 0 || offlineCount >= totalChapters)
                                         ? QStringLiteral("✓ Offline")
                                         : QStringLiteral("⬇ %1 ch").arg(offlineCount);
            pills.append(PillSpec{
                offLabel,
                QColor(5, 150, 105),
                QColor(16, 185, 129),
                QColor(255, 255, 255)});
        }
        if (broken) {
            pills.append(PillSpec{
                isCompact ? QStringLiteral("✕") : QStringLiteral("✕ Broken"),
                QColor(220, 38, 38),
                QColor(248, 113, 113),
                QColor(255, 255, 255)});
        }

        QFont pillFont = opt.font;
        pillFont.setFamily(QStringLiteral("Noto Sans"));
        pillFont.setBold(true);
        pillFont.setPixelSize(isCompact ? 11 : 12);
        const QFontMetrics pillFm(pillFont);
        const int pillPadX = isCompact ? 8 : 9;
        const int pillH = isCompact ? 22 : 24;
        const int pillGap = 6;
        int rightCursor = rowRect.right() - 24;

        painter->setFont(pillFont);
        for (const auto &pill : pills) {
            const int pw = pillFm.horizontalAdvance(pill.text) + pillPadX * 2;
            const int px = rightCursor - pw;
            if (px < textLeft + 90)
                break;
            const QRectF pr(px, rowRect.top() + (rowRect.height() - pillH) / 2.0, pw, pillH);
            painter->setPen(QPen(pill.border, 1.2));
            painter->setBrush(pill.bg);
            painter->drawRoundedRect(pr, pillH / 2.0, pillH / 2.0);
            painter->setPen(pill.fg);
            painter->drawText(pr, Qt::AlignCenter, pill.text);
            rightCursor = px - pillGap;
        }

        const int textRight = std::max(textLeft + 40, rightCursor - 6);
        const QRect textRect(textLeft, rowRect.top() + 4, textRight - textLeft, rowRect.height() - 8);
        const QString title = index.data(kBrowserRoleTitle).toString();
        const QString subtitle = index.data(kBrowserRoleSubtitle).toString();
        const QString brokenReason = index.data(kBrowserRoleBrokenReason).toString();
        const QString brokenTag = broken
                                      ? (brokenReason.isEmpty() ? QStringLiteral("✕ Unavailable")
                                                                : QStringLiteral("✕ %1").arg(brokenReason))
                                      : QString();
        const QString effSub = brokenTag.isEmpty()
                                   ? subtitle
                                   : (subtitle.isEmpty() ? brokenTag : (brokenTag + QStringLiteral(" · ") + subtitle));

        QColor titleColor = broken
                                ? QColor(248, 113, 113)
                                : ((opt.state & QStyle::State_Selected)
                                       ? opt.palette.color(QPalette::HighlightedText)
                                       : opt.palette.color(QPalette::Text));
        if (!titleColor.isValid())
            titleColor = QColor(241, 245, 249);
        QColor subColor = titleColor;
        subColor.setAlphaF(broken ? 0.88 : 0.72);

        if (isCompact) {
            QFont f = opt.font;
            f.setBold(true);
            painter->setFont(f);
            const QFontMetrics fm(f);
            const QString combined = effSub.isEmpty() ? title : (title + QStringLiteral("  ·  ") + effSub);
            painter->setPen(titleColor);
            painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                              fm.elidedText(combined, Qt::ElideRight, textRect.width()));
        } else {
            QFont titleFont = opt.font;
            titleFont.setBold(true);
            const QFontMetrics tfm(titleFont);
            const int titleH = tfm.height() + 2;

            QFont subFont = opt.font;
            subFont.setBold(false);
            if (subFont.pixelSize() > 12)
                subFont.setPixelSize(subFont.pixelSize() - 1);
            else if (subFont.pointSize() > 9)
                subFont.setPointSize(subFont.pointSize() - 1);
            const QFontMetrics sfm(subFont);

            if (effSub.isEmpty()) {
                painter->setFont(titleFont);
                painter->setPen(titleColor);
                painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                                  tfm.elidedText(title, Qt::ElideRight, textRect.width()));
            } else {
                const int subH = sfm.height() + 2;
                const int blockH = titleH + 3 + subH;
                const int topY = textRect.top() + std::max(0, (textRect.height() - blockH) / 2);
                const QRect tRect(textRect.left(), topY, textRect.width(), titleH);
                const QRect sRect(textRect.left(), topY + titleH + 3, textRect.width(),
                                  std::max(subH, textRect.bottom() - (topY + titleH + 3)));
                painter->setFont(titleFont);
                painter->setPen(titleColor);
                painter->drawText(tRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                                  tfm.elidedText(title, Qt::ElideRight, tRect.width()));
                painter->setFont(subFont);
                painter->setPen(subColor);
                painter->drawText(sRect, Qt::AlignTop | Qt::AlignLeft | Qt::TextSingleLine,
                                  sfm.elidedText(effSub, Qt::ElideRight, sRect.width()));
            }
        }

        painter->restore();
    }
};

} // namespace

// ---------------------------------------------------------------------------
// DuoToggleCheckBox (Custom Vector QPainter: Bold White ✓ ON / Bold Red ✕ OFF)
// ---------------------------------------------------------------------------

DuoToggleCheckBox::DuoToggleCheckBox(const QString &text, QWidget *parent)
    : QCheckBox(text, parent) {
    setMinimumHeight(44);
    setMaximumHeight(46);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_StyledBackground, false);
}

void DuoToggleCheckBox::setLightMode(bool light) {
    if (m_lightMode != light) {
        m_lightMode = light;
        update();
    }
}

QRect DuoToggleCheckBox::indicatorRect() const {
    constexpr int kBoxSize = 28;
    const int y = (height() - kBoxSize) / 2;
    return QRect(2, std::max(0, y), kBoxSize, kBoxSize);
}

QSize DuoToggleCheckBox::sizeHint() const {
    const QFontMetrics fm(font());
    const int textW = fm.horizontalAdvance(text());
    return QSize(std::max(140, 42 + textW + 8), 44);
}

QSize DuoToggleCheckBox::minimumSizeHint() const {
    return QSize(110, 44);
}

bool DuoToggleCheckBox::hitButton(const QPoint &pos) const {
    return rect().contains(pos);
}

void DuoToggleCheckBox::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const bool checked = isChecked();
    const bool enabled = isEnabled();
    const bool hovered = underMouse();
    const bool pressed = isDown();
    const bool lightTheme = m_lightMode;

    const QRect box = indicatorRect();
    const QRectF boxF(box.x() + 0.75, box.y() + 0.75, box.width() - 1.5, box.height() - 1.5);

    if (!enabled)
        p.setOpacity(0.45);

    if (hasFocus()) {
        p.setPen(QPen(QColor(QStringLiteral("#C084FC")), 2.0));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(rect()).adjusted(1.0, 2.0, -1.0, -2.0), 10.0, 10.0);
    }

    if (checked) {
        // ON: DuoManga violet rounded box (#7E22CE / #A855F7) + crisp bold white checkmark (✓)
        const QColor fill = pressed ? QColor(QStringLiteral("#6B21A8"))
                                    : (hovered ? QColor(QStringLiteral("#A855F7"))
                                               : QColor(QStringLiteral("#7E22CE")));
        p.setBrush(fill);
        p.setPen(QPen(QColor(QStringLiteral("#C084FC")), 1.5));
        p.drawRoundedRect(boxF, 7.5, 7.5);

        QPainterPath checkPath;
        const qreal bx = box.x();
        const qreal by = box.y();
        const qreal bw = box.width();
        const qreal bh = box.height();
        checkPath.moveTo(bx + bw * 0.22, by + bh * 0.52);
        checkPath.lineTo(bx + bw * 0.42, by + bh * 0.73);
        checkPath.lineTo(bx + bw * 0.78, by + bh * 0.29);

        QPen checkPen(QColor(255, 255, 255), 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(checkPen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(checkPath);
    } else {
        // OFF: Subtle dark/bordered rounded box (#1E293B / #475569) + bold crimson X (✕)
        const QColor fill = lightTheme
                                ? (hovered ? QColor(QStringLiteral("#CBD5E1")) : QColor(QStringLiteral("#E2E8F0")))
                                : (hovered ? QColor(QStringLiteral("#26354B")) : QColor(QStringLiteral("#1E293B")));
        const QColor border = lightTheme ? QColor(QStringLiteral("#94A3B8")) : QColor(QStringLiteral("#475569"));
        p.setBrush(fill);
        p.setPen(QPen(border, 1.5));
        p.drawRoundedRect(boxF, 7.5, 7.5);

        QPainterPath xPath;
        const qreal bx = box.x();
        const qreal by = box.y();
        const qreal bw = box.width();
        const qreal bh = box.height();
        xPath.moveTo(bx + bw * 0.28, by + bh * 0.28);
        xPath.lineTo(bx + bw * 0.72, by + bh * 0.72);
        xPath.moveTo(bx + bw * 0.72, by + bh * 0.28);
        xPath.lineTo(bx + bw * 0.28, by + bh * 0.72);

        QPen xPen(QColor(QStringLiteral("#EF4444")), 2.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(xPen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(xPath);
    }

    QFont tf = font();
    tf.setPixelSize(13);
    tf.setWeight(checked ? QFont::DemiBold : QFont::Medium);
    p.setFont(tf);

    const QColor textCol = lightTheme
                               ? QColor(QStringLiteral("#0F172A"))
                               : (checked ? QColor(QStringLiteral("#F1F5F9")) : QColor(QStringLiteral("#CBD5E1")));
    p.setPen(textCol);

    const QRect textRect(box.right() + 10, 0, std::max(0, width() - box.right() - 14), height());
    const QFontMetrics fm(tf);
    const QString elided = fm.elidedText(text(), Qt::ElideRight, textRect.width());
    p.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter, elided);
}

// ---------------------------------------------------------------------------
// MangaStageWindow (Top Screen DSI-1 1200x675)
// ---------------------------------------------------------------------------

MangaStageWindow::MangaStageWindow(KavitaClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoManga Reader"));
    setFocusPolicy(Qt::StrongFocus);

    const KavitaConfig cfg = m_client ? m_client->config() : KavitaConfigStore::load();
    m_viewMode = parseMangaViewMode(cfg.viewMode);
    m_direction = parseReadingDirection(cfg.readingDirection);
    m_zoomPercent = std::clamp(cfg.zoomPercent, 100, 175);
    m_canvasTheme = cfg.canvasTheme.trimmed().isEmpty() ? QStringLiteral("softdark") : cfg.canvasTheme;
    m_continuousChapters = cfg.continuousChapters;
    m_browserViewMode = parseBrowserViewMode(cfg.libraryViewMode);
    m_edgeFlowCooldown.start();

    m_pageNotifyTimer = new QTimer(this);
    m_pageNotifyTimer->setSingleShot(true);
    m_pageNotifyTimer->setInterval(260);
    connect(m_pageNotifyTimer, &QTimer::timeout, this, [this]() {
        if (m_pageNotifyDirty && m_hasChapter) {
            m_pageNotifyDirty = false;
            Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
        }
    });

    m_progressSyncTimer = new QTimer(this);
    m_progressSyncTimer->setSingleShot(true);
    m_progressSyncTimer->setInterval(1200);
    connect(m_progressSyncTimer, &QTimer::timeout, this, &MangaStageWindow::flushProgressSync);

    m_bannerTimer = new QTimer(this);
    m_bannerTimer->setSingleShot(true);
    connect(m_bannerTimer, &QTimer::timeout, this, [this]() {
        if (m_bannerPill)
            m_bannerPill->hide();
    });

    buildUi();
    applyTheme(duoshared::parseThemeMode(cfg.themeMode));

    if (m_client) {
        connect(m_client, &KavitaClient::pageReady, this, &MangaStageWindow::onPageReady);
        connect(m_client, &KavitaClient::pageDecodedReady, this, &MangaStageWindow::onPageDecodedReady);
        connect(m_client, &KavitaClient::coverReady, this, &MangaStageWindow::onCoverReady);
    }
}

void MangaStageWindow::buildUi() {
    auto *rootLay = new QVBoxLayout(this);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(0);

    m_stack = new QStackedWidget(this);
    rootLay->addWidget(m_stack);

    // Page 0: Idle Showcase
    auto *idlePage = new QWidget(this);
    idlePage->setObjectName(QStringLiteral("PageContainer"));
    auto *idleOuter = new QVBoxLayout(idlePage);
    idleOuter->setContentsMargins(64, 48, 64, 48);
    idleOuter->setAlignment(Qt::AlignCenter);

    auto *card = new QFrame(idlePage);
    card->setObjectName(QStringLiteral("CardFrame"));
    card->setMaximumWidth(860);
    auto *cardLay = new QHBoxLayout(card);
    cardLay->setContentsMargins(28, 28, 28, 28);
    cardLay->setSpacing(28);

    m_idleCoverLabel = new QLabel(card);
    m_idleCoverLabel->setFixedSize(kStageIdleCoverW, kStageIdleCoverH);
    m_idleCoverLabel->setAlignment(Qt::AlignCenter);
    m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(128, duoshared::AppId::DuoManga));

    auto *txtCol = new QVBoxLayout();
    txtCol->setSpacing(10);
    auto *brandLbl = new QLabel(QStringLiteral("DUOMANGA"), card);
    brandLbl->setObjectName(QStringLiteral("AccentText"));

    m_idleTitleLabel = new QLabel(QStringLiteral("Ready to Read"), card);
    m_idleTitleLabel->setObjectName(QStringLiteral("PageTitle"));
    m_idleTitleLabel->setWordWrap(true);

    m_idleMetaLabel = new QLabel(QString(), card);
    m_idleMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_idleMetaLabel->setWordWrap(true);

    txtCol->addStretch(1);
    txtCol->addWidget(brandLbl);
    txtCol->addWidget(m_idleTitleLabel);
    txtCol->addWidget(m_idleMetaLabel);
    txtCol->addStretch(1);

    cardLay->addWidget(m_idleCoverLabel);
    cardLay->addLayout(txtCol, 1);
    idleOuter->addWidget(card);
    m_stack->addWidget(idlePage);

    // Page 1: Full-Bleed Pure-Art 60fps GPU Manga Canvas Stage
    auto *stagePage = new QWidget(this);
    stagePage->setObjectName(QStringLiteral("DuoRoot"));
    auto *stageLay = new QVBoxLayout(stagePage);
    stageLay->setContentsMargins(0, 0, 0, 0);
    stageLay->setSpacing(0);

    m_mangaCanvas = new SmoothMangaCanvas(stagePage);
    m_mangaCanvas->setObjectName(QStringLiteral("DuoMangaCanvas"));
    m_mangaCanvas->setCanvasBackground(canvasBackgroundColor(m_canvasTheme));
    connect(m_mangaCanvas, &SmoothMangaCanvas::scrolled, this, [this](double, double) {
        onCanvasScrolled();
    });
    connect(m_mangaCanvas, &SmoothMangaCanvas::overscrollEdge, this, &MangaStageWindow::onCanvasOverscrollEdge);
    connect(m_mangaCanvas, &SmoothMangaCanvas::singlePageTapRequested, this, [this](int visualDelta) {
        stepHorizontal(visualDelta);
    });
    connect(m_mangaCanvas, &SmoothMangaCanvas::canvasTapped, this, [this]() {
        if (m_hasChapter && !m_loadedPages.contains(m_currentPage) && m_client)
            requestWindowAround(m_currentPage);
    });
    connect(m_mangaCanvas, &SmoothMangaCanvas::autoScrollStateChanged,
            this, &MangaStageWindow::autoScrollChanged);
    connect(m_mangaCanvas, &SmoothMangaCanvas::panelStateChanged,
            this, &MangaStageWindow::panelStateChanged);

    stageLay->addWidget(m_mangaCanvas, 1);
    m_stack->addWidget(stagePage);

    m_bannerPill = new QLabel(stagePage);
    m_bannerPill->setStyleSheet(QStringLiteral(
        "background-color: rgba(16, 10, 26, 232);"
        "color: #F3E8FF;"
        "border: 1px solid #C084FC;"
        "border-radius: 12px;"
        "padding: 8px 18px;"
        "font-size: 14px;"
        "font-weight: 700;"));
    m_bannerPill->hide();

    // Page 2: Interactive Top-Screen OSK Dock Host
    m_oskDockHost = new duoshared::DuoOskDockHost(duoshared::AppId::DuoManga, this);
    m_stack->addWidget(m_oskDockHost);

    // Page 3: Full-Height Dual-Screen Visual Browser Stage (Cards / List / Compact + Badges + Long-Press + Fast Scrub)
    auto *browserPage = new QWidget(this);
    browserPage->setObjectName(QStringLiteral("DuoRoot"));
    auto *bLay = new QVBoxLayout(browserPage);
    bLay->setContentsMargins(18, 12, 18, 12);
    bLay->setSpacing(8);

    auto *bHdr = new QHBoxLayout();
    bHdr->setSpacing(10);
    m_browserKickerLabel = new QLabel(QStringLiteral("LIBRARY"), browserPage);
    m_browserKickerLabel->setObjectName(QStringLiteral("AccentText"));
    m_browserTitleLabel = new QLabel(QStringLiteral("DuoManga"), browserPage);
    m_browserTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
    m_browserTitleLabel->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 700; color: #E2E8F0;"));
    constrainLabel(m_browserTitleLabel);
    bHdr->addWidget(m_browserKickerLabel);
    bHdr->addWidget(m_browserTitleLabel, 1);

    m_browserViewToggleWrap = new QWidget(browserPage);
    auto *vtLay = new QHBoxLayout(m_browserViewToggleWrap);
    vtLay->setContentsMargins(0, 0, 0, 0);
    vtLay->setSpacing(4);
    m_viewCardsBtn = new QPushButton(QStringLiteral("▦ Cards"), m_browserViewToggleWrap);
    m_viewListBtn = new QPushButton(QStringLiteral("☰ List"), m_browserViewToggleWrap);
    m_viewCompactBtn = new QPushButton(QStringLiteral("≡ Compact"), m_browserViewToggleWrap);
    for (QPushButton *b : {m_viewCardsBtn, m_viewListBtn, m_viewCompactBtn}) {
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setMinimumHeight(34);
        b->setMinimumWidth(86);
        vtLay->addWidget(b);
    }
    connect(m_viewCardsBtn, &QPushButton::clicked, this, [this]() {
        setBrowserViewMode(QStringLiteral("cards"));
        Q_EMIT browserViewModeChanged(QStringLiteral("cards"));
    });
    connect(m_viewListBtn, &QPushButton::clicked, this, [this]() {
        setBrowserViewMode(QStringLiteral("list"));
        Q_EMIT browserViewModeChanged(QStringLiteral("list"));
    });
    connect(m_viewCompactBtn, &QPushButton::clicked, this, [this]() {
        setBrowserViewMode(QStringLiteral("compact"));
        Q_EMIT browserViewModeChanged(QStringLiteral("compact"));
    });
    bHdr->addWidget(m_browserViewToggleWrap);
    bLay->addLayout(bHdr);

    const QColor mangaAccent(duoshared::appBrand(duoshared::AppId::DuoManga).accentHex);

    m_browserList = new QListWidget(browserPage);
    m_browserList->setItemDelegate(new MangaBrowserDelegate(m_browserList));
    m_browserList->setIconSize(QSize(50, 72));
    m_browserList->setContextMenuPolicy(Qt::CustomContextMenu);
    constrainListWidget(m_browserList);
    m_browserList->viewport()->installEventFilter(this);

    m_browserLongPressTimer = new QTimer(this);
    m_browserLongPressTimer->setSingleShot(true);
    m_browserLongPressTimer->setInterval(520);
    connect(m_browserLongPressTimer, &QTimer::timeout, this, [this]() {
        if (!m_browserList || m_browserPressRow < 0 || m_browserPressRow >= m_browserList->count())
            return;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - m_lastContextMenuMs < 450)
            return;
        m_lastContextMenuMs = now;
        m_browserLongPressTriggered = true;
        if (QScroller *sc = QScroller::scroller(m_browserList->viewport()))
            sc->stop();
        duoshared::DuoHaptics::instance().playTick();
        m_suppressBrowserRowSignal = true;
        m_browserList->setCurrentRow(m_browserPressRow);
        m_suppressBrowserRowSignal = false;
        Q_EMIT browserRowSelected(m_browserPressRow);
        Q_EMIT browserRowContextMenuRequested(m_browserPressRow, m_browserPressGlobalPos);
    });

    connect(m_browserList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        if (!m_browserList)
            return;
        if (m_browserLongPressTimer)
            m_browserLongPressTimer->stop();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (now - m_lastContextMenuMs < 450)
            return;
        QListWidgetItem *item = m_browserList->itemAt(pos);
        const int row = item ? m_browserList->row(item) : m_browserList->currentRow();
        if (row < 0)
            return;
        m_lastContextMenuMs = now;
        m_browserLongPressTriggered = true;
        m_suppressBrowserRowSignal = true;
        m_browserList->setCurrentRow(row);
        m_suppressBrowserRowSignal = false;
        Q_EMIT browserRowSelected(row);
        Q_EMIT browserRowContextMenuRequested(row, m_browserList->viewport()->mapToGlobal(pos));
    });

    m_browserOverlay = duoshared::attachAlphabetFastScroll(
        m_browserList,
        mangaAccent,
        8,
        [this]() { return m_browserScrollIndexMode != MangaStageScrollIndexMode::Off; },
        [this](const QString &text, int row, int) {
            if (m_browserScrollIndexMode == MangaStageScrollIndexMode::FuzzyChapter)
                return duoshared::fuzzyChapterJumpLabel(text, row);
            return duoshared::sortLetterForTitle(text);
        });
    connect(m_browserList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (!m_suppressBrowserRowSignal && row >= 0)
            Q_EMIT browserRowSelected(row);
    });
    connect(m_browserList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (!item || m_browserLongPressTriggered)
            return;
        const int row = m_browserList->row(item);
        if (row >= 0)
            Q_EMIT browserRowActivated(row);
    });
    if (QScrollBar *vsb = m_browserList->verticalScrollBar()) {
        connect(vsb, &QScrollBar::valueChanged, this, [this, vsb](int val) {
            const int mx = vsb->maximum();
            if (mx > 0 && val >= mx - 140)
                Q_EMIT browserNearBottom();
        });
    }
    bLay->addWidget(m_browserList, 1);
    m_stack->addWidget(browserPage);

    // Narrow right-edge vertical swipe on top screen for brightness without interfering with continuous scroll
    m_brightnessGesture = new duoshared::DuoStageGestureFilter(
        this, m_mangaCanvas, duoshared::DuoStageGestureFilter::Mode::RightEdgeOnly, this);
    m_brightnessGesture->setAccentColor(mangaAccent);
    m_brightnessGesture->setEnabledCallback([this]() {
        return m_stack && m_stack->currentIndex() == 1 && m_hasChapter;
    });
    connect(m_brightnessGesture, &duoshared::DuoStageGestureFilter::brightnessChanged,
            this, &MangaStageWindow::topBrightnessChanged);

    m_scrubOverlay = new duoshared::DuoScrubOverlay(this);
    m_scrubOverlay->setAccentColor(mangaAccent);

    applyBrowserViewModeUi();
    m_stack->setCurrentIndex(0);
}

void MangaStageWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoManga));
    if (m_oskDockHost)
        m_oskDockHost->applyTheme(mode);
}

QSize MangaStageWindow::activeBrowserCoverSize() const {
    if (!m_browserShowCovers)
        return QSize(0, 0);
    switch (m_browserViewMode) {
    case MangaBrowserViewMode::Cards: return QSize(134, 178);
    case MangaBrowserViewMode::Compact: return QSize(28, 40);
    case MangaBrowserViewMode::List: return QSize(50, 72);
    }
    return QSize(50, 72);
}

void MangaStageWindow::setBrowserViewMode(const QString &mode) {
    const MangaBrowserViewMode next = parseBrowserViewMode(mode);
    const bool changed = (m_browserViewMode != next);
    m_browserViewMode = next;
    applyBrowserViewModeUi();
    if (changed && m_browserShowCovers && !m_browserEntries.isEmpty()) {
        const int cur = m_browserList ? m_browserList->currentRow() : 0;
        rebuildBrowserItemsFromEntries(cur);
    }
}

QString MangaStageWindow::browserViewMode() const {
    return browserViewModeKey(m_browserViewMode);
}

void MangaStageWindow::applyBrowserViewModeUi() {
    if (m_browserViewToggleWrap)
        m_browserViewToggleWrap->setVisible(m_browserShowCovers);
    if (m_viewCardsBtn)
        m_viewCardsBtn->setChecked(m_browserViewMode == MangaBrowserViewMode::Cards);
    if (m_viewListBtn)
        m_viewListBtn->setChecked(m_browserViewMode == MangaBrowserViewMode::List);
    if (m_viewCompactBtn)
        m_viewCompactBtn->setChecked(m_browserViewMode == MangaBrowserViewMode::Compact);
    if (!m_browserList)
        return;

    if (m_browserShowCovers && m_browserViewMode == MangaBrowserViewMode::Cards) {
        m_browserList->setViewMode(QListView::IconMode);
        m_browserList->setFlow(QListView::LeftToRight);
        m_browserList->setWrapping(true);
        m_browserList->setResizeMode(QListView::Adjust);
        m_browserList->setMovement(QListView::Static);
        m_browserList->setSpacing(10);
        m_browserList->setGridSize(QSize(184, 256));
        m_browserList->setIconSize(QSize(134, 178));
        m_browserList->setWordWrap(true);
    } else if (m_browserShowCovers && m_browserViewMode == MangaBrowserViewMode::Compact) {
        m_browserList->setViewMode(QListView::ListMode);
        m_browserList->setFlow(QListView::TopToBottom);
        m_browserList->setWrapping(false);
        m_browserList->setSpacing(1);
        m_browserList->setGridSize(QSize());
        m_browserList->setIconSize(QSize(28, 40));
        m_browserList->setWordWrap(false);
    } else {
        m_browserList->setViewMode(QListView::ListMode);
        m_browserList->setFlow(QListView::TopToBottom);
        m_browserList->setWrapping(false);
        m_browserList->setSpacing(2);
        m_browserList->setGridSize(QSize());
        m_browserList->setIconSize(m_browserShowCovers ? QSize(50, 72) : QSize(0, 0));
        m_browserList->setWordWrap(true);
    }
}

QListWidgetItem *MangaStageWindow::createBrowserListItem(const MangaStageListEntry &e) {
    QListWidgetItem *it = nullptr;
    if (m_browserShowCovers) {
        const QSize covSize = activeBrowserCoverSize();
        const int radius = (m_browserViewMode == MangaBrowserViewMode::Cards) ? 8 : 5;
        QPixmap covPx;
        if (!e.coverKey.isEmpty() && m_stageCoverCache.contains(e.coverKey)) {
            covPx = duoshared::roundedCoverPixmap(m_stageCoverCache.value(e.coverKey), covSize, radius);
        } else {
            covPx = duoshared::placeholderCoverIcon(covSize, radius).pixmap(covSize);
        }
        const bool coverLibBadge = (m_browserViewMode == MangaBrowserViewMode::Cards) && e.inLibrary;
        const int coverOffCount = (m_browserViewMode == MangaBrowserViewMode::Cards) ? e.offlineCount : 0;
        covPx = applyCoverBadges(covPx, e.broken, coverOffCount, e.totalChapters, coverLibBadge);
        const QIcon covIcon(covPx);

        const QString brokenTag = e.broken
                                      ? (e.brokenReason.isEmpty() ? QStringLiteral("✕ Unavailable")
                                                                  : QStringLiteral("✕ %1").arg(e.brokenReason))
                                      : QString();
        const QString effSub = brokenTag.isEmpty()
                                   ? e.subtitle
                                   : (e.subtitle.isEmpty() ? brokenTag : (brokenTag + QStringLiteral(" · ") + e.subtitle));

        if (m_browserViewMode == MangaBrowserViewMode::Cards) {
            const QString cardTitle = e.broken ? (QStringLiteral("✕ ") + e.title) : e.title;
            it = new QListWidgetItem(covIcon, elideClean(cardTitle, 38), m_browserList);
            it->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
            it->setSizeHint(QSize(174, 248));
        } else if (m_browserViewMode == MangaBrowserViewMode::Compact) {
            const QString compactText = effSub.isEmpty()
                                            ? e.title
                                            : (e.title + QStringLiteral("  ·  ") + effSub);
            it = new QListWidgetItem(covIcon, compactText, m_browserList);
            it->setSizeHint(QSize(0, 48));
        } else {
            const QString fullText = effSub.isEmpty()
                                         ? e.title
                                         : (e.title + QLatin1Char('\n') + effSub);
            it = new QListWidgetItem(covIcon, fullText, m_browserList);
            it->setSizeHint(QSize(0, 84));
        }
        if (e.broken)
            it->setForeground(QColor(248, 113, 113));
    } else {
        const QString fullText = e.subtitle.isEmpty()
                                     ? e.title
                                     : (e.title + QLatin1Char('\n') + e.subtitle);
        it = new QListWidgetItem(fullText, m_browserList);
        it->setSizeHint(QSize(0, e.subtitle.isEmpty() ? 54 : 72));
        if (e.offlineCount > 0)
            it->setForeground(QColor(52, 211, 153));
    }
    if (it) {
        it->setData(kBrowserRoleTitle, e.title);
        it->setData(kBrowserRoleSubtitle, e.subtitle);
        it->setData(kBrowserRoleInLibrary, e.inLibrary);
        it->setData(kBrowserRoleOfflineCount, e.offlineCount);
        it->setData(kBrowserRoleTotalChapters, e.totalChapters);
        it->setData(kBrowserRoleBroken, e.broken);
        it->setData(kBrowserRoleBrokenReason, e.brokenReason);
        it->setData(kBrowserRoleHasCovers, m_browserShowCovers);
    }
    return it;
}

void MangaStageWindow::rebuildBrowserItemsFromEntries(int selectedRow) {
    if (!m_browserList)
        return;
    m_suppressBrowserRowSignal = true;
    m_browserList->setUpdatesEnabled(false);
    m_browserList->clear();
    m_browserCoverRows.clear();
    applyBrowserViewModeUi();

    for (int i = 0; i < m_browserEntries.size(); ++i) {
        const auto &e = m_browserEntries.at(i);
        createBrowserListItem(e);
        if (!e.coverKey.isEmpty())
            m_browserCoverRows[e.coverKey].append(i);
        if (m_browserShowCovers && m_client && !e.coverKey.isEmpty() && !e.coverUrl.isEmpty() &&
            !m_stageCoverCache.contains(e.coverKey)) {
            m_client->requestCover(e.coverKey, e.coverUrl, e.coverHeaders);
        }
    }

    if (selectedRow >= 0 && selectedRow < m_browserList->count())
        m_browserList->setCurrentRow(selectedRow);
    m_browserList->setUpdatesEnabled(true);
    m_suppressBrowserRowSignal = false;
}

void MangaStageWindow::showLibraryBrowser(const QString &kicker,
                                          const QString &title,
                                          const QVector<MangaStageListEntry> &entries,
                                          int selectedRow,
                                          MangaStageScrollIndexMode scrollIndexMode,
                                          bool showCovers) {
    if (!m_browserList)
        return;
    m_browserScrollIndexMode = scrollIndexMode;
    m_browserShowCovers = showCovers;
    if (m_browserOverlay)
        m_browserOverlay->hideImmediate();
    m_browserKickerLabel->setText(kicker.toUpper());
    m_browserTitleLabel->setText(title);

    m_browserEntries = entries;
    rebuildBrowserItemsFromEntries(selectedRow);

    m_preDockIdx = 3;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(3);
}

void MangaStageWindow::appendLibraryBrowserEntries(const QString &title,
                                                   const QVector<MangaStageListEntry> &entries) {
    if (!m_browserList)
        return;
    if (!title.isEmpty() && m_browserTitleLabel)
        m_browserTitleLabel->setText(title);
    if (entries.isEmpty())
        return;
    m_suppressBrowserRowSignal = true;
    m_browserList->setUpdatesEnabled(false);
    const int baseRow = m_browserEntries.size();
    m_browserEntries.reserve(baseRow + entries.size());
    for (int i = 0; i < entries.size(); ++i) {
        const auto &e = entries.at(i);
        const int rowIdx = baseRow + i;
        m_browserEntries.append(e);
        createBrowserListItem(e);
        if (!e.coverKey.isEmpty())
            m_browserCoverRows[e.coverKey].append(rowIdx);
        if (m_browserShowCovers && m_client && !e.coverKey.isEmpty() && !e.coverUrl.isEmpty() &&
            !m_stageCoverCache.contains(e.coverKey)) {
            m_client->requestCover(e.coverKey, e.coverUrl, e.coverHeaders);
        }
    }
    if (m_browserList->currentRow() < 0 && m_browserList->count() > 0)
        m_browserList->setCurrentRow(0);
    m_browserList->setUpdatesEnabled(true);
    m_suppressBrowserRowSignal = false;
}

void MangaStageWindow::setBrowserTitle(const QString &title) {
    if (m_browserTitleLabel)
        m_browserTitleLabel->setText(title);
}

void MangaStageWindow::showActiveReaderIfOpen() {
    if (!m_stack)
        return;
    if (m_hasChapter) {
        m_preDockIdx = 1;
        if (m_stack->currentIndex() != 2)
            m_stack->setCurrentIndex(1);
    } else {
        m_preDockIdx = 0;
        if (m_stack->currentIndex() != 2)
            m_stack->setCurrentIndex(0);
    }
}

void MangaStageWindow::setBrowserSelectedRow(int row) {
    if (!m_browserList || row < 0 || row >= m_browserList->count())
        return;
    if (m_browserList->currentRow() == row)
        return;
    m_suppressBrowserRowSignal = true;
    m_browserList->setCurrentRow(row);
    m_suppressBrowserRowSignal = false;
}

void MangaStageWindow::updateBrowserItemText(int row, const QString &text) {
    if (!m_browserList || row < 0 || row >= m_browserList->count())
        return;
    const int nl = text.indexOf(QLatin1Char('\n'));
    const QString titleStr = (nl >= 0) ? text.left(nl) : text;
    const QString subStr = (nl >= 0) ? text.mid(nl + 1) : QString();
    if (row < m_browserEntries.size()) {
        m_browserEntries[row].title = titleStr;
        m_browserEntries[row].subtitle = subStr;
    }
    QListWidgetItem *it = m_browserList->item(row);
    if (!it)
        return;
    it->setData(kBrowserRoleTitle, titleStr);
    it->setData(kBrowserRoleSubtitle, subStr);
    if (m_browserShowCovers && m_browserViewMode == MangaBrowserViewMode::Cards) {
        const bool broken = (row < m_browserEntries.size()) && m_browserEntries.at(row).broken;
        it->setText(elideClean(broken ? (QStringLiteral("✕ ") + titleStr) : titleStr, 38));
    } else if (m_browserShowCovers && m_browserViewMode == MangaBrowserViewMode::Compact) {
        QString flat = text;
        flat.replace(QLatin1Char('\n'), QStringLiteral("  ·  "));
        it->setText(flat);
    } else {
        it->setText(text);
        if (!m_browserShowCovers)
            it->setSizeHint(QSize(0, text.contains(QLatin1Char('\n')) ? 72 : 54));
    }
}

void MangaStageWindow::updateBrowserItemBroken(int row, bool broken, const QString &reason) {
    if (!m_browserList || row < 0 || row >= m_browserEntries.size() || row >= m_browserList->count())
        return;
    m_browserEntries[row].broken = broken;
    m_browserEntries[row].brokenReason = reason;
    const auto &e = m_browserEntries.at(row);
    QListWidgetItem *it = m_browserList->item(row);
    if (!it)
        return;
    it->setData(kBrowserRoleBroken, broken);
    it->setData(kBrowserRoleBrokenReason, reason);
    if (m_browserShowCovers) {
        const QSize covSize = activeBrowserCoverSize();
        const int radius = (m_browserViewMode == MangaBrowserViewMode::Cards) ? 8 : 5;
        QPixmap covPx = (!e.coverKey.isEmpty() && m_stageCoverCache.contains(e.coverKey))
                            ? duoshared::roundedCoverPixmap(m_stageCoverCache.value(e.coverKey), covSize, radius)
                            : duoshared::placeholderCoverIcon(covSize, radius).pixmap(covSize);
        const bool coverLibBadge = (m_browserViewMode == MangaBrowserViewMode::Cards) && e.inLibrary;
        const int coverOffCount = (m_browserViewMode == MangaBrowserViewMode::Cards) ? e.offlineCount : 0;
        covPx = applyCoverBadges(covPx, broken, coverOffCount, e.totalChapters, coverLibBadge);
        it->setIcon(QIcon(covPx));
    }
    const QString brokenTag = broken
                                  ? (reason.isEmpty() ? QStringLiteral("✕ Unavailable")
                                                      : QStringLiteral("✕ %1").arg(reason))
                                  : QString();
    const QString effSub = brokenTag.isEmpty()
                               ? e.subtitle
                               : (e.subtitle.isEmpty() ? brokenTag : (brokenTag + QStringLiteral(" · ") + e.subtitle));
    if (m_browserShowCovers && m_browserViewMode == MangaBrowserViewMode::Cards) {
        it->setText(elideClean(broken ? (QStringLiteral("✕ ") + e.title) : e.title, 38));
    } else if (m_browserShowCovers && m_browserViewMode == MangaBrowserViewMode::Compact) {
        it->setText(effSub.isEmpty() ? e.title : (e.title + QStringLiteral("  ·  ") + effSub));
    } else {
        it->setText(effSub.isEmpty() ? e.title : (e.title + QLatin1Char('\n') + effSub));
    }
    it->setForeground(broken ? QBrush(QColor(248, 113, 113)) : QBrush());
    if (m_browserList->viewport())
        m_browserList->viewport()->update();
}

void MangaStageWindow::updateBrowserItemOffline(int row, int offlineCount, int totalChapters) {
    if (!m_browserList || row < 0 || row >= m_browserEntries.size() || row >= m_browserList->count())
        return;
    m_browserEntries[row].offlineCount = offlineCount;
    m_browserEntries[row].totalChapters = totalChapters;
    const auto &e = m_browserEntries.at(row);
    QListWidgetItem *it = m_browserList->item(row);
    if (!it)
        return;
    it->setData(kBrowserRoleOfflineCount, offlineCount);
    it->setData(kBrowserRoleTotalChapters, totalChapters);
    if (m_browserShowCovers) {
        const QSize covSize = activeBrowserCoverSize();
        const int radius = (m_browserViewMode == MangaBrowserViewMode::Cards) ? 8 : 5;
        QPixmap covPx = (!e.coverKey.isEmpty() && m_stageCoverCache.contains(e.coverKey))
                            ? duoshared::roundedCoverPixmap(m_stageCoverCache.value(e.coverKey), covSize, radius)
                            : duoshared::placeholderCoverIcon(covSize, radius).pixmap(covSize);
        const bool coverLibBadge = (m_browserViewMode == MangaBrowserViewMode::Cards) && e.inLibrary;
        const int coverOffCount = (m_browserViewMode == MangaBrowserViewMode::Cards) ? offlineCount : 0;
        covPx = applyCoverBadges(covPx, e.broken, coverOffCount, totalChapters, coverLibBadge);
        it->setIcon(QIcon(covPx));
    } else {
        it->setForeground(offlineCount > 0 ? QBrush(QColor(52, 211, 153)) : QBrush());
    }
    if (m_browserList->viewport())
        m_browserList->viewport()->update();
}

void MangaStageWindow::updateBrowserItemInLibrary(int row, bool inLibrary) {
    if (!m_browserList || row < 0 || row >= m_browserEntries.size() || row >= m_browserList->count())
        return;
    m_browserEntries[row].inLibrary = inLibrary;
    const auto &e = m_browserEntries.at(row);
    QListWidgetItem *it = m_browserList->item(row);
    if (!it)
        return;
    it->setData(kBrowserRoleInLibrary, inLibrary);
    if (m_browserShowCovers && m_browserViewMode == MangaBrowserViewMode::Cards) {
        const QSize covSize = activeBrowserCoverSize();
        QPixmap covPx = (!e.coverKey.isEmpty() && m_stageCoverCache.contains(e.coverKey))
                            ? duoshared::roundedCoverPixmap(m_stageCoverCache.value(e.coverKey), covSize, 8)
                            : duoshared::placeholderCoverIcon(covSize, 8).pixmap(covSize);
        covPx = applyCoverBadges(covPx, e.broken, e.offlineCount, e.totalChapters, inLibrary);
        it->setIcon(QIcon(covPx));
    }
    if (m_browserList->viewport())
        m_browserList->viewport()->update();
}

bool MangaStageWindow::eventFilter(QObject *watched, QEvent *event) {
    if (m_browserList && watched == m_browserList->viewport()) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                m_browserLongPressTriggered = false;
                const QPoint vpPos = me->pos();
                QListWidgetItem *it = m_browserList->itemAt(vpPos);
                m_browserPressRow = it ? m_browserList->row(it) : -1;
                m_browserPressPos = vpPos;
                m_browserPressGlobalPos = me->globalPosition().toPoint();
                if (m_browserPressRow >= 0 && m_browserLongPressTimer)
                    m_browserLongPressTimer->start();
            }
        } else if (event->type() == QEvent::MouseMove) {
            if (m_browserLongPressTimer && m_browserLongPressTimer->isActive()) {
                auto *me = static_cast<QMouseEvent *>(event);
                if ((me->pos() - m_browserPressPos).manhattanLength() > 18)
                    m_browserLongPressTimer->stop();
            }
        } else if (event->type() == QEvent::MouseButtonRelease) {
            if (m_browserLongPressTimer)
                m_browserLongPressTimer->stop();
            if (m_browserLongPressTriggered) {
                m_browserLongPressTriggered = false;
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void MangaStageWindow::showSeriesIdle(const KavitaSeries &series, const QMap<QString, QString> &coverHeaders) {
    if (m_hasChapter)
        return;
    const QString title = series.displayTitle();
    if (title.isEmpty()) {
        m_expectedIdleCoverKey.clear();
        m_idleTitleLabel->setText(QStringLiteral("Ready to Read"));
        m_idleMetaLabel->clear();
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(128, duoshared::AppId::DuoManga));
        return;
    }
    m_idleTitleLabel->setText(title);
    QStringList meta;
    if (!series.externalSourceName.isEmpty())
        meta.append(series.externalSourceName);
    else if (!series.libraryName.isEmpty())
        meta.append(series.libraryName);
    if (!series.author.isEmpty())
        meta.append(QStringLiteral("Author: ") + series.author);
    if (!series.status.isEmpty())
        meta.append(QStringLiteral("Status: ") + series.status);
    if (series.pages > 0)
        meta.append(QStringLiteral("%1 / %2 pages read").arg(series.pagesRead).arg(series.pages));
    if (!series.summary.isEmpty())
        meta.append(series.summary);
    m_idleMetaLabel->setText(meta.join(QStringLiteral("\n")));

    if (!series.coverUrl.isEmpty() && m_client) {
        m_expectedIdleCoverKey = seriesCoverCacheKey(series);
        if (m_stageCoverCache.contains(m_expectedIdleCoverKey)) {
            m_idleCoverLabel->setPixmap(duoshared::roundedCoverPixmap(
                m_stageCoverCache.value(m_expectedIdleCoverKey), QSize(kStageIdleCoverW, kStageIdleCoverH), 14));
        } else {
            m_client->requestCover(m_expectedIdleCoverKey, series.coverUrl, coverHeaders);
        }
    }
}

void MangaStageWindow::onCoverReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (pixmap.isNull())
        return;
    if (m_stageCoverCache.size() >= 160)
        m_stageCoverCache.clear();
    m_stageCoverCache.insert(cacheKey, pixmap);
    if (cacheKey == m_expectedIdleCoverKey) {
        m_idleCoverLabel->setPixmap(duoshared::roundedCoverPixmap(
            pixmap, QSize(kStageIdleCoverW, kStageIdleCoverH), 14));
    }
    if (m_browserList && m_browserShowCovers && m_browserCoverRows.contains(cacheKey)) {
        const QSize covSize = activeBrowserCoverSize();
        const int radius = (m_browserViewMode == MangaBrowserViewMode::Cards) ? 8 : 5;
        const QPixmap normalPx = duoshared::roundedCoverPixmap(pixmap, covSize, radius);
        const QIcon normalIcon(normalPx);
        const QVector<int> rows = m_browserCoverRows.value(cacheKey);
        for (int row : rows) {
            if (row >= 0 && row < m_browserList->count()) {
                if (row < m_browserEntries.size()) {
                    const auto &e = m_browserEntries.at(row);
                    const bool coverLibBadge = (m_browserViewMode == MangaBrowserViewMode::Cards) && e.inLibrary;
                    const int coverOffCount = (m_browserViewMode == MangaBrowserViewMode::Cards) ? e.offlineCount : 0;
                    if (e.broken || coverOffCount > 0 || coverLibBadge) {
                        m_browserList->item(row)->setIcon(
                            QIcon(applyCoverBadges(normalPx, e.broken, coverOffCount, e.totalChapters, coverLibBadge)));
                    } else {
                        m_browserList->item(row)->setIcon(normalIcon);
                    }
                } else {
                    m_browserList->item(row)->setIcon(normalIcon);
                }
            }
        }
    }
}

void MangaStageWindow::openChapter(const KavitaChapter &chapter, int startPage) {
    flushProgressSync();
    if (m_mangaCanvas)
        m_mangaCanvas->clearAllPages();
    m_chapter = chapter;
    if (m_chapter.isExternal() && m_chapter.pages <= 0 && !m_chapter.externalPageUrls.isEmpty())
        m_chapter.pages = m_chapter.externalPageUrls.size();
    m_hasChapter = true;
    m_loadedPages.clear();
    m_progressDirty = false;
    m_pageNotifyDirty = false;
    m_prefetchedNext = false;
    m_prefetchedPrev = false;
    m_edgeFlowCooldown.restart();

    const int maxPage = std::max(0, m_chapter.pages - 1);
    const int resumeIdx = (m_chapter.pages > 0 && m_chapter.pagesRead >= m_chapter.pages)
                              ? 0
                              : std::clamp(m_chapter.pagesRead, 0, maxPage);
    const bool startAtBottom = (startPage == -2);
    const int initial = startAtBottom ? maxPage : ((startPage >= 0) ? startPage : resumeIdx);
    m_currentPage = std::clamp(initial, 0, maxPage);

    m_preDockIdx = 1;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(1);
    rebuildCanvas();

    if (m_chapter.format == 3) {
        if (m_mangaCanvas)
            m_mangaCanvas->setPageMessage(0, QStringLiteral("EPUB book — open in DuoRead"));
        Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
        return;
    }

    if (m_viewMode == MangaViewMode::ContinuousScroll && m_mangaCanvas) {
        const int targetPage = m_currentPage;
        auto scrollInitial = [this, targetPage, startAtBottom]() {
            if (!m_hasChapter || !m_mangaCanvas || m_viewMode != MangaViewMode::ContinuousScroll)
                return;
            m_ignoreScrollUpdate = true;
            if (startAtBottom)
                m_mangaCanvas->scrollToBottom();
            else if (m_currentPage == targetPage)
                m_mangaCanvas->scrollToPage(targetPage);
            m_ignoreScrollUpdate = false;
        };
        scrollInitial();
        QTimer::singleShot(0, this, scrollInitial);
    }
    if (!m_chapter.isExternal() && !m_chapter.isDownloadedOffline && m_chapter.id > 0 && m_client &&
        m_client->config().authMode != QLatin1String("opds")) {
        m_client->fetchChapterInfo(m_chapter.id);
    }
    requestWindowAround(m_currentPage);
    checkPrefetchThresholds();
    Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::closeChapter() {
    if (!m_hasChapter)
        return;
    hidePageScrub();
    if (m_pageNotifyTimer)
        m_pageNotifyTimer->stop();
    m_pageNotifyDirty = false;
    m_progressDirty = true;
    flushProgressSync();
    m_hasChapter = false;
    m_loadedPages.clear();
    if (m_mangaCanvas)
        m_mangaCanvas->clearAllPages();
    if (m_bannerPill)
        m_bannerPill->hide();
    m_preDockIdx = 0;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(0);
    Q_EMIT chapterStateChanged(m_chapter, m_currentPage, false);
}

void MangaStageWindow::showPageScrub(int pageIndex, int totalPages, const QString &subtitle) {
    if (!m_scrubOverlay || !m_hasChapter)
        return;
    const int tot = std::max(1, totalPages);
    const int cur = std::clamp(pageIndex + 1, 1, tot);
    const double ratio = (tot > 1) ? static_cast<double>(cur - 1) / static_cast<double>(tot - 1) : 1.0;
    m_scrubOverlay->showLabel(
        QStringLiteral("Page %1 / %2").arg(cur).arg(tot),
        subtitle.isEmpty() ? m_chapter.displayTitle() : subtitle,
        ratio);
}

void MangaStageWindow::hidePageScrub() {
    if (m_scrubOverlay)
        m_scrubOverlay->hideOverlay();
}

void MangaStageWindow::setViewMode(MangaViewMode mode) {
    if (m_viewMode == mode)
        return;
    m_viewMode = mode;
    if (!m_hasChapter)
        return;
    rebuildCanvas();
    if (m_viewMode == MangaViewMode::ContinuousScroll && m_mangaCanvas) {
        const int targetPage = m_currentPage;
        m_ignoreScrollUpdate = true;
        m_mangaCanvas->scrollToPage(targetPage);
        m_ignoreScrollUpdate = false;
        QTimer::singleShot(0, this, [this, targetPage]() {
            if (m_hasChapter && m_mangaCanvas && m_viewMode == MangaViewMode::ContinuousScroll && m_currentPage == targetPage) {
                m_ignoreScrollUpdate = true;
                m_mangaCanvas->scrollToPage(targetPage);
                m_ignoreScrollUpdate = false;
            }
        });
    }
    requestWindowAround(m_currentPage);
    Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::setReadingDirection(ReadingDirection dir) {
    m_direction = dir;
    if (m_mangaCanvas)
        m_mangaCanvas->setReadingDirection(dir);
    if (m_hasChapter)
        Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::setZoomPercent(int zoomPercent) {
    const int clamped = std::clamp(zoomPercent, 100, 175);
    if (m_zoomPercent == clamped)
        return;
    m_zoomPercent = clamped;
    if (!m_hasChapter || !m_mangaCanvas)
        return;
    m_ignoreScrollUpdate = true;
    m_mangaCanvas->setChapterLayout(std::max(1, m_chapter.pages), m_viewMode, m_zoomPercent, m_currentPage);
    m_ignoreScrollUpdate = false;
}

void MangaStageWindow::setContinuousChapters(bool enabled) {
    m_continuousChapters = enabled;
    if (m_continuousChapters && m_hasChapter)
        checkPrefetchThresholds();
}

void MangaStageWindow::setCanvasTheme(const QString &canvasTheme) {
    m_canvasTheme = canvasTheme.trimmed().isEmpty() ? QStringLiteral("softdark") : canvasTheme;
    if (m_mangaCanvas)
        m_mangaCanvas->setCanvasBackground(canvasBackgroundColor(m_canvasTheme));
}

void MangaStageWindow::setAutoCropMargins(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setAutoCropMargins(enabled);
}

void MangaStageWindow::setAntiMoireFilter(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setAntiMoireFilter(enabled);
}

void MangaStageWindow::setWarmthPreset(MangaWarmthPreset preset) {
    if (m_mangaCanvas)
        m_mangaCanvas->setWarmthPreset(preset);
}

void MangaStageWindow::setCrispInkBoost(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setCrispInkBoost(enabled);
}

void MangaStageWindow::setSmartSpreadSplit(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setSmartSpreadSplit(enabled);
}

void MangaStageWindow::setGrayscaleFastPath(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setGrayscaleFastPath(enabled);
}

void MangaStageWindow::focusNormalizedPoint(const QPointF &normPt, int panelIdx) {
    if (m_mangaCanvas && m_hasChapter)
        m_mangaCanvas->focusNormalizedPoint(normPt, panelIdx);
}

QImage MangaStageWindow::currentPageImage() const {
    if (m_loadedPages.contains(m_currentPage))
        return m_loadedPages.value(m_currentPage);
    return m_mangaCanvas ? m_mangaCanvas->pageImageForLoupe(m_currentPage) : QImage();
}

QVector<QRectF> MangaStageWindow::currentPagePanels() const {
    return m_mangaCanvas ? m_mangaCanvas->panelsForPage(m_currentPage) : QVector<QRectF>{};
}

int MangaStageWindow::currentPanelIndex() const {
    return m_mangaCanvas ? m_mangaCanvas->currentPanelIndex() : 0;
}

int MangaStageWindow::currentPagePanelCount() const {
    return m_mangaCanvas ? m_mangaCanvas->currentPagePanelCount() : 0;
}

void MangaStageWindow::showBrightnessFeedback(int percent) {
    if (m_brightnessGesture)
        m_brightnessGesture->showBrightnessHud(percent);
}

void MangaStageWindow::setScrollConfig(int speed, int accel) {
    if (m_mangaCanvas)
        m_mangaCanvas->setScrollConfig(speed, accel);
}

void MangaStageWindow::setTrackpadAccel(int accel) {
    if (m_mangaCanvas)
        m_mangaCanvas->setTrackpadAccel(accel);
}

void MangaStageWindow::setDpadScrollDirection(int dirY) {
    if (m_mangaCanvas)
        m_mangaCanvas->setDpadDirection(dirY);
}

void MangaStageWindow::setStickScrollAxes(double axisX, double axisY) {
    if (m_mangaCanvas)
        m_mangaCanvas->setStickAxes(axisX, axisY);
}

void MangaStageWindow::setAutoScrollEnabled(bool enabled) {
    if (m_mangaCanvas)
        m_mangaCanvas->setAutoScrollEnabled(enabled);
}

bool MangaStageWindow::isAutoScrollEnabled() const {
    return m_mangaCanvas && m_mangaCanvas->isAutoScrollEnabled();
}

void MangaStageWindow::setAutoScrollSpeed(int speed) {
    if (m_mangaCanvas)
        m_mangaCanvas->setAutoScrollSpeed(speed);
}

void MangaStageWindow::forwardWheelEvent(QWheelEvent *event) {
    if (m_mangaCanvas && event)
        m_mangaCanvas->handleWheelEvent(event);
}

void MangaStageWindow::stopScrollMotion() {
    if (m_mangaCanvas)
        m_mangaCanvas->stopMotion();
}

MangaScrollPerfStats MangaStageWindow::scrollPerfStats() const {
    return m_mangaCanvas ? m_mangaCanvas->perfStats() : MangaScrollPerfStats{};
}

void MangaStageWindow::resetScrollPerfStats() {
    if (m_mangaCanvas)
        m_mangaCanvas->resetPerfStats();
}

void MangaStageWindow::showTransientBanner(const QString &text, int durationMs) {
    if (!m_bannerPill || text.isEmpty())
        return;
    m_bannerPill->setText(text);
    m_bannerPill->adjustSize();
    m_bannerPill->move(std::max(16, (width() - m_bannerPill->width()) / 2), 18);
    m_bannerPill->show();
    m_bannerPill->raise();
    if (m_bannerTimer)
        m_bannerTimer->start(std::max(500, durationMs));
}

void MangaStageWindow::checkPrefetchThresholds() {
    if (!m_hasChapter || !m_continuousChapters || m_chapter.pages <= 0)
        return;
    if (!m_prefetchedNext && m_currentPage >= std::max(0, m_chapter.pages - 3)) {
        m_prefetchedNext = true;
        Q_EMIT prefetchChapterRequested(1);
    }
    if (!m_prefetchedPrev && m_currentPage <= 1) {
        m_prefetchedPrev = true;
        Q_EMIT prefetchChapterRequested(-1);
    }
}

void MangaStageWindow::rebuildCanvas() {
    if (!m_mangaCanvas)
        return;
    m_ignoreScrollUpdate = true;
    m_mangaCanvas->setChapterLayout(std::max(1, m_chapter.pages), m_viewMode, m_zoomPercent, m_currentPage);
    m_ignoreScrollUpdate = false;
}

void MangaStageWindow::requestWindowAround(int centerPage) {
    if (!m_client || !m_hasChapter || m_chapter.pages <= 0)
        return;
    const int lo = std::max(0, centerPage - 1);
    const int hi = std::min(m_chapter.pages - 1, centerPage + 2);
    m_client->requestPageImage(m_chapter, centerPage);
    for (int i = lo; i <= hi; ++i) {
        if (i != centerPage && !m_loadedPages.contains(i))
            m_client->requestPageImage(m_chapter, i);
    }
}

void MangaStageWindow::onPageReady(const QString &chapterKey,
                                   int pageIndex,
                                   const QPixmap &pixmap,
                                   bool ok,
                                   const QString &error) {
    if (!m_hasChapter || chapterKey != m_chapter.uniqueKey() || !m_mangaCanvas)
        return;
    if (!ok || pixmap.isNull()) {
        const QString msg = QStringLiteral("Page %1 failed: %2")
                                .arg(pageIndex + 1)
                                .arg(error.isEmpty() ? QStringLiteral("Load error") : error);
        m_mangaCanvas->setPageMessage(pageIndex, msg);
        return;
    }

    const QImage img = pixmap.toImage();
    m_loadedPages.insert(pageIndex, img);
    for (auto it = m_loadedPages.begin(); it != m_loadedPages.end();) {
        if (std::abs(it.key() - m_currentPage) > 12)
            it = m_loadedPages.erase(it);
        else
            ++it;
    }
    m_mangaCanvas->setPageImageRaw(pageIndex, img);
    Q_EMIT pageContentUpdated(pageIndex);
}

void MangaStageWindow::onPageDecodedReady(const QString &chapterKey,
                                          int pageIndex,
                                          const DecodedMangaPage &decoded,
                                          bool ok,
                                          const QString &error) {
    if (!m_hasChapter || chapterKey != m_chapter.uniqueKey() || !m_mangaCanvas)
        return;
    if (!ok || !decoded.isValid()) {
        const QString msg = QStringLiteral("Page %1 failed: %2")
                                .arg(pageIndex + 1)
                                .arg(error.isEmpty() ? QStringLiteral("Load error") : error);
        m_mangaCanvas->setPageMessage(pageIndex, msg);
        return;
    }

    m_loadedPages.insert(pageIndex, decoded.image);
    for (auto it = m_loadedPages.begin(); it != m_loadedPages.end();) {
        if (std::abs(it.key() - m_currentPage) > 12)
            it = m_loadedPages.erase(it);
        else
            ++it;
    }
    m_mangaCanvas->setPageDecoded(pageIndex, decoded);
    Q_EMIT pageContentUpdated(pageIndex);
}

void MangaStageWindow::scheduleProgressSync() {
    m_progressDirty = true;
    if (m_progressSyncTimer)
        m_progressSyncTimer->start();
}

void MangaStageWindow::flushProgressSync() {
    if (m_progressSyncTimer && m_progressSyncTimer->isActive())
        m_progressSyncTimer->stop();
    if (!m_progressDirty || !m_hasChapter || !m_client)
        return;
    m_progressDirty = false;
    m_client->saveChapterProgress(m_chapter, m_currentPage + 1);
}

void MangaStageWindow::goToPage(int pageIndex, bool syncRemote, bool startAtLastPanel) {
    if (!m_hasChapter || m_chapter.pages <= 0 || !m_mangaCanvas)
        return;
    const int target = std::clamp(pageIndex, 0, m_chapter.pages - 1);
    const bool changed = (target != m_currentPage);
    m_currentPage = target;

    m_ignoreScrollUpdate = true;
    if (m_viewMode == MangaViewMode::ContinuousScroll)
        m_mangaCanvas->scrollToPage(m_currentPage);
    else
        m_mangaCanvas->setCurrentSinglePage(m_currentPage, startAtLastPanel);
    m_ignoreScrollUpdate = false;

    requestWindowAround(m_currentPage);
    if (syncRemote && m_client) {
        m_progressDirty = true;
        flushProgressSync();
    }
    if (changed)
        Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::onCanvasScrolled() {
    if (m_ignoreScrollUpdate || !m_hasChapter || !m_mangaCanvas ||
        m_viewMode != MangaViewMode::ContinuousScroll)
        return;

    const int bestIdx = m_mangaCanvas->pageIndexAtViewportCenter();
    if (bestIdx != m_currentPage && bestIdx >= 0 && bestIdx < std::max(1, m_chapter.pages)) {
        m_currentPage = bestIdx;
        requestWindowAround(m_currentPage);
        checkPrefetchThresholds();
        scheduleProgressSync();
        m_pageNotifyDirty = true;
    }
    if (m_pageNotifyDirty && m_pageNotifyTimer)
        m_pageNotifyTimer->start();
}

void MangaStageWindow::onCanvasOverscrollEdge(int deltaDir) {
    if (!m_hasChapter || !m_continuousChapters || m_viewMode != MangaViewMode::ContinuousScroll)
        return;
    if (m_edgeFlowCooldown.elapsed() <= 650)
        return;
    if (deltaDir > 0 && m_currentPage >= std::max(0, m_chapter.pages - 1)) {
        m_edgeFlowCooldown.restart();
        Q_EMIT autoChapterFlowRequested(+1);
    } else if (deltaDir < 0 && m_currentPage == 0) {
        m_edgeFlowCooldown.restart();
        Q_EMIT autoChapterFlowRequested(-1);
    }
}

void MangaStageWindow::stepPage(int logicalDelta) {
    if (!m_hasChapter)
        return;
    if (m_mangaCanvas && m_viewMode == MangaViewMode::PanelFlow &&
        m_mangaCanvas->stepPanel(logicalDelta)) {
        return;
    }
    if (m_mangaCanvas && m_viewMode != MangaViewMode::ContinuousScroll &&
        m_mangaCanvas->stepSpreadHalf(logicalDelta)) {
        return;
    }
    const int next = m_currentPage + logicalDelta;
    if (next < 0) {
        Q_EMIT chapterStepRequested(-1);
        return;
    }
    if (next >= m_chapter.pages) {
        Q_EMIT chapterStepRequested(1);
        return;
    }
    const bool startAtLastPanel = (m_viewMode == MangaViewMode::PanelFlow && logicalDelta < 0);
    goToPage(next, true, startAtLastPanel);
}

void MangaStageWindow::stepHorizontal(int visualDelta) {
    const int logical = (m_direction == ReadingDirection::Rtl) ? -visualDelta : visualDelta;
    stepPage(logical);
}

void MangaStageWindow::scrollVertical(int deltaPixels) {
    if (!m_hasChapter || !m_mangaCanvas || deltaPixels == 0)
        return;
    m_mangaCanvas->scrollByPixels(0.0, static_cast<double>(deltaPixels));
}

void MangaStageWindow::scrollVerticalF(double deltaPixels) {
    if (!m_hasChapter || !m_mangaCanvas || std::fabs(deltaPixels) < 0.01)
        return;
    m_mangaCanvas->scrollByTrackpadDelta(deltaPixels);
}

void MangaStageWindow::applyScrollFling(double velPxPerSec) {
    if (!m_hasChapter || !m_mangaCanvas)
        return;
    m_mangaCanvas->applyScrollFling(velPxPerSec);
}

void MangaStageWindow::scrollHorizontal(int deltaPixels) {
    if (!m_hasChapter || !m_mangaCanvas || deltaPixels == 0)
        return;
    m_mangaCanvas->scrollByPixels(static_cast<double>(deltaPixels), 0.0);
}

bool MangaStageWindow::canPanVertically() const {
    return m_hasChapter && m_mangaCanvas && m_mangaCanvas->maxScrollY() > 4.0;
}

bool MangaStageWindow::canPanHorizontally() const {
    return m_hasChapter && m_mangaCanvas && m_mangaCanvas->maxScrollX() > 4.0;
}

bool MangaStageWindow::panOrStepHorizontal(int visualDelta, int pixels) {
    if (!m_hasChapter || !m_mangaCanvas)
        return false;
    if (canPanHorizontally()) {
        const double sx = m_mangaCanvas->scrollX();
        const double mx = m_mangaCanvas->maxScrollX();
        if (visualDelta < 0 && sx > 2.0) {
            m_mangaCanvas->scrollByPixels(-static_cast<double>(pixels), 0.0);
            return true;
        }
        if (visualDelta > 0 && sx < mx - 2.0) {
            m_mangaCanvas->scrollByPixels(static_cast<double>(pixels), 0.0);
            return true;
        }
    }
    stepHorizontal(visualDelta);
    return false;
}

bool MangaStageWindow::panOrStepVertical(int dir, int pixels) {
    if (!m_hasChapter)
        return false;
    if (canPanVertically() && (m_viewMode != MangaViewMode::FitHeight || m_zoomPercent > 100)) {
        scrollVertical(dir < 0 ? -pixels : pixels);
        return true;
    }
    stepPage(dir < 0 ? -1 : 1);
    return false;
}

void MangaStageWindow::applyChapterInfo(int chapterId, int pages, int format) {
    if (!m_hasChapter || m_chapter.id != chapterId)
        return;
    bool changed = false;
    if (pages > 0 && m_chapter.pages != pages) {
        m_chapter.pages = pages;
        changed = true;
    }
    if (format > 0 && m_chapter.format != format) {
        m_chapter.format = format;
        changed = true;
    }
    if (!changed)
        return;
    m_currentPage = std::clamp(m_currentPage, 0, std::max(0, m_chapter.pages - 1));
    rebuildCanvas();
    if (m_chapter.format == 3 && m_mangaCanvas) {
        m_mangaCanvas->setPageMessage(0, QStringLiteral("EPUB book — open in DuoRead"));
    } else {
        requestWindowAround(m_currentPage);
    }
    Q_EMIT chapterStateChanged(m_chapter, m_currentPage, true);
}

void MangaStageWindow::flushReadingProgress() {
    flushProgressSync();
}

void MangaStageWindow::dockInteractiveDeck(QWidget *deckContent) {
    if (!m_oskDockHost || !m_stack || !deckContent)
        return;
    if (m_stack->currentIndex() != 2)
        m_preDockIdx = m_stack->currentIndex();
    m_oskDockHost->dockWidget(deckContent);
    m_stack->setCurrentIndex(2);
}

void MangaStageWindow::undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent) {
    if (!m_oskDockHost || !m_stack)
        return;
    if (m_oskDockHost->isDocked())
        m_oskDockHost->undockWidget(originalParentLayout, originalParent);
    if (m_stack->currentIndex() == 2)
        m_stack->setCurrentIndex(m_hasChapter ? 1 : m_preDockIdx);
}

bool MangaStageWindow::isDeckDocked() const {
    return m_oskDockHost && m_oskDockHost->isDocked();
}

void MangaStageWindow::closeEvent(QCloseEvent *event) {
    flushProgressSync();
    QWidget::closeEvent(event);
}

void MangaStageWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
}

void MangaStageWindow::keyPressEvent(QKeyEvent *event) {
    if (m_hasChapter) {
        switch (event->key()) {
        case Qt::Key_PageUp:
            Q_EMIT chapterStepRequested(-1);
            event->accept();
            return;
        case Qt::Key_PageDown:
            Q_EMIT chapterStepRequested(1);
            event->accept();
            return;
        case Qt::Key_Escape:
            Q_EMIT closeRequested();
            event->accept();
            return;
        default:
            break;
        }
    }
    QWidget::keyPressEvent(event);
}

// ---------------------------------------------------------------------------
// MangaDeckWindow (Bottom Screen DP-1 800x520)
// ---------------------------------------------------------------------------

MangaDeckWindow::MangaDeckWindow(KavitaClient *client, MangaStageWindow *stageWin, QWidget *parent)
    : QWidget(parent),
      m_client(client),
      m_suwayomi(new SuwayomiClient(this)),
      m_mangayomi(new MangayomiEngine(this)),
      m_stageWin(stageWin),
      m_gamepad(new duoshared::DuoGamepad(this)) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoManga Deck"));

    m_cfg = m_client ? m_client->config() : KavitaConfigStore::load();
    m_mangaHealthMap = KavitaConfigStore::loadMangaHealthMap();
    m_seriesMetaMap = KavitaConfigStore::loadSeriesMetaMap();
    m_horizRepeatClock.start();
    m_readingSessionTimer.start();

    if (m_client) {
        m_client->setAllowSelfSignedSsl(m_cfg.allowSelfSignedSsl);
        m_client->setDownloadConcurrency(parseDownloadConcurrencyMode(m_cfg.downloadConcurrency));
    }
    m_suwayomi->setAllowSelfSignedSsl(m_cfg.allowSelfSignedSsl);
    m_mangayomi->setAllowSelfSignedSsl(m_cfg.allowSelfSignedSsl);

    buildUi();
    applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));
    syncReaderControlState();
    rebuildLibrarySwitcherBar();
    refreshTagsUi();
    updateReaderTabVisibility();
    updateDualScreenListVisibility();
    qApp->installEventFilter(this);

    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setInterval(15000);
    connect(m_telemetryTimer, &QTimer::timeout, this, &MangaDeckWindow::updateTelemetry);
    m_telemetryTimer->start();
    updateTelemetry();

    if (m_client) {
        connect(m_client, &KavitaClient::serverPinged, this, &MangaDeckWindow::onServerPinged);
        connect(m_client, &KavitaClient::authenticated, this, &MangaDeckWindow::onAuthenticated);
        connect(m_client, &KavitaClient::librariesLoaded, this, &MangaDeckWindow::onLibrariesLoaded);
        connect(m_client, &KavitaClient::onDeckLoaded, this, &MangaDeckWindow::onOnDeckLoaded);
        connect(m_client, &KavitaClient::librarySeriesLoaded, this, &MangaDeckWindow::onLibrarySeriesLoaded);
        connect(m_client, &KavitaClient::searchResultsLoaded, this, &MangaDeckWindow::onSearchResultsLoaded);
        connect(m_client, &KavitaClient::seriesVolumesLoaded, this, &MangaDeckWindow::onSeriesVolumesLoaded);
        connect(m_client, &KavitaClient::opdsCatalogLoaded, this, &MangaDeckWindow::onOpdsCatalogLoaded);
        connect(m_client, &KavitaClient::chapterInfoLoaded, this, &MangaDeckWindow::onChapterInfoLoaded);
        connect(m_client, &KavitaClient::coverReady, this, &MangaDeckWindow::onCoverReady);
        connect(m_client, &KavitaClient::offlineDownloadProgress, this, &MangaDeckWindow::onOfflineDownloadProgress);
        connect(m_client, &KavitaClient::offlineDownloadFinished, this, &MangaDeckWindow::onOfflineDownloadFinished);
        connect(m_client, &KavitaClient::downloadQueueChanged, this, &MangaDeckWindow::refreshDownloadQueueUi);
    }

    // Suwayomi
    connect(m_suwayomi, &SuwayomiClient::serverPinged, this, &MangaDeckWindow::onSuwayomiServerPinged);
    connect(m_suwayomi, &SuwayomiClient::extensionReposLoaded, this, &MangaDeckWindow::onSuwayomiReposLoaded);
    connect(m_suwayomi, &SuwayomiClient::extensionReposSaved, this, &MangaDeckWindow::onSuwayomiReposSaved);
    connect(m_suwayomi, &SuwayomiClient::extensionsLoaded, this, &MangaDeckWindow::onSuwayomiExtensionsLoaded);
    connect(m_suwayomi, &SuwayomiClient::extensionUpdated, this, &MangaDeckWindow::onSuwayomiExtensionUpdated);
    connect(m_suwayomi, &SuwayomiClient::sourcesLoaded, this, &MangaDeckWindow::onSuwayomiSourcesLoaded);
    connect(m_suwayomi, &SuwayomiClient::sourceMangaLoaded, this, &MangaDeckWindow::onSuwayomiSourceMangaLoaded);
    connect(m_suwayomi, &SuwayomiClient::libraryMangasLoaded, this, &MangaDeckWindow::onSuwayomiLibraryLoaded);
    connect(m_suwayomi, &SuwayomiClient::mangaDetailLoaded, this, &MangaDeckWindow::onSuwayomiMangaDetailLoaded);
    connect(m_suwayomi, &SuwayomiClient::mangaDetailProbed, this, &MangaDeckWindow::onSuwayomiMangaDetailProbed);
    connect(m_suwayomi, &SuwayomiClient::mangaLibraryToggled, this, &MangaDeckWindow::onSuwayomiLibraryToggled);
    connect(m_suwayomi, &SuwayomiClient::chapterPagesLoaded, this, &MangaDeckWindow::onSuwayomiChapterPagesLoaded);

    // Mangayomi JS
    connect(m_mangayomi, &MangayomiEngine::repositoryLoaded, this, &MangaDeckWindow::onJsRepoLoaded);
    connect(m_mangayomi, &MangayomiEngine::extensionInstalled, this, &MangaDeckWindow::onJsExtensionInstalled);
    connect(m_mangayomi, &MangayomiEngine::extensionUninstalled, this, &MangaDeckWindow::onJsExtensionUninstalled);
    connect(m_mangayomi, &MangayomiEngine::mangaListLoaded, this, &MangaDeckWindow::onJsMangaListLoaded);
    connect(m_mangayomi, &MangayomiEngine::globalBrowseChunk, this, &MangaDeckWindow::onJsGlobalBrowseChunk);
    connect(m_mangayomi, &MangayomiEngine::globalBrowseFinished, this, &MangaDeckWindow::onJsGlobalBrowseFinished);
    connect(m_mangayomi, &MangayomiEngine::globalSearchChunk, this, &MangaDeckWindow::onJsGlobalSearchChunk);
    connect(m_mangayomi, &MangayomiEngine::globalSearchFinished, this, &MangaDeckWindow::onJsGlobalSearchFinished);
    connect(m_mangayomi, &MangayomiEngine::mangaDetailLoaded, this, &MangaDeckWindow::onJsMangaDetailLoaded);
    connect(m_mangayomi, &MangayomiEngine::chapterPagesLoaded, this, &MangaDeckWindow::onJsChapterPagesLoaded);
    connect(m_mangayomi, &MangayomiEngine::mangaHealthProbed, this, &MangaDeckWindow::onJsMangaHealthProbed);
    connect(m_mangayomi, &MangayomiEngine::mangaHealthProbeProgress, this, &MangaDeckWindow::onJsMangaHealthProbeProgress);
    connect(m_mangayomi, &MangayomiEngine::mangaHealthProbeFinished, this, &MangaDeckWindow::onJsMangaHealthProbeFinished);

    if (m_stageWin) {
        m_stageWin->setContinuousChapters(m_cfg.continuousChapters);
        m_stageWin->setCanvasTheme(m_cfg.canvasTheme);
        m_stageWin->setReadingDirection(parseReadingDirection(m_cfg.readingDirection));
        m_stageWin->setAutoCropMargins(m_cfg.autoCropMargins);
        m_stageWin->setAntiMoireFilter(m_cfg.antiMoireFilter);
        m_stageWin->setWarmthPreset(parseMangaWarmthPreset(m_cfg.warmthPreset));
        m_stageWin->setCrispInkBoost(m_cfg.crispInkBoost);
        m_stageWin->setSmartSpreadSplit(m_cfg.smartSpreadSplit);
        m_stageWin->setGrayscaleFastPath(m_cfg.grayscaleFastPath);
        m_stageWin->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
        m_stageWin->setTrackpadAccel(m_cfg.trackpadAccel);
        m_stageWin->setAutoScrollSpeed(m_cfg.autoScrollSpeed);
        m_stageWin->setBrowserViewMode(m_cfg.libraryViewMode);

        connect(m_stageWin, &MangaStageWindow::chapterStateChanged, this, &MangaDeckWindow::onStageChapterStateChanged);
        connect(m_stageWin, &MangaStageWindow::pageContentUpdated, this, [this](int pageIndex) {
            if (m_stageWin && pageIndex == m_stageWin->currentPage())
                syncLoupeWidget();
        });
        connect(m_stageWin, &MangaStageWindow::panelStateChanged, this, [this](int, int panelIdx, int) {
            if (m_loupeWidget)
                m_loupeWidget->setActivePanelIndex(panelIdx);
            updateReaderMetricsUi();
        });
        connect(m_stageWin, &MangaStageWindow::chapterStepRequested, this, &MangaDeckWindow::onStageChapterStepRequested);
        connect(m_stageWin, &MangaStageWindow::autoChapterFlowRequested, this, &MangaDeckWindow::onStageAutoChapterFlowRequested);
        connect(m_stageWin, &MangaStageWindow::prefetchChapterRequested, this, &MangaDeckWindow::onStagePrefetchChapterRequested);
        connect(m_stageWin, &MangaStageWindow::topBrightnessChanged, this, [this](int pct) {
            if (m_topBrightnessSlider) {
                QSignalBlocker b(m_topBrightnessSlider);
                m_topBrightnessSlider->setValue(std::clamp(pct, 5, 100));
            }
            if (m_topBrightnessLabel)
                m_topBrightnessLabel->setText(QStringLiteral("%1%").arg(std::clamp(pct, 5, 100)));
        });
        connect(m_stageWin, &MangaStageWindow::autoScrollChanged, this, [this](bool running) {
            if (m_autoScrollToggleBtn) {
                QSignalBlocker b(m_autoScrollToggleBtn);
                m_autoScrollToggleBtn->setChecked(running);
                m_autoScrollToggleBtn->setText(running ? QStringLiteral("⏸  Pause Auto-Scroll")
                                                       : QStringLiteral("▶  Start Auto-Scroll"));
            }
            if (m_homeAutoScrollBtn) {
                QSignalBlocker b(m_homeAutoScrollBtn);
                m_homeAutoScrollBtn->setChecked(running);
                m_homeAutoScrollBtn->setText(running ? QStringLiteral("⏸ Auto")
                                                     : QStringLiteral("▶ Auto"));
            }
        });
        connect(m_stageWin, &MangaStageWindow::closeRequested, this, [this]() {
            setDeckSleep(false);
            if (m_stageWin)
                m_stageWin->closeChapter();
            updateReaderTabVisibility();
            switchTab(TabLibrary);
        });
        connect(m_stageWin, &MangaStageWindow::browserRowSelected, this, &MangaDeckWindow::onStageBrowserRowSelected);
        connect(m_stageWin, &MangaStageWindow::browserRowActivated, this, &MangaDeckWindow::onStageBrowserRowActivated);
        connect(m_stageWin, &MangaStageWindow::browserRowContextMenuRequested, this, &MangaDeckWindow::onStageBrowserContextMenu);
        connect(m_stageWin, &MangaStageWindow::browserNearBottom, this, &MangaDeckWindow::maybeLoadMoreDiscover);
        connect(m_stageWin, &MangaStageWindow::browserViewModeChanged, this, [this](const QString &mode) {
            if (m_cfg.libraryViewMode != mode) {
                m_cfg.libraryViewMode = mode;
                scheduleConfigSave(true);
            }
        });
    }

    m_oskWatcher = new duoshared::DuoOskWatcher(this);
    m_oskWatcher->attachBottomWindow(this);
    connect(m_oskWatcher, &duoshared::DuoOskWatcher::keyboardVisibilityChanged, this, [this](bool) {
        syncOskMirror();
    });
    for (QLineEdit *ed : {m_serverEdit, m_userEdit, m_passEdit, m_libSearchEdit, m_chSearchEdit,
                          m_discoverSearchEdit, m_srcFilterEdit, m_srcRepoUrlEdit,
                          m_newLibNameEdit, m_newLibUrlEdit, m_newLibUserEdit, m_newLibPassEdit,
                          m_newTagEdit}) {
        if (ed)
            connect(ed, &QLineEdit::textChanged, this, [this]() { syncOskMirror(); });
    }
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *) {
        if (m_oskWatcher && m_oskWatcher->isKeyboardOpen())
            syncOskMirror();
    });

    connect(m_gamepad, &duoshared::DuoGamepad::axesUpdated, this,
            [this](float, float, float, float, float, float) {
                syncSmoothScrollInputsToStage();
            });
    connect(m_gamepad, &duoshared::DuoGamepad::dpadChanged, this, [this](int, int dy) {
        if (!m_stageWin || !m_stageWin->hasActiveChapter()) {
            m_dpadHeldY = 0;
            syncSmoothScrollInputsToStage();
            return;
        }
        m_dpadHeldY = (parseDpadScrollMode(m_cfg.dpadScrollMode) == DpadScrollMode::Smooth) ? dy : 0;
        syncSmoothScrollInputsToStage();
    });
    connect(m_gamepad, &duoshared::DuoGamepad::buttonReleased, this, [this](duoshared::DuoGamepad::Button btn) {
        using B = duoshared::DuoGamepad::Button;
        if ((btn == B::DpadUp && m_dpadHeldY < 0) || (btn == B::DpadDown && m_dpadHeldY > 0)) {
            m_dpadHeldY = 0;
            syncSmoothScrollInputsToStage();
        }
    });

    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button btn) {
        using B = duoshared::DuoGamepad::Button;
        if (m_stageWin && m_stageWin->hasActiveChapter() &&
            m_tabStack && m_tabStack->currentIndex() == TabReader) {
            const DpadScrollMode dpadMode = parseDpadScrollMode(m_cfg.dpadScrollMode);
            switch (btn) {
            case B::L1: onStageChapterStepRequested(-1); break;
            case B::R1: onStageChapterStepRequested(1); break;
            case B::DpadLeft:
                m_stageWin->panOrStepHorizontal(-1, 120);
                break;
            case B::DpadRight:
                m_stageWin->panOrStepHorizontal(1, 120);
                break;
            case B::DpadUp:
                if (m_stageWin->viewMode() != MangaViewMode::ContinuousScroll && m_stageWin->zoomPercent() <= 100 &&
                    parsePageDpadMode(m_cfg.pageDpadMode) == PageDpadMode::LrOnly) {
                    break;
                }
                if (dpadMode == DpadScrollMode::Smooth) {
                    m_dpadHeldY = -1;
                    syncSmoothScrollInputsToStage();
                } else if (dpadMode == DpadScrollMode::PageStep) {
                    m_stageWin->panOrStepVertical(-1, 160);
                }
                break;
            case B::DpadDown:
                if (m_stageWin->viewMode() != MangaViewMode::ContinuousScroll && m_stageWin->zoomPercent() <= 100 &&
                    parsePageDpadMode(m_cfg.pageDpadMode) == PageDpadMode::LrOnly) {
                    break;
                }
                if (dpadMode == DpadScrollMode::Smooth) {
                    m_dpadHeldY = 1;
                    syncSmoothScrollInputsToStage();
                } else if (dpadMode == DpadScrollMode::PageStep) {
                    m_stageWin->panOrStepVertical(1, 160);
                }
                break;
            case B::East:
                if (m_deckAsleep) {
                    setDeckSleep(false);
                } else {
                    m_stageWin->closeChapter();
                    updateReaderTabVisibility();
                    switchTab(TabLibrary);
                }
                break;
            case B::South:
                setDeckSleep(!m_deckAsleep);
                break;
            default: break;
            }
            return;
        }

        // Browsing navigation via controller
        if (!m_rootStack || m_rootStack->currentIndex() != 1 || !m_tabStack)
            return;
        const int curTab = m_tabStack->currentIndex();
        if (btn == B::L1) {
            const int prev = (curTab > TabLibrary) ? (curTab - 1) : TabLibrary;
            switchTab(prev);
        } else if (btn == B::R1) {
            const int next = std::min(static_cast<int>(TabSettings), curTab + 1);
            switchTab(next);
        } else if (btn == B::DpadUp || btn == B::DpadDown) {
            const int delta = (btn == B::DpadUp) ? -1 : 1;
            QListWidget *list = nullptr;
            if (curTab == TabLibrary && m_librarySubStack) {
                if (m_librarySubStack->currentIndex() == LibSubSeries) list = m_libraryLocalList;
                else if (m_librarySubStack->currentIndex() == LibSubChapters) list = m_chaptersLocalList;
                else list = m_offlineList;
            } else if (curTab == TabDiscover) {
                list = m_discoverLocalList;
            } else if (curTab == TabSettings) {
                list = m_settingsNavList;
            }
            if (list && list->count() > 0) {
                const int nextRow = std::clamp(list->currentRow() + delta, 0, list->count() - 1);
                list->setCurrentRow(nextRow);
            }
        } else if (btn == B::South) {
            if (curTab == TabLibrary && m_librarySubStack) {
                if (m_librarySubStack->currentIndex() == LibSubSeries && m_libOpenChaptersBtn && m_libOpenChaptersBtn->isEnabled())
                    m_libOpenChaptersBtn->click();
                else if (m_librarySubStack->currentIndex() == LibSubChapters && m_detailReadBtn && m_detailReadBtn->isEnabled())
                    m_detailReadBtn->click();
            } else if (curTab == TabDiscover && m_discoverOpenBtn && m_discoverOpenBtn->isEnabled()) {
                m_discoverOpenBtn->click();
            }
        } else if (btn == B::East) {
            if (curTab == TabLibrary && m_librarySubStack && m_librarySubStack->currentIndex() != LibSubSeries) {
                if (m_librarySubStack->currentIndex() == LibSubChapters && m_detailBackBtn)
                    m_detailBackBtn->click();
                else if (m_librarySubStack->currentIndex() == LibSubDownloads && m_dlBackBtn)
                    m_dlBackBtn->click();
            }
        }
    });
}

MangaDeckWindow::~MangaDeckWindow() {
    KavitaConfigStore::flushAsyncSaves();
}

void MangaDeckWindow::buildUi() {
    setMinimumSize(640, 420);
    m_rootLayout = new QVBoxLayout(this);
    m_rootLayout->setContentsMargins(0, 0, 0, 0);
    m_rootLayout->setSpacing(0);

    m_oskPlaceholder = new duoshared::DuoOskDeckPlaceholder(QStringLiteral("DuoManga"), this);
    m_oskPlaceholder->hide();
    m_rootLayout->addWidget(m_oskPlaceholder);

    m_rootStack = new QStackedWidget(this);
    m_rootLayout->addWidget(m_rootStack, 1);

    m_rootStack->addWidget(createLoginPage());
    m_rootStack->addWidget(createMainPage());

    // Zero Cold-Launch Login Flash: ALWAYS start directly on MainPage (index 1)!
    m_rootStack->setCurrentIndex(1);

    // Unified Combined Dim + Full-Screen Hold-to-Wake Trackpad (zero bleed-through, LRA haptics)
    const QColor mangaAccent(duoshared::appBrand(duoshared::AppId::DuoManga).accentHex);
    m_darkTrackpad = new duoshared::DuoDarkTrackpad(this);
    m_darkTrackpad->setObjectName(QStringLiteral("DeckDarkTrackpad"));
    m_darkTrackpad->setAccentColor(mangaAccent);
    m_darkTrackpad->setScrollAcceleration(m_cfg.trackpadAccel);
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::pageStepRequested, this, [this](int visualDelta) {
        if (m_stageWin && m_stageWin->hasActiveChapter()) {
            m_stageWin->stepHorizontal(visualDelta);
            updateReaderMetricsUi();
        }
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::smoothScrollDelta, this, [this](double dyPx) {
        if (m_stageWin && m_stageWin->hasActiveChapter() && std::fabs(dyPx) >= 0.01)
            m_stageWin->scrollVerticalF(dyPx);
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::smoothScrollFling, this, [this](double velPxPerSec) {
        if (m_stageWin && m_stageWin->hasActiveChapter())
            m_stageWin->applyScrollFling(velPxPerSec);
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::wakeUiRequested, this, [this]() {
        setDeckSleep(false);
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::activeChanged, this, [this](bool active) {
        m_deckAsleep = active;
        if (!active)
            resetReaderIdleTimer();
    });

    // Debounced async config save timer (keeps sliders silky 60 fps)
    m_configSaveTimer = new QTimer(this);
    m_configSaveTimer->setSingleShot(true);
    m_configSaveTimer->setInterval(200);
    connect(m_configSaveTimer, &QTimer::timeout, this, [this]() {
        KavitaConfigStore::saveConfigAsync(m_cfg);
    });

    // Live reading session tick
    m_sessionTickTimer = new QTimer(this);
    m_sessionTickTimer->setInterval(15000);
    connect(m_sessionTickTimer, &QTimer::timeout, this, [this]() {
        if (m_tabStack && m_tabStack->currentIndex() == TabReader &&
            m_stageWin && m_stageWin->hasActiveChapter()) {
            updateReaderMetricsUi();
        }
    });
    m_sessionTickTimer->start();

    // Optional Auto-Dim bottom screen after 15s idle (OFF by default: m_cfg.autoDimDeck == false!)
    m_readerIdleTimer = new QTimer(this);
    m_readerIdleTimer->setSingleShot(true);
    m_readerIdleTimer->setInterval(15000);
    connect(m_readerIdleTimer, &QTimer::timeout, this, [this]() {
        if (!m_cfg.autoDimDeck)
            return;
        const bool readingActive = (m_rootStack && m_rootStack->currentIndex() == 1 &&
                                    m_tabStack && m_tabStack->currentIndex() == TabReader &&
                                    m_stageWin && m_stageWin->hasActiveChapter());
        const bool oskOpen = (m_oskWatcher && m_oskWatcher->isKeyboardOpen());
        const bool modalActive = (QApplication::activeModalWidget() != nullptr);
        const bool typing = (qobject_cast<QLineEdit *>(QApplication::focusWidget()) != nullptr);
        if (readingActive && !oskOpen && !modalActive && !typing &&
            isVisible() && !m_deckAsleep) {
            setDeckSleep(true);
        }
    });
}

QWidget *MangaDeckWindow::createLoginPage() {
    auto *scroll = new QScrollArea(this);
    scroll->setObjectName(QStringLiteral("PageContainer"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);

    auto *page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("ScrollContent"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(16, 12, 16, 12);
    lay->setSpacing(10);

    auto *topRow = new QHBoxLayout();
    topRow->setSpacing(10);
    auto *iconLbl = new QLabel(page);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(44, duoshared::AppId::DuoManga));
    auto *title = new QLabel(QStringLiteral("Connect Kavita Server"), page);
    title->setObjectName(QStringLiteral("PageTitle"));

    auto *backBtn = new QPushButton(QStringLiteral("← Library"), page);
    backBtn->setMinimumHeight(42);
    connect(backBtn, &QPushButton::clicked, this, [this]() {
        m_rootStack->setCurrentIndex(1);
        switchTab(TabLibrary);
    });

    m_loginThemeBtn = new QPushButton(duoshared::themeModeDisplayName(duoshared::parseThemeMode(m_cfg.themeMode)), page);
    m_loginThemeBtn->setMinimumWidth(132);
    connect(m_loginThemeBtn, &QPushButton::clicked, this, [this]() {
        setThemeMode(duoshared::toggleThemeMode(duoshared::parseThemeMode(m_cfg.themeMode)), true);
    });

    topRow->addWidget(iconLbl);
    topRow->addWidget(title, 1);
    topRow->addWidget(m_loginThemeBtn);
    topRow->addWidget(backBtn);
    lay->addLayout(topRow);

    auto *modeRow = new QHBoxLayout();
    modeRow->setSpacing(8);
    m_authRestBtn = new QPushButton(QStringLiteral("Kavita Account"), page);
    m_authOpdsBtn = new QPushButton(QStringLiteral("OPDS Feed"), page);
    m_authRestBtn->setCheckable(true);
    m_authOpdsBtn->setCheckable(true);
    const bool isOpds = (m_cfg.authMode == QLatin1String("opds"));
    m_authRestBtn->setChecked(!isOpds);
    m_authOpdsBtn->setChecked(isOpds);
    connect(m_authRestBtn, &QPushButton::clicked, this, [this]() {
        m_cfg.authMode = QStringLiteral("rest");
        m_authRestBtn->setChecked(true);
        m_authOpdsBtn->setChecked(false);
        m_restCredWidget->setVisible(true);
        m_serverEdit->setPlaceholderText(QStringLiteral("http://server:5000"));
        m_signInBtn->setText(QStringLiteral("Sign In"));
    });
    connect(m_authOpdsBtn, &QPushButton::clicked, this, [this]() {
        m_cfg.authMode = QStringLiteral("opds");
        m_authRestBtn->setChecked(false);
        m_authOpdsBtn->setChecked(true);
        m_restCredWidget->setVisible(false);
        m_serverEdit->setPlaceholderText(QStringLiteral("http://server:5000/api/opds/..."));
        m_signInBtn->setText(QStringLiteral("Open OPDS Feed"));
    });
    modeRow->addWidget(m_authRestBtn, 1);
    modeRow->addWidget(m_authOpdsBtn, 1);
    lay->addLayout(modeRow);

    auto *srvRow = new QHBoxLayout();
    srvRow->setSpacing(8);
    m_serverEdit = new QLineEdit(page);
    m_serverEdit->setPlaceholderText(QStringLiteral("http://server:5000"));
    m_serverEdit->setText(isOpds ? m_cfg.opdsUrl : m_cfg.serverUrl);
    m_serverOskBtn = new QPushButton(QStringLiteral("⌨"), page);
    m_serverOskBtn->setFixedWidth(52);
    connect(m_serverOskBtn, &QPushButton::clicked, this, [this]() {
        m_serverEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable())
        m_serverOskBtn->hide();
    auto *pingBtn = new QPushButton(QStringLiteral("Check Server"), page);
    pingBtn->setMinimumWidth(140);
    connect(pingBtn, &QPushButton::clicked, this, &MangaDeckWindow::onPingServer);
    connect(m_serverEdit, &QLineEdit::returnPressed, this, &MangaDeckWindow::onPingServer);
    srvRow->addWidget(m_serverEdit, 1);
    srvRow->addWidget(m_serverOskBtn);
    srvRow->addWidget(pingBtn);
    lay->addLayout(srvRow);

    m_serverStatusLabel = new QLabel(QString(), page);
    m_serverStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_serverStatusLabel->setWordWrap(true);
    lay->addWidget(m_serverStatusLabel);

    m_restCredWidget = new QWidget(page);
    auto *credLay = new QVBoxLayout(m_restCredWidget);
    credLay->setContentsMargins(0, 0, 0, 0);
    credLay->setSpacing(8);
    m_userEdit = new QLineEdit(m_restCredWidget);
    m_userEdit->setPlaceholderText(QStringLiteral("Username"));
    m_userEdit->setText(m_cfg.username);
    m_passEdit = new QLineEdit(m_restCredWidget);
    m_passEdit->setPlaceholderText(QStringLiteral("Password"));
    m_passEdit->setEchoMode(QLineEdit::Password);
    connect(m_passEdit, &QLineEdit::returnPressed, this, &MangaDeckWindow::onLogin);
    credLay->addWidget(m_userEdit);
    credLay->addWidget(m_passEdit);
    m_restCredWidget->setVisible(!isOpds);
    lay->addWidget(m_restCredWidget);

    m_signInBtn = new QPushButton(isOpds ? QStringLiteral("Open OPDS Feed") : QStringLiteral("Sign In"), page);
    m_signInBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_signInBtn->setMinimumHeight(48);
    connect(m_signInBtn, &QPushButton::clicked, this, &MangaDeckWindow::onLogin);
    lay->addWidget(m_signInBtn);

    m_loginErrorLabel = new QLabel(page);
    m_loginErrorLabel->setObjectName(QStringLiteral("ErrorText"));
    m_loginErrorLabel->setWordWrap(true);
    m_loginErrorLabel->hide();
    lay->addWidget(m_loginErrorLabel);
    lay->addStretch(1);

    scroll->setWidget(page);
    return scroll;
}

QWidget *MangaDeckWindow::createMainPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(10, 6, 10, 6);
    lay->setSpacing(6);

    // Exact 4-Tab DuoHeaderBar matching DuoRead: Reader (hidden when idle) · Library · Discover · Settings
    m_headerBar = new duoshared::DuoHeaderBar(page);
    m_headerBar->addTab(TabReader, QStringLiteral("Reader"));
    m_headerBar->addTab(TabLibrary, QStringLiteral("Library"));
    m_headerBar->addTab(TabDiscover, QStringLiteral("Discover"));
    m_headerBar->addTab(TabSettings, QStringLiteral("Settings"));
    for (int tid : {static_cast<int>(TabReader), static_cast<int>(TabLibrary),
                    static_cast<int>(TabDiscover), static_cast<int>(TabSettings)}) {
        if (QPushButton *tb = m_headerBar->tabButton(tid))
            tb->setFocusPolicy(Qt::NoFocus);
    }
    m_headerBar->setTabVisible(TabReader, false);
    m_headerBar->setQuitButtonVisible(false);
    m_headerBar->setActiveTab(TabLibrary);
    connect(m_headerBar, &duoshared::DuoHeaderBar::tabSelected, this, &MangaDeckWindow::switchTab);
    connect(m_headerBar, &duoshared::DuoHeaderBar::themeToggleClicked, this, [this]() {
        const auto cur = duoshared::parseThemeMode(m_cfg.themeMode);
        const auto next = duoshared::toggleThemeMode(cur);
        setThemeMode(next, true);
    });
    connect(m_headerBar, &duoshared::DuoHeaderBar::quitClicked, this, &MangaDeckWindow::quitRequested);
    lay->addWidget(m_headerBar);

    m_loadingBar = duoshared::createLoadingBar(page);
    lay->addWidget(m_loadingBar);

    m_tabStack = new QStackedWidget(page);
    m_tabStack->addWidget(createReaderTab());
    m_tabStack->addWidget(createLibraryTab());
    m_tabStack->addWidget(createDiscoverTab());
    m_tabStack->addWidget(createSettingsTab());
    m_tabStack->setCurrentIndex(TabLibrary);
    lay->addWidget(m_tabStack, 1);

    return page;
}

QWidget *MangaDeckWindow::createReaderTab() {
    auto *tab = new QWidget(this);
    tab->setStyleSheet(QStringLiteral(
        "QPushButton { min-height: 40px; padding: 4px 10px; font-size: 14px; font-weight: 600; border-radius: 10px; }"
        "QPushButton#PrimaryButton { min-height: 40px; padding: 4px 12px; font-size: 14px; font-weight: 700; }"
        "QLineEdit { min-height: 40px; font-size: 14px; padding: 4px 10px; }"
        "QComboBox { min-height: 40px; font-size: 14px; }"
        "QSlider { min-height: 44px; max-height: 46px; background: transparent; }"
        "QSlider::groove:horizontal { height: 14px; border-radius: 7px; }"
        "QSlider::sub-page:horizontal { height: 14px; border-radius: 7px; }"
        "QSlider::handle:horizontal { width: 32px; height: 32px; margin: -9px 0; border-radius: 16px; }"));
    auto *rootLay = new QVBoxLayout(tab);
    rootLay->setContentsMargins(2, 2, 2, 2);
    rootLay->setSpacing(0);

    m_readerViewStack = new QStackedWidget(tab);
    rootLay->addWidget(m_readerViewStack, 1);

    // =========================================================================
    // View 0 (ReaderViewHome): Clean 2-Column Reader Deck (Zero Accidental Scrubber!)
    //   - Header (46 px): Title + conditional Retry/Migrate + 🔍 Loupe + ⚙ Tools + 🌙 Dim + ✕ Close
    //   - Column A (~46%): Live Reading Metrics + Prev/Next Ch + Loupe/Auto-Scroll
    //   - Column B (~54%): Always-Visible Thumb Trackpad + ⇄ Left/Right Handedness Swap
    // =========================================================================
    auto *homeView = new QWidget(m_readerViewStack);
    auto *lay = new QVBoxLayout(homeView);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    auto *hdrRow = new QHBoxLayout();
    hdrRow->setContentsMargins(2, 0, 2, 0);
    hdrRow->setSpacing(6);

    m_readerTitleLabel = new QLabel(QStringLiteral("No Chapter Open"), homeView);
    m_readerTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
    m_readerTitleLabel->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700; color: #F8FAFC;"));
    constrainLabel(m_readerTitleLabel);

    m_retryChapterBtn = new QPushButton(QStringLiteral("↻ Retry"), homeView);
    m_retryChapterBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_retryChapterBtn->setMinimumHeight(46);
    m_retryChapterBtn->hide();
    connect(m_retryChapterBtn, &QPushButton::clicked, this, [this]() {
        m_retryChapterBtn->hide();
        if (m_stageWin && m_stageWin->hasActiveChapter())
            m_stageWin->goToPage(m_stageWin->currentPage(), false);
    });

    m_migrateReaderBtn = new QPushButton(QStringLiteral("⇄ Migrate"), homeView);
    m_migrateReaderBtn->setMinimumHeight(46);
    m_migrateReaderBtn->hide();
    connect(m_migrateReaderBtn, &QPushButton::clicked, this, [this]() {
        if (!m_readingSeries.externalBackend.isEmpty())
            triggerCrossSourceMigration(m_readingSeries, true);
    });

    m_readerLoupeQuickBtn = new QPushButton(QStringLiteral("🔍 Loupe"), homeView);
    m_readerLoupeQuickBtn->setToolTip(QStringLiteral("Open Live Panel Loupe"));
    m_readerLoupeQuickBtn->setFocusPolicy(Qt::NoFocus);
    m_readerLoupeQuickBtn->setMinimumSize(102, 46);
    connect(m_readerLoupeQuickBtn, &QPushButton::clicked, this, [this]() {
        syncLoupeWidget();
        openReaderSubsection(ReaderViewLoupe);
    });

    m_readerToolsBtn = new QPushButton(QStringLiteral("⚙"), homeView);
    m_readerToolsBtn->setToolTip(QStringLiteral("Reader Tools (Display, Layout, Loupe, Chapters)"));
    m_readerToolsBtn->setMinimumSize(46, 46);
    m_readerToolsBtn->setMaximumWidth(52);
    m_readerToolsBtn->setStyleSheet(QStringLiteral("QPushButton { font-size: 18px; padding: 2px; }"));
    connect(m_readerToolsBtn, &QPushButton::clicked, this, [this]() {
        openReaderTools(-1);
    });

    m_dimBtn = new QPushButton(QStringLiteral("🌙 Dim"), homeView);
    m_dimBtn->setMinimumSize(98, 46);
    connect(m_dimBtn, &QPushButton::clicked, this, [this]() {
        if (m_stageWin && m_stageWin->hasActiveChapter())
            setDeckSleep(true);
    });

    m_closeChapterBtn = new QPushButton(QStringLiteral("✕"), homeView);
    m_closeChapterBtn->setToolTip(QStringLiteral("Close current chapter"));
    m_closeChapterBtn->setMinimumSize(48, 46);
    m_closeChapterBtn->setMaximumWidth(54);
    connect(m_closeChapterBtn, &QPushButton::clicked, this, [this]() {
        setDeckSleep(false);
        if (m_readerIdleTimer)
            m_readerIdleTimer->stop();
        if (m_stageWin)
            m_stageWin->closeChapter();
        updateReaderTabVisibility();
        switchTab(TabLibrary);
    });

    hdrRow->addWidget(m_readerTitleLabel, 1);
    hdrRow->addWidget(m_retryChapterBtn);
    hdrRow->addWidget(m_migrateReaderBtn);
    hdrRow->addWidget(m_readerLoupeQuickBtn);
    hdrRow->addWidget(m_readerToolsBtn);
    hdrRow->addWidget(m_dimBtn);
    hdrRow->addWidget(m_closeChapterBtn);
    lay->addLayout(hdrRow);

    // 2-Column Body: Metrics (~46%) + Always-Visible Thumb Trackpad (~54%)
    m_readDeckBodyLayout = new QHBoxLayout();
    m_readDeckBodyLayout->setContentsMargins(0, 0, 0, 0);
    m_readDeckBodyLayout->setSpacing(8);

    m_metricsCard = new QFrame(homeView);
    m_metricsCard->setObjectName(QStringLiteral("CardFrame"));
    auto *mcLay = new QVBoxLayout(m_metricsCard);
    mcLay->setContentsMargins(14, 12, 14, 12);
    mcLay->setSpacing(8);

    m_readerSubtitleLabel = new QLabel(QStringLiteral("Open a manga from Library."), m_metricsCard);
    m_readerSubtitleLabel->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600; color: #E2E8F0;"));
    constrainLabel(m_readerSubtitleLabel);

    m_metricsPosLabel = new QLabel(QStringLiteral("Page 0 / 0 · 0%"), m_metricsCard);
    m_metricsPosLabel->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 700; color: #C084FC;"));
    constrainLabel(m_metricsPosLabel);

    m_metricsProgressBar = new QProgressBar(m_metricsCard);
    m_metricsProgressBar->setRange(0, 1000);
    m_metricsProgressBar->setValue(0);
    m_metricsProgressBar->setTextVisible(false);
    m_metricsProgressBar->setFixedHeight(8);
    m_metricsProgressBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: rgba(148,163,184,0.22); border-radius: 4px; border: none; }"
        "QProgressBar::chunk { background-color: #A855F7; border-radius: 4px; }"));

    m_metricsMetaLabel = new QLabel(QStringLiteral("Ch 0 / 0 · RTL · Vertical Strip"), m_metricsCard);
    m_metricsMetaLabel->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 600; color: #CBD5E1;"));
    constrainLabel(m_metricsMetaLabel);

    m_metricsSessionLabel = new QLabel(QStringLiteral("Session 0m · 0 pages"), m_metricsCard);
    m_metricsSessionLabel->setStyleSheet(QStringLiteral("font-size: 12px; color: #94A3B8;"));
    constrainLabel(m_metricsSessionLabel);

    auto *chNavRow = new QHBoxLayout();
    chNavRow->setSpacing(6);
    m_prevChapterBtn = new QPushButton(QStringLiteral("◀ Prev Ch"), m_metricsCard);
    m_prevChapterBtn->setMinimumHeight(46);
    connect(m_prevChapterBtn, &QPushButton::clicked, this, [this]() {
        onStageChapterStepRequested(-1);
    });
    m_nextChapterBtn = new QPushButton(QStringLiteral("Next Ch ▶"), m_metricsCard);
    m_nextChapterBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_nextChapterBtn->setMinimumHeight(46);
    connect(m_nextChapterBtn, &QPushButton::clicked, this, [this]() {
        onStageChapterStepRequested(+1);
    });
    chNavRow->addWidget(m_prevChapterBtn, 1);
    chNavRow->addWidget(m_nextChapterBtn, 1);

    auto *quickRow = new QHBoxLayout();
    quickRow->setSpacing(6);
    m_homeLoupeBtn = new QPushButton(QStringLiteral("📑 Chapters"), m_metricsCard);
    m_homeLoupeBtn->setMinimumHeight(46);
    connect(m_homeLoupeBtn, &QPushButton::clicked, this, [this]() {
        openReaderTools(ReaderToolChapters);
    });
    m_homeAutoScrollBtn = new QPushButton(QStringLiteral("▶ Auto"), m_metricsCard);
    m_homeAutoScrollBtn->setCheckable(true);
    m_homeAutoScrollBtn->setMinimumHeight(46);
    connect(m_homeAutoScrollBtn, &QPushButton::clicked, this, [this](bool on) {
        if (m_stageWin)
            m_stageWin->setAutoScrollEnabled(on);
    });
    quickRow->addWidget(m_homeLoupeBtn, 1);
    quickRow->addWidget(m_homeAutoScrollBtn, 1);

    mcLay->addWidget(m_readerSubtitleLabel);
    mcLay->addWidget(m_metricsPosLabel);
    mcLay->addWidget(m_metricsProgressBar);
    mcLay->addWidget(m_metricsMetaLabel);
    mcLay->addWidget(m_metricsSessionLabel);
    mcLay->addStretch(1);
    mcLay->addLayout(chNavRow);
    mcLay->addLayout(quickRow);

    // Always-Visible Thumb Trackpad (~54%) + ⇄ Swap
    m_trackpadCard = new QFrame(homeView);
    m_trackpadCard->setObjectName(QStringLiteral("CardFrame"));
    auto *tpLay = new QVBoxLayout(m_trackpadCard);
    tpLay->setContentsMargins(8, 8, 8, 8);
    tpLay->setSpacing(6);

    auto *tpHdr = new QHBoxLayout();
    tpHdr->setContentsMargins(4, 0, 0, 0);
    tpHdr->setSpacing(6);
    auto *tpTitle = new QLabel(QStringLiteral("THUMB TRACKPAD"), m_trackpadCard);
    tpTitle->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 700; letter-spacing: 0.8px; color: #C084FC;"));
    m_trackpadSwapBtn = new QPushButton(QStringLiteral("⇄"), m_trackpadCard);
    m_trackpadSwapBtn->setToolTip(QStringLiteral("Swap Trackpad Left / Right"));
    m_trackpadSwapBtn->setMinimumSize(46, 44);
    m_trackpadSwapBtn->setMaximumWidth(54);
    connect(m_trackpadSwapBtn, &QPushButton::clicked, this, [this]() {
        m_cfg.trackpadOnLeft = !m_cfg.trackpadOnLeft;
        scheduleConfigSave(true);
        applyTrackpadHandedness();
        syncReaderControlState();
    });
    tpHdr->addWidget(tpTitle, 1);
    tpHdr->addWidget(m_trackpadSwapBtn);
    tpLay->addLayout(tpHdr);

    m_inlineTrackpad = new duoshared::DuoInlineTrackpadWidget(m_trackpadCard);
    m_inlineTrackpad->setAccentColor(QColor(duoshared::appBrand(duoshared::AppId::DuoManga).accentHex));
    m_inlineTrackpad->setScrollAcceleration(m_cfg.trackpadAccel);
    connect(m_inlineTrackpad, &duoshared::DuoInlineTrackpadWidget::pageStepRequested, this, [this](int visualDelta) {
        if (m_stageWin && m_stageWin->hasActiveChapter() && visualDelta != 0) {
            m_stageWin->stepHorizontal(visualDelta);
            updateReaderMetricsUi();
        }
    });
    connect(m_inlineTrackpad, &duoshared::DuoInlineTrackpadWidget::smoothScrollDelta, this, [this](double dyPx) {
        if (m_stageWin && m_stageWin->hasActiveChapter() && std::fabs(dyPx) >= 0.01)
            m_stageWin->scrollVerticalF(dyPx);
    });
    connect(m_inlineTrackpad, &duoshared::DuoInlineTrackpadWidget::smoothScrollFling, this, [this](double velPxPerSec) {
        if (m_stageWin && m_stageWin->hasActiveChapter())
            m_stageWin->applyScrollFling(velPxPerSec);
    });
    tpLay->addWidget(m_inlineTrackpad, 1);

    applyTrackpadHandedness();
    lay->addLayout(m_readDeckBodyLayout, 1);

    // =========================================================================
    // View 1 (ReaderViewLoupe): Full-Deck Live 2.5x Panel Loupe
    // =========================================================================
    auto *loupeView = new QWidget(m_readerViewStack);
    auto *loupeLay = new QVBoxLayout(loupeView);
    loupeLay->setContentsMargins(0, 0, 0, 0);
    loupeLay->setSpacing(6);

    auto *loupeTop = new QHBoxLayout();
    loupeTop->setSpacing(6);
    m_loupeBackBtn = new QPushButton(QStringLiteral("← Back"), loupeView);
    m_loupeBackBtn->setFocusPolicy(Qt::NoFocus);
    m_loupeBackBtn->setMinimumSize(100, 44);
    connect(m_loupeBackBtn, &QPushButton::clicked, this, [this]() {
        openReaderSubsection(ReaderViewHome);
    });
    auto *loupeTitle = new QLabel(QStringLiteral("Live Panel Loupe"), loupeView);
    loupeTitle->setObjectName(QStringLiteral("SectionHeading"));
    loupeTitle->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700; color: #F8FAFC;"));
    m_loupePanelFlowBtn = new QPushButton(QStringLiteral("Panel Flow"), loupeView);
    m_loupePanelFlowBtn->setCheckable(true);
    m_loupePanelFlowBtn->setMinimumHeight(44);
    connect(m_loupePanelFlowBtn, &QPushButton::clicked, this, [this](bool on) {
        const MangaViewMode next = on ? MangaViewMode::PanelFlow : MangaViewMode::ContinuousScroll;
        m_cfg.viewMode = mangaViewModeKey(next);
        if (m_stageWin)
            m_stageWin->setViewMode(next);
        scheduleConfigSave(true);
        syncReaderControlState();
        syncLoupeWidget();
    });
    m_loupeZoomToggleBtn = new QPushButton(QStringLiteral("2.5×"), loupeView);
    m_loupeZoomToggleBtn->setMinimumSize(78, 44);
    connect(m_loupeZoomToggleBtn, &QPushButton::clicked, this, [this]() {
        if (!m_loupeWidget)
            return;
        const double next = (m_loupeWidget->loupeZoom() < 3.0) ? 3.5 : 2.5;
        m_loupeWidget->setLoupeZoom(next);
        m_loupeZoomToggleBtn->setText(QStringLiteral("%1×").arg(next, 0, 'f', 1));
    });
    loupeTop->addWidget(m_loupeBackBtn);
    loupeTop->addWidget(loupeTitle, 1);
    loupeTop->addWidget(m_loupePanelFlowBtn);
    loupeTop->addWidget(m_loupeZoomToggleBtn);
    loupeLay->addLayout(loupeTop);

    m_loupeWidget = new MangaLoupeWidget(loupeView);
    connect(m_loupeWidget, &MangaLoupeWidget::focusAreaRequested, this, [this](const QPointF &normPt, int panelIdx) {
        if (m_stageWin && m_stageWin->hasActiveChapter())
            m_stageWin->focusNormalizedPoint(normPt, panelIdx);
    });
    loupeLay->addWidget(m_loupeWidget, 1);

    // =========================================================================
    // View 2 (ReaderViewTools): Consolidated 4-Tab Drawer opened by ⚙
    //   Top bar (44 px): ← Back | 🎨 Display | ↕ Layout | 🔍 Loupe | 📑 Chapters
    // =========================================================================
    auto *toolsView = new QWidget(m_readerViewStack);
    auto *toolsRootLay = new QVBoxLayout(toolsView);
    toolsRootLay->setContentsMargins(0, 0, 0, 0);
    toolsRootLay->setSpacing(6);

    auto *toolsTopRow = new QHBoxLayout();
    toolsTopRow->setSpacing(6);
    m_readerToolsBackBtn = new QPushButton(QStringLiteral("← Back"), toolsView);
    m_readerToolsBackBtn->setFocusPolicy(Qt::NoFocus);
    m_readerToolsBackBtn->setMinimumSize(94, 44);
    m_readerToolsBackBtn->setMaximumWidth(104);
    connect(m_readerToolsBackBtn, &QPushButton::clicked, this, [this]() {
        openReaderSubsection(ReaderViewHome);
    });
    toolsTopRow->addWidget(m_readerToolsBackBtn);

    m_readerSubDisplayBtn = new QPushButton(QStringLiteral("🎨 Display"), toolsView);
    m_readerSubScrollBtn = new QPushButton(QStringLiteral("↕ Layout"), toolsView);
    m_readerSubLoupeBtn = new QPushButton(QStringLiteral("🔍 Loupe"), toolsView);
    m_readerSubChaptersBtn = new QPushButton(QStringLiteral("📑 Chapters"), toolsView);
    for (QPushButton *b : {m_readerSubDisplayBtn, m_readerSubScrollBtn, m_readerSubLoupeBtn, m_readerSubChaptersBtn}) {
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setMinimumHeight(44);
        toolsTopRow->addWidget(b, 1);
    }
    m_readerSubDisplayBtn->setChecked(true);
    connect(m_readerSubDisplayBtn, &QPushButton::clicked, this, [this]() { openReaderTools(ReaderToolDisplay); });
    connect(m_readerSubScrollBtn, &QPushButton::clicked, this, [this]() { openReaderTools(ReaderToolScroll); });
    connect(m_readerSubLoupeBtn, &QPushButton::clicked, this, [this]() {
        syncLoupeWidget();
        openReaderSubsection(ReaderViewLoupe);
    });
    connect(m_readerSubChaptersBtn, &QPushButton::clicked, this, [this]() { openReaderTools(ReaderToolChapters); });
    toolsRootLay->addLayout(toolsTopRow);

    m_readerToolsStack = new QStackedWidget(toolsView);
    toolsRootLay->addWidget(m_readerToolsStack, 1);

    // --- Tool 0: Display & Filters ---
    {
        auto *scroll = new QScrollArea(m_readerToolsStack);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        duoshared::enableTouchScroll(scroll);
        auto *dispPane = new QWidget(scroll);
        dispPane->setObjectName(QStringLiteral("ScrollContent"));
        auto *dLay = new QVBoxLayout(dispPane);
        dLay->setContentsMargins(0, 0, 0, 0);
        dLay->setSpacing(6);

        auto *card = new QFrame(dispPane);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *g = new QGridLayout(card);
        g->setContentsMargins(10, 8, 10, 8);
        g->setHorizontalSpacing(8);
        g->setVerticalSpacing(6);

        const int initBright = duoshared::DuoStageGestureFilter::readTopScreenBrightnessPercent();
        m_topBrightnessSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_topBrightnessSlider->setRange(5, 100);
        m_topBrightnessSlider->setValue(initBright);
        m_topBrightnessSlider->setMinimumHeight(44);
        m_topBrightnessLabel = new QLabel(QStringLiteral("%1%").arg(initBright), card);
        m_topBrightnessLabel->setMinimumWidth(46);
        m_topBrightnessLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_topBrightnessSlider, &QSlider::valueChanged, this, [this](int pct) {
            if (m_topBrightnessLabel)
                m_topBrightnessLabel->setText(QStringLiteral("%1%").arg(pct));
            duoshared::DuoStageGestureFilter::writeTopScreenBrightnessPercent(pct);
            if (m_stageWin)
                m_stageWin->showBrightnessFeedback(pct);
        });
        g->addWidget(new QLabel(QStringLiteral("☀ Brightness"), card), 0, 0);
        g->addWidget(m_topBrightnessSlider, 0, 1);
        g->addWidget(m_topBrightnessLabel, 0, 2);

        auto *bgRow = new QHBoxLayout();
        bgRow->setSpacing(6);
        m_canvasSoftDarkBtn = new QPushButton(QStringLiteral("Soft Dark"), card);
        m_canvasMidnightBtn = new QPushButton(QStringLiteral("Midnight"), card);
        m_canvasPaperBtn = new QPushButton(QStringLiteral("Paper"), card);
        auto setCanvas = [this](const QString &key) {
            m_cfg.canvasTheme = key;
            if (m_stageWin)
                m_stageWin->setCanvasTheme(key);
            scheduleConfigSave(true);
            syncReaderControlState();
        };
        for (QPushButton *b : {m_canvasSoftDarkBtn, m_canvasMidnightBtn, m_canvasPaperBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(40);
            bgRow->addWidget(b, 1);
        }
        connect(m_canvasSoftDarkBtn, &QPushButton::clicked, this, [setCanvas]() { setCanvas(QStringLiteral("softdark")); });
        connect(m_canvasMidnightBtn, &QPushButton::clicked, this, [setCanvas]() { setCanvas(QStringLiteral("midnight")); });
        connect(m_canvasPaperBtn, &QPushButton::clicked, this, [setCanvas]() { setCanvas(QStringLiteral("paper")); });
        g->addWidget(new QLabel(QStringLiteral("Background"), card), 1, 0);
        g->addLayout(bgRow, 1, 1, 1, 2);

        auto *enhRow1 = new QHBoxLayout();
        enhRow1->setSpacing(6);
        m_autoCropBtn = new QPushButton(QStringLiteral("✂ Auto-Crop"), card);
        m_antiMoireBtn = new QPushButton(QStringLiteral("✨ Anti-Moiré"), card);
        m_warmthBtn = new QPushButton(QStringLiteral("🌅 Warmth: Off"), card);
        m_autoCropBtn->setCheckable(true);
        m_antiMoireBtn->setCheckable(true);
        connect(m_autoCropBtn, &QPushButton::clicked, this, [this](bool on) {
            m_cfg.autoCropMargins = on;
            if (m_stageWin)
                m_stageWin->setAutoCropMargins(on);
            scheduleConfigSave(true);
            syncReaderControlState();
        });
        connect(m_antiMoireBtn, &QPushButton::clicked, this, [this](bool on) {
            m_cfg.antiMoireFilter = on;
            if (m_stageWin)
                m_stageWin->setAntiMoireFilter(on);
            scheduleConfigSave(true);
            syncReaderControlState();
        });
        connect(m_warmthBtn, &QPushButton::clicked, this, [this]() {
            const auto cur = parseMangaWarmthPreset(m_cfg.warmthPreset);
            const auto next = (cur == MangaWarmthPreset::Neutral6500K)
                                  ? MangaWarmthPreset::Warm4500K
                                  : ((cur == MangaWarmthPreset::Warm4500K)
                                         ? MangaWarmthPreset::Amber3200K
                                         : MangaWarmthPreset::Neutral6500K);
            m_cfg.warmthPreset = mangaWarmthPresetKey(next);
            if (m_stageWin)
                m_stageWin->setWarmthPreset(next);
            scheduleConfigSave(true);
            syncReaderControlState();
        });
        enhRow1->addWidget(m_autoCropBtn, 1);
        enhRow1->addWidget(m_antiMoireBtn, 1);
        enhRow1->addWidget(m_warmthBtn, 1);
        g->addWidget(new QLabel(QStringLiteral("Image"), card), 2, 0);
        g->addLayout(enhRow1, 2, 1, 1, 2);

        auto *enhRow2 = new QHBoxLayout();
        enhRow2->setSpacing(6);
        m_crispInkBtn = new QPushButton(QStringLiteral("◐ Crisp Ink"), card);
        m_spreadSplitBtn = new QPushButton(QStringLiteral("📖 Spread Split"), card);
        m_grayscaleToolBtn = new QPushButton(QStringLiteral("⚡ Grayscale"), card);
        for (QPushButton *b : {m_crispInkBtn, m_spreadSplitBtn, m_grayscaleToolBtn}) {
            b->setCheckable(true);
            enhRow2->addWidget(b, 1);
        }
        connect(m_crispInkBtn, &QPushButton::clicked, this, [this](bool on) {
            m_cfg.crispInkBoost = on;
            if (m_stageWin)
                m_stageWin->setCrispInkBoost(on);
            scheduleConfigSave(true);
            syncReaderControlState();
        });
        connect(m_spreadSplitBtn, &QPushButton::clicked, this, [this](bool on) {
            m_cfg.smartSpreadSplit = on;
            if (m_stageWin)
                m_stageWin->setSmartSpreadSplit(on);
            scheduleConfigSave(true);
            syncReaderControlState();
        });
        connect(m_grayscaleToolBtn, &QPushButton::clicked, this, [this](bool on) {
            m_cfg.grayscaleFastPath = on;
            if (m_stageWin)
                m_stageWin->setGrayscaleFastPath(on);
            scheduleConfigSave(true);
            syncReaderControlState();
        });
        g->addWidget(new QLabel(QStringLiteral("Enhancers"), card), 3, 0);
        g->addLayout(enhRow2, 3, 1, 1, 2);

        dLay->addWidget(card);
        dLay->addStretch(1);
        scroll->setWidget(dispPane);
        m_readerToolsStack->addWidget(scroll);
    }

    // --- Tool 1: Layout & Scroll ---
    {
        auto *scroll = new QScrollArea(m_readerToolsStack);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        duoshared::enableTouchScroll(scroll);
        applyBrightVerticalScrollbar(scroll);

        auto *layPane = new QWidget(scroll);
        layPane->setObjectName(QStringLiteral("ScrollContent"));
        auto *vLay = new QVBoxLayout(layPane);
        vLay->setContentsMargins(0, 0, 4, 0);
        vLay->setSpacing(6);

        auto *card = new QFrame(layPane);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *g = new QGridLayout(card);
        g->setContentsMargins(10, 8, 10, 8);
        g->setHorizontalSpacing(8);
        g->setVerticalSpacing(6);

        auto *layoutRow = new QHBoxLayout();
        layoutRow->setSpacing(5);
        m_viewContBtn = new QPushButton(QStringLiteral("Strip"), card);
        m_viewWidthBtn = new QPushButton(QStringLiteral("Width"), card);
        m_viewHeightBtn = new QPushButton(QStringLiteral("Height"), card);
        m_viewPanelBtn = new QPushButton(QStringLiteral("Panel Flow"), card);
        auto setMode = [this](MangaViewMode mode) {
            m_cfg.viewMode = mangaViewModeKey(mode);
            if (m_stageWin)
                m_stageWin->setViewMode(mode);
            scheduleConfigSave(true);
            syncReaderControlState();
            updateReaderMetricsUi();
        };
        for (QPushButton *b : {m_viewContBtn, m_viewWidthBtn, m_viewHeightBtn, m_viewPanelBtn}) {
            b->setCheckable(true);
            layoutRow->addWidget(b, 1);
        }
        connect(m_viewContBtn, &QPushButton::clicked, this, [setMode]() { setMode(MangaViewMode::ContinuousScroll); });
        connect(m_viewWidthBtn, &QPushButton::clicked, this, [setMode]() { setMode(MangaViewMode::FitWidth); });
        connect(m_viewHeightBtn, &QPushButton::clicked, this, [setMode]() { setMode(MangaViewMode::FitHeight); });
        connect(m_viewPanelBtn, &QPushButton::clicked, this, [setMode]() { setMode(MangaViewMode::PanelFlow); });
        g->addWidget(new QLabel(QStringLiteral("Layout"), card), 0, 0);
        g->addLayout(layoutRow, 0, 1, 1, 2);

        auto *dirZoomRow = new QHBoxLayout();
        dirZoomRow->setSpacing(6);
        m_dirRtlBtn = new QPushButton(QStringLiteral("RTL Manga"), card);
        m_dirLtrBtn = new QPushButton(QStringLiteral("LTR Comic"), card);
        m_dirRtlBtn->setCheckable(true);
        m_dirLtrBtn->setCheckable(true);
        connect(m_dirRtlBtn, &QPushButton::clicked, this, [this]() {
            m_cfg.readingDirection = QStringLiteral("rtl");
            if (m_stageWin) m_stageWin->setReadingDirection(ReadingDirection::Rtl);
            scheduleConfigSave(true);
            syncReaderControlState();
            updateReaderMetricsUi();
        });
        connect(m_dirLtrBtn, &QPushButton::clicked, this, [this]() {
            m_cfg.readingDirection = QStringLiteral("ltr");
            if (m_stageWin) m_stageWin->setReadingDirection(ReadingDirection::Ltr);
            scheduleConfigSave(true);
            syncReaderControlState();
            updateReaderMetricsUi();
        });
        m_zoomDecBtn = new QPushButton(QStringLiteral("Zoom -"), card);
        m_zoomLabel = new QLabel(QStringLiteral("100%"), card);
        m_zoomLabel->setAlignment(Qt::AlignCenter);
        m_zoomLabel->setMinimumWidth(48);
        m_zoomIncBtn = new QPushButton(QStringLiteral("Zoom +"), card);
        connect(m_zoomDecBtn, &QPushButton::clicked, this, [this]() {
            m_cfg.zoomPercent = std::clamp(m_cfg.zoomPercent - 25, 100, 175);
            if (m_stageWin) m_stageWin->setZoomPercent(m_cfg.zoomPercent);
            scheduleConfigSave(true);
            syncReaderControlState();
        });
        connect(m_zoomIncBtn, &QPushButton::clicked, this, [this]() {
            m_cfg.zoomPercent = std::clamp(m_cfg.zoomPercent + 25, 100, 175);
            if (m_stageWin) m_stageWin->setZoomPercent(m_cfg.zoomPercent);
            scheduleConfigSave(true);
            syncReaderControlState();
        });
        dirZoomRow->addWidget(m_dirRtlBtn, 1);
        dirZoomRow->addWidget(m_dirLtrBtn, 1);
        dirZoomRow->addWidget(m_zoomDecBtn);
        dirZoomRow->addWidget(m_zoomLabel);
        dirZoomRow->addWidget(m_zoomIncBtn);
        g->addWidget(new QLabel(QStringLiteral("Order & Zoom"), card), 1, 0);
        g->addLayout(dirZoomRow, 1, 1, 1, 2);

        m_autoScrollToggleBtn = new QPushButton(QStringLiteral("▶  Start Auto-Scroll"), card);
        m_autoScrollToggleBtn->setCheckable(true);
        connect(m_autoScrollToggleBtn, &QPushButton::clicked, this, [this](bool on) {
            if (m_stageWin)
                m_stageWin->setAutoScrollEnabled(on);
        });
        g->addWidget(m_autoScrollToggleBtn, 2, 0, 1, 3);

        m_autoScrollSpeedSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_autoScrollSpeedSlider->setRange(1, 10);
        m_autoScrollSpeedSlider->setValue(m_cfg.autoScrollSpeed);
        m_autoScrollSpeedLabel = new QLabel(QStringLiteral("%1 / 10").arg(m_cfg.autoScrollSpeed), card);
        m_autoScrollSpeedLabel->setMinimumWidth(54);
        m_autoScrollSpeedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_autoScrollSpeedSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_syncingUi) return;
            m_cfg.autoScrollSpeed = val;
            m_autoScrollSpeedLabel->setText(QStringLiteral("%1 / 10").arg(val));
            if (m_stageWin) m_stageWin->setAutoScrollSpeed(val);
            if (!m_autoScrollSpeedSlider->isSliderDown())
                scheduleConfigSave(true);
        });
        connect(m_autoScrollSpeedSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleConfigSave(true);
        });
        g->addWidget(new QLabel(QStringLiteral("Auto Speed"), card), 3, 0);
        g->addWidget(m_autoScrollSpeedSlider, 3, 1);
        g->addWidget(m_autoScrollSpeedLabel, 3, 2);

        m_readerSpeedSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_readerSpeedSlider->setRange(1, 10);
        m_readerSpeedSlider->setValue(m_cfg.scrollSpeed);
        m_readerSpeedLabel = new QLabel(QStringLiteral("%1 / 10").arg(m_cfg.scrollSpeed), card);
        m_readerSpeedLabel->setMinimumWidth(54);
        m_readerSpeedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_readerSpeedSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_syncingUi) return;
            m_cfg.scrollSpeed = val;
            m_readerSpeedLabel->setText(QStringLiteral("%1 / 10").arg(val));
            if (m_settingsSpeedSlider && !m_settingsSpeedSlider->isSliderDown()) {
                QSignalBlocker b(m_settingsSpeedSlider);
                m_settingsSpeedSlider->setValue(val);
            }
            if (m_settingsSpeedLabel)
                m_settingsSpeedLabel->setText(QStringLiteral("%1 / 10").arg(val));
            if (m_stageWin) m_stageWin->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
            if (!m_readerSpeedSlider->isSliderDown())
                scheduleConfigSave(true);
        });
        connect(m_readerSpeedSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleConfigSave(true);
        });
        g->addWidget(new QLabel(QStringLiteral("Scroll Speed"), card), 4, 0);
        g->addWidget(m_readerSpeedSlider, 4, 1);
        g->addWidget(m_readerSpeedLabel, 4, 2);

        m_readerAccelSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_readerAccelSlider->setRange(0, 100);
        m_readerAccelSlider->setValue(m_cfg.stickAcceleration);
        m_readerAccelLabel = new QLabel(QStringLiteral("%1%").arg(m_cfg.stickAcceleration), card);
        m_readerAccelLabel->setMinimumWidth(54);
        m_readerAccelLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_readerAccelSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_syncingUi) return;
            m_cfg.stickAcceleration = val;
            m_readerAccelLabel->setText(QStringLiteral("%1%").arg(val));
            if (m_settingsAccelSlider && !m_settingsAccelSlider->isSliderDown()) {
                QSignalBlocker b(m_settingsAccelSlider);
                m_settingsAccelSlider->setValue(val);
            }
            if (m_settingsAccelLabel)
                m_settingsAccelLabel->setText(QStringLiteral("%1%").arg(val));
            if (m_stageWin) m_stageWin->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
            if (!m_readerAccelSlider->isSliderDown())
                scheduleConfigSave(true);
        });
        connect(m_readerAccelSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleConfigSave(true);
        });
        g->addWidget(new QLabel(QStringLiteral("Stick Accel"), card), 5, 0);
        g->addWidget(m_readerAccelSlider, 5, 1);
        g->addWidget(m_readerAccelLabel, 5, 2);

        auto *tpAccRow = new QHBoxLayout();
        tpAccRow->setSpacing(6);
        m_trackpadAccelDecBtn = new QPushButton(QStringLiteral("-"), card);
        m_trackpadAccelDecBtn->setFixedWidth(44);
        m_readerTrackpadAccelSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_readerTrackpadAccelSlider->setRange(0, 100);
        m_readerTrackpadAccelSlider->setValue(m_cfg.trackpadAccel);
        m_trackpadAccelIncBtn = new QPushButton(QStringLiteral("+"), card);
        m_trackpadAccelIncBtn->setFixedWidth(44);
        m_readerTrackpadAccelLabel = new QLabel(QStringLiteral("%1%").arg(m_cfg.trackpadAccel), card);
        m_readerTrackpadAccelLabel->setMinimumWidth(54);
        m_readerTrackpadAccelLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_trackpadAccelDecBtn, &QPushButton::clicked, this, [this]() {
            setTrackpadAccelValue(m_cfg.trackpadAccel - 5, true);
        });
        connect(m_trackpadAccelIncBtn, &QPushButton::clicked, this, [this]() {
            setTrackpadAccelValue(m_cfg.trackpadAccel + 5, true);
        });
        connect(m_readerTrackpadAccelSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_syncingUi) return;
            setTrackpadAccelValue(val, !m_readerTrackpadAccelSlider->isSliderDown());
        });
        connect(m_readerTrackpadAccelSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleConfigSave(true);
        });
        tpAccRow->addWidget(m_trackpadAccelDecBtn);
        tpAccRow->addWidget(m_readerTrackpadAccelSlider, 1);
        tpAccRow->addWidget(m_trackpadAccelIncBtn);
        g->addWidget(new QLabel(QStringLiteral("Trackpad Accel"), card), 6, 0);
        g->addLayout(tpAccRow, 6, 1);
        g->addWidget(m_readerTrackpadAccelLabel, 6, 2);

        vLay->addWidget(card);
        vLay->addStretch(1);
        scroll->setWidget(layPane);
        m_readerToolsStack->addWidget(scroll);
    }

    // --- Tool 2: Loupe placeholder (clicking 🔍 Loupe switches straight to full-deck ReaderViewLoupe!) ---
    m_readerToolsStack->addWidget(new QWidget(m_readerToolsStack));

    // --- Tool 3: Chapters & Actions (safe intentional Page Jump + Chapter Picker + Download/Migrate/Favorite) ---
    {
        auto *chPane = new QWidget(m_readerToolsStack);
        auto *cl = new QVBoxLayout(chPane);
        cl->setContentsMargins(0, 0, 0, 0);
        cl->setSpacing(6);

        auto *actRow = new QHBoxLayout();
        actRow->setSpacing(6);
        m_toolPageBack5Btn = new QPushButton(QStringLiteral("-5p"), chPane);
        m_toolPageBack5Btn->setFixedWidth(64);
        connect(m_toolPageBack5Btn, &QPushButton::clicked, this, [this]() {
            if (m_stageWin && m_stageWin->hasActiveChapter())
                m_stageWin->goToPage(m_stageWin->currentPage() - 5, true);
        });
        m_toolPagePosLabel = new QLabel(QStringLiteral("Page 1 / 1"), chPane);
        m_toolPagePosLabel->setAlignment(Qt::AlignCenter);
        m_toolPagePosLabel->setMinimumWidth(84);
        m_toolPageFwd5Btn = new QPushButton(QStringLiteral("+5p"), chPane);
        m_toolPageFwd5Btn->setFixedWidth(64);
        connect(m_toolPageFwd5Btn, &QPushButton::clicked, this, [this]() {
            if (m_stageWin && m_stageWin->hasActiveChapter())
                m_stageWin->goToPage(m_stageWin->currentPage() + 5, true);
        });
        m_toolDownloadChBtn = new QPushButton(QStringLiteral("⬇ Download"), chPane);
        connect(m_toolDownloadChBtn, &QPushButton::clicked, this, [this]() {
            if (m_readingChapterRow >= 0 && m_readingChapterRow < m_readingChapters.size())
                queueDownloadChapter(m_readingChapters.at(m_readingChapterRow));
        });
        m_toolMigrateBtn = new QPushButton(QStringLiteral("⇄ Migrate"), chPane);
        connect(m_toolMigrateBtn, &QPushButton::clicked, this, [this]() {
            if (!m_readingSeries.externalBackend.isEmpty())
                triggerCrossSourceMigration(m_readingSeries, true);
        });
        m_toolFavBtn = new QPushButton(QStringLiteral("★ Fav"), chPane);
        m_toolFavBtn->setCheckable(true);
        connect(m_toolFavBtn, &QPushButton::clicked, this, [this]() {
            toggleSeriesFavorite(m_readingSeries);
            m_toolFavBtn->setChecked(m_readingSeries.favorite);
        });

        actRow->addWidget(m_toolPageBack5Btn);
        actRow->addWidget(m_toolPagePosLabel);
        actRow->addWidget(m_toolPageFwd5Btn);
        actRow->addWidget(m_toolDownloadChBtn, 1);
        actRow->addWidget(m_toolMigrateBtn, 1);
        actRow->addWidget(m_toolFavBtn);
        cl->addLayout(actRow);

        m_readerChaptersList = new QListWidget(chPane);
        constrainListWidget(m_readerChaptersList);
        applyBrightVerticalScrollbar(m_readerChaptersList);
        connect(m_readerChaptersList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
            const int row = m_readerChaptersList->row(it);
            if (row >= 0 && row < m_readingChapters.size()) {
                openReadingChapterAt(row, 0);
                openReaderSubsection(ReaderViewHome);
            }
        });
        cl->addWidget(m_readerChaptersList, 1);
        m_readerToolsStack->addWidget(chPane);
    }

    m_readerToolsStack->setCurrentIndex(ReaderToolDisplay);
    m_readerViewStack->addWidget(homeView);  // 0: ReaderViewHome
    m_readerViewStack->addWidget(loupeView); // 1: ReaderViewLoupe
    m_readerViewStack->addWidget(toolsView); // 2: ReaderViewTools
    m_readerViewStack->setCurrentIndex(ReaderViewHome);
    return tab;
}

QWidget *MangaDeckWindow::createLibraryTab() {
    auto *tab = new QWidget(this);
    auto *lay = new QVBoxLayout(tab);
    lay->setContentsMargins(2, 2, 2, 2);
    lay->setSpacing(6);

    // Compact Multi-Library Switcher Bar (automatically hidden when <= 1 library configured!)
    m_librarySwitcherWrap = new QWidget(tab);
    m_librarySwitcherLay = new QHBoxLayout(m_librarySwitcherWrap);
    m_librarySwitcherLay->setContentsMargins(0, 0, 0, 0);
    m_librarySwitcherLay->setSpacing(6);
    lay->addWidget(m_librarySwitcherWrap);

    m_librarySubStack = new QStackedWidget(tab);
    lay->addWidget(m_librarySubStack, 1);

    const QColor mangaAccent(duoshared::appBrand(duoshared::AppId::DuoManga).accentHex);

    // =========================================================================
    // Sub 0 (LibSubSeries): Unified My Library Control Deck (Zero 3-Level Nesting!)
    // =========================================================================
    {
        auto *sub = new QWidget(m_librarySubStack);
        auto *sl = new QVBoxLayout(sub);
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(6);

        // Row 1: Search bar + Kavita Shelf selector (hidden for non-Kavita) + OPDS Back
        auto *srchRow = new QHBoxLayout();
        srchRow->setSpacing(5);

        m_opdsBackBtn = new QPushButton(QStringLiteral("← OPDS"), sub);
        m_opdsBackBtn->setMinimumHeight(34);
        m_opdsBackBtn->hide();
        connect(m_opdsBackBtn, &QPushButton::clicked, this, [this]() {
            if (m_opdsHistory.isEmpty())
                return;
            const QString prev = m_opdsHistory.takeLast();
            navigateOpds(prev, false);
        });

        m_kavitaShelfCombo = new QComboBox(sub);
        m_kavitaShelfCombo->setMinimumHeight(34);
        m_kavitaShelfCombo->setMinimumWidth(116);
        m_kavitaShelfCombo->setMaximumWidth(154);
        m_kavitaShelfCombo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        m_kavitaShelfCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        m_kavitaShelfCombo->setMinimumContentsLength(6);
        duoshared::enableTouchCombo(m_kavitaShelfCombo);
        m_kavitaShelfCombo->hide();
        connect(m_kavitaShelfCombo, &QComboBox::currentIndexChanged, this, [this]() {
            if (m_syncingUi || !m_kavitaShelfCombo->isVisible())
                return;
            const QString key = m_kavitaShelfCombo->currentData().toString();
            if (key.isEmpty() || key == m_kavitaShelfMode)
                return;
            m_kavitaShelfMode = key;
            if (key == QLatin1String("on_deck")) {
                setLoading(true);
                m_client->fetchOnDeck();
            } else if (key == QLatin1String("all")) {
                setLoading(true);
                m_client->fetchLibrarySeries(0);
            } else if (key.startsWith(QLatin1String("lib:"))) {
                const int lid = key.mid(4).toInt();
                setLoading(true);
                m_client->fetchLibrarySeries(lid);
            }
        });

        m_libSearchEdit = new QLineEdit(sub);
        m_libSearchEdit->setPlaceholderText(QStringLiteral("Filter library..."));
        m_libSearchEdit->setMinimumHeight(34);
        auto runLibSearch = [this]() {
            duoshared::DuoOskWatcher::hideOsk();
            const auto *lib = m_cfg.activeLibrary();
            const QString q = m_libSearchEdit->text().trimmed();
            if (lib && lib->type == MangaLibraryType::Kavita && lib->authMode != QLatin1String("opds") && !q.isEmpty()) {
                m_kavitaShelfMode = QStringLiteral("search");
                setLoading(true);
                m_client->searchSeries(q);
                return;
            }
            applyLibraryFilterAndSort();
        };
        connect(m_libSearchEdit, &QLineEdit::returnPressed, this, runLibSearch);
        connect(m_libSearchEdit, &QLineEdit::textChanged, this, [this]() {
            const auto *lib = m_cfg.activeLibrary();
            if (!lib || lib->type != MangaLibraryType::Kavita || lib->authMode == QLatin1String("opds"))
                applyLibraryFilterAndSort();
        });

        m_libSearchGoBtn = new QPushButton(QStringLiteral("Search"), sub);
        m_libSearchGoBtn->setMinimumHeight(34);
        connect(m_libSearchGoBtn, &QPushButton::clicked, this, runLibSearch);

        m_libSearchClearBtn = new QPushButton(QStringLiteral("×"), sub);
        m_libSearchClearBtn->setMinimumSize(34, 34);
        m_libSearchClearBtn->setMaximumWidth(38);
        connect(m_libSearchClearBtn, &QPushButton::clicked, this, [this]() {
            m_libSearchEdit->clear();
            const auto *lib = m_cfg.activeLibrary();
            if (lib && lib->type == MangaLibraryType::Kavita && m_kavitaShelfMode == QLatin1String("search")) {
                m_kavitaShelfMode = QStringLiteral("on_deck");
                fetchKavitaHome();
                return;
            }
            applyLibraryFilterAndSort();
        });

        srchRow->addWidget(m_opdsBackBtn);
        srchRow->addWidget(m_kavitaShelfCombo);
        srchRow->addWidget(m_libSearchEdit, 1);
        srchRow->addWidget(m_libSearchGoBtn);
        srchRow->addWidget(m_libSearchClearBtn);
        sl->addLayout(srchRow);

        // Row 2: Filter chips (All · ★ Favs · Unread · Offline · History) + Custom Tag Combo + Sort
        auto *filterRow = new QHBoxLayout();
        filterRow->setSpacing(4);
        m_libFilterAllBtn = new QPushButton(QStringLiteral("All"), sub);
        m_libFilterFavBtn = new QPushButton(QStringLiteral("★ Favs"), sub);
        m_libFilterUnreadBtn = new QPushButton(QStringLiteral("Unread"), sub);
        m_libFilterOfflineBtn = new QPushButton(QStringLiteral("Offline"), sub);
        m_libFilterHistoryBtn = new QPushButton(QStringLiteral("History"), sub);
        for (QPushButton *b : {m_libFilterAllBtn, m_libFilterFavBtn, m_libFilterUnreadBtn, m_libFilterOfflineBtn, m_libFilterHistoryBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(34);
            filterRow->addWidget(b, 1);
        }
        m_libFilterAllBtn->setChecked(true);
        auto setLibFilter = [this](int mode) {
            m_libFilterMode = mode;
            m_libFilterAllBtn->setChecked(mode == 0);
            m_libFilterUnreadBtn->setChecked(mode == 1);
            m_libFilterOfflineBtn->setChecked(mode == 2);
            m_libFilterHistoryBtn->setChecked(mode == 3);
            m_libFilterFavBtn->setChecked(mode == 4);
            applyLibraryFilterAndSort();
        };
        connect(m_libFilterAllBtn, &QPushButton::clicked, this, [setLibFilter]() { setLibFilter(0); });
        connect(m_libFilterUnreadBtn, &QPushButton::clicked, this, [setLibFilter]() { setLibFilter(1); });
        connect(m_libFilterOfflineBtn, &QPushButton::clicked, this, [setLibFilter]() { setLibFilter(2); });
        connect(m_libFilterHistoryBtn, &QPushButton::clicked, this, [setLibFilter]() { setLibFilter(3); });
        connect(m_libFilterFavBtn, &QPushButton::clicked, this, [setLibFilter]() { setLibFilter(4); });

        m_libTagFilterCombo = new QComboBox(sub);
        m_libTagFilterCombo->setMinimumHeight(34);
        m_libTagFilterCombo->setMinimumWidth(116);
        m_libTagFilterCombo->setMaximumWidth(144);
        m_libTagFilterCombo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        m_libTagFilterCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        m_libTagFilterCombo->setMinimumContentsLength(6);
        duoshared::enableTouchCombo(m_libTagFilterCombo);
        m_libTagFilterCombo->addItem(QStringLiteral("All Tags"), QString());
        connect(m_libTagFilterCombo, &QComboBox::currentIndexChanged, this, [this]() {
            if (m_syncingUi)
                return;
            m_libTagFilter = m_libTagFilterCombo->currentData().toString().trimmed();
            applyLibraryFilterAndSort();
        });
        filterRow->addWidget(m_libTagFilterCombo);

        m_libSortBtn = new QPushButton(QStringLiteral("A–Z"), sub);
        m_libSortBtn->setMinimumHeight(34);
        m_libSortBtn->setMinimumWidth(68);
        m_libSortBtn->setMaximumWidth(82);
        connect(m_libSortBtn, &QPushButton::clicked, this, [this]() {
            m_libSortRecent = !m_libSortRecent;
            m_libSortBtn->setText(m_libSortRecent ? QStringLiteral("Recent") : QStringLiteral("A–Z"));
            applyLibraryFilterAndSort();
        });
        filterRow->addWidget(m_libSortBtn);
        sl->addLayout(filterRow);

        // Row 3: Spacious Selected Manga Showcase Card (fills DP-1 while DSI-1 hosts the full Visual Browser!)
        m_libShowcaseCard = new QFrame(sub);
        m_libShowcaseCard->setObjectName(QStringLiteral("CardFrame"));
        auto *pcLay = new QHBoxLayout(m_libShowcaseCard);
        pcLay->setContentsMargins(12, 8, 12, 8);
        pcLay->setSpacing(12);

        auto *covCol = new QVBoxLayout();
        covCol->setSpacing(5);
        m_libShowcaseCover = new QLabel(m_libShowcaseCard);
        m_libShowcaseCover->setFixedSize(108, 156);
        m_libShowcaseCover->setAlignment(Qt::AlignCenter);
        m_libShowcaseCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(84, duoshared::AppId::DuoManga));

        m_libShowcaseOfflinePill = new QLabel(QStringLiteral("Offline: 0"), m_libShowcaseCard);
        m_libShowcaseOfflinePill->setAlignment(Qt::AlignCenter);
        m_libShowcaseOfflinePill->setFixedWidth(108);
        m_libShowcaseOfflinePill->setWordWrap(true);
        m_libShowcaseOfflinePill->setStyleSheet(QStringLiteral(
            "QLabel { font-size: 11px; font-weight: 700; padding: 3px 6px; border-radius: 7px;"
            " background: rgba(16,185,129,0.12); color: #34D399; border: 1px solid rgba(16,185,129,0.35); }"));
        covCol->addWidget(m_libShowcaseCover, 0, Qt::AlignHCenter);
        covCol->addWidget(m_libShowcaseOfflinePill, 0, Qt::AlignHCenter);
        covCol->addStretch(1);

        auto *pcText = new QVBoxLayout();
        pcText->setSpacing(4);
        m_libShowcaseTitle = new QLabel(QStringLiteral("No Manga in Library"), m_libShowcaseCard);
        m_libShowcaseTitle->setObjectName(QStringLiteral("SectionHeading"));
        m_libShowcaseTitle->setStyleSheet(QStringLiteral("font-size: 19px; font-weight: 700; color: #F8FAFC;"));
        constrainBodyLabel(m_libShowcaseTitle);

        m_libShowcaseMeta = new QLabel(QString(), m_libShowcaseCard);
        m_libShowcaseMeta->setObjectName(QStringLiteral("AccentText"));
        m_libShowcaseMeta->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600;"));
        constrainBodyLabel(m_libShowcaseMeta);

        m_libShowcaseSummary = new QLabel(QString(), m_libShowcaseCard);
        m_libShowcaseSummary->setObjectName(QStringLiteral("SecondaryText"));
        m_libShowcaseSummary->setStyleSheet(QStringLiteral("font-size: 13px;"));
        constrainBodyLabel(m_libShowcaseSummary);

        m_libShowcaseDlBar = new QProgressBar(m_libShowcaseCard);
        m_libShowcaseDlBar->setRange(0, 100);
        m_libShowcaseDlBar->setValue(0);
        m_libShowcaseDlBar->setFixedHeight(16);
        m_libShowcaseDlBar->setTextVisible(true);
        m_libShowcaseDlBar->hide();

        auto *cardActRow = new QHBoxLayout();
        cardActRow->setSpacing(6);
        m_libShowcaseDlAllBtn = new QPushButton(QStringLiteral("⬇ Download"), m_libShowcaseCard);
        m_libShowcaseDlAllBtn->setMinimumHeight(36);
        m_libShowcaseDlAllBtn->setEnabled(false);
        connect(m_libShowcaseDlAllBtn, &QPushButton::clicked, this, [this]() {
            if (m_selectedLibraryRow >= 0 && m_selectedLibraryRow < m_filteredLibrarySeries.size()) {
                openSeriesDetail(m_filteredLibrarySeries.at(m_selectedLibraryRow), TabLibrary);
                QTimer::singleShot(150, this, &MangaDeckWindow::queueDownloadAllForDetail);
            }
        });

        m_libShowcaseQueueBtn = new QPushButton(QStringLiteral("⬇ Queue"), m_libShowcaseCard);
        m_libShowcaseQueueBtn->setMinimumHeight(36);
        connect(m_libShowcaseQueueBtn, &QPushButton::clicked, this, [this]() {
            refreshOfflineList();
            refreshDownloadQueueUi();
            switchLibrarySubView(LibSubDownloads);
        });

        m_libShowcaseMigrateBtn = new QPushButton(QStringLiteral("⇄ Migrate"), m_libShowcaseCard);
        m_libShowcaseMigrateBtn->setMinimumHeight(36);
        m_libShowcaseMigrateBtn->setEnabled(false);
        connect(m_libShowcaseMigrateBtn, &QPushButton::clicked, this, [this]() {
            if (m_selectedLibraryRow >= 0 && m_selectedLibraryRow < m_filteredLibrarySeries.size())
                triggerCrossSourceMigration(m_filteredLibrarySeries.at(m_selectedLibraryRow), false);
        });

        m_libShowcaseTagsBtn = new QPushButton(QStringLiteral("🏷 Tags"), m_libShowcaseCard);
        m_libShowcaseTagsBtn->setMinimumHeight(36);
        m_libShowcaseTagsBtn->setEnabled(false);
        connect(m_libShowcaseTagsBtn, &QPushButton::clicked, this, [this]() {
            if (m_selectedLibraryRow >= 0 && m_selectedLibraryRow < m_filteredLibrarySeries.size()) {
                KavitaSeries s = m_filteredLibrarySeries.at(m_selectedLibraryRow);
                showTagPickerDialog(s);
            }
        });

        cardActRow->addWidget(m_libShowcaseDlAllBtn, 2);
        cardActRow->addWidget(m_libShowcaseQueueBtn, 1);
        cardActRow->addWidget(m_libShowcaseMigrateBtn, 1);
        cardActRow->addWidget(m_libShowcaseTagsBtn, 1);

        pcText->addWidget(m_libShowcaseTitle);
        pcText->addWidget(m_libShowcaseMeta);
        pcText->addWidget(m_libShowcaseSummary, 1);
        pcText->addWidget(m_libShowcaseDlBar);
        pcText->addLayout(cardActRow);

        pcLay->addLayout(covCol);
        pcLay->addLayout(pcText, 1);
        sl->addWidget(m_libShowcaseCard, 1);

        // Local fallback list (hidden in dual-screen mode; shown in --single-screen mode!)
        m_libraryLocalList = new QListWidget(sub);
        m_libraryLocalList->setIconSize(QSize(kListCoverW, kListCoverH));
        m_libraryLocalList->setContextMenuPolicy(Qt::CustomContextMenu);
        constrainListWidget(m_libraryLocalList);
        duoshared::attachAlphabetFastScroll(m_libraryLocalList, mangaAccent, 8);
        connect(m_libraryLocalList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
            QListWidgetItem *it = m_libraryLocalList->itemAt(pos);
            const int row = it ? m_libraryLocalList->row(it) : m_libraryLocalList->currentRow();
            if (row >= 0 && row < m_filteredLibrarySeries.size())
                showSeriesContextMenu(m_filteredLibrarySeries.at(row), false, m_libraryLocalList->viewport()->mapToGlobal(pos));
        });
        connect(m_libraryLocalList, &QListWidget::currentRowChanged, this, [this](int row) {
            m_selectedLibraryRow = row;
            updateLibraryShowcaseCard(row);
            if (row >= 0 && row < m_filteredLibrarySeries.size() && m_stageWin) {
                if (m_lastDualScreen)
                    m_stageWin->setBrowserSelectedRow(row);
                else if (!m_stageWin->hasActiveChapter())
                    m_stageWin->showSeriesIdle(m_filteredLibrarySeries.at(row), coverHeadersForSeries(m_filteredLibrarySeries.at(row)));
            }
        });
        connect(m_libraryLocalList, &QListWidget::itemDoubleClicked, this, [this]() {
            if (m_libOpenChaptersBtn && m_libOpenChaptersBtn->isEnabled())
                m_libOpenChaptersBtn->click();
        });
        sl->addWidget(m_libraryLocalList, 1);

        // Row 4: Footer (42 px)
        auto *foot = new QHBoxLayout();
        foot->setSpacing(6);
        m_libRefreshBtn = new QPushButton(QStringLiteral("↻ Refresh"), sub);
        m_libRefreshBtn->setMinimumHeight(42);
        connect(m_libRefreshBtn, &QPushButton::clicked, this, &MangaDeckWindow::loadActiveLibraryContents);

        m_libRemoveBtn = new QPushButton(QStringLiteral("✕ Remove"), sub);
        m_libRemoveBtn->setObjectName(QStringLiteral("DangerButton"));
        m_libRemoveBtn->setMinimumHeight(42);
        m_libRemoveBtn->setEnabled(false);
        connect(m_libRemoveBtn, &QPushButton::clicked, this, [this]() {
            if (m_selectedLibraryRow < 0 || m_selectedLibraryRow >= m_filteredLibrarySeries.size())
                return;
            const KavitaSeries s = m_filteredLibrarySeries.at(m_selectedLibraryRow);
            if (s.externalBackend == QLatin1String("mangayomi_js") || s.externalBackend == QLatin1String("suwayomi"))
                addOrRemoveLibrarySeries(s, false);
        });

        m_libOpenChaptersBtn = new QPushButton(QStringLiteral("Chapters"), sub);
        m_libOpenChaptersBtn->setMinimumHeight(42);
        m_libOpenChaptersBtn->setEnabled(false);
        connect(m_libOpenChaptersBtn, &QPushButton::clicked, this, [this]() {
            if (m_selectedLibraryRow >= 0 && m_selectedLibraryRow < m_filteredLibrarySeries.size())
                openSeriesDetail(m_filteredLibrarySeries.at(m_selectedLibraryRow), TabLibrary);
        });

        m_libContinueBtn = new QPushButton(QStringLiteral("▶ Read / Continue"), sub);
        m_libContinueBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_libContinueBtn->setMinimumHeight(42);
        m_libContinueBtn->setEnabled(false);
        connect(m_libContinueBtn, &QPushButton::clicked, this, [this]() {
            if (m_selectedLibraryRow < 0 || m_selectedLibraryRow >= m_filteredLibrarySeries.size())
                return;
            const KavitaSeries s = m_filteredLibrarySeries.at(m_selectedLibraryRow);
            if (s.isOpdsSubsection && !s.opdsHref.isEmpty()) {
                navigateOpds(s.opdsHref, true);
                return;
            }
            if (s.externalBackend == QLatin1String("local_cbz") && !s.inlineChapters.isEmpty()) {
                openSeriesDetail(s, TabLibrary);
                const int idx = std::clamp(s.lastChapterIndex, 0, static_cast<int>(m_detailChapters.size()) - 1);
                openDetailChapterAt(idx, -1);
                return;
            }
            openSeriesDetail(s, TabLibrary);
        });

        foot->addWidget(m_libRefreshBtn);
        foot->addWidget(m_libRemoveBtn);
        foot->addWidget(m_libOpenChaptersBtn, 1);
        foot->addWidget(m_libContinueBtn, 2);
        sl->addLayout(foot);

        m_librarySubStack->addWidget(sub);
    }

    // =========================================================================
    // Sub 1 (LibSubChapters): Unified Series Detail & Chapters Action Deck
    //   (Chapters render full-height on DSI-1 Stage with FuzzyChapter scrub!)
    // =========================================================================
    {
        auto *sub = new QWidget(m_librarySubStack);
        auto *sl = new QVBoxLayout(sub);
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(6);

        // Row 1: ← Back + Title + 🏷 Tags + ⇄ Migrate + + Library
        auto *topRow = new QHBoxLayout();
        topRow->setSpacing(6);
        m_detailBackBtn = new QPushButton(QStringLiteral("← Back"), sub);
        m_detailBackBtn->setFocusPolicy(Qt::NoFocus);
        m_detailBackBtn->setMinimumHeight(38);
        connect(m_detailBackBtn, &QPushButton::clicked, this, [this]() {
            switchLibrarySubView(LibSubSeries);
            if (m_detailReturnTab == TabDiscover)
                switchTab(TabDiscover);
            else
                syncStageBrowser();
        });

        m_detailTitleLabel = new QLabel(QStringLiteral("Series"), sub);
        m_detailTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
        m_detailTitleLabel->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700; color: #F8FAFC;"));
        constrainLabel(m_detailTitleLabel);

        m_detailTagsBtn = new QPushButton(QStringLiteral("🏷 Tags"), sub);
        m_detailTagsBtn->setMinimumHeight(38);
        connect(m_detailTagsBtn, &QPushButton::clicked, this, [this]() {
            if (m_hasDetailSeries)
                showTagPickerDialog(m_detailSeries);
        });

        m_detailMigrateBtn = new QPushButton(QStringLiteral("⇄ Migrate"), sub);
        m_detailMigrateBtn->setMinimumHeight(38);
        connect(m_detailMigrateBtn, &QPushButton::clicked, this, [this]() {
            if (m_hasDetailSeries && !m_detailSeries.externalBackend.isEmpty())
                triggerCrossSourceMigration(m_detailSeries, false);
        });

        m_detailToggleLibBtn = new QPushButton(QStringLiteral("+ Library"), sub);
        m_detailToggleLibBtn->setMinimumHeight(38);
        connect(m_detailToggleLibBtn, &QPushButton::clicked, this, [this]() {
            if (!m_hasDetailSeries)
                return;
            addOrRemoveLibrarySeries(m_detailSeries, !m_detailSeries.inLibrary);
        });

        topRow->addWidget(m_detailBackBtn);
        topRow->addWidget(m_detailTitleLabel, 1);
        topRow->addWidget(m_detailTagsBtn);
        topRow->addWidget(m_detailMigrateBtn);
        topRow->addWidget(m_detailToggleLibBtn);
        sl->addLayout(topRow);

        // Row 2: Detail Showcase Card
        m_detailCard = new QFrame(sub);
        m_detailCard->setObjectName(QStringLiteral("CardFrame"));
        auto *dcLay = new QHBoxLayout(m_detailCard);
        dcLay->setContentsMargins(10, 8, 10, 8);
        dcLay->setSpacing(10);

        m_detailCoverLabel = new QLabel(m_detailCard);
        m_detailCoverLabel->setFixedSize(88, 126);
        m_detailCoverLabel->setAlignment(Qt::AlignCenter);
        m_detailCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(68, duoshared::AppId::DuoManga));

        auto *dText = new QVBoxLayout();
        dText->setSpacing(4);
        m_detailMetaLabel = new QLabel(QString(), m_detailCard);
        m_detailMetaLabel->setObjectName(QStringLiteral("AccentText"));
        m_detailMetaLabel->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 600;"));
        constrainBodyLabel(m_detailMetaLabel);

        m_detailSummaryLabel = new QLabel(QString(), m_detailCard);
        m_detailSummaryLabel->setObjectName(QStringLiteral("SecondaryText"));
        m_detailSummaryLabel->setStyleSheet(QStringLiteral("font-size: 13px;"));
        constrainBodyLabel(m_detailSummaryLabel);

        m_detailDlBar = new QProgressBar(m_detailCard);
        m_detailDlBar->setRange(0, 100);
        m_detailDlBar->setValue(0);
        m_detailDlBar->setFixedHeight(16);
        m_detailDlBar->hide();

        dText->addWidget(m_detailMetaLabel);
        dText->addWidget(m_detailSummaryLabel, 1);
        dText->addWidget(m_detailDlBar);
        dcLay->addWidget(m_detailCoverLabel, 0, Qt::AlignTop);
        dcLay->addLayout(dText, 1);
        sl->addWidget(m_detailCard, 1);

        // Row 3: Chapter Filter (All / Unread / Offline) + Sort (Oldest ↑ / Newest ↓) + Search + Jump Unread
        auto *chCtrlRow = new QHBoxLayout();
        chCtrlRow->setSpacing(4);
        m_chFilterAllBtn = new QPushButton(QStringLiteral("All"), sub);
        m_chFilterUnreadBtn = new QPushButton(QStringLiteral("Unread"), sub);
        m_chFilterOfflineBtn = new QPushButton(QStringLiteral("Offline"), sub);
        for (QPushButton *b : {m_chFilterAllBtn, m_chFilterUnreadBtn, m_chFilterOfflineBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(34);
            chCtrlRow->addWidget(b);
        }
        m_chFilterAllBtn->setChecked(true);
        auto setChFilter = [this](int mode) {
            m_chFilterMode = mode;
            m_chFilterAllBtn->setChecked(mode == 0);
            m_chFilterUnreadBtn->setChecked(mode == 1);
            m_chFilterOfflineBtn->setChecked(mode == 2);
            applyChaptersFilterAndSort();
        };
        connect(m_chFilterAllBtn, &QPushButton::clicked, this, [setChFilter]() { setChFilter(0); });
        connect(m_chFilterUnreadBtn, &QPushButton::clicked, this, [setChFilter]() { setChFilter(1); });
        connect(m_chFilterOfflineBtn, &QPushButton::clicked, this, [setChFilter]() { setChFilter(2); });

        m_chSortBtn = new QPushButton(QStringLiteral("Oldest ↑"), sub);
        m_chSortBtn->setMinimumHeight(34);
        connect(m_chSortBtn, &QPushButton::clicked, this, [this]() {
            m_chSortNewest = !m_chSortNewest;
            m_chSortBtn->setText(m_chSortNewest ? QStringLiteral("Newest ↓") : QStringLiteral("Oldest ↑"));
            applyChaptersFilterAndSort();
        });

        m_chSearchEdit = new QLineEdit(sub);
        m_chSearchEdit->setPlaceholderText(QStringLiteral("Filter ch..."));
        m_chSearchEdit->setMinimumHeight(34);
        connect(m_chSearchEdit, &QLineEdit::textChanged, this, [this]() { applyChaptersFilterAndSort(); });

        m_chJumpUnreadBtn = new QPushButton(QStringLiteral("Jump Unread"), sub);
        m_chJumpUnreadBtn->setMinimumHeight(34);
        connect(m_chJumpUnreadBtn, &QPushButton::clicked, this, [this]() {
            for (int r = 0; r < m_filteredChapterIndices.size(); ++r) {
                const auto &ch = m_detailChapters.at(m_filteredChapterIndices.at(r));
                if (ch.pages <= 0 || ch.pagesRead < ch.pages) {
                    m_selectedDetailChapterIdx = m_filteredChapterIndices.at(r);
                    if (m_chaptersLocalList)
                        m_chaptersLocalList->setCurrentRow(r);
                    if (m_lastDualScreen && m_stageWin)
                        m_stageWin->setBrowserSelectedRow(r);
                    break;
                }
            }
        });

        chCtrlRow->addWidget(m_chSortBtn);
        chCtrlRow->addWidget(m_chSearchEdit, 1);
        chCtrlRow->addWidget(m_chJumpUnreadBtn);
        sl->addLayout(chCtrlRow);

        // Local fallback chapter list (hidden in dual-screen mode!)
        m_chaptersLocalList = new QListWidget(sub);
        m_chaptersLocalList->setContextMenuPolicy(Qt::CustomContextMenu);
        constrainListWidget(m_chaptersLocalList);
        connect(m_chaptersLocalList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
            QListWidgetItem *it = m_chaptersLocalList->itemAt(pos);
            const int row = it ? m_chaptersLocalList->row(it) : m_chaptersLocalList->currentRow();
            if (row >= 0 && row < m_filteredChapterIndices.size())
                showChapterContextMenu(m_filteredChapterIndices.at(row), m_chaptersLocalList->viewport()->mapToGlobal(pos));
        });
        connect(m_chaptersLocalList, &QListWidget::currentRowChanged, this, [this](int row) {
            if (row >= 0 && row < m_filteredChapterIndices.size()) {
                m_selectedDetailChapterIdx = m_filteredChapterIndices.at(row);
                if (m_lastDualScreen && m_stageWin)
                    m_stageWin->setBrowserSelectedRow(row);
            }
        });
        connect(m_chaptersLocalList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
            const int row = m_chaptersLocalList->row(it);
            if (row >= 0 && row < m_filteredChapterIndices.size())
                openDetailChapterAt(m_filteredChapterIndices.at(row), -1);
        });
        sl->addWidget(m_chaptersLocalList, 1);

        // Row 4: Footer (⬇ Download All · ⬇ Queue · 🗑 Cache · ▶ Read / Continue)
        auto *foot = new QHBoxLayout();
        foot->setSpacing(6);
        m_detailDlAllBtn = new QPushButton(QStringLiteral("⬇ Download All"), sub);
        m_detailDlAllBtn->setMinimumHeight(42);
        connect(m_detailDlAllBtn, &QPushButton::clicked, this, &MangaDeckWindow::queueDownloadAllForDetail);

        m_detailQueueBtn = new QPushButton(QStringLiteral("⬇ Queue"), sub);
        m_detailQueueBtn->setMinimumHeight(42);
        connect(m_detailQueueBtn, &QPushButton::clicked, this, [this]() {
            refreshOfflineList();
            refreshDownloadQueueUi();
            switchLibrarySubView(LibSubDownloads);
        });

        m_detailDelCacheBtn = new QPushButton(QStringLiteral("🗑 Cache"), sub);
        m_detailDelCacheBtn->setObjectName(QStringLiteral("DangerButton"));
        m_detailDelCacheBtn->setMinimumHeight(42);
        connect(m_detailDelCacheBtn, &QPushButton::clicked, this, [this]() {
            if (!m_hasDetailSeries)
                return;
            KavitaConfigStore::removeOfflineChaptersForSeries(m_detailSeries.displayTitle());
            if (m_client)
                m_client->refreshOfflineIndex();
            for (auto &ch : m_detailChapters) {
                ch.isDownloadedOffline = false;
                ch.offlineCbzPath.clear();
                ch.offlineDir.clear();
            }
            applyChaptersFilterAndSort();
            updateDetailCardUi();
            refreshOfflineList();
        });

        m_detailReadBtn = new QPushButton(QStringLiteral("▶ Read Chapter"), sub);
        m_detailReadBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_detailReadBtn->setMinimumHeight(42);
        m_detailReadBtn->setEnabled(false);
        connect(m_detailReadBtn, &QPushButton::clicked, this, [this]() {
            const int idx = (m_selectedDetailChapterIdx >= 0 && m_selectedDetailChapterIdx < m_detailChapters.size())
                                ? m_selectedDetailChapterIdx
                                : (m_filteredChapterIndices.isEmpty() ? 0 : m_filteredChapterIndices.first());
            openDetailChapterAt(idx, -1);
        });

        foot->addWidget(m_detailDlAllBtn, 1);
        foot->addWidget(m_detailQueueBtn);
        foot->addWidget(m_detailDelCacheBtn);
        foot->addWidget(m_detailReadBtn, 2);
        sl->addLayout(foot);

        m_librarySubStack->addWidget(sub);
    }

    // =========================================================================
    // Sub 2 (LibSubDownloads): Active Downloads Queue & Offline Archive
    // =========================================================================
    {
        auto *sub = new QWidget(m_librarySubStack);
        auto *sl = new QVBoxLayout(sub);
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(6);

        auto *topRow = new QHBoxLayout();
        topRow->setSpacing(6);
        m_dlBackBtn = new QPushButton(QStringLiteral("← Back"), sub);
        m_dlBackBtn->setMinimumHeight(38);
        connect(m_dlBackBtn, &QPushButton::clicked, this, [this]() {
            switchLibrarySubView(m_hasDetailSeries ? LibSubChapters : LibSubSeries);
        });
        auto *dlHdr = new QLabel(QStringLiteral("Downloads & Offline"), sub);
        dlHdr->setObjectName(QStringLiteral("SectionHeading"));
        m_dlRetryBtn = new QPushButton(QStringLiteral("↻ Retry Failed"), sub);
        m_dlRetryBtn->setMinimumHeight(38);
        connect(m_dlRetryBtn, &QPushButton::clicked, this, [this]() {
            if (m_client)
                m_client->retryFailedDownloads();
        });
        m_dlClearDoneBtn = new QPushButton(QStringLiteral("Cancel All"), sub);
        m_dlClearDoneBtn->setObjectName(QStringLiteral("DangerButton"));
        m_dlClearDoneBtn->setMinimumHeight(38);
        connect(m_dlClearDoneBtn, &QPushButton::clicked, this, [this]() {
            if (m_client)
                m_client->cancelAllDownloads();
            refreshDownloadQueueUi();
        });
        topRow->addWidget(m_dlBackBtn);
        topRow->addWidget(dlHdr, 1);
        topRow->addWidget(m_dlRetryBtn);
        topRow->addWidget(m_dlClearDoneBtn);
        sl->addLayout(topRow);

        auto *speedRow = new QHBoxLayout();
        speedRow->setSpacing(6);
        m_dlModeSafeBtn = new QPushButton(QStringLiteral("Safe (1×)"), sub);
        m_dlModeSmartBtn = new QPushButton(QStringLiteral("⚡ Smart (2×)"), sub);
        m_dlModeFastBtn = new QPushButton(QStringLiteral("Fast (3×)"), sub);
        for (QPushButton *b : {m_dlModeSafeBtn, m_dlModeSmartBtn, m_dlModeFastBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(34);
            speedRow->addWidget(b, 1);
        }
        auto applyDlMode = [this](DownloadConcurrencyMode mode) {
            m_cfg.downloadConcurrency = downloadConcurrencyModeKey(mode);
            if (m_client)
                m_client->setDownloadConcurrency(mode);
            scheduleConfigSave(true);
            syncReaderControlState();
        };
        connect(m_dlModeSafeBtn, &QPushButton::clicked, this, [applyDlMode]() { applyDlMode(DownloadConcurrencyMode::Safe1x); });
        connect(m_dlModeSmartBtn, &QPushButton::clicked, this, [applyDlMode]() { applyDlMode(DownloadConcurrencyMode::Smart2x); });
        connect(m_dlModeFastBtn, &QPushButton::clicked, this, [applyDlMode]() { applyDlMode(DownloadConcurrencyMode::Fast3x); });
        sl->addLayout(speedRow);

        auto *activeCard = new QFrame(sub);
        activeCard->setObjectName(QStringLiteral("CardFrame"));
        auto *acLay = new QVBoxLayout(activeCard);
        acLay->setContentsMargins(10, 6, 10, 6);
        acLay->setSpacing(4);
        auto *acTop = new QHBoxLayout();
        m_dlActiveTitleLabel = new QLabel(QStringLiteral("No active downloads"), activeCard);
        m_dlActiveTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
        constrainLabel(m_dlActiveTitleLabel);
        m_dlPauseBtn = new QPushButton(QStringLiteral("⏸ Pause"), activeCard);
        m_dlPauseBtn->setMinimumHeight(34);
        connect(m_dlPauseBtn, &QPushButton::clicked, this, [this]() {
            if (!m_client) return;
            if (m_client->isDownloadsPaused()) m_client->resumeDownloads();
            else m_client->pauseDownloads();
            refreshDownloadQueueUi();
        });
        m_dlCancelAllBtn = new QPushButton(QStringLiteral("⏹ Stop"), activeCard);
        m_dlCancelAllBtn->setMinimumHeight(34);
        connect(m_dlCancelAllBtn, &QPushButton::clicked, this, [this]() {
            if (m_client) m_client->cancelAllDownloads();
            refreshDownloadQueueUi();
        });
        acTop->addWidget(m_dlActiveTitleLabel, 1);
        acTop->addWidget(m_dlPauseBtn);
        acTop->addWidget(m_dlCancelAllBtn);
        m_dlActiveMetaLabel = new QLabel(QString(), activeCard);
        m_dlActiveMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
        m_dlActiveBar = new QProgressBar(activeCard);
        m_dlActiveBar->setRange(0, 100);
        m_dlActiveBar->setValue(0);
        m_dlActiveBar->setFixedHeight(14);
        acLay->addLayout(acTop);
        acLay->addWidget(m_dlActiveMetaLabel);
        acLay->addWidget(m_dlActiveBar);
        sl->addWidget(activeCard);

        m_dlQueueList = new QListWidget(sub);
        m_dlQueueList->setMaximumHeight(96);
        constrainListWidget(m_dlQueueList);
        m_dlQueueList->hide();
        sl->addWidget(m_dlQueueList);

        m_offlineStatusLabel = new QLabel(QStringLiteral("Offline Archive (0 chapters)"), sub);
        m_offlineStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
        sl->addWidget(m_offlineStatusLabel);

        m_offlineList = new QListWidget(sub);
        constrainListWidget(m_offlineList);
        applyBrightVerticalScrollbar(m_offlineList);
        connect(m_offlineList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
            const int row = m_offlineList->row(it);
            if (row >= 0 && row < m_offlineChapters.size() && m_stageWin) {
                m_readingChapters = m_offlineChapters;
                m_readingChapterRow = row;
                m_readingExternal = false;
                m_readingSeries = KavitaSeries{};
                m_readingSeries.name = m_offlineChapters.at(row).seriesTitle;
                openReadingChapterAt(row, -1);
            }
        });
        sl->addWidget(m_offlineList, 1);

        m_librarySubStack->addWidget(sub);
    }

    m_librarySubStack->setCurrentIndex(LibSubSeries);
    return tab;
}

QWidget *MangaDeckWindow::createDiscoverTab() {
    auto *tab = new QWidget(this);
    auto *lay = new QVBoxLayout(tab);
    lay->setContentsMargins(2, 2, 2, 2);
    lay->setSpacing(6);

    // Row 1: Unified Search bar
    auto *srchRow = new QHBoxLayout();
    srchRow->setSpacing(6);
    m_discoverSearchEdit = new QLineEdit(tab);
    m_discoverSearchEdit->setPlaceholderText(QStringLiteral("Search manga across sources..."));
    m_discoverSearchEdit->setMinimumHeight(36);
    auto runDiscoverSearch = [this]() {
        m_discoverQuery = m_discoverSearchEdit->text().trimmed();
        duoshared::DuoOskWatcher::hideOsk();
        loadDiscoverFeed(1, false);
    };
    connect(m_discoverSearchEdit, &QLineEdit::returnPressed, this, runDiscoverSearch);

    m_discoverSearchBtn = new QPushButton(QStringLiteral("Search"), tab);
    m_discoverSearchBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_discoverSearchBtn->setMinimumHeight(36);
    connect(m_discoverSearchBtn, &QPushButton::clicked, this, runDiscoverSearch);

    m_discoverClearBtn = new QPushButton(QStringLiteral("×"), tab);
    m_discoverClearBtn->setMinimumSize(38, 36);
    connect(m_discoverClearBtn, &QPushButton::clicked, this, [this]() {
        m_discoverSearchEdit->clear();
        if (!m_discoverQuery.isEmpty()) {
            m_discoverQuery.clear();
            loadDiscoverFeed(1, false);
        }
    });

    srchRow->addWidget(m_discoverSearchEdit, 1);
    srchRow->addWidget(m_discoverSearchBtn);
    srchRow->addWidget(m_discoverClearBtn);
    lay->addLayout(srchRow);

    // Row 2: Popular · Latest · 🔍 Check Readable · N loaded · + More · ⚙ Sources
    auto *modeRow = new QHBoxLayout();
    modeRow->setSpacing(5);
    m_discoverPopularBtn = new QPushButton(QStringLiteral("Popular"), tab);
    m_discoverPopularBtn->setCheckable(true);
    m_discoverPopularBtn->setChecked(true);
    m_discoverPopularBtn->setMinimumHeight(34);
    connect(m_discoverPopularBtn, &QPushButton::clicked, this, [this]() {
        m_discoverLatest = false;
        m_discoverQuery.clear();
        m_discoverSearchEdit->clear();
        m_discoverPopularBtn->setChecked(true);
        m_discoverLatestBtn->setChecked(false);
        loadDiscoverFeed(1, false);
    });

    m_discoverLatestBtn = new QPushButton(QStringLiteral("Latest"), tab);
    m_discoverLatestBtn->setCheckable(true);
    m_discoverLatestBtn->setMinimumHeight(34);
    connect(m_discoverLatestBtn, &QPushButton::clicked, this, [this]() {
        m_discoverLatest = true;
        m_discoverQuery.clear();
        m_discoverSearchEdit->clear();
        m_discoverPopularBtn->setChecked(false);
        m_discoverLatestBtn->setChecked(true);
        loadDiscoverFeed(1, false);
    });

    m_discoverCheckReadableBtn = new QPushButton(QStringLiteral("🔍 Check Readable"), tab);
    m_discoverCheckReadableBtn->setMinimumHeight(34);
    connect(m_discoverCheckReadableBtn, &QPushButton::clicked, this, [this]() {
        if (m_discoverProbing) {
            stopDiscoverReadabilityCheck();
        } else if (!m_discoverMangas.isEmpty()) {
            startDiscoverReadabilityCheck(m_discoverMangas, false);
        }
    });

    m_discoverPageLabel = new QLabel(QStringLiteral("0 loaded"), tab);
    m_discoverPageLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_discoverPageLabel->setAlignment(Qt::AlignCenter);
    m_discoverPageLabel->setMinimumWidth(62);

    m_discoverMoreBtn = new QPushButton(QStringLiteral("+ More"), tab);
    m_discoverMoreBtn->setMinimumHeight(34);
    connect(m_discoverMoreBtn, &QPushButton::clicked, this, [this]() {
        if (!m_discoverLoadingMore)
            loadDiscoverFeed(m_discoverPage + 1, true);
    });

    m_discoverSourcesBtn = new QPushButton(QStringLiteral("⚙ Sources"), tab);
    m_discoverSourcesBtn->setMinimumHeight(34);
    connect(m_discoverSourcesBtn, &QPushButton::clicked, this, [this]() {
        openSettingsCategory(SettingsSources);
    });

    modeRow->addWidget(m_discoverPopularBtn, 1);
    modeRow->addWidget(m_discoverLatestBtn, 1);
    modeRow->addWidget(m_discoverCheckReadableBtn);
    modeRow->addWidget(m_discoverPageLabel);
    modeRow->addWidget(m_discoverMoreBtn);
    modeRow->addWidget(m_discoverSourcesBtn);
    lay->addLayout(modeRow);

    // Row 3: Sources Card (0 = Installed Source Pill Grid, 1 = Clean Empty State with Add Sources CTA!)
    m_discoverSourcesStack = new QStackedWidget(tab);

    {
        auto *srcCard = new QFrame(m_discoverSourcesStack);
        srcCard->setObjectName(QStringLiteral("CardFrame"));
        auto *scOuter = new QVBoxLayout(srcCard);
        scOuter->setContentsMargins(8, 6, 8, 6);
        scOuter->setSpacing(4);
        auto *scHdr = new QLabel(QStringLiteral("Sources"), srcCard);
        scHdr->setObjectName(QStringLiteral("SecondaryText"));
        scOuter->addWidget(scHdr);

        m_discoverSourcesScroll = new QScrollArea(srcCard);
        m_discoverSourcesScroll->setFrameShape(QFrame::NoFrame);
        m_discoverSourcesScroll->setWidgetResizable(true);
        m_discoverSourcesScroll->setMinimumHeight(52);
        duoshared::enableTouchScroll(m_discoverSourcesScroll);
        m_discoverSourcesWrap = new QWidget(m_discoverSourcesScroll);
        m_discoverSourcesWrap->setObjectName(QStringLiteral("ScrollContent"));
        m_discoverSourcesGrid = new QGridLayout(m_discoverSourcesWrap);
        m_discoverSourcesGrid->setContentsMargins(2, 2, 2, 2);
        m_discoverSourcesGrid->setSpacing(5);
        m_discoverSourcesGrid->setAlignment(Qt::AlignTop);
        m_discoverSourcesScroll->setWidget(m_discoverSourcesWrap);
        scOuter->addWidget(m_discoverSourcesScroll, 1);
        m_discoverSourcesStack->addWidget(srcCard);
    }

    {
        auto *emptyCard = new QFrame(m_discoverSourcesStack);
        emptyCard->setObjectName(QStringLiteral("CardFrame"));
        auto *el = new QVBoxLayout(emptyCard);
        el->setContentsMargins(16, 14, 16, 14);
        el->setSpacing(8);
        el->setAlignment(Qt::AlignCenter);

        auto *emptyTitle = new QLabel(QStringLiteral("No manga sources installed"), emptyCard);
        emptyTitle->setObjectName(QStringLiteral("SectionHeading"));
        emptyTitle->setAlignment(Qt::AlignCenter);

        auto *emptySub = new QLabel(QStringLiteral("Add a source repository in Settings to browse and install manga sources."), emptyCard);
        emptySub->setObjectName(QStringLiteral("SecondaryText"));
        emptySub->setWordWrap(true);
        emptySub->setAlignment(Qt::AlignCenter);

        m_discoverEmptyCtaBtn = new QPushButton(QStringLiteral("+ Add Sources"), emptyCard);
        m_discoverEmptyCtaBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_discoverEmptyCtaBtn->setMinimumSize(180, 44);
        connect(m_discoverEmptyCtaBtn, &QPushButton::clicked, this, [this]() {
            openSettingsCategory(SettingsSources);
            if (m_srcToggleReposBtn && !m_srcToggleReposBtn->isChecked())
                m_srcToggleReposBtn->setChecked(true);
        });

        el->addWidget(emptyTitle);
        el->addWidget(emptySub);
        el->addWidget(m_discoverEmptyCtaBtn, 0, Qt::AlignHCenter);
        m_discoverSourcesStack->addWidget(emptyCard);
    }

    lay->addWidget(m_discoverSourcesStack, 1);

    // Local fallback results list (hidden in dual-screen mode!)
    m_discoverLocalList = new QListWidget(tab);
    m_discoverLocalList->setIconSize(QSize(kListCoverW, kListCoverH));
    m_discoverLocalList->setContextMenuPolicy(Qt::CustomContextMenu);
    constrainListWidget(m_discoverLocalList);
    connect(m_discoverLocalList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *it = m_discoverLocalList->itemAt(pos);
        const int row = it ? m_discoverLocalList->row(it) : m_discoverLocalList->currentRow();
        if (row >= 0 && row < m_discoverMangas.size())
            showSeriesContextMenu(m_discoverMangas.at(row), true, m_discoverLocalList->viewport()->mapToGlobal(pos));
    });
    connect(m_discoverLocalList, &QListWidget::currentRowChanged, this, [this](int row) {
        m_selectedDiscoverRow = row;
        updateDiscoverPreviewCard(row);
        if (row >= 0 && row < m_discoverMangas.size() && m_stageWin) {
            if (m_lastDualScreen)
                m_stageWin->setBrowserSelectedRow(row);
            else if (!m_stageWin->hasActiveChapter())
                m_stageWin->showSeriesIdle(m_discoverMangas.at(row), coverHeadersForSeries(m_discoverMangas.at(row)));
        }
    });
    connect(m_discoverLocalList, &QListWidget::itemDoubleClicked, this, [this]() {
        if (m_discoverOpenBtn && m_discoverOpenBtn->isEnabled())
            m_discoverOpenBtn->click();
    });
    if (QScrollBar *dvsb = m_discoverLocalList->verticalScrollBar()) {
        connect(dvsb, &QScrollBar::valueChanged, this, [this, dvsb](int val) {
            const int mx = dvsb->maximum();
            if (mx > 0 && val >= mx - 120)
                maybeLoadMoreDiscover();
        });
    }
    lay->addWidget(m_discoverLocalList, 1);

    // Row 4: Compact Selected Manga Preview Card with Sapphire Blue "✓ Library" Pill
    m_discoverPreviewCard = new QFrame(tab);
    m_discoverPreviewCard->setObjectName(QStringLiteral("CardFrame"));
    auto *dpLay = new QHBoxLayout(m_discoverPreviewCard);
    dpLay->setContentsMargins(10, 6, 10, 6);
    dpLay->setSpacing(10);

    m_discoverPreviewCover = new QLabel(m_discoverPreviewCard);
    m_discoverPreviewCover->setFixedSize(46, 68);
    m_discoverPreviewCover->setAlignment(Qt::AlignCenter);
    m_discoverPreviewCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(40, duoshared::AppId::DuoManga));

    auto *dpText = new QVBoxLayout();
    dpText->setSpacing(2);
    auto *dpTitleRow = new QHBoxLayout();
    dpTitleRow->setContentsMargins(0, 0, 0, 0);
    dpTitleRow->setSpacing(6);
    m_discoverPreviewTitle = new QLabel(QStringLiteral("No Manga Selected"), m_discoverPreviewCard);
    m_discoverPreviewTitle->setObjectName(QStringLiteral("SectionHeading"));
    m_discoverPreviewTitle->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700; color: #F8FAFC;"));
    m_discoverPreviewTitle->setWordWrap(false);
    m_discoverPreviewTitle->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

    m_discoverPreviewLibPill = new QLabel(QStringLiteral("✓ Library"), m_discoverPreviewCard);
    m_discoverPreviewLibPill->setStyleSheet(QStringLiteral(
        "QLabel { background: #0284C7; color: #FFFFFF; border: 1px solid #38BDF8; "
        "border-radius: 9px; padding: 1px 7px; font-size: 11px; font-weight: 700; }"));
    m_discoverPreviewLibPill->setFixedHeight(20);
    m_discoverPreviewLibPill->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_discoverPreviewLibPill->hide();
    dpTitleRow->addWidget(m_discoverPreviewTitle, 1);
    dpTitleRow->addWidget(m_discoverPreviewLibPill, 0, Qt::AlignVCenter);

    m_discoverPreviewMeta = new QLabel(QString(), m_discoverPreviewCard);
    m_discoverPreviewMeta->setObjectName(QStringLiteral("AccentText"));
    constrainLabel(m_discoverPreviewMeta);
    m_discoverStatusLabel = new QLabel(QString(), m_discoverPreviewCard);
    m_discoverStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_discoverStatusLabel);
    dpText->addLayout(dpTitleRow);
    dpText->addWidget(m_discoverPreviewMeta);
    dpText->addWidget(m_discoverStatusLabel);

    m_discoverOpenBtn = new QPushButton(QStringLiteral("Open Manga"), m_discoverPreviewCard);
    m_discoverOpenBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_discoverOpenBtn->setMinimumSize(116, 42);
    m_discoverOpenBtn->setEnabled(false);
    connect(m_discoverOpenBtn, &QPushButton::clicked, this, [this]() {
        if (m_selectedDiscoverRow >= 0 && m_selectedDiscoverRow < m_discoverMangas.size())
            openSeriesDetail(m_discoverMangas.at(m_selectedDiscoverRow), TabDiscover);
    });

    dpLay->addWidget(m_discoverPreviewCover, 0, Qt::AlignVCenter);
    dpLay->addLayout(dpText, 1);
    dpLay->addWidget(m_discoverOpenBtn, 0, Qt::AlignVCenter);
    lay->addWidget(m_discoverPreviewCard);

    return tab;
}

QWidget *MangaDeckWindow::createSettingsTab() {
    auto *tab = new QWidget(this);
    auto *rootLay = new QHBoxLayout(tab);
    rootLay->setContentsMargins(4, 2, 4, 4);
    rootLay->setSpacing(8);

    // 2-Column Handheld Settings Hub (172 px left sidebar + 7 right pages, zero clipping in 800x520!)
    m_settingsNavList = new QListWidget(tab);
    m_settingsNavList->setObjectName(QStringLiteral("SettingsCategoryList"));
    m_settingsNavList->setFixedWidth(172);
    m_settingsNavList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_settingsNavList->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    for (const QString &lbl : {
             QStringLiteral("Sources & Repos"),
             QStringLiteral("Libraries"),
             QStringLiteral("Tags"),
             QStringLiteral("Reading"),
             QStringLiteral("Controls"),
             QStringLiteral("Backup & Sync"),
             QStringLiteral("About"),
         }) {
        auto *it = new QListWidgetItem(lbl, m_settingsNavList);
        it->setSizeHint(QSize(0, 42));
    }
    rootLay->addWidget(m_settingsNavList);

    m_settingsPagesStack = new QStackedWidget(tab);
    rootLay->addWidget(m_settingsPagesStack, 1);

    m_settingsPagesStack->addWidget(createSourcesSettingsPage(m_settingsPagesStack));
    m_settingsPagesStack->addWidget(createLibrariesSettingsPage(m_settingsPagesStack));
    m_settingsPagesStack->addWidget(createTagsSettingsPage(m_settingsPagesStack));
    m_settingsPagesStack->addWidget(createReadingSettingsPage(m_settingsPagesStack));
    m_settingsPagesStack->addWidget(createControlsSettingsPage(m_settingsPagesStack));
    m_settingsPagesStack->addWidget(createBackupSettingsPage(m_settingsPagesStack));
    m_settingsPagesStack->addWidget(createAboutSettingsPage(m_settingsPagesStack));

    connect(m_settingsNavList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= m_settingsPagesStack->count())
            return;
        m_settingsPagesStack->setCurrentIndex(row);
        if (row == SettingsSources) {
            refreshSourcesRepoCombo();
            const QString libId = currentExtensionLibraryId();
            const MangaLibraryProfile *lib = m_cfg.findLibrary(libId);
            if (lib && lib->type == MangaLibraryType::MangayomiJs) {
                if (m_extCatalog.isEmpty() && !lib->repoUrls.isEmpty() && m_mangayomi) {
                    if (m_srcStatusLabel)
                        m_srcStatusLabel->setText(QStringLiteral("Syncing repository…"));
                    setLoading(true);
                    m_mangayomi->fetchRepository(libId, lib->repoUrls.first());
                } else {
                    applySourcesCatalogFilter();
                }
            } else if (lib && lib->type == MangaLibraryType::Suwayomi) {
                m_suwayomi->setProfile(*lib);
                m_suwayomi->fetchExtensionRepos();
                m_suwayomi->fetchExtensions();
                applySourcesCatalogFilter();
            } else {
                applySourcesCatalogFilter();
            }
            syncStageBrowser();
        } else if (row == SettingsLibraries) {
            refreshLibraryManagerList();
        } else if (row == SettingsTags) {
            refreshTagsUi();
        }
    });
    m_settingsNavList->setCurrentRow(SettingsSources);

    return tab;
}

QWidget *MangaDeckWindow::createSourcesSettingsPage(QWidget *parent) {
    auto *sub = new QWidget(parent);
    auto *sl = new QVBoxLayout(sub);
    sl->setContentsMargins(0, 0, 0, 0);
    sl->setSpacing(6);

    // Row 1: Search bar + Language Filter + Sort (A-Z / Installed) + Collapsible Repos Toggle
    auto *filterRow = new QHBoxLayout();
    filterRow->setSpacing(5);

    m_srcFilterEdit = new QLineEdit(sub);
    m_srcFilterEdit->setPlaceholderText(QStringLiteral("Search sources..."));
    m_srcFilterEdit->setMinimumHeight(36);
    connect(m_srcFilterEdit, &QLineEdit::textChanged, this, [this]() { applySourcesCatalogFilter(); });

    m_srcLangCombo = new QComboBox(sub);
    m_srcLangCombo->setMinimumHeight(36);
    m_srcLangCombo->setMinimumWidth(104);
    m_srcLangCombo->setMaximumWidth(132);
    m_srcLangCombo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_srcLangCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_srcLangCombo->setMinimumContentsLength(6);
    duoshared::enableTouchCombo(m_srcLangCombo);
    m_srcLangCombo->addItem(QStringLiteral("All Langs"), QString());
    connect(m_srcLangCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi)
            return;
        const QString libId = currentExtensionLibraryId();
        if (auto *lib = m_cfg.findLibraryMut(libId)) {
            const QString lang = m_srcLangCombo->currentData().toString().trimmed();
            if (lib->preferredLang != lang) {
                lib->preferredLang = lang;
                scheduleConfigSave(true);
            }
        }
        applySourcesCatalogFilter();
    });

    m_srcSortBtn = new QPushButton(QStringLiteral("A–Z"), sub);
    m_srcSortBtn->setMinimumHeight(36);
    m_srcSortBtn->setMaximumWidth(86);
    connect(m_srcSortBtn, &QPushButton::clicked, this, [this]() {
        m_srcSortAlpha = !m_srcSortAlpha;
        m_srcSortBtn->setText(m_srcSortAlpha ? QStringLiteral("A–Z") : QStringLiteral("Installed ↑"));
        applySourcesCatalogFilter();
    });

    m_srcToggleReposBtn = new QPushButton(QStringLiteral("Repos ▾"), sub);
    m_srcToggleReposBtn->setCheckable(true);
    m_srcToggleReposBtn->setMinimumHeight(36);
    m_srcToggleReposBtn->setMinimumWidth(92);
    connect(m_srcToggleReposBtn, &QPushButton::toggled, this, [this](bool on) {
        if (m_srcReposCard)
            m_srcReposCard->setVisible(on);
    });

    filterRow->addWidget(m_srcFilterEdit, 1);
    filterRow->addWidget(m_srcLangCombo);
    filterRow->addWidget(m_srcSortBtn);
    filterRow->addWidget(m_srcToggleReposBtn);
    sl->addLayout(filterRow);

    // Collapsible Repository URL Card
    m_srcReposCard = new QFrame(sub);
    m_srcReposCard->setObjectName(QStringLiteral("CardFrame"));
    auto *rLay = new QVBoxLayout(m_srcReposCard);
    rLay->setContentsMargins(10, 8, 10, 8);
    rLay->setSpacing(6);

    auto *addRow = new QHBoxLayout();
    addRow->setSpacing(6);
    m_srcRepoUrlEdit = new QLineEdit(m_srcReposCard);
    m_srcRepoUrlEdit->setPlaceholderText(QStringLiteral("Paste repository index.json URL..."));
    m_srcRepoUrlEdit->setMinimumHeight(36);
    connect(m_srcRepoUrlEdit, &QLineEdit::returnPressed, this, &MangaDeckWindow::triggerSourcesAddRepo);

    m_srcAddRepoBtn = new QPushButton(QStringLiteral("+ Add / Sync"), m_srcReposCard);
    m_srcAddRepoBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_srcAddRepoBtn->setMinimumHeight(36);
    connect(m_srcAddRepoBtn, &QPushButton::clicked, this, &MangaDeckWindow::triggerSourcesAddRepo);
    addRow->addWidget(m_srcRepoUrlEdit, 1);
    addRow->addWidget(m_srcAddRepoBtn);
    rLay->addLayout(addRow);

    auto *repoCtrlRow = new QHBoxLayout();
    repoCtrlRow->setSpacing(6);
    m_srcRepoCombo = new QComboBox(m_srcReposCard);
    m_srcRepoCombo->setMinimumHeight(36);
    constrainComboBox(m_srcRepoCombo, 8);

    m_srcSyncRepoBtn = new QPushButton(QStringLiteral("↻ Sync"), m_srcReposCard);
    m_srcSyncRepoBtn->setMinimumHeight(36);
    connect(m_srcSyncRepoBtn, &QPushButton::clicked, this, [this]() {
        const QString libId = currentExtensionLibraryId();
        const auto type = currentExtensionLibraryType();
        const QString url = m_srcRepoCombo->currentData().toString().trimmed();
        const QString effUrl = url.isEmpty() ? m_srcRepoCombo->currentText().trimmed() : url;
        if (type == MangaLibraryType::Suwayomi) {
            if (m_srcStatusLabel)
                m_srcStatusLabel->setText(QStringLiteral("Syncing Suwayomi extensions…"));
            setLoading(true);
            m_suwayomi->fetchExtensions();
            return;
        }
        if (libId.isEmpty() || effUrl.isEmpty())
            return;
        if (m_srcStatusLabel)
            m_srcStatusLabel->setText(QStringLiteral("Syncing repository…"));
        setLoading(true);
        m_mangayomi->fetchRepository(libId, effUrl);
    });

    m_srcRemoveRepoBtn = new QPushButton(QStringLiteral("Remove"), m_srcReposCard);
    m_srcRemoveRepoBtn->setObjectName(QStringLiteral("DangerButton"));
    m_srcRemoveRepoBtn->setMinimumHeight(36);
    connect(m_srcRemoveRepoBtn, &QPushButton::clicked, this, [this]() {
        const QString libId = currentExtensionLibraryId();
        const auto type = currentExtensionLibraryType();
        const QString url = m_srcRepoCombo->currentData().toString().trimmed();
        const QString effUrl = url.isEmpty() ? m_srcRepoCombo->currentText().trimmed() : url;
        if (effUrl.isEmpty())
            return;
        if (type == MangaLibraryType::Suwayomi) {
            m_suwayomiRepos.removeAll(effUrl);
            setLoading(true);
            m_suwayomi->saveExtensionRepos(m_suwayomiRepos);
        }
        if (auto *lib = m_cfg.findLibraryMut(libId)) {
            lib->repoUrls.removeAll(effUrl);
            scheduleConfigSave(true);
        }
        refreshSourcesRepoCombo();
    });

    repoCtrlRow->addWidget(m_srcRepoCombo, 1);
    repoCtrlRow->addWidget(m_srcSyncRepoBtn);
    repoCtrlRow->addWidget(m_srcRemoveRepoBtn);
    rLay->addLayout(repoCtrlRow);
    sl->addWidget(m_srcReposCard);

    // Selected Source Action Card (1-Tap Install/Update/Remove + Browse ->)
    m_srcDetailCard = new QFrame(sub);
    m_srcDetailCard->setObjectName(QStringLiteral("CardFrame"));
    auto *dLay = new QVBoxLayout(m_srcDetailCard);
    dLay->setContentsMargins(10, 8, 10, 8);
    dLay->setSpacing(6);

    m_srcDetailTitle = new QLabel(QStringLiteral("No Source Selected"), m_srcDetailCard);
    m_srcDetailTitle->setObjectName(QStringLiteral("SectionHeading"));
    m_srcDetailTitle->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700; color: #F8FAFC;"));
    constrainLabel(m_srcDetailTitle);

    m_srcDetailMeta = new QLabel(QString(), m_srcDetailCard);
    m_srcDetailMeta->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_srcDetailMeta);

    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(6);

    m_srcInstallBtn = new QPushButton(QStringLiteral("Install"), m_srcDetailCard);
    m_srcInstallBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_srcInstallBtn->setMinimumHeight(40);
    m_srcInstallBtn->setEnabled(false);
    connect(m_srcInstallBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_srcCatalogLocalList ? m_srcCatalogLocalList->currentRow() : -1;
        activateSourceCatalogRow(row);
    });

    m_srcBrowseBtn = new QPushButton(QStringLiteral("Browse →"), m_srcDetailCard);
    m_srcBrowseBtn->setMinimumHeight(40);
    m_srcBrowseBtn->setEnabled(false);
    m_srcBrowseBtn->hide();
    connect(m_srcBrowseBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_srcCatalogLocalList ? m_srcCatalogLocalList->currentRow() : -1;
        if (row < 0 || row >= m_filteredExtCatalog.size())
            return;
        const auto &e = m_filteredExtCatalog.at(row);
        if (!e.installed)
            return;
        switchTab(TabDiscover);
        if (e.isSuwayomi) {
            // Find matching sourceId if available, otherwise All Sources
            QString matchSrcId;
            for (const auto &s : std::as_const(m_extSources)) {
                if (s.name.contains(e.name, Qt::CaseInsensitive) || e.name.contains(s.name, Qt::CaseInsensitive)) {
                    matchSrcId = s.id;
                    break;
                }
            }
            selectDiscoverSource(matchSrcId, true);
        } else {
            selectDiscoverSource(e.id, true);
        }
    });

    m_srcUninstallBtn = new QPushButton(QStringLiteral("Remove"), m_srcDetailCard);
    m_srcUninstallBtn->setObjectName(QStringLiteral("DangerButton"));
    m_srcUninstallBtn->setMinimumHeight(40);
    m_srcUninstallBtn->setEnabled(false);
    m_srcUninstallBtn->hide();
    connect(m_srcUninstallBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_srcCatalogLocalList ? m_srcCatalogLocalList->currentRow() : -1;
        if (row < 0 || row >= m_filteredExtCatalog.size())
            return;
        const auto e = m_filteredExtCatalog.at(row);
        setLoading(true);
        if (e.isSuwayomi)
            m_suwayomi->updateExtension(e.id, false, false, true);
        else
            m_mangayomi->uninstallExtension(currentExtensionLibraryId(), e.id);
    });

    actRow->addWidget(m_srcInstallBtn, 2);
    actRow->addWidget(m_srcBrowseBtn, 2);
    actRow->addWidget(m_srcUninstallBtn, 1);
    dLay->addWidget(m_srcDetailTitle);
    dLay->addWidget(m_srcDetailMeta);
    dLay->addLayout(actRow);
    sl->addWidget(m_srcDetailCard);

    // Local catalog list (hidden in dual-screen mode since top screen hosts full catalog!)
    m_srcCatalogLocalList = new QListWidget(sub);
    constrainListWidget(m_srcCatalogLocalList);
    duoshared::attachAlphabetFastScroll(
        m_srcCatalogLocalList, QColor(duoshared::appBrand(duoshared::AppId::DuoManga).accentHex), 8);
    connect(m_srcCatalogLocalList, &QListWidget::currentRowChanged, this, [this](int row) {
        updateSelectedSourceCard(row);
        if (m_lastDualScreen && m_stageWin && row >= 0)
            m_stageWin->setBrowserSelectedRow(row);
    });
    connect(m_srcCatalogLocalList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
        if (it)
            activateSourceCatalogRow(m_srcCatalogLocalList->row(it));
    });
    sl->addWidget(m_srcCatalogLocalList, 1);

    m_srcStatusLabel = new QLabel(QStringLiteral("Paste a repository URL above to load manga sources."), sub);
    m_srcStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_srcStatusLabel);
    sl->addWidget(m_srcStatusLabel);

    return sub;
}

QWidget *MangaDeckWindow::createLibrariesSettingsPage(QWidget *parent) {
    auto *scroll = new QScrollArea(parent);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);
    applyBrightVerticalScrollbar(scroll);

    auto *pane = new QWidget(scroll);
    pane->setObjectName(QStringLiteral("ScrollContent"));
    pane->setStyleSheet(QStringLiteral(
        "QPushButton { min-height: 32px; padding: 3px 10px; font-size: 13px; }"
        "QLineEdit, QComboBox { min-height: 32px; max-height: 36px; padding: 2px 8px; font-size: 13px; }"));
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(4, 2, 6, 4);
    lay->setSpacing(6);

    auto *hdr = new QLabel(QStringLiteral("Libraries"), pane);
    hdr->setObjectName(QStringLiteral("SectionHeading"));
    constrainLabel(hdr);
    lay->addWidget(hdr);

    m_libMgrList = new QListWidget(pane);
    m_libMgrList->setMinimumHeight(76);
    m_libMgrList->setMaximumHeight(96);
    constrainListWidget(m_libMgrList);
    connect(m_libMgrList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < m_cfg.libraries.size())
            populateLibraryEditForm(m_cfg.libraries.at(row).id);
    });
    lay->addWidget(m_libMgrList);

    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(6);
    m_setActiveLibBtn = new QPushButton(QStringLiteral("Open Selected"), pane);
    m_setActiveLibBtn->setMinimumHeight(34);
    connect(m_setActiveLibBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_libMgrList->currentRow();
        if (row >= 0 && row < m_cfg.libraries.size()) {
            activateLibraryProfile(m_cfg.libraries.at(row).id);
            switchTab(TabLibrary);
        }
    });

    m_newLibModeBtn = new QPushButton(QStringLiteral("+ New Library"), pane);
    m_newLibModeBtn->setMinimumHeight(34);
    connect(m_newLibModeBtn, &QPushButton::clicked, this, &MangaDeckWindow::enterNewLibraryMode);

    m_deleteLibBtn = new QPushButton(QStringLiteral("Delete"), pane);
    m_deleteLibBtn->setObjectName(QStringLiteral("DangerButton"));
    m_deleteLibBtn->setMinimumHeight(34);
    connect(m_deleteLibBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_libMgrList->currentRow();
        if (row >= 0 && row < m_cfg.libraries.size()) {
            const QString removedName = m_cfg.libraries.at(row).name;
            removeLibraryProfile(m_cfg.libraries.at(row).id);
            refreshLibraryManagerList();
            m_libMgrStatusLabel->setText(QStringLiteral("Deleted \"%1\".").arg(removedName));
        }
    });
    actRow->addWidget(m_setActiveLibBtn, 2);
    actRow->addWidget(m_newLibModeBtn, 2);
    actRow->addWidget(m_deleteLibBtn, 1);
    lay->addLayout(actRow);

    m_libMgrStatusLabel = new QLabel(QString(), pane);
    m_libMgrStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_libMgrStatusLabel);
    lay->addWidget(m_libMgrStatusLabel);

    auto *formCard = new QFrame(pane);
    formCard->setObjectName(QStringLiteral("CardFrame"));
    auto *grid = new QGridLayout(formCard);
    grid->setContentsMargins(10, 8, 10, 8);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(6);

    m_libFormHeadingLabel = new QLabel(QStringLiteral("Edit Library"), formCard);
    m_libFormHeadingLabel->setObjectName(QStringLiteral("AccentText"));
    constrainLabel(m_libFormHeadingLabel);

    m_newLibNameEdit = new QLineEdit(formCard);
    m_newLibNameEdit->setPlaceholderText(QStringLiteral("Library Name"));

    m_newLibTypeCombo = new QComboBox(formCard);
    m_newLibTypeCombo->addItem(QStringLiteral("Manga Extensions"), QStringLiteral("mangayomi_js"));
    m_newLibTypeCombo->addItem(QStringLiteral("Suwayomi Server"), QStringLiteral("suwayomi"));
    m_newLibTypeCombo->addItem(QStringLiteral("Kavita Server"), QStringLiteral("kavita"));
    m_newLibTypeCombo->addItem(QStringLiteral("Local CBZ Folder"), QStringLiteral("local_cbz"));
    constrainComboBox(m_newLibTypeCombo, 10);

    m_newLibUrlEdit = new QLineEdit(formCard);
    m_newLibUrlEdit->setPlaceholderText(QStringLiteral("Repository URL (optional)"));

    m_newLibUserEdit = new QLineEdit(formCard);
    m_newLibUserEdit->setPlaceholderText(QStringLiteral("Username"));

    m_newLibPassEdit = new QLineEdit(formCard);
    m_newLibPassEdit->setPlaceholderText(QStringLiteral("Password"));
    m_newLibPassEdit->setEchoMode(QLineEdit::Password);

    auto updateLibFormFields = [this]() {
        const auto t = parseMangaLibraryType(m_newLibTypeCombo->currentData().toString());
        if (t == MangaLibraryType::MangayomiJs) {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("Repository URL (optional)"));
            m_newLibUserEdit->hide();
            m_newLibPassEdit->hide();
            if (m_testLibServerBtn) m_testLibServerBtn->hide();
        } else if (t == MangaLibraryType::LocalCbz) {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("Folder path (default: ~/DuoLibrary/Manga)"));
            m_newLibUserEdit->hide();
            m_newLibPassEdit->hide();
            if (m_testLibServerBtn) m_testLibServerBtn->hide();
        } else if (t == MangaLibraryType::Suwayomi) {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("http://server:4567"));
            m_newLibUserEdit->show();
            m_newLibPassEdit->show();
            if (m_testLibServerBtn) m_testLibServerBtn->show();
        } else {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("http://server:5000"));
            m_newLibUserEdit->show();
            m_newLibPassEdit->show();
            if (m_testLibServerBtn) m_testLibServerBtn->show();
        }
    };
    connect(m_newLibTypeCombo, &QComboBox::currentIndexChanged, this, updateLibFormFields);

    m_testLibServerBtn = new QPushButton(QStringLiteral("Test Server"), formCard);
    m_testLibServerBtn->setMinimumHeight(38);
    connect(m_testLibServerBtn, &QPushButton::clicked, this, [this]() {
        const auto t = parseMangaLibraryType(m_newLibTypeCombo->currentData().toString());
        const QString url = m_newLibUrlEdit->text().trimmed();
        if (url.isEmpty()) {
            m_libMgrStatusLabel->setText(QStringLiteral("Enter a server URL"));
            return;
        }
        m_testingLibraryServer = true;
        m_libMgrStatusLabel->setText(QStringLiteral("Checking %1…").arg(url));
        if (t == MangaLibraryType::Suwayomi)
            m_suwayomi->pingServer(url, m_newLibUserEdit->text().trimmed(), m_newLibPassEdit->text());
        else if (m_client)
            m_client->pingServer(url, url.contains(QLatin1String("/api/opds/"), Qt::CaseInsensitive));
    });

    m_libSaveBtn = new QPushButton(QStringLiteral("Save Changes"), formCard);
    m_libSaveBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_libSaveBtn->setMinimumHeight(38);
    connect(m_libSaveBtn, &QPushButton::clicked, this, [this]() {
        if (m_editingLibId.isEmpty())
            return;
        MangaLibraryProfile *lib = m_cfg.findLibraryMut(m_editingLibId);
        if (!lib)
            return;
        duoshared::DuoOskWatcher::hideOsk();
        const QString name = m_newLibNameEdit->text().trimmed();
        const auto type = parseMangaLibraryType(m_newLibTypeCombo->currentData().toString());
        const QString urlOrDir = m_newLibUrlEdit->text().trimmed();
        if ((type == MangaLibraryType::Kavita || type == MangaLibraryType::Suwayomi) && urlOrDir.isEmpty()) {
            m_libMgrStatusLabel->setText(QStringLiteral("Enter a server URL"));
            return;
        }
        lib->name = name.isEmpty() ? mangaLibraryTypeLabel(type) : name;
        lib->type = type;
        if (type == MangaLibraryType::MangayomiJs) {
            if (!urlOrDir.isEmpty() && !lib->repoUrls.contains(urlOrDir))
                lib->repoUrls.prepend(urlOrDir);
        } else if (type == MangaLibraryType::LocalCbz) {
            lib->localDir = urlOrDir;
        } else if (type == MangaLibraryType::Suwayomi) {
            lib->serverUrl = SuwayomiClient::normalizeUrl(urlOrDir);
            lib->username = m_newLibUserEdit->text().trimmed();
            if (!m_newLibPassEdit->text().isEmpty())
                lib->password = m_newLibPassEdit->text();
            lib->allowSelfSignedSsl = m_cfg.allowSelfSignedSsl;
        } else {
            const bool opds = urlOrDir.contains(QLatin1String("/api/opds/"), Qt::CaseInsensitive);
            lib->authMode = opds ? QStringLiteral("opds") : QStringLiteral("rest");
            if (opds)
                lib->opdsUrl = urlOrDir;
            else
                lib->serverUrl = KavitaClient::normalizeUrl(urlOrDir);
            lib->username = m_newLibUserEdit->text().trimmed();
            lib->allowSelfSignedSsl = m_cfg.allowSelfSignedSsl;
            if (!opds && !m_newLibPassEdit->text().isEmpty() && m_client) {
                m_cfg.serverUrl = lib->serverUrl;
                m_cfg.username = lib->username;
                m_client->setConfig(m_cfg);
                m_client->login(lib->serverUrl, lib->username, m_newLibPassEdit->text());
            }
        }
        const QString savedName = lib->name;
        const bool isActive = (lib->id == m_cfg.activeLibraryId);
        saveConfigImmediate();
        rebuildLibrarySwitcherBar();
        updateActiveLibraryHeaderLabel();
        refreshLibraryManagerList();
        if (isActive)
            activateLibraryProfile(lib->id);
        m_libMgrStatusLabel->setText(QStringLiteral("Saved \"%1\"").arg(savedName));
    });

    m_libCreateBtn = new QPushButton(QStringLiteral("+ Create Library"), formCard);
    m_libCreateBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_libCreateBtn->setMinimumHeight(38);
    m_libCreateBtn->hide();
    connect(m_libCreateBtn, &QPushButton::clicked, this, [this]() {
        duoshared::DuoOskWatcher::hideOsk();
        const QString name = m_newLibNameEdit->text().trimmed();
        const auto type = parseMangaLibraryType(m_newLibTypeCombo->currentData().toString());
        const QString urlOrDir = m_newLibUrlEdit->text().trimmed();
        if ((type == MangaLibraryType::Kavita || type == MangaLibraryType::Suwayomi) && urlOrDir.isEmpty()) {
            m_libMgrStatusLabel->setText(QStringLiteral("Please enter a server URL."));
            return;
        }
        MangaLibraryProfile p;
        p.name = name.isEmpty() ? mangaLibraryTypeLabel(type) : name;
        p.id = makeLibraryId(p.name);
        p.type = type;
        p.allowSelfSignedSsl = m_cfg.allowSelfSignedSsl;
        if (type == MangaLibraryType::MangayomiJs) {
            if (!urlOrDir.isEmpty())
                p.repoUrls.append(urlOrDir);
        } else if (type == MangaLibraryType::LocalCbz) {
            p.localDir = urlOrDir;
        } else if (type == MangaLibraryType::Suwayomi) {
            p.serverUrl = SuwayomiClient::normalizeUrl(urlOrDir);
            p.username = m_newLibUserEdit->text().trimmed();
            p.password = m_newLibPassEdit->text();
        } else {
            const bool opds = urlOrDir.contains(QLatin1String("/api/opds/"), Qt::CaseInsensitive);
            p.authMode = opds ? QStringLiteral("opds") : QStringLiteral("rest");
            if (opds)
                p.opdsUrl = urlOrDir;
            else
                p.serverUrl = KavitaClient::normalizeUrl(urlOrDir);
            p.username = m_newLibUserEdit->text().trimmed();
        }
        const QString newId = addLibraryProfile(p, true);
        if (type == MangaLibraryType::Kavita && p.authMode == QLatin1String("rest") &&
            !m_newLibPassEdit->text().isEmpty() && m_client) {
            m_cfg.serverUrl = p.serverUrl;
            m_cfg.username = p.username;
            m_client->setConfig(m_cfg);
            m_client->login(p.serverUrl, p.username, m_newLibPassEdit->text());
        }
        refreshLibraryManagerList();
        populateLibraryEditForm(newId);
        m_libMgrStatusLabel->setText(QStringLiteral("✓ Created \"%1\".").arg(p.name));
    });

    auto *btns = new QHBoxLayout();
    btns->setSpacing(6);
    btns->addWidget(m_testLibServerBtn, 1);
    btns->addWidget(m_libSaveBtn, 2);
    btns->addWidget(m_libCreateBtn, 2);

    grid->addWidget(m_libFormHeadingLabel, 0, 0, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("Name"), formCard), 1, 0);
    grid->addWidget(m_newLibNameEdit, 1, 1);
    grid->addWidget(new QLabel(QStringLiteral("Type"), formCard), 2, 0);
    grid->addWidget(m_newLibTypeCombo, 2, 1);
    grid->addWidget(new QLabel(QStringLiteral("URL / Path"), formCard), 3, 0);
    grid->addWidget(m_newLibUrlEdit, 3, 1);
    grid->addWidget(m_newLibUserEdit, 4, 0, 1, 2);
    grid->addWidget(m_newLibPassEdit, 5, 0, 1, 2);
    grid->addLayout(btns, 6, 0, 1, 2);
    lay->addWidget(formCard);
    lay->addStretch(1);

    updateLibFormFields();
    scroll->setWidget(pane);
    return scroll;
}

QWidget *MangaDeckWindow::createTagsSettingsPage(QWidget *parent) {
    auto *pane = new QWidget(parent);
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(4, 2, 4, 2);
    lay->setSpacing(6);

    auto *hdr = new QLabel(QStringLiteral("Custom Tags"), pane);
    hdr->setObjectName(QStringLiteral("SectionHeading"));
    constrainLabel(hdr);
    lay->addWidget(hdr);

    auto *addRow = new QHBoxLayout();
    addRow->setSpacing(6);
    m_newTagEdit = new QLineEdit(pane);
    m_newTagEdit->setPlaceholderText(QStringLiteral("New tag name..."));
    m_newTagEdit->setMinimumHeight(38);
    auto doAddTag = [this]() {
        const QString name = m_newTagEdit->text().trimmed();
        if (name.isEmpty())
            return;
        duoshared::DuoOskWatcher::hideOsk();
        if (addCustomTag(name)) {
            m_newTagEdit->clear();
            if (m_tagsStatusLabel)
                m_tagsStatusLabel->setText(QStringLiteral("Created \"%1\"").arg(name));
        } else if (m_tagsStatusLabel) {
            m_tagsStatusLabel->setText(QStringLiteral("Tag \"%1\" already exists").arg(name));
        }
    };
    connect(m_newTagEdit, &QLineEdit::returnPressed, this, doAddTag);

    m_addTagBtn = new QPushButton(QStringLiteral("+ Add Tag"), pane);
    m_addTagBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_addTagBtn->setMinimumHeight(38);
    connect(m_addTagBtn, &QPushButton::clicked, this, doAddTag);
    addRow->addWidget(m_newTagEdit, 1);
    addRow->addWidget(m_addTagBtn);
    lay->addLayout(addRow);

    m_tagsManagerList = new QListWidget(pane);
    m_tagsManagerList->setMinimumHeight(80);
    constrainListWidget(m_tagsManagerList);
    applyBrightVerticalScrollbar(m_tagsManagerList);
    lay->addWidget(m_tagsManagerList, 1);

    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(6);
    m_deleteTagBtn = new QPushButton(QStringLiteral("Delete Tag"), pane);
    m_deleteTagBtn->setObjectName(QStringLiteral("DangerButton"));
    m_deleteTagBtn->setMinimumHeight(40);
    connect(m_deleteTagBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_tagsManagerList->currentRow();
        if (row < 0 || row >= m_cfg.customTags.size())
            return;
        const QString tag = m_cfg.customTags.at(row);
        if (tag.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0) {
            if (m_tagsStatusLabel)
                m_tagsStatusLabel->setText(QStringLiteral("\"Favorite\" cannot be deleted"));
            return;
        }
        if (removeCustomTag(tag) && m_tagsStatusLabel)
            m_tagsStatusLabel->setText(QStringLiteral("Deleted \"%1\"").arg(tag));
    });

    m_resetTagsBtn = new QPushButton(QStringLiteral("Restore Defaults"), pane);
    m_resetTagsBtn->setMinimumHeight(40);
    connect(m_resetTagsBtn, &QPushButton::clicked, this, [this]() {
        for (const QString &defTag : KavitaConfig::defaultCustomTags()) {
            if (!m_cfg.customTags.contains(defTag, Qt::CaseInsensitive))
                m_cfg.customTags.append(defTag);
        }
        scheduleConfigSave(true);
        refreshTagsUi();
        if (m_tagsStatusLabel)
            m_tagsStatusLabel->setText(QStringLiteral("Defaults restored"));
    });
    actRow->addWidget(m_deleteTagBtn, 1);
    actRow->addWidget(m_resetTagsBtn, 1);
    lay->addLayout(actRow);

    m_tagsStatusLabel = new QLabel(QString(), pane);
    m_tagsStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_tagsStatusLabel);
    lay->addWidget(m_tagsStatusLabel);

    return pane;
}

QWidget *MangaDeckWindow::createReadingSettingsPage(QWidget *parent) {
    auto *scroll = new QScrollArea(parent);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);
    applyBrightVerticalScrollbar(scroll);

    auto *page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("ScrollContent"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(4, 4, 6, 4);
    lay->setSpacing(10);

    auto *card = new QFrame(page);
    card->setObjectName(QStringLiteral("CardFrame"));
    auto *grid = new QGridLayout(card);
    grid->setContentsMargins(14, 12, 14, 12);
    grid->setSpacing(8);

    m_settingsViewCombo = new QComboBox(card);
    m_settingsViewCombo->addItem(QStringLiteral("Vertical Strip"), QStringLiteral("continuous"));
    m_settingsViewCombo->addItem(QStringLiteral("Fit Width"), QStringLiteral("fit_width"));
    m_settingsViewCombo->addItem(QStringLiteral("Fit Height"), QStringLiteral("fit_height"));
    m_settingsViewCombo->addItem(QStringLiteral("Panel Flow"), QStringLiteral("panel_flow"));
    constrainComboBox(m_settingsViewCombo, 10);
    connect(m_settingsViewCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.viewMode = m_settingsViewCombo->currentData().toString();
        if (m_stageWin) m_stageWin->setViewMode(parseMangaViewMode(m_cfg.viewMode));
        scheduleConfigSave(true);
        syncReaderControlState();
    });

    m_settingsDirCombo = new QComboBox(card);
    m_settingsDirCombo->addItem(QStringLiteral("Right-to-Left (Manga)"), QStringLiteral("rtl"));
    m_settingsDirCombo->addItem(QStringLiteral("Left-to-Right (Comic)"), QStringLiteral("ltr"));
    constrainComboBox(m_settingsDirCombo, 10);
    connect(m_settingsDirCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.readingDirection = m_settingsDirCombo->currentData().toString();
        if (m_stageWin) m_stageWin->setReadingDirection(parseReadingDirection(m_cfg.readingDirection));
        scheduleConfigSave(true);
        syncReaderControlState();
    });

    m_settingsCanvasThemeCombo = new QComboBox(card);
    m_settingsCanvasThemeCombo->addItem(QStringLiteral("Soft Dark"), QStringLiteral("softdark"));
    m_settingsCanvasThemeCombo->addItem(QStringLiteral("Midnight Slate"), QStringLiteral("midnight"));
    m_settingsCanvasThemeCombo->addItem(QStringLiteral("Paper"), QStringLiteral("paper"));
    constrainComboBox(m_settingsCanvasThemeCombo, 10);
    connect(m_settingsCanvasThemeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.canvasTheme = m_settingsCanvasThemeCombo->currentData().toString();
        if (m_stageWin) m_stageWin->setCanvasTheme(m_cfg.canvasTheme);
        scheduleConfigSave(true);
        syncReaderControlState();
    });

    m_settingsWarmthCombo = new QComboBox(card);
    m_settingsWarmthCombo->addItem(QStringLiteral("Off (Neutral)"), QStringLiteral("neutral"));
    m_settingsWarmthCombo->addItem(QStringLiteral("Warm Tint"), QStringLiteral("warm"));
    m_settingsWarmthCombo->addItem(QStringLiteral("Night Amber"), QStringLiteral("night"));
    constrainComboBox(m_settingsWarmthCombo, 10);
    connect(m_settingsWarmthCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.warmthPreset = m_settingsWarmthCombo->currentData().toString();
        if (m_stageWin) m_stageWin->setWarmthPreset(parseMangaWarmthPreset(m_cfg.warmthPreset));
        scheduleConfigSave(true);
        syncReaderControlState();
    });

    m_settingsThemeCombo = new QComboBox(card);
    m_settingsThemeCombo->addItem(QStringLiteral("Midnight Slate"), QStringLiteral("midnight"));
    m_settingsThemeCombo->addItem(QStringLiteral("Soft Dark"), QStringLiteral("soft_dark"));
    constrainComboBox(m_settingsThemeCombo, 10);
    connect(m_settingsThemeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        setThemeMode(duoshared::parseThemeMode(m_settingsThemeCombo->currentData().toString()), true);
    });

    m_settingsDlModeCombo = new QComboBox(card);
    m_settingsDlModeCombo->addItem(QStringLiteral("Safe (1×)"), QStringLiteral("safe"));
    m_settingsDlModeCombo->addItem(QStringLiteral("Smart (2×)"), QStringLiteral("smart"));
    m_settingsDlModeCombo->addItem(QStringLiteral("Fast (3×)"), QStringLiteral("fast"));
    constrainComboBox(m_settingsDlModeCombo, 10);
    connect(m_settingsDlModeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.downloadConcurrency = m_settingsDlModeCombo->currentData().toString();
        if (m_client)
            m_client->setDownloadConcurrency(parseDownloadConcurrencyMode(m_cfg.downloadConcurrency));
        scheduleConfigSave(true);
        syncReaderControlState();
    });

    m_autoCropChk = new DuoToggleCheckBox(QStringLiteral("Auto-crop page margins"), card);
    connect(m_autoCropChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.autoCropMargins = on;
        if (m_stageWin) m_stageWin->setAutoCropMargins(on);
        scheduleConfigSave(true);
        syncReaderControlState();
    });

    m_antiMoireChk = new DuoToggleCheckBox(QStringLiteral("Anti-moiré halftone smoothing"), card);
    connect(m_antiMoireChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.antiMoireFilter = on;
        if (m_stageWin) m_stageWin->setAntiMoireFilter(on);
        scheduleConfigSave(true);
        syncReaderControlState();
    });

    m_crispInkChk = new DuoToggleCheckBox(QStringLiteral("Crisp ink contrast boost"), card);
    connect(m_crispInkChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.crispInkBoost = on;
        if (m_stageWin) m_stageWin->setCrispInkBoost(on);
        scheduleConfigSave(true);
        syncReaderControlState();
    });

    m_spreadSplitChk = new DuoToggleCheckBox(QStringLiteral("Auto-split double-page spreads"), card);
    connect(m_spreadSplitChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.smartSpreadSplit = on;
        if (m_stageWin) m_stageWin->setSmartSpreadSplit(on);
        scheduleConfigSave(true);
        syncReaderControlState();
    });

    m_grayscaleChk = new DuoToggleCheckBox(QStringLiteral("Grayscale memory saver"), card);
    connect(m_grayscaleChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.grayscaleFastPath = on;
        if (m_stageWin) m_stageWin->setGrayscaleFastPath(on);
        scheduleConfigSave(true);
        syncReaderControlState();
    });

    m_continuousChaptersChk = new DuoToggleCheckBox(QStringLiteral("Auto-advance chapters"), card);
    connect(m_continuousChaptersChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.continuousChapters = on;
        if (m_stageWin) m_stageWin->setContinuousChapters(on);
        scheduleConfigSave(true);
    });

    m_autoDimDeckChk = new DuoToggleCheckBox(QStringLiteral("Auto-dim bottom screen"), card);
    connect(m_autoDimDeckChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.autoDimDeck = on;
        m_cfg.autoSleepBottomDeck = on;
        scheduleConfigSave(true);
        resetReaderIdleTimer();
    });

    auto *saveBtn = new QPushButton(QStringLiteral("Save Settings"), card);
    saveBtn->setObjectName(QStringLiteral("PrimaryButton"));
    saveBtn->setMinimumHeight(40);
    m_settingsSavedLabel = new QLabel(QString(), card);
    m_settingsSavedLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_settingsSavedLabel);
    connect(saveBtn, &QPushButton::clicked, this, [this]() {
        saveConfigImmediate();
        if (m_settingsSavedLabel)
            m_settingsSavedLabel->setText(QStringLiteral("Settings saved."));
    });

    int r = 0;
    grid->addWidget(new QLabel(QStringLiteral("Default Layout"), card), r, 0);
    grid->addWidget(m_settingsViewCombo, r++, 1);
    grid->addWidget(new QLabel(QStringLiteral("Reading Order"), card), r, 0);
    grid->addWidget(m_settingsDirCombo, r++, 1);
    grid->addWidget(new QLabel(QStringLiteral("Page Background"), card), r, 0);
    grid->addWidget(m_settingsCanvasThemeCombo, r++, 1);
    grid->addWidget(new QLabel(QStringLiteral("Night Warmth"), card), r, 0);
    grid->addWidget(m_settingsWarmthCombo, r++, 1);
    grid->addWidget(new QLabel(QStringLiteral("App Theme"), card), r, 0);
    grid->addWidget(m_settingsThemeCombo, r++, 1);
    grid->addWidget(new QLabel(QStringLiteral("Download Speed"), card), r, 0);
    grid->addWidget(m_settingsDlModeCombo, r++, 1);
    grid->addWidget(m_autoCropChk, r++, 0, 1, 2);
    grid->addWidget(m_antiMoireChk, r++, 0, 1, 2);
    grid->addWidget(m_crispInkChk, r++, 0, 1, 2);
    grid->addWidget(m_spreadSplitChk, r++, 0, 1, 2);
    grid->addWidget(m_grayscaleChk, r++, 0, 1, 2);
    grid->addWidget(m_continuousChaptersChk, r++, 0, 1, 2);
    grid->addWidget(m_autoDimDeckChk, r++, 0, 1, 2);
    grid->addWidget(saveBtn, r++, 0, 1, 2);
    grid->addWidget(m_settingsSavedLabel, r++, 0, 1, 2);

    lay->addWidget(card);
    lay->addStretch(1);
    scroll->setWidget(page);
    return scroll;
}

QWidget *MangaDeckWindow::createControlsSettingsPage(QWidget *parent) {
    auto *scroll = new QScrollArea(parent);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);
    applyBrightVerticalScrollbar(scroll);

    auto *page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("ScrollContent"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(4, 4, 6, 4);
    lay->setSpacing(10);

    auto *card = new QFrame(page);
    card->setObjectName(QStringLiteral("CardFrame"));
    auto *grid = new QGridLayout(card);
    grid->setContentsMargins(14, 12, 14, 12);
    grid->setSpacing(8);

    m_settingsTrackpadSideCombo = new QComboBox(card);
    m_settingsTrackpadSideCombo->addItem(QStringLiteral("Right Side"), QStringLiteral("right"));
    m_settingsTrackpadSideCombo->addItem(QStringLiteral("Left Side"), QStringLiteral("left"));
    constrainComboBox(m_settingsTrackpadSideCombo, 10);
    connect(m_settingsTrackpadSideCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.trackpadOnLeft = (m_settingsTrackpadSideCombo->currentData().toString() == QLatin1String("left"));
        applyTrackpadHandedness();
        scheduleConfigSave(true);
    });

    m_settingsStickCombo = new QComboBox(card);
    m_settingsStickCombo->addItem(QStringLiteral("Right Stick"), QStringLiteral("right"));
    m_settingsStickCombo->addItem(QStringLiteral("Left Stick"), QStringLiteral("left"));
    m_settingsStickCombo->addItem(QStringLiteral("Both Sticks"), QStringLiteral("both"));
    m_settingsStickCombo->addItem(QStringLiteral("Off"), QStringLiteral("off"));
    constrainComboBox(m_settingsStickCombo, 10);
    connect(m_settingsStickCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.scrollStick = m_settingsStickCombo->currentData().toString();
        scheduleConfigSave(true);
    });

    m_settingsDpadCombo = new QComboBox(card);
    m_settingsDpadCombo->addItem(QStringLiteral("Smooth Scroll"), QStringLiteral("smooth"));
    m_settingsDpadCombo->addItem(QStringLiteral("Page Step"), QStringLiteral("page"));
    m_settingsDpadCombo->addItem(QStringLiteral("Off"), QStringLiteral("off"));
    constrainComboBox(m_settingsDpadCombo, 10);
    connect(m_settingsDpadCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.dpadScrollMode = m_settingsDpadCombo->currentData().toString();
        scheduleConfigSave(true);
    });

    m_settingsPageDpadCombo = new QComboBox(card);
    m_settingsPageDpadCombo->addItem(QStringLiteral("Left / Right = Pages"), QStringLiteral("lr_only"));
    m_settingsPageDpadCombo->addItem(QStringLiteral("Left / Right = Pages · Up / Down = Pan"), QStringLiteral("lr_ud_pan"));
    m_settingsPageDpadCombo->addItem(QStringLiteral("Off"), QStringLiteral("off"));
    constrainComboBox(m_settingsPageDpadCombo, 10);
    connect(m_settingsPageDpadCombo, &QComboBox::currentIndexChanged, this, [this]() {
        if (m_syncingUi) return;
        m_cfg.pageDpadMode = m_settingsPageDpadCombo->currentData().toString();
        scheduleConfigSave(true);
    });

    m_settingsSpeedSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
    m_settingsSpeedSlider->setRange(1, 10);
    m_settingsSpeedSlider->setMinimumHeight(44);
    m_settingsSpeedLabel = new QLabel(card);
    m_settingsSpeedLabel->setMinimumWidth(52);
    m_settingsSpeedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_settingsSpeedSlider, &QSlider::valueChanged, this, [this](int val) {
        if (m_syncingUi) return;
        m_cfg.scrollSpeed = val;
        m_settingsSpeedLabel->setText(QStringLiteral("%1 / 10").arg(val));
        if (m_readerSpeedSlider && !m_readerSpeedSlider->isSliderDown()) {
            QSignalBlocker b(m_readerSpeedSlider);
            m_readerSpeedSlider->setValue(val);
        }
        if (m_readerSpeedLabel)
            m_readerSpeedLabel->setText(QStringLiteral("%1 / 10").arg(val));
        if (m_stageWin) m_stageWin->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
        if (!m_settingsSpeedSlider->isSliderDown())
            scheduleConfigSave(true);
    });
    connect(m_settingsSpeedSlider, &QSlider::sliderReleased, this, [this]() {
        scheduleConfigSave(true);
    });

    m_settingsAccelSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
    m_settingsAccelSlider->setRange(0, 100);
    m_settingsAccelSlider->setMinimumHeight(44);
    m_settingsAccelLabel = new QLabel(card);
    m_settingsAccelLabel->setMinimumWidth(52);
    m_settingsAccelLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_settingsAccelSlider, &QSlider::valueChanged, this, [this](int val) {
        if (m_syncingUi) return;
        m_cfg.stickAcceleration = val;
        m_settingsAccelLabel->setText(QStringLiteral("%1%").arg(val));
        if (m_readerAccelSlider && !m_readerAccelSlider->isSliderDown()) {
            QSignalBlocker b(m_readerAccelSlider);
            m_readerAccelSlider->setValue(val);
        }
        if (m_readerAccelLabel)
            m_readerAccelLabel->setText(QStringLiteral("%1%").arg(val));
        if (m_stageWin) m_stageWin->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
        if (!m_settingsAccelSlider->isSliderDown())
            scheduleConfigSave(true);
    });
    connect(m_settingsAccelSlider, &QSlider::sliderReleased, this, [this]() {
        scheduleConfigSave(true);
    });

    auto *tpRow = new QHBoxLayout();
    tpRow->setSpacing(6);
    m_settingsTpAccelDecBtn = new QPushButton(QStringLiteral("-"), card);
    m_settingsTpAccelDecBtn->setMinimumSize(44, 44);
    m_settingsTpAccelDecBtn->setMaximumWidth(48);
    m_settingsTpAccelSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
    m_settingsTpAccelSlider->setRange(0, 100);
    m_settingsTpAccelSlider->setMinimumHeight(44);
    m_settingsTpAccelIncBtn = new QPushButton(QStringLiteral("+"), card);
    m_settingsTpAccelIncBtn->setMinimumSize(44, 44);
    m_settingsTpAccelIncBtn->setMaximumWidth(48);
    m_settingsTpAccelLabel = new QLabel(card);
    m_settingsTpAccelLabel->setMinimumWidth(52);
    m_settingsTpAccelLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(m_settingsTpAccelDecBtn, &QPushButton::clicked, this, [this]() {
        setTrackpadAccelValue(m_cfg.trackpadAccel - 5, true);
    });
    connect(m_settingsTpAccelIncBtn, &QPushButton::clicked, this, [this]() {
        setTrackpadAccelValue(m_cfg.trackpadAccel + 5, true);
    });
    connect(m_settingsTpAccelSlider, &QSlider::valueChanged, this, [this](int val) {
        if (m_syncingUi) return;
        setTrackpadAccelValue(val, !m_settingsTpAccelSlider->isSliderDown());
    });
    connect(m_settingsTpAccelSlider, &QSlider::sliderReleased, this, [this]() {
        scheduleConfigSave(true);
    });
    tpRow->addWidget(m_settingsTpAccelDecBtn);
    tpRow->addWidget(m_settingsTpAccelSlider, 1);
    tpRow->addWidget(m_settingsTpAccelIncBtn);

    m_mirrorTopChk = new DuoToggleCheckBox(QStringLiteral("Mirror typing to top screen"), card);
    connect(m_mirrorTopChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.mirrorTopOnKeyboard = on;
        scheduleConfigSave(true);
        syncOskMirror();
    });

    int r = 0;
    grid->addWidget(new QLabel(QStringLiteral("Trackpad Side"), card), r, 0);
    grid->addWidget(m_settingsTrackpadSideCombo, r++, 1, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("Trackpad Accel"), card), r, 0);
    grid->addLayout(tpRow, r, 1);
    grid->addWidget(m_settingsTpAccelLabel, r++, 2);
    grid->addWidget(new QLabel(QStringLiteral("Scroll Speed"), card), r, 0);
    grid->addWidget(m_settingsSpeedSlider, r, 1);
    grid->addWidget(m_settingsSpeedLabel, r++, 2);
    grid->addWidget(new QLabel(QStringLiteral("Stick Accel"), card), r, 0);
    grid->addWidget(m_settingsAccelSlider, r, 1);
    grid->addWidget(m_settingsAccelLabel, r++, 2);
    grid->addWidget(new QLabel(QStringLiteral("Analog Stick"), card), r, 0);
    grid->addWidget(m_settingsStickCombo, r++, 1, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("Scroll D-Pad"), card), r, 0);
    grid->addWidget(m_settingsDpadCombo, r++, 1, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("Page D-Pad"), card), r, 0);
    grid->addWidget(m_settingsPageDpadCombo, r++, 1, 1, 2);
    grid->addWidget(m_mirrorTopChk, r++, 0, 1, 3);

    lay->addWidget(card);
    lay->addStretch(1);
    scroll->setWidget(page);
    return scroll;
}

QWidget *MangaDeckWindow::createBackupSettingsPage(QWidget *parent) {
    auto *scroll = new QScrollArea(parent);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);
    applyBrightVerticalScrollbar(scroll);

    auto *page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("ScrollContent"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(4, 4, 6, 4);
    lay->setSpacing(10);

    auto *card = new QFrame(page);
    card->setObjectName(QStringLiteral("CardFrame"));
    auto *cLay = new QVBoxLayout(card);
    cLay->setContentsMargins(14, 12, 14, 12);
    cLay->setSpacing(10);

    m_allowSslChk = new DuoToggleCheckBox(QStringLiteral("Allow self-signed HTTPS certificates"), card);
    connect(m_allowSslChk, &QCheckBox::toggled, this, [this](bool on) {
        if (m_syncingUi) return;
        m_cfg.allowSelfSignedSsl = on;
        if (m_client) m_client->setAllowSelfSignedSsl(on);
        if (m_suwayomi) m_suwayomi->setAllowSelfSignedSsl(on);
        if (m_mangayomi) m_mangayomi->setAllowSelfSignedSsl(on);
        scheduleConfigSave(true);
    });
    cLay->addWidget(m_allowSslChk);

    auto *bakRow = new QHBoxLayout();
    bakRow->setSpacing(8);
    m_exportBackupBtn = new QPushButton(QStringLiteral("Export Backup"), card);
    m_exportBackupBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_exportBackupBtn->setMinimumHeight(44);
    connect(m_exportBackupBtn, &QPushButton::clicked, this, [this]() {
        saveConfigImmediate();
        QString err;
        const QString path = KavitaConfigStore::defaultBackupPath();
        const bool ok = KavitaConfigStore::exportBackupJson(path, &err);
        if (m_backupStatusLabel) {
            m_backupStatusLabel->setText(ok ? QStringLiteral("Backup exported to %1").arg(path)
                                            : QStringLiteral("Export failed: %1").arg(err));
        }
    });

    m_importBackupBtn = new QPushButton(QStringLiteral("Restore Backup"), card);
    m_importBackupBtn->setMinimumHeight(44);
    connect(m_importBackupBtn, &QPushButton::clicked, this, [this]() {
        QString err;
        const QString path = KavitaConfigStore::defaultBackupPath();
        const bool ok = KavitaConfigStore::importBackupJson(path, &err);
        if (ok) {
            m_cfg = KavitaConfigStore::load();
            m_mangaHealthMap = KavitaConfigStore::loadMangaHealthMap();
            m_seriesMetaMap = KavitaConfigStore::loadSeriesMetaMap();
            if (m_client) m_client->setConfig(m_cfg);
            rebuildLibrarySwitcherBar();
            refreshLibraryManagerList();
            refreshTagsUi();
            syncReaderControlState();
            loadActiveLibraryContents();
            if (m_backupStatusLabel)
                m_backupStatusLabel->setText(QStringLiteral("Backup restored from %1").arg(path));
        } else if (m_backupStatusLabel) {
            m_backupStatusLabel->setText(QStringLiteral("Restore failed: %1").arg(err));
        }
    });
    bakRow->addWidget(m_exportBackupBtn, 1);
    bakRow->addWidget(m_importBackupBtn, 1);
    cLay->addLayout(bakRow);

    auto *maintRow = new QHBoxLayout();
    maintRow->setSpacing(8);
    m_clearCacheBtn = new QPushButton(QStringLiteral("Clear Image Cache"), card);
    m_clearCacheBtn->setMinimumHeight(42);
    connect(m_clearCacheBtn, &QPushButton::clicked, this, [this]() {
        if (m_client) m_client->clearCaches();
        m_coverCache.clear();
        if (m_backupStatusLabel)
            m_backupStatusLabel->setText(QStringLiteral("Image cache cleared."));
    });

    m_signOutBtn = new QPushButton(QStringLiteral("Sign Out Server"), card);
    m_signOutBtn->setObjectName(QStringLiteral("DangerButton"));
    m_signOutBtn->setMinimumHeight(42);
    connect(m_signOutBtn, &QPushButton::clicked, this, [this]() {
        if (m_stageWin)
            m_stageWin->closeChapter();
        m_cfg.token.clear();
        m_cfg.apiKey.clear();
        m_cfg.opdsUrl.clear();
        for (auto &lib : m_cfg.libraries) {
            if (lib.type == MangaLibraryType::Kavita || lib.type == MangaLibraryType::Suwayomi) {
                lib.token.clear();
                lib.apiKey.clear();
                lib.password.clear();
            }
        }
        saveConfigImmediate();
        if (m_client)
            m_client->setConfig(m_cfg);
        m_detailChapters.clear();
        m_allLibrarySeries.clear();
        m_filteredLibrarySeries.clear();
        updateReaderTabVisibility();
        if (m_backupStatusLabel)
            m_backupStatusLabel->setText(QStringLiteral("Signed out of server credentials."));
        // Never trap extension/local users on Kavita Login; only stay in Settings or switch if Kavita active
        const auto *active = m_cfg.activeLibrary();
        if (active && (active->type == MangaLibraryType::Kavita || active->type == MangaLibraryType::Suwayomi)) {
            if (m_settingsAcctLabel)
                m_settingsAcctLabel->setText(QStringLiteral("Signed out — sign in via Settings → Libraries"));
        }
    });
    maintRow->addWidget(m_clearCacheBtn, 1);
    maintRow->addWidget(m_signOutBtn, 1);
    cLay->addLayout(maintRow);

    m_backupStatusLabel = new QLabel(QString(), card);
    m_backupStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_backupStatusLabel);
    cLay->addWidget(m_backupStatusLabel);

    m_settingsAcctLabel = new QLabel(QString(), card);
    m_settingsAcctLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_settingsAcctLabel);
    cLay->addWidget(m_settingsAcctLabel);

    lay->addWidget(card);
    lay->addStretch(1);
    scroll->setWidget(page);
    return scroll;
}

QWidget *MangaDeckWindow::createAboutSettingsPage(QWidget *parent) {
    auto *scroll = new QScrollArea(parent);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);
    applyBrightVerticalScrollbar(scroll);

    auto *page = new QWidget(scroll);
    page->setObjectName(QStringLiteral("ScrollContent"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(4, 4, 6, 4);
    lay->setSpacing(10);

    auto *card = new QFrame(page);
    card->setObjectName(QStringLiteral("CardFrame"));
    auto *cLay = new QVBoxLayout(card);
    cLay->setContentsMargins(14, 10, 14, 10);
    cLay->setSpacing(7);

    auto *hdrRow = new QHBoxLayout();
    hdrRow->setSpacing(10);
    auto *iconLbl = new QLabel(card);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(40, duoshared::AppId::DuoManga));
    auto *titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    auto *nameLbl = new QLabel(QStringLiteral("DuoManga"), card);
    nameLbl->setObjectName(QStringLiteral("PageTitle"));
    auto *verLbl = new QLabel(QStringLiteral("Version %1 (v4 Parity)").arg(QStringLiteral(DUOMANGA_VERSION)), card);
    verLbl->setObjectName(QStringLiteral("AccentText"));
    titleCol->addWidget(nameLbl);
    titleCol->addWidget(verLbl);
    hdrRow->addWidget(iconLbl);
    hdrRow->addLayout(titleCol, 1);
    cLay->addLayout(hdrRow);

    auto *summaryLbl = new QLabel(
        QStringLiteral("Dual-screen manga and comic reader supporting extension sources, Suwayomi, Kavita, and local CBZ folders."),
        card);
    summaryLbl->setObjectName(QStringLiteral("SecondaryText"));
    summaryLbl->setWordWrap(true);
    cLay->addWidget(summaryLbl);

    auto *techHdr = new QLabel(QStringLiteral("Technical Details"), card);
    techHdr->setObjectName(QStringLiteral("SectionHeading"));
    cLay->addWidget(techHdr);

    auto *form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setSpacing(5);
    auto addDetail = [&](const QString &k, const QString &v) -> QLabel * {
        auto *keyLbl = new QLabel(k, card);
        keyLbl->setTextFormat(Qt::PlainText);
        auto *val = new QLabel(v, card);
        val->setObjectName(QStringLiteral("SecondaryText"));
        val->setWordWrap(true);
        form->addRow(keyLbl, val);
        return val;
    };
    addDetail(QStringLiteral("Architecture"), QStringLiteral("Native C++20 · Qt6 (Zero-Electron)"));
    addDetail(QStringLiteral("GPU Renderer"),
              QStringLiteral("OpenGL ES 3.0 PBO async uploads · GL_R8 grayscale fast path · Adreno 610 trilinear mipmaps + 4-tap RGSS anti-moiré"));
    addDetail(QStringLiteral("Panel & Loupe"),
              QStringLiteral("Pure-C++ connected-component Guided Panel Flow (<10 ms) · Live 2.5× Speech-Bubble Loupe · GPU Auto-Crop & Spread Split"));
    addDetail(QStringLiteral("Storage & Sync"),
              QStringLiteral("Standard .cbz chapter packs · SQLite WAL index · Coalescing async persistence · 0600 credentials"));
    addDetail(QStringLiteral("Extension Engine"),
              QStringLiteral("Embedded QuickJS-NG + Native C++20 HTML5 DOM · Suwayomi GraphQL · Kavita REST & OPDS-PSE · Local CBZ"));
    const QString screenDesc = m_screenSummary.isEmpty()
                                   ? duoshared::DuoScreenRouter::detectScreens().summary
                                   : m_screenSummary;
    m_aboutScreenLabel = addDetail(QStringLiteral("Displays"), screenDesc);
    cLay->addLayout(form);

    lay->addWidget(card);
    lay->addStretch(1);
    scroll->setWidget(page);
    return scroll;
}

// ---------------------------------------------------------------------------
// Navigation, Dual-Screen Visual Browser Stage Sync & Library Management
// ---------------------------------------------------------------------------

void MangaDeckWindow::switchTab(int tabIdx) {
    if (!m_tabStack)
        return;
    const int clamped = std::clamp(tabIdx, static_cast<int>(TabReader), static_cast<int>(TabSettings));
    if (clamped == TabReader && (!m_stageWin || !m_stageWin->hasActiveChapter()))
        return;
    if (clamped != TabReader)
        setDeckSleep(false);
    m_tabStack->setCurrentIndex(clamped);
    if (m_headerBar)
        m_headerBar->setActiveTab(clamped);

    if (clamped == TabReader) {
        if (m_stageWin)
            m_stageWin->showActiveReaderIfOpen();
        updateReaderMetricsUi();
        resetReaderIdleTimer();
    } else {
        if (m_readerIdleTimer)
            m_readerIdleTimer->stop();
        if (clamped == TabDiscover) {
            const QString extLibId = currentExtensionLibraryId();
            if (!extLibId.isEmpty() && extLibId != m_activeExtLibId) {
                m_activeExtLibId = extLibId;
                m_activeExtType = currentExtensionLibraryType();
                if (m_activeExtType == MangaLibraryType::MangayomiJs)
                    refreshJsInstalledSources();
                else if (const auto *lib = m_cfg.findLibrary(extLibId)) {
                    m_suwayomi->setProfile(*lib);
                    m_suwayomi->fetchSources();
                }
            }
            rebuildDiscoverSourceButtons();
            if (m_discoverMangas.isEmpty() && !m_extSources.isEmpty())
                loadDiscoverFeed(1, false);
        } else if (clamped == TabSettings && m_settingsNavList) {
            if (m_settingsNavList->currentRow() == SettingsSources)
                refreshSourcesRepoCombo();
            else if (m_settingsNavList->currentRow() == SettingsLibraries)
                refreshLibraryManagerList();
            else if (m_settingsNavList->currentRow() == SettingsTags)
                refreshTagsUi();
        }
        syncStageBrowser();
    }
    updateDualScreenListVisibility();
}

void MangaDeckWindow::switchLibrarySubView(int subIdx) {
    if (!m_librarySubStack)
        return;
    const int clamped = std::clamp(subIdx, static_cast<int>(LibSubSeries), static_cast<int>(LibSubDownloads));
    m_librarySubStack->setCurrentIndex(clamped);
    updateDualScreenListVisibility();
    syncStageBrowser();
}

void MangaDeckWindow::openSettingsCategory(int catIdx) {
    switchTab(TabSettings);
    if (m_settingsNavList && catIdx >= 0 && catIdx < m_settingsNavList->count())
        m_settingsNavList->setCurrentRow(catIdx);
}

void MangaDeckWindow::openReaderSubsection(int viewPage) {
    if (!m_readerViewStack)
        return;
    const int clamped = std::clamp(viewPage, static_cast<int>(ReaderViewHome), static_cast<int>(ReaderViewTools));
    m_readerViewStack->setCurrentIndex(clamped);
    if (clamped == ReaderViewLoupe) {
        syncLoupeWidget();
        if (m_loupePanelFlowBtn && m_stageWin)
            m_loupePanelFlowBtn->setChecked(m_stageWin->viewMode() == MangaViewMode::PanelFlow);
    }
}

void MangaDeckWindow::openReaderTools(int toolTab) {
    if (!m_readerViewStack || !m_readerToolsStack)
        return;
    if (toolTab == ReaderToolLoupe) {
        syncLoupeWidget();
        openReaderSubsection(ReaderViewLoupe);
        return;
    }
    m_readerViewStack->setCurrentIndex(ReaderViewTools);
    const int idx = (toolTab >= 0 && toolTab < m_readerToolsStack->count())
                        ? toolTab
                        : m_readerToolsStack->currentIndex();
    m_readerToolsStack->setCurrentIndex(idx);
    if (m_readerSubDisplayBtn) m_readerSubDisplayBtn->setChecked(idx == ReaderToolDisplay);
    if (m_readerSubScrollBtn) m_readerSubScrollBtn->setChecked(idx == ReaderToolScroll);
    if (m_readerSubLoupeBtn) m_readerSubLoupeBtn->setChecked(false);
    if (m_readerSubChaptersBtn) m_readerSubChaptersBtn->setChecked(idx == ReaderToolChapters);
    if (idx == ReaderToolChapters)
        refreshReaderChaptersList();
}

void MangaDeckWindow::updateReaderTabVisibility() {
    if (!m_headerBar)
        return;
    const bool open = (m_stageWin && m_stageWin->hasActiveChapter());
    m_headerBar->setTabVisible(TabReader, open);
    if (!open && m_tabStack && m_tabStack->currentIndex() == TabReader)
        switchTab(TabLibrary);
}

void MangaDeckWindow::updateDualScreenListVisibility() {
    const bool dual = m_lastDualScreen;
    if (m_libShowcaseCard) m_libShowcaseCard->setVisible(dual);
    if (m_libraryLocalList) m_libraryLocalList->setVisible(!dual);
    if (m_detailCard) m_detailCard->setVisible(dual);
    if (m_chaptersLocalList) m_chaptersLocalList->setVisible(!dual);
    if (m_discoverLocalList) m_discoverLocalList->setVisible(!dual);
    if (m_srcDetailCard) m_srcDetailCard->setVisible(dual);
    if (m_srcCatalogLocalList) m_srcCatalogLocalList->setVisible(!dual);
}

QMap<QString, QString> MangaDeckWindow::coverHeadersForSeries(const KavitaSeries &s) const {
    if (s.externalBackend == QLatin1String("suwayomi") && m_suwayomi)
        return m_suwayomi->authHeaders();
    return {};
}

void MangaDeckWindow::syncStageBrowser() {
    if (!m_stageWin || !m_lastDualScreen || !m_tabStack)
        return;
    if (m_rootStack && m_rootStack->currentIndex() != 1)
        return;

    const int curTab = m_tabStack->currentIndex();
    if (curTab == TabReader) {
        m_stageContext = StageBrowserContext::None;
        m_stageWin->showActiveReaderIfOpen();
        return;
    }

    if (curTab == TabLibrary && m_librarySubStack) {
        const int sub = m_librarySubStack->currentIndex();
        if (sub == LibSubSeries) {
            m_stageContext = StageBrowserContext::Library;
            const auto *active = m_cfg.activeLibrary();
            const QString libName = active ? active->name : QStringLiteral("Library");
            const QString kicker = QStringLiteral("LIBRARY · %1").arg(libName);
            QVector<MangaStageListEntry> entries;
            entries.reserve(m_filteredLibrarySeries.size());
            for (const auto &s : std::as_const(m_filteredLibrarySeries)) {
                MangaStageListEntry e;
                e.title = s.favorite ? (QStringLiteral("★ ") + s.displayTitle()) : s.displayTitle();
                const int offCnt = m_client ? m_client->offlineCountForSeries(s.displayTitle()) : 0;
                e.subtitle = formatSeriesSubtitle(s, offCnt);
                e.coverKey = seriesCoverCacheKey(s);
                e.coverUrl = s.coverUrl;
                e.coverHeaders = coverHeadersForSeries(s);
                e.offlineCount = offCnt;
                e.totalChapters = s.totalChapters;
                e.inLibrary = false; // Inside Library view itself, don't clutter every item with ✓ Library
                const auto h = KavitaConfigStore::lookupMangaHealth(m_mangaHealthMap, s);
                if (h.checkedAtEpochMs > 0 && h.broken) {
                    e.broken = true;
                    e.brokenReason = h.reason;
                }
                entries.append(std::move(e));
            }
            const QString title = QStringLiteral("%1 (%2)").arg(libName).arg(entries.size());
            m_stageWin->showLibraryBrowser(
                kicker, title, entries, m_selectedLibraryRow,
                m_libSortRecent ? MangaStageScrollIndexMode::Off : MangaStageScrollIndexMode::Alpha,
                true);
            return;
        }
        if (sub == LibSubChapters) {
            m_stageContext = StageBrowserContext::Chapters;
            QVector<MangaStageListEntry> entries;
            entries.reserve(m_filteredChapterIndices.size());
            int selRow = -1;
            for (int r = 0; r < m_filteredChapterIndices.size(); ++r) {
                const int idx = m_filteredChapterIndices.at(r);
                const auto &ch = m_detailChapters.at(idx);
                if (idx == m_selectedDetailChapterIdx)
                    selRow = r;
                MangaStageListEntry e;
                e.title = formatChapterTitle(ch);
                e.subtitle = formatChapterSubtitle(ch);
                e.offlineCount = ch.isDownloadedOffline ? 1 : 0;
                entries.append(std::move(e));
            }
            const QString title = QStringLiteral("%1 · %2 chapter(s)")
                                      .arg(m_detailSeries.displayTitle())
                                      .arg(entries.size());
            m_stageWin->showLibraryBrowser(
                QStringLiteral("CHAPTERS"), title, entries, selRow,
                MangaStageScrollIndexMode::FuzzyChapter, false);
            return;
        }
        if (sub == LibSubDownloads) {
            m_stageContext = StageBrowserContext::Downloads;
            QVector<MangaStageListEntry> entries;
            entries.reserve(m_offlineChapters.size());
            for (const auto &ch : std::as_const(m_offlineChapters)) {
                MangaStageListEntry e;
                e.title = formatChapterTitle(ch);
                e.subtitle = formatChapterSubtitle(ch);
                e.offlineCount = 1;
                entries.append(std::move(e));
            }
            m_stageWin->showLibraryBrowser(
                QStringLiteral("DOWNLOADS & OFFLINE"),
                QStringLiteral("Offline Archive (%1)").arg(entries.size()),
                entries, m_offlineList ? m_offlineList->currentRow() : 0,
                MangaStageScrollIndexMode::Alpha, false);
            return;
        }
    }

    if (curTab == TabDiscover) {
        m_stageContext = StageBrowserContext::Discover;
        QString srcLabel = QStringLiteral("All Sources");
        if (!m_discoverSourceId.isEmpty()) {
            for (const auto &s : std::as_const(m_extSources)) {
                if (s.id == m_discoverSourceId) {
                    srcLabel = s.name;
                    break;
                }
            }
        }
        const QString modeStr = !m_discoverQuery.isEmpty()
                                    ? QStringLiteral("Search: %1").arg(m_discoverQuery)
                                    : (m_discoverLatest ? QStringLiteral("Latest") : QStringLiteral("Popular"));
        QVector<MangaStageListEntry> entries;
        entries.reserve(m_discoverMangas.size());
        for (const auto &s : std::as_const(m_discoverMangas)) {
            MangaStageListEntry e;
            e.title = s.displayTitle();
            const int offCnt = m_client ? m_client->offlineCountForSeries(s.displayTitle()) : 0;
            e.subtitle = formatSeriesSubtitle(s, offCnt);
            e.coverKey = seriesCoverCacheKey(s);
            e.coverUrl = s.coverUrl;
            e.coverHeaders = coverHeadersForSeries(s);
            e.inLibrary = isSeriesInLibrary(s);
            e.offlineCount = offCnt;
            e.totalChapters = s.totalChapters;
            const auto h = KavitaConfigStore::lookupMangaHealth(m_mangaHealthMap, s);
            if (h.checkedAtEpochMs > 0 && h.broken) {
                e.broken = true;
                e.brokenReason = h.reason;
            }
            entries.append(std::move(e));
        }
        m_stageWin->showLibraryBrowser(
            QStringLiteral("DISCOVER · %1").arg(srcLabel),
            QStringLiteral("%1 (%2)").arg(modeStr).arg(entries.size()),
            entries, m_selectedDiscoverRow,
            MangaStageScrollIndexMode::Off, true);
        return;
    }

    if (curTab == TabSettings && m_settingsNavList && m_settingsNavList->currentRow() == SettingsSources) {
        m_stageContext = StageBrowserContext::Sources;
        QVector<MangaStageListEntry> entries;
        entries.reserve(m_filteredExtCatalog.size());
        for (const auto &ext : std::as_const(m_filteredExtCatalog)) {
            MangaStageListEntry e;
            e.title = ext.name;
            QStringList meta;
            if (!ext.lang.isEmpty()) meta.append(ext.lang.toUpper());
            if (!ext.version.isEmpty()) meta.append(QStringLiteral("v") + ext.version);
            if (ext.hasUpdate) meta.append(QStringLiteral("Update Available"));
            else if (ext.installed) meta.append(QStringLiteral("Installed ✓"));
            e.subtitle = meta.join(QStringLiteral(" · "));
            e.offlineCount = 0;
            entries.append(std::move(e));
        }
        m_stageWin->showLibraryBrowser(
            QStringLiteral("SOURCES & REPOS"),
            QStringLiteral("Available Sources (%1)").arg(entries.size()),
            entries, m_srcCatalogLocalList ? m_srcCatalogLocalList->currentRow() : 0,
            m_srcSortAlpha ? MangaStageScrollIndexMode::Alpha : MangaStageScrollIndexMode::Off,
            false);
        return;
    }

    // Other settings pages keep the active reader or idle showcase cleanly on top screen
    m_stageContext = StageBrowserContext::None;
    m_stageWin->showActiveReaderIfOpen();
}

void MangaDeckWindow::onStageBrowserRowSelected(int row) {
    if (row < 0)
        return;
    switch (m_stageContext) {
    case StageBrowserContext::Library:
        if (row < m_filteredLibrarySeries.size()) {
            m_selectedLibraryRow = row;
            if (m_libraryLocalList) {
                QSignalBlocker b(m_libraryLocalList);
                m_libraryLocalList->setCurrentRow(row);
            }
            updateLibraryShowcaseCard(row);
        }
        break;
    case StageBrowserContext::Chapters:
        if (row < m_filteredChapterIndices.size()) {
            m_selectedDetailChapterIdx = m_filteredChapterIndices.at(row);
            if (m_chaptersLocalList) {
                QSignalBlocker b(m_chaptersLocalList);
                m_chaptersLocalList->setCurrentRow(row);
            }
        }
        break;
    case StageBrowserContext::Downloads:
        if (m_offlineList && row < m_offlineList->count()) {
            QSignalBlocker b(m_offlineList);
            m_offlineList->setCurrentRow(row);
        }
        break;
    case StageBrowserContext::Discover:
        if (row < m_discoverMangas.size()) {
            m_selectedDiscoverRow = row;
            if (m_discoverLocalList) {
                QSignalBlocker b(m_discoverLocalList);
                m_discoverLocalList->setCurrentRow(row);
            }
            updateDiscoverPreviewCard(row);
        }
        break;
    case StageBrowserContext::Sources:
        if (row < m_filteredExtCatalog.size()) {
            if (m_srcCatalogLocalList) {
                QSignalBlocker b(m_srcCatalogLocalList);
                m_srcCatalogLocalList->setCurrentRow(row);
            }
            updateSelectedSourceCard(row);
        }
        break;
    case StageBrowserContext::None:
        break;
    }
}

void MangaDeckWindow::onStageBrowserRowActivated(int row) {
    onStageBrowserRowSelected(row);
    switch (m_stageContext) {
    case StageBrowserContext::Library:
        if (row >= 0 && row < m_filteredLibrarySeries.size())
            openSeriesDetail(m_filteredLibrarySeries.at(row), TabLibrary);
        break;
    case StageBrowserContext::Chapters:
        if (row >= 0 && row < m_filteredChapterIndices.size())
            openDetailChapterAt(m_filteredChapterIndices.at(row), -1);
        break;
    case StageBrowserContext::Downloads:
        if (row >= 0 && row < m_offlineChapters.size()) {
            m_readingChapters = m_offlineChapters;
            m_readingChapterRow = row;
            m_readingExternal = false;
            m_readingSeries = KavitaSeries{};
            m_readingSeries.name = m_offlineChapters.at(row).seriesTitle;
            openReadingChapterAt(row, -1);
        }
        break;
    case StageBrowserContext::Discover:
        if (row >= 0 && row < m_discoverMangas.size())
            openSeriesDetail(m_discoverMangas.at(row), TabDiscover);
        break;
    case StageBrowserContext::Sources:
        activateSourceCatalogRow(row);
        break;
    case StageBrowserContext::None:
        break;
    }
}

void MangaDeckWindow::onStageBrowserContextMenu(int row, const QPoint &globalPos) {
    onStageBrowserRowSelected(row);
    if (m_stageContext == StageBrowserContext::Library && row >= 0 && row < m_filteredLibrarySeries.size()) {
        showSeriesContextMenu(m_filteredLibrarySeries.at(row), false, globalPos);
    } else if (m_stageContext == StageBrowserContext::Discover && row >= 0 && row < m_discoverMangas.size()) {
        showSeriesContextMenu(m_discoverMangas.at(row), true, globalPos);
    } else if (m_stageContext == StageBrowserContext::Chapters && row >= 0 && row < m_filteredChapterIndices.size()) {
        showChapterContextMenu(m_filteredChapterIndices.at(row), globalPos);
    }
}

// ---------------------------------------------------------------------------
// Multi-Library Profiles & Startup Self-Heal (Zero Cold-Launch Login Flash!)
// ---------------------------------------------------------------------------

void MangaDeckWindow::ensureDefaultLibraryAndEnter() {
    if (!m_cfg.hasAnyLibrary()) {
        MangaLibraryProfile p;
        p.id = QStringLiteral("lib_manga_js_default");
        p.name = QStringLiteral("Manga Extensions");
        p.type = MangaLibraryType::MangayomiJs;
        m_cfg.libraries.append(p);
        m_cfg.activeLibraryId = p.id;
        saveConfigImmediate();
    } else if (m_cfg.libraries.isEmpty() && m_cfg.hasSession()) {
        upsertKavitaLibraryProfile();
    }

    if (m_rootStack)
        m_rootStack->setCurrentIndex(1);

    rebuildLibrarySwitcherBar();
    refreshLibraryManagerList();
    updateActiveLibraryHeaderLabel();
    switchTab(TabLibrary);

    if (const auto *active = m_cfg.activeLibrary())
        activateLibraryProfile(active->id);
}

void MangaDeckWindow::autoConnectSavedSession() {
    ensureDefaultLibraryAndEnter();
}

QString MangaDeckWindow::activeLibraryIdSafe() const {
    if (const auto *active = m_cfg.activeLibrary())
        return active->id;
    return {};
}

QString MangaDeckWindow::currentExtensionLibraryId() const {
    if (const auto *active = m_cfg.activeLibrary()) {
        if (active->type == MangaLibraryType::MangayomiJs || active->type == MangaLibraryType::Suwayomi)
            return active->id;
    }
    for (const auto &lib : m_cfg.libraries) {
        if (lib.type == MangaLibraryType::MangayomiJs || lib.type == MangaLibraryType::Suwayomi)
            return lib.id;
    }
    return {};
}

MangaLibraryType MangaDeckWindow::currentExtensionLibraryType() const {
    const QString id = currentExtensionLibraryId();
    if (const auto *lib = m_cfg.findLibrary(id))
        return lib->type;
    return MangaLibraryType::MangayomiJs;
}

QString MangaDeckWindow::addLibraryProfile(const MangaLibraryProfile &profile, bool activate) {
    MangaLibraryProfile copy = profile;
    if (copy.id.trimmed().isEmpty())
        copy.id = makeLibraryId(copy.name.isEmpty() ? mangaLibraryTypeLabel(copy.type) : copy.name);
    if (copy.name.trimmed().isEmpty())
        copy.name = mangaLibraryTypeLabel(copy.type);
    m_cfg.libraries.append(copy);
    if (activate || m_cfg.activeLibraryId.isEmpty())
        m_cfg.activeLibraryId = copy.id;
    saveConfigImmediate();
    rebuildLibrarySwitcherBar();
    refreshLibraryManagerList();
    updateActiveLibraryHeaderLabel();
    if (activate)
        activateLibraryProfile(copy.id);
    return copy.id;
}

bool MangaDeckWindow::removeLibraryProfile(const QString &libraryId) {
    int idx = -1;
    for (int i = 0; i < m_cfg.libraries.size(); ++i) {
        if (m_cfg.libraries.at(i).id == libraryId) {
            idx = i;
            break;
        }
    }
    if (idx < 0)
        return false;
    m_cfg.libraries.removeAt(idx);
    if (m_cfg.libraries.isEmpty()) {
        MangaLibraryProfile def;
        def.id = QStringLiteral("lib_manga_js_default");
        def.name = QStringLiteral("Manga Extensions");
        def.type = MangaLibraryType::MangayomiJs;
        m_cfg.libraries.append(def);
    }
    if (m_cfg.activeLibraryId == libraryId)
        m_cfg.activeLibraryId = m_cfg.libraries.first().id;
    saveConfigImmediate();
    rebuildLibrarySwitcherBar();
    refreshLibraryManagerList();
    updateActiveLibraryHeaderLabel();
    activateLibraryProfile(m_cfg.activeLibraryId);
    return true;
}

void MangaDeckWindow::upsertKavitaLibraryProfile() {
    for (auto &lib : m_cfg.libraries) {
        if (lib.type == MangaLibraryType::Kavita) {
            lib.serverUrl = m_cfg.serverUrl;
            lib.authMode = m_cfg.authMode;
            lib.opdsUrl = m_cfg.opdsUrl;
            lib.username = m_cfg.username;
            lib.token = m_cfg.token;
            lib.apiKey = m_cfg.apiKey;
            m_cfg.activeLibraryId = lib.id;
            saveConfigImmediate();
            return;
        }
    }
    MangaLibraryProfile p;
    p.id = QStringLiteral("lib_kavita_default");
    p.name = QStringLiteral("Kavita");
    p.type = MangaLibraryType::Kavita;
    p.serverUrl = m_cfg.serverUrl;
    p.authMode = m_cfg.authMode;
    p.opdsUrl = m_cfg.opdsUrl;
    p.username = m_cfg.username;
    p.token = m_cfg.token;
    p.apiKey = m_cfg.apiKey;
    m_cfg.libraries.prepend(p);
    m_cfg.activeLibraryId = p.id;
    saveConfigImmediate();
}

void MangaDeckWindow::rebuildLibrarySwitcherBar() {
    if (!m_librarySwitcherLay || !m_librarySwitcherWrap)
        return;
    while (QLayoutItem *item = m_librarySwitcherLay->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete item;
    }
    // Hide switcher bar cleanly when <= 1 library configured so zero height is wasted!
    if (m_cfg.libraries.size() <= 1) {
        m_librarySwitcherWrap->hide();
        return;
    }
    m_librarySwitcherWrap->show();
    for (const auto &lib : std::as_const(m_cfg.libraries)) {
        QString label = lib.name;
        label.replace(QLatin1Char('&'), QStringLiteral("&&"));
        auto *btn = new QPushButton(label, m_librarySwitcherWrap);
        btn->setCheckable(true);
        btn->setMinimumHeight(34);
        btn->setChecked(lib.id == m_cfg.activeLibraryId);
        const QString id = lib.id;
        connect(btn, &QPushButton::clicked, this, [this, id]() {
            activateLibraryProfile(id);
        });
        m_librarySwitcherLay->addWidget(btn);
    }
    m_librarySwitcherLay->addStretch(1);
}

void MangaDeckWindow::updateActiveLibraryHeaderLabel() {
    if (!m_headerBar)
        return;
    QPushButton *libTab = m_headerBar->tabButton(TabLibrary);
    if (!libTab)
        return;
    QString name;
    if (const auto *active = m_cfg.activeLibrary())
        name = active->name.trimmed();
    if (name.isEmpty()) {
        libTab->setText(QStringLiteral("Library"));
    } else {
        QString safe = name;
        safe.replace(QLatin1Char('&'), QStringLiteral("&&"));
        libTab->setText(QStringLiteral("Library · %1").arg(safe));
    }
    if (m_settingsAcctLabel) {
        if (const auto *active = m_cfg.activeLibrary()) {
            m_settingsAcctLabel->setText(
                QStringLiteral("Active Library: %1 (%2)")
                    .arg(active->name, mangaLibraryTypeLabel(active->type)));
        }
    }
}

void MangaDeckWindow::activateLibraryProfile(const QString &libId) {
    const MangaLibraryProfile *lib = m_cfg.findLibrary(libId);
    if (!lib)
        return;
    m_cfg.activeLibraryId = lib->id;
    scheduleConfigSave(true);
    rebuildLibrarySwitcherBar();
    updateActiveLibraryHeaderLabel();

    m_hasDetailSeries = false;
    m_detailChapters.clear();
    m_filteredChapterIndices.clear();
    m_selectedLibraryRow = -1;
    m_opdsHistory.clear();
    if (m_opdsBackBtn) m_opdsBackBtn->hide();
    if (m_kavitaShelfCombo) m_kavitaShelfCombo->setVisible(lib->type == MangaLibraryType::Kavita && lib->authMode != QLatin1String("opds"));

    if (m_librarySubStack && m_librarySubStack->currentIndex() != LibSubSeries)
        m_librarySubStack->setCurrentIndex(LibSubSeries);

    loadActiveLibraryContents();
}

void MangaDeckWindow::loadActiveLibraryContents() {
    const MangaLibraryProfile *lib = m_cfg.activeLibrary();
    if (!lib)
        return;
    if (m_client)
        m_client->refreshOfflineIndex();

    if (lib->type == MangaLibraryType::Kavita) {
        m_cfg.serverUrl = lib->serverUrl;
        m_cfg.authMode = lib->authMode;
        m_cfg.opdsUrl = lib->opdsUrl;
        m_cfg.username = lib->username;
        m_cfg.token = lib->token;
        m_cfg.apiKey = lib->apiKey;
        if (m_client)
            m_client->setConfig(m_cfg);
        fetchKavitaHome();
        return;
    }

    if (lib->type == MangaLibraryType::LocalCbz) {
        refreshLocalCbzLibrary();
        return;
    }

    // MangayomiJs or Suwayomi
    m_activeExtLibId = lib->id;
    m_activeExtType = lib->type;
    m_extCatalog.clear();
    m_filteredExtCatalog.clear();
    m_extSources.clear();
    m_discoverSourceId.clear();
    m_discoverMangas.clear();
    m_discoverSeenKeys.clear();
    m_discoverPage = 1;

    if (lib->type == MangaLibraryType::MangayomiJs) {
        refreshJsInstalledSources();
        refreshJsSavedLibrary();
        refreshSourcesRepoCombo();
        if (!lib->repoUrls.isEmpty() && m_mangayomi) {
            setLoading(true);
            for (const QString &rUrl : lib->repoUrls)
                m_mangayomi->fetchRepository(lib->id, rUrl);
        }
        rebuildDiscoverSourceButtons();
    } else if (lib->type == MangaLibraryType::Suwayomi) {
        m_suwayomi->setProfile(*lib);
        setLoading(true);
        m_suwayomi->fetchLibraryMangas();
        m_suwayomi->fetchSources();
        m_suwayomi->fetchExtensionRepos();
        m_suwayomi->fetchExtensions();
    }
}

void MangaDeckWindow::fetchKavitaHome() {
    if (!m_client)
        return;
    if (m_cfg.authMode == QLatin1String("opds")) {
        if (!m_cfg.opdsUrl.isEmpty())
            navigateOpds(m_cfg.opdsUrl, false);
        else {
            m_allLibrarySeries.clear();
            applyLibraryFilterAndSort();
        }
        return;
    }
    if (!m_cfg.hasSession()) {
        m_allLibrarySeries.clear();
        applyLibraryFilterAndSort();
        if (m_libShowcaseMeta)
            m_libShowcaseMeta->setText(QStringLiteral("Sign in to your Kavita server in Settings → Libraries."));
        return;
    }
    setLoading(true);
    m_kavitaShelfMode = QStringLiteral("on_deck");
    m_client->fetchLibraries();
    m_client->fetchOnDeck();
}

void MangaDeckWindow::navigateOpds(const QString &url, bool pushHistory) {
    if (!m_client || url.trimmed().isEmpty())
        return;
    if (pushHistory && !m_currentOpdsUrl.isEmpty())
        m_opdsHistory.append(m_currentOpdsUrl);
    m_pendingOpdsUrl = url;
    if (m_opdsBackBtn)
        m_opdsBackBtn->setVisible(!m_opdsHistory.isEmpty());
    setLoading(true);
    m_client->fetchOpdsCatalog(url);
}

void MangaDeckWindow::refreshLocalCbzLibrary() {
    const auto *lib = m_cfg.activeLibrary();
    const QString dir = (lib && !lib->localDir.trimmed().isEmpty()) ? lib->localDir : QString();
    const QString libId = lib ? lib->id : QString();
    m_allLibrarySeries = KavitaConfigStore::scanLocalCbzLibrary(dir, libId);
    applySeriesMetaToList(m_allLibrarySeries);
    applyLibraryFilterAndSort();
}

void MangaDeckWindow::refreshJsSavedLibrary() {
    const QString libId = m_activeExtLibId.isEmpty() ? currentExtensionLibraryId() : m_activeExtLibId;
    if (libId.isEmpty())
        return;
    QVector<KavitaSeries> saved = KavitaConfigStore::loadSavedJsManga(libId);
    applySeriesMetaToList(saved);
    const auto *active = m_cfg.activeLibrary();
    if (active && active->id == libId && active->type == MangaLibraryType::MangayomiJs) {
        m_allLibrarySeries = saved;
        applyLibraryFilterAndSort();
    }
    syncDiscoverLibraryBadges();
}

void MangaDeckWindow::refreshJsInstalledSources() {
    const QString libId = m_activeExtLibId.isEmpty() ? currentExtensionLibraryId() : m_activeExtLibId;
    if (libId.isEmpty())
        return;
    const QVector<MangaExtensionMeta> installed = KavitaConfigStore::loadInstalledJsPlugins(libId);
    m_extSources.clear();
    for (const auto &e : installed) {
        MangaSourceMeta sm;
        sm.id = e.id;
        sm.name = e.name;
        sm.lang = e.lang;
        sm.iconUrl = e.iconUrl;
        sm.supportsLatest = true;
        sm.isSuwayomi = false;
        m_extSources.append(sm);
        // Ensure installed extension appears in catalog even before repo sync completes
        bool found = false;
        for (auto &cur : m_extCatalog) {
            if (cur.id == e.id) {
                cur.installed = true;
                cur.localPath = e.localPath;
                found = true;
                break;
            }
        }
        if (!found)
            m_extCatalog.append(e);
    }
    applySourcesCatalogFilter();
    rebuildDiscoverSourceButtons();
}

void MangaDeckWindow::applySeriesMetaToList(QVector<KavitaSeries> &list) const {
    for (auto &s : list)
        KavitaConfigStore::applySeriesMeta(s, m_seriesMetaMap);
}

void MangaDeckWindow::persistSeriesUserMeta(const KavitaSeries &s) {
    const QString key = s.seriesMetaKey();
    const SeriesUserMeta meta = KavitaConfigStore::extractSeriesMeta(s);
    m_seriesMetaMap.insert(key, meta);
    KavitaConfigStore::upsertSeriesMetaAsync(key, meta);
    if (s.externalBackend == QLatin1String("mangayomi_js") && s.inLibrary) {
        const QString libId = s.externalLibraryId.isEmpty() ? currentExtensionLibraryId() : s.externalLibraryId;
        if (!libId.isEmpty())
            KavitaConfigStore::saveJsMangaAsync(libId, s);
    }
    // Keep in-memory copies synchronized
    for (auto &it : m_allLibrarySeries) {
        if (it.seriesMetaKey() == key) {
            it.favorite = s.favorite;
            it.tags = s.tags;
            it.tagTimestamps = s.tagTimestamps;
            it.lastReadEpochMs = s.lastReadEpochMs;
            it.lastChapterIndex = s.lastChapterIndex;
            it.lastPageRead = s.lastPageRead;
            it.totalChapters = std::max(it.totalChapters, s.totalChapters);
        }
    }
    for (auto &it : m_filteredLibrarySeries) {
        if (it.seriesMetaKey() == key) {
            it.favorite = s.favorite;
            it.tags = s.tags;
            it.tagTimestamps = s.tagTimestamps;
            it.lastReadEpochMs = s.lastReadEpochMs;
            it.lastChapterIndex = s.lastChapterIndex;
            it.lastPageRead = s.lastPageRead;
            it.totalChapters = std::max(it.totalChapters, s.totalChapters);
        }
    }
    if (m_hasDetailSeries && m_detailSeries.seriesMetaKey() == key) {
        m_detailSeries.favorite = s.favorite;
        m_detailSeries.tags = s.tags;
        m_detailSeries.tagTimestamps = s.tagTimestamps;
        m_detailSeries.lastReadEpochMs = s.lastReadEpochMs;
    }
}

void MangaDeckWindow::applyLibraryFilterAndSort() {
    const QString query = m_libSearchEdit ? m_libSearchEdit->text().trimmed().toLower() : QString();
    QVector<KavitaSeries> out;
    out.reserve(m_allLibrarySeries.size());

    for (const auto &s : std::as_const(m_allLibrarySeries)) {
        if (!query.isEmpty()) {
            const bool match = s.displayTitle().toLower().contains(query) ||
                               s.author.toLower().contains(query) ||
                               s.externalSourceName.toLower().contains(query);
            if (!match)
                continue;
        }
        if (m_libFilterMode == 4 && !s.favorite)
            continue;
        if (m_libFilterMode == 1) {
            const bool hasUnread = (s.unreadCount > 0) || (s.pages > 0 && s.pagesRead < s.pages) || (s.pagesRead == 0);
            if (!hasUnread)
                continue;
        }
        if (m_libFilterMode == 2) {
            const int offCnt = m_client ? m_client->offlineCountForSeries(s.displayTitle()) : 0;
            const bool isLocal = (s.externalBackend == QLatin1String("local_cbz"));
            if (offCnt <= 0 && !isLocal)
                continue;
        }
        if (m_libFilterMode == 3 && s.lastReadEpochMs <= 0 && s.pagesRead <= 0)
            continue;
        if (!m_libTagFilter.isEmpty() && !s.hasTag(m_libTagFilter))
            continue;
        out.append(s);
    }

    if (m_libSortRecent) {
        std::sort(out.begin(), out.end(), [](const KavitaSeries &a, const KavitaSeries &b) {
            if (a.lastReadEpochMs != b.lastReadEpochMs)
                return a.lastReadEpochMs > b.lastReadEpochMs;
            return a.displayTitle().compare(b.displayTitle(), Qt::CaseInsensitive) < 0;
        });
    } else {
        std::sort(out.begin(), out.end(), [](const KavitaSeries &a, const KavitaSeries &b) {
            return a.displayTitle().compare(b.displayTitle(), Qt::CaseInsensitive) < 0;
        });
    }

    m_filteredLibrarySeries = std::move(out);

    if (m_libraryLocalList) {
        QSignalBlocker blk(m_libraryLocalList);
        m_libraryLocalList->clear();
        for (const auto &s : std::as_const(m_filteredLibrarySeries)) {
            const int offCnt = m_client ? m_client->offlineCountForSeries(s.displayTitle()) : 0;
            const QString cKey = seriesCoverCacheKey(s);
            QPixmap px = m_coverCache.contains(cKey)
                             ? duoshared::roundedCoverPixmap(m_coverCache.value(cKey), QSize(kListCoverW, kListCoverH), 6)
                             : duoshared::placeholderCoverIcon(QSize(kListCoverW, kListCoverH), 6).pixmap(QSize(kListCoverW, kListCoverH));
            auto *it = new QListWidgetItem(QIcon(px), formatSeriesRowLine(s, offCnt), m_libraryLocalList);
            it->setSizeHint(QSize(0, 74));
            if (m_client && !s.coverUrl.isEmpty() && !m_coverCache.contains(cKey))
                m_client->requestCover(cKey, s.coverUrl, coverHeadersForSeries(s));
        }
    }

    if (m_filteredLibrarySeries.isEmpty()) {
        m_selectedLibraryRow = -1;
    } else {
        m_selectedLibraryRow = std::clamp(m_selectedLibraryRow, 0, static_cast<int>(m_filteredLibrarySeries.size()) - 1);
        if (m_libraryLocalList) {
            QSignalBlocker blk(m_libraryLocalList);
            m_libraryLocalList->setCurrentRow(m_selectedLibraryRow);
        }
    }
    updateLibraryShowcaseCard(m_selectedLibraryRow);
    if (m_tabStack && m_tabStack->currentIndex() == TabLibrary &&
        m_librarySubStack && m_librarySubStack->currentIndex() == LibSubSeries) {
        syncStageBrowser();
    }
}

void MangaDeckWindow::updateLibraryShowcaseCard(int row) {
    if (!m_libShowcaseTitle)
        return;
    const bool valid = (row >= 0 && row < m_filteredLibrarySeries.size());
    if (m_libOpenChaptersBtn) m_libOpenChaptersBtn->setEnabled(valid);
    if (m_libContinueBtn) m_libContinueBtn->setEnabled(valid);
    if (m_libShowcaseDlAllBtn) m_libShowcaseDlAllBtn->setEnabled(valid);
    if (m_libShowcaseTagsBtn) m_libShowcaseTagsBtn->setEnabled(valid);

    if (!valid) {
        m_libShowcaseTitle->setText(QStringLiteral("No Manga in Library"));
        m_libShowcaseMeta->setText(QStringLiteral("Open Discover or Settings → Libraries to add manga."));
        m_libShowcaseSummary->clear();
        m_libShowcaseOfflinePill->setText(QStringLiteral("Offline: 0"));
        m_libShowcaseCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(84, duoshared::AppId::DuoManga));
        if (m_libRemoveBtn) m_libRemoveBtn->setEnabled(false);
        if (m_libShowcaseMigrateBtn) m_libShowcaseMigrateBtn->setEnabled(false);
        return;
    }

    const auto &s = m_filteredLibrarySeries.at(row);
    const bool isExt = (s.externalBackend == QLatin1String("mangayomi_js") || s.externalBackend == QLatin1String("suwayomi"));
    if (m_libRemoveBtn) m_libRemoveBtn->setEnabled(isExt);
    if (m_libShowcaseMigrateBtn) m_libShowcaseMigrateBtn->setEnabled(isExt);

    const int offCnt = (s.externalBackend == QLatin1String("local_cbz"))
                           ? static_cast<int>(s.inlineChapters.size())
                           : (m_client ? m_client->offlineCountForSeries(s.displayTitle()) : 0);
    m_libShowcaseTitle->setText(s.favorite ? (QStringLiteral("★ ") + s.displayTitle()) : s.displayTitle());
    m_libShowcaseMeta->setText(formatSeriesSubtitle(s, offCnt));
    m_libShowcaseSummary->setText(s.summary.isEmpty() ? QStringLiteral("Tap Chapters or double-tap on the top screen to browse chapters.")
                                                    : elideClean(s.summary, 220));
    if (s.totalChapters > 0)
        m_libShowcaseOfflinePill->setText(QStringLiteral("Offline: %1/%2").arg(offCnt).arg(s.totalChapters));
    else
        m_libShowcaseOfflinePill->setText(QStringLiteral("Offline: %1 ch").arg(offCnt));

    const QString cKey = seriesCoverCacheKey(s);
    if (m_coverCache.contains(cKey)) {
        m_libShowcaseCover->setPixmap(duoshared::roundedCoverPixmap(m_coverCache.value(cKey), QSize(108, 156), 10));
    } else {
        m_libShowcaseCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(84, duoshared::AppId::DuoManga));
        if (m_client && !s.coverUrl.isEmpty())
            m_client->requestCover(cKey, s.coverUrl, coverHeadersForSeries(s));
    }
}

// ---------------------------------------------------------------------------
// Unified Series Detail & Chapters Action Deck
// ---------------------------------------------------------------------------

void MangaDeckWindow::openSeriesDetail(const KavitaSeries &series, int returnTab) {
    if (series.isOpdsSubsection && !series.opdsHref.isEmpty()) {
        navigateOpds(series.opdsHref, true);
        return;
    }

    m_detailSeries = series;
    KavitaConfigStore::applySeriesMeta(m_detailSeries, m_seriesMetaMap);
    m_detailSeries.inLibrary = isSeriesInLibrary(m_detailSeries) || series.inLibrary;
    m_hasDetailSeries = true;
    m_detailReturnTab = returnTab;
    m_detailChapters.clear();
    m_filteredChapterIndices.clear();
    m_selectedDetailChapterIdx = -1;
    if (m_chSearchEdit)
        m_chSearchEdit->clear();

    if (m_tabStack && m_tabStack->currentIndex() != TabLibrary)
        switchTab(TabLibrary);
    switchLibrarySubView(LibSubChapters);
    updateDetailCardUi();

    if (!series.inlineChapters.isEmpty()) {
        m_detailChapters = series.inlineChapters;
        if (m_client) {
            m_client->refreshOfflineIndex();
            for (auto &ch : m_detailChapters) {
                if (m_client->isChapterOffline(ch.uniqueKey()))
                    ch.isDownloadedOffline = true;
            }
        }
        applyChaptersFilterAndSort();
        updateDetailCardUi();
        return;
    }

    if (series.externalBackend == QLatin1String("mangayomi_js")) {
        const QString libId = series.externalLibraryId.isEmpty() ? currentExtensionLibraryId() : series.externalLibraryId;
        setLoading(true);
        m_mangayomi->fetchMangaDetail(libId, series.externalSourceId, series.externalUrl);
    } else if (series.externalBackend == QLatin1String("suwayomi")) {
        setLoading(true);
        m_suwayomi->fetchMangaDetailAndChapters(series.suwayomiMangaId);
    } else if (m_client && series.id > 0) {
        setLoading(true);
        m_client->fetchSeriesVolumes(series.id, series.displayTitle(), series.format);
    }
}

void MangaDeckWindow::updateDetailCardUi() {
    if (!m_hasDetailSeries)
        return;
    const auto &s = m_detailSeries;
    const bool isExt = (s.externalBackend == QLatin1String("mangayomi_js") || s.externalBackend == QLatin1String("suwayomi"));
    if (m_detailTitleLabel)
        m_detailTitleLabel->setText(s.favorite ? (QStringLiteral("★ ") + s.displayTitle()) : s.displayTitle());
    if (m_detailMigrateBtn)
        m_detailMigrateBtn->setVisible(isExt);
    if (m_detailToggleLibBtn) {
        m_detailToggleLibBtn->setVisible(isExt);
        m_detailToggleLibBtn->setText(s.inLibrary ? QStringLiteral("✓ Library") : QStringLiteral("+ Library"));
    }
    const int offCnt = m_client ? m_client->offlineCountForSeries(s.displayTitle()) : 0;
    QStringList meta;
    if (!s.externalSourceName.isEmpty()) meta.append(s.externalSourceName);
    else if (!s.libraryName.isEmpty()) meta.append(s.libraryName);
    if (!s.author.isEmpty()) meta.append(s.author);
    if (!s.status.isEmpty()) meta.append(s.status);
    meta.append(QStringLiteral("%1 chapter(s)").arg(m_detailChapters.size()));
    if (offCnt > 0) meta.append(QStringLiteral("%1 offline").arg(offCnt));
    if (!s.tags.isEmpty()) meta.append(QStringLiteral("Tags: ") + s.tags.join(QStringLiteral(", ")));
    if (m_detailMetaLabel)
        m_detailMetaLabel->setText(meta.join(QStringLiteral(" · ")));
    if (m_detailSummaryLabel)
        m_detailSummaryLabel->setText(elideClean(s.summary, 220));
    if (m_detailReadBtn) {
        m_detailReadBtn->setEnabled(!m_detailChapters.isEmpty());
        m_detailReadBtn->setText(m_detailChapters.isEmpty() ? QStringLiteral("Loading...") : QStringLiteral("▶ Read Chapter"));
    }
    if (m_detailDlAllBtn)
        m_detailDlAllBtn->setEnabled(!m_detailChapters.isEmpty() && s.externalBackend != QLatin1String("local_cbz"));
    if (m_detailDelCacheBtn)
        m_detailDelCacheBtn->setEnabled(offCnt > 0 && s.externalBackend != QLatin1String("local_cbz"));

    const QString cKey = seriesCoverCacheKey(s);
    if (m_coverCache.contains(cKey)) {
        m_detailCoverLabel->setPixmap(duoshared::roundedCoverPixmap(m_coverCache.value(cKey), QSize(88, 126), 8));
    } else {
        m_detailCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(68, duoshared::AppId::DuoManga));
        if (m_client && !s.coverUrl.isEmpty())
            m_client->requestCover(cKey, s.coverUrl, coverHeadersForSeries(s));
    }
}

void MangaDeckWindow::applyChaptersFilterAndSort() {
    const QString q = m_chSearchEdit ? m_chSearchEdit->text().trimmed().toLower() : QString();
    m_filteredChapterIndices.clear();
    m_filteredChapterIndices.reserve(m_detailChapters.size());

    for (int i = 0; i < m_detailChapters.size(); ++i) {
        const auto &ch = m_detailChapters.at(i);
        if (m_chFilterMode == 1 && ch.pages > 0 && ch.pagesRead >= ch.pages)
            continue;
        if (m_chFilterMode == 2 && !ch.isDownloadedOffline)
            continue;
        if (!q.isEmpty() && !ch.displayTitle().toLower().contains(q) && !ch.number.toLower().contains(q))
            continue;
        m_filteredChapterIndices.append(i);
    }

    if (m_chSortNewest)
        std::reverse(m_filteredChapterIndices.begin(), m_filteredChapterIndices.end());

    if (m_chaptersLocalList) {
        QSignalBlocker blk(m_chaptersLocalList);
        m_chaptersLocalList->clear();
        for (int idx : std::as_const(m_filteredChapterIndices)) {
            const auto &ch = m_detailChapters.at(idx);
            const QString line = formatChapterTitle(ch) + QLatin1Char('\n') + formatChapterSubtitle(ch);
            auto *it = new QListWidgetItem(line, m_chaptersLocalList);
            it->setSizeHint(QSize(0, 62));
            if (ch.isDownloadedOffline)
                it->setForeground(QColor(52, 211, 153));
        }
    }

    if (!m_filteredChapterIndices.isEmpty()) {
        if (m_selectedDetailChapterIdx < 0 || !m_filteredChapterIndices.contains(m_selectedDetailChapterIdx))
            m_selectedDetailChapterIdx = m_filteredChapterIndices.first();
        const int visRow = m_filteredChapterIndices.indexOf(m_selectedDetailChapterIdx);
        if (m_chaptersLocalList && visRow >= 0) {
            QSignalBlocker blk(m_chaptersLocalList);
            m_chaptersLocalList->setCurrentRow(visRow);
        }
    } else {
        m_selectedDetailChapterIdx = -1;
    }

    if (m_tabStack && m_tabStack->currentIndex() == TabLibrary &&
        m_librarySubStack && m_librarySubStack->currentIndex() == LibSubChapters) {
        syncStageBrowser();
    }
}

void MangaDeckWindow::openDetailChapterAt(int detailChIdx, int startPage) {
    if (detailChIdx < 0 || detailChIdx >= m_detailChapters.size())
        return;
    m_readingSeries = m_detailSeries;
    m_readingChapters = m_detailChapters;
    m_readingSeries.lastReadEpochMs = QDateTime::currentMSecsSinceEpoch();
    m_readingSeries.lastChapterIndex = detailChIdx;
    m_readingSeries.totalChapters = m_detailChapters.size();
    persistSeriesUserMeta(m_readingSeries);

    m_readingExternal = (m_detailSeries.externalBackend == QLatin1String("mangayomi_js") ||
                         m_detailSeries.externalBackend == QLatin1String("suwayomi"));
    openReadingChapterAt(detailChIdx, startPage);
}

void MangaDeckWindow::openReadingChapterAt(int readingRow, int startPage) {
    if (readingRow < 0 || readingRow >= m_readingChapters.size() || !m_stageWin)
        return;
    m_readingChapterRow = readingRow;
    const KavitaChapter &ch = m_readingChapters.at(readingRow);

    if ((ch.externalBackend == QLatin1String("mangayomi_js") || ch.externalBackend == QLatin1String("suwayomi")) &&
        !ch.isDownloadedOffline && ch.externalPageUrls.isEmpty()) {
        requestExternalChapterPages(ch, readingRow, QStringLiteral("open"), startPage);
        return;
    }

    m_readingSessionTimer.restart();
    m_sessionPagesTurned = 0;
    m_lastSessionPage = -1;
    m_stageWin->openChapter(ch, startPage);
    updateReaderTabVisibility();
    switchTab(TabReader);
    openReaderSubsection(ReaderViewHome);
    updateReaderMetricsUi();
}

void MangaDeckWindow::requestExternalChapterPages(const KavitaChapter &ch, int readingRow, const QString &action, int startPage) {
    const QString tag = QStringLiteral("%1:%2").arg(action).arg(readingRow);
    if (action == QLatin1String("open") || action == QLatin1String("download")) {
        m_pendingExternalOpenRow = readingRow;
        m_pendingExternalStartPage = startPage;
        m_pendingExternalAction = action;
        setLoading(true);
    } else if (action == QLatin1String("download_all")) {
        m_pendingExternalAction = action;
    }

    if (ch.externalBackend == QLatin1String("suwayomi")) {
        m_suwayomi->fetchChapterPages(ch.suwayomiChapterId, tag);
    } else if (ch.externalBackend == QLatin1String("mangayomi_js")) {
        const QString libId = ch.externalLibraryId.isEmpty() ? currentExtensionLibraryId() : ch.externalLibraryId;
        m_mangayomi->fetchChapterPages(libId, ch.externalSourceId, ch.externalChapterUrl, tag);
    }
}

void MangaDeckWindow::queueDownloadChapter(const KavitaChapter &ch) {
    if (!m_client || ch.isDownloadedOffline || m_client->isChapterQueuedOrActive(ch.uniqueKey()))
        return;
    if ((ch.externalBackend == QLatin1String("mangayomi_js") || ch.externalBackend == QLatin1String("suwayomi")) &&
        ch.externalPageUrls.isEmpty()) {
        int idx = -1;
        for (int i = 0; i < m_detailChapters.size(); ++i) {
            if (m_detailChapters.at(i).uniqueKey() == ch.uniqueKey()) {
                idx = i;
                break;
            }
        }
        if (idx >= 0)
            requestExternalChapterPages(ch, idx, QStringLiteral("download"), 0);
        return;
    }
    m_client->downloadChapterOffline(ch);
    refreshDownloadQueueUi();
}

void MangaDeckWindow::queueDownloadAllForDetail() {
    if (!m_client || m_detailChapters.isEmpty())
        return;
    m_pendingExtDownloadRows.clear();
    int queued = 0;
    for (int i = 0; i < m_detailChapters.size(); ++i) {
        const auto &ch = m_detailChapters.at(i);
        if (ch.isDownloadedOffline || m_client->isChapterQueuedOrActive(ch.uniqueKey()))
            continue;
        if ((ch.externalBackend == QLatin1String("mangayomi_js") || ch.externalBackend == QLatin1String("suwayomi")) &&
            ch.externalPageUrls.isEmpty()) {
            m_pendingExtDownloadRows.append(i);
        } else {
            m_client->downloadChapterOffline(ch);
            ++queued;
        }
    }
    if (!m_pendingExtDownloadRows.isEmpty()) {
        const int firstRow = m_pendingExtDownloadRows.takeFirst();
        requestExternalChapterPages(m_detailChapters.at(firstRow), firstRow, QStringLiteral("download_all"), 0);
        ++queued;
    }
    if (queued > 0 && m_detailMetaLabel) {
        m_detailMetaLabel->setText(QStringLiteral("Queued %1 chapter(s) for offline download.")
                                       .arg(queued + m_pendingExtDownloadRows.size()));
    }
    refreshDownloadQueueUi();
}

void MangaDeckWindow::refreshOfflineList() {
    if (m_client)
        m_client->refreshOfflineIndex();
    m_offlineChapters = m_client ? m_client->offlineChaptersSnapshot() : KavitaConfigStore::loadOfflineChapters();
    if (m_offlineStatusLabel)
        m_offlineStatusLabel->setText(QStringLiteral("Offline Archive (%1 chapters)").arg(m_offlineChapters.size()));
    if (m_offlineList) {
        m_offlineList->clear();
        for (const auto &ch : std::as_const(m_offlineChapters)) {
            const QString line = formatChapterTitle(ch) + QLatin1Char('\n') + formatChapterSubtitle(ch);
            auto *it = new QListWidgetItem(line, m_offlineList);
            it->setSizeHint(QSize(0, 58));
        }
    }
    if (m_tabStack && m_tabStack->currentIndex() == TabLibrary &&
        m_librarySubStack && m_librarySubStack->currentIndex() == LibSubDownloads) {
        syncStageBrowser();
    }
}

void MangaDeckWindow::refreshDownloadQueueUi() {
    if (!m_client)
        return;
    const QVector<MangaDownloadJob> jobs = m_client->downloadQueue();
    if (m_dlQueueList)
        m_dlQueueList->clear();

    bool anyActive = false;
    bool anyFailed = false;
    MangaDownloadJob activeJob;
    bool foundActive = false;

    for (const auto &job : jobs) {
        if (job.status == QLatin1String("Done") || job.status == QLatin1String("Cancelled"))
            continue;
        if (job.status == QLatin1String("Queued") || job.status == QLatin1String("Downloading") ||
            job.status == QLatin1String("Paused")) {
            anyActive = true;
            if (!foundActive && (job.status == QLatin1String("Downloading") || job.status == QLatin1String("Paused"))) {
                activeJob = job;
                foundActive = true;
            }
        }
        if (job.status == QLatin1String("Failed"))
            anyFailed = true;
        if (m_dlQueueList) {
            const QString line = QStringLiteral("[%1] %2 — %3 (%4/%5)")
                                     .arg(job.status,
                                          job.seriesTitle.isEmpty() ? QStringLiteral("Manga") : job.seriesTitle,
                                          job.chapterTitle)
                                     .arg(job.donePages)
                                     .arg(std::max(1, job.totalPages));
            m_dlQueueList->addItem(line);
        }
    }

    if (m_dlQueueList)
        m_dlQueueList->setVisible(m_dlQueueList->count() > 0);
    if (m_dlActiveTitleLabel) {
        if (foundActive) {
            m_dlActiveTitleLabel->setText(QStringLiteral("%1 — %2").arg(activeJob.seriesTitle, activeJob.chapterTitle));
            const int pct = (activeJob.totalPages > 0) ? (activeJob.donePages * 100 / activeJob.totalPages) : 0;
            if (m_dlActiveBar) m_dlActiveBar->setValue(pct);
            if (m_dlActiveMetaLabel) {
                m_dlActiveMetaLabel->setText(QStringLiteral("%1 · %2/%3 pages")
                                                 .arg(activeJob.status)
                                                 .arg(activeJob.donePages)
                                                 .arg(std::max(1, activeJob.totalPages)));
            }
        } else {
            m_dlActiveTitleLabel->setText(anyActive ? QStringLiteral("Preparing download queue…")
                                                    : QStringLiteral("No active downloads"));
            if (m_dlActiveBar) m_dlActiveBar->setValue(0);
            if (m_dlActiveMetaLabel)
                m_dlActiveMetaLabel->setText(QStringLiteral("%1 queued").arg(m_client->pendingDownloadCount()));
        }
    }
    if (m_dlPauseBtn) {
        m_dlPauseBtn->setText(m_client->isDownloadsPaused() ? QStringLiteral("▶ Resume") : QStringLiteral("⏸ Pause"));
        m_dlPauseBtn->setEnabled(anyActive || m_client->isDownloadsPaused());
    }
    if (m_dlRetryBtn)
        m_dlRetryBtn->setEnabled(anyFailed);
    const int pending = m_client->pendingDownloadCount();
    const QString qLbl = pending > 0 ? QStringLiteral("⬇ Queue (%1)").arg(pending) : QStringLiteral("⬇ Queue");
    if (m_libShowcaseQueueBtn) m_libShowcaseQueueBtn->setText(qLbl);
    if (m_detailQueueBtn) m_detailQueueBtn->setText(qLbl);
}

// ---------------------------------------------------------------------------
// Long-Press Context Menus, Remove Confirmation & Tag Picker
// ---------------------------------------------------------------------------

bool MangaDeckWindow::confirmRemoveWithOfflineCheck(const QString &seriesTitle, bool &deleteOfflineOut) {
    deleteOfflineOut = false;
    const auto stats = KavitaConfigStore::offlineStorageForSeries(seriesTitle);
    const int dlCount = stats.first;
    const qint64 dlBytes = stats.second;

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Remove from Library"));
    dlg.setModal(true);
    dlg.setStyleSheet(QStringLiteral("QDialog { background-color: #090C12; border: 1px solid #334155; }"));
    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);

    auto *titleLbl = new QLabel(QStringLiteral("Remove \"%1\" from your library?").arg(seriesTitle), &dlg);
    titleLbl->setObjectName(QStringLiteral("SectionHeading"));
    titleLbl->setWordWrap(true);
    lay->addWidget(titleLbl);

    const QString infoText = (dlCount > 0)
                                 ? QStringLiteral("%1 downloaded chapter(s) (%2)")
                                       .arg(dlCount)
                                       .arg(KavitaConfigStore::formatByteSize(dlBytes))
                                 : QStringLiteral("No local downloads");
    auto *infoLbl = new QLabel(infoText, &dlg);
    infoLbl->setObjectName(QStringLiteral("SecondaryText"));
    infoLbl->setWordWrap(true);
    lay->addWidget(infoLbl);

    int choice = 0;
    auto *btnRow = new QHBoxLayout();
    btnRow->setSpacing(8);
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), &dlg);
    cancelBtn->setMinimumHeight(42);
    connect(cancelBtn, &QPushButton::clicked, &dlg, [&]() { choice = 0; dlg.reject(); });

    auto *keepBtn = new QPushButton(dlCount > 0 ? QStringLiteral("Remove (Keep Downloads)") : QStringLiteral("Remove"), &dlg);
    keepBtn->setObjectName(QStringLiteral("PrimaryButton"));
    keepBtn->setMinimumHeight(42);
    connect(keepBtn, &QPushButton::clicked, &dlg, [&]() { choice = 1; dlg.accept(); });

    btnRow->addWidget(cancelBtn, 1);
    btnRow->addWidget(keepBtn, 1);
    if (dlCount > 0) {
        auto *delBtn = new QPushButton(QStringLiteral("Remove && Delete Downloads"), &dlg);
        delBtn->setObjectName(QStringLiteral("DangerButton"));
        delBtn->setMinimumHeight(42);
        connect(delBtn, &QPushButton::clicked, &dlg, [&]() { choice = 2; dlg.accept(); });
        btnRow->addWidget(delBtn, 1);
    }
    lay->addLayout(btnRow);

    if (dlg.exec() != QDialog::Accepted || choice == 0)
        return false;
    deleteOfflineOut = (choice == 2);
    return true;
}

void MangaDeckWindow::addOrRemoveLibrarySeries(KavitaSeries series, bool targetInLibrary) {
    bool deleteOffline = false;
    if (!targetInLibrary && !m_migrateSuppressDialog) {
        const auto off = KavitaConfigStore::offlineStorageForSeries(series.displayTitle());
        if (off.first > 0) {
            if (!confirmRemoveWithOfflineCheck(series.displayTitle(), deleteOffline))
                return;
        }
    }
    if (deleteOffline) {
        KavitaConfigStore::removeOfflineChaptersForSeries(series.displayTitle());
        if (m_client) m_client->refreshOfflineIndex();
        refreshOfflineList();
    }

    series.inLibrary = targetInLibrary;
    if (series.externalBackend == QLatin1String("suwayomi")) {
        m_suwayomi->setMangaInLibrary(series.suwayomiMangaId, targetInLibrary);
    } else if (series.externalBackend == QLatin1String("mangayomi_js")) {
        const QString libId = series.externalLibraryId.isEmpty() ? currentExtensionLibraryId() : series.externalLibraryId;
        if (targetInLibrary)
            KavitaConfigStore::saveJsManga(libId, series);
        else
            KavitaConfigStore::removeJsManga(libId, series.externalUniqueKey());
        if (m_hasDetailSeries && m_detailSeries.externalUniqueKey() == series.externalUniqueKey()) {
            m_detailSeries.inLibrary = targetInLibrary;
            updateDetailCardUi();
        }
        refreshJsSavedLibrary();
        syncDiscoverLibraryBadges();
    }
}

void MangaDeckWindow::showSeriesContextMenu(const KavitaSeries &series, bool isDiscover, const QPoint &globalPos) {
    QMenu menu(this);
    menu.setStyleSheet(QStringLiteral(
        "QMenu { background: #141824; color: #F1F5F9; border: 1px solid #334155; border-radius: 10px; padding: 6px; font-size: 14px; }"
        "QMenu::item { padding: 10px 18px; border-radius: 6px; }"
        "QMenu::item:selected { background: #7E22CE; color: #FFFFFF; }"));

    QAction *openAct = menu.addAction(QStringLiteral("📑 Open Details & Chapters"));
    const bool isExt = (series.externalBackend == QLatin1String("mangayomi_js") ||
                        series.externalBackend == QLatin1String("suwayomi"));
    const bool inLib = isSeriesInLibrary(series) || series.inLibrary;

    QAction *libAct = nullptr;
    if (isExt)
        libAct = menu.addAction(inLib ? QStringLiteral("✕ Remove from Library") : QStringLiteral("+ Add to Library"));

    QAction *favAct = menu.addAction(series.favorite ? QStringLiteral("★ Remove Favorite") : QStringLiteral("★ Favorite"));

    QMenu *tagsMenu = menu.addMenu(QStringLiteral("🏷 Tags…"));
    QHash<QAction *, QString> tagActions;
    for (const QString &t : std::as_const(m_cfg.customTags)) {
        const bool has = series.hasTag(t);
        QAction *ta = tagsMenu->addAction((has ? QStringLiteral("✓ ") : QStringLiteral("   ")) + t);
        tagActions.insert(ta, t);
    }

    QAction *dlAct = menu.addAction(QStringLiteral("⬇ Download Chapters"));
    QAction *probeAct = isExt ? menu.addAction(QStringLiteral("🔍 Check if Readable")) : nullptr;
    QAction *migAct = isExt ? menu.addAction(QStringLiteral("⇄ Migrate Source")) : nullptr;
    const int offCnt = m_client ? m_client->offlineCountForSeries(series.displayTitle()) : 0;
    QAction *delCacheAct = (offCnt > 0) ? menu.addAction(QStringLiteral("🗑 Delete Offline Cache")) : nullptr;

    QAction *picked = menu.exec(globalPos);
    if (!picked)
        return;

    KavitaSeries copy = series;
    if (picked == openAct) {
        openSeriesDetail(copy, isDiscover ? TabDiscover : TabLibrary);
    } else if (libAct && picked == libAct) {
        addOrRemoveLibrarySeries(copy, !inLib);
    } else if (picked == favAct) {
        toggleSeriesFavorite(copy);
    } else if (tagActions.contains(picked)) {
        toggleSeriesTag(copy, tagActions.value(picked));
    } else if (picked == dlAct) {
        openSeriesDetail(copy, isDiscover ? TabDiscover : TabLibrary);
        QTimer::singleShot(180, this, &MangaDeckWindow::queueDownloadAllForDetail);
    } else if (probeAct && picked == probeAct) {
        startDiscoverReadabilityCheck({copy}, true);
    } else if (migAct && picked == migAct) {
        triggerCrossSourceMigration(copy, false);
    } else if (delCacheAct && picked == delCacheAct) {
        KavitaConfigStore::removeOfflineChaptersForSeries(copy.displayTitle());
        if (m_client) m_client->refreshOfflineIndex();
        refreshOfflineList();
        applyLibraryFilterAndSort();
        syncDiscoverLibraryBadges();
    }
}

void MangaDeckWindow::showChapterContextMenu(int detailChIdx, const QPoint &globalPos) {
    if (detailChIdx < 0 || detailChIdx >= m_detailChapters.size())
        return;
    const auto &ch = m_detailChapters.at(detailChIdx);
    QMenu menu(this);
    menu.setStyleSheet(QStringLiteral(
        "QMenu { background: #141824; color: #F1F5F9; border: 1px solid #334155; border-radius: 10px; padding: 6px; font-size: 14px; }"
        "QMenu::item { padding: 10px 18px; border-radius: 6px; }"
        "QMenu::item:selected { background: #7E22CE; color: #FFFFFF; }"));

    QAction *readAct = menu.addAction(QStringLiteral("▶ Read Chapter"));
    QAction *dlAct = (!ch.isDownloadedOffline) ? menu.addAction(QStringLiteral("⬇ Download Chapter")) : nullptr;
    QAction *dl10Act = menu.addAction(QStringLiteral("⬇ Download Next 10"));
    QAction *delAct = ch.isDownloadedOffline ? menu.addAction(QStringLiteral("🗑 Delete Offline Copy")) : nullptr;

    QAction *picked = menu.exec(globalPos);
    if (!picked)
        return;

    if (picked == readAct) {
        openDetailChapterAt(detailChIdx, -1);
    } else if (dlAct && picked == dlAct) {
        queueDownloadChapter(ch);
    } else if (picked == dl10Act) {
        const int end = std::min(static_cast<int>(m_detailChapters.size()), detailChIdx + 10);
        for (int i = detailChIdx; i < end; ++i)
            queueDownloadChapter(m_detailChapters.at(i));
    } else if (delAct && picked == delAct) {
        KavitaConfigStore::removeOfflineChapter(ch.uniqueKey());
        if (m_client) m_client->refreshOfflineIndex();
        m_detailChapters[detailChIdx].isDownloadedOffline = false;
        applyChaptersFilterAndSort();
        updateDetailCardUi();
        refreshOfflineList();
    }
}

void MangaDeckWindow::showTagPickerDialog(KavitaSeries &series) {
    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Tags — %1").arg(series.displayTitle()));
    dlg.setModal(true);
    dlg.setStyleSheet(QStringLiteral("QDialog { background-color: #090C12; border: 1px solid #334155; }"));
    dlg.resize(440, 360);
    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(14, 12, 14, 12);
    lay->setSpacing(8);

    auto *hdr = new QLabel(QStringLiteral("Select tags for %1").arg(series.displayTitle()), &dlg);
    hdr->setObjectName(QStringLiteral("SectionHeading"));
    hdr->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700; color: #F8FAFC;"));
    hdr->setWordWrap(true);
    lay->addWidget(hdr);

    auto *scroll = new QScrollArea(&dlg);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);
    applyBrightVerticalScrollbar(scroll);
    auto *body = new QWidget(scroll);
    body->setObjectName(QStringLiteral("ScrollContent"));
    auto *bLay = new QVBoxLayout(body);
    bLay->setSpacing(4);

    QVector<QPair<QString, DuoToggleCheckBox *>> checks;
    for (const QString &tag : std::as_const(m_cfg.customTags)) {
        auto *cb = new DuoToggleCheckBox(tag, body);
        cb->setChecked(series.hasTag(tag) ||
                       (tag.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0 && series.favorite));
        bLay->addWidget(cb);
        checks.append({tag, cb});
    }
    bLay->addStretch(1);
    scroll->setWidget(body);
    lay->addWidget(scroll, 1);

    auto *doneBtn = new QPushButton(QStringLiteral("Done"), &dlg);
    doneBtn->setObjectName(QStringLiteral("PrimaryButton"));
    doneBtn->setMinimumHeight(42);
    connect(doneBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    lay->addWidget(doneBtn);

    if (dlg.exec() == QDialog::Accepted) {
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        series.tags.clear();
        for (const auto &pr : checks) {
            const bool on = pr.second->isChecked();
            if (pr.first.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0)
                series.favorite = on;
            if (on) {
                series.tags.append(pr.first);
                if (!series.tagTimestamps.contains(pr.first))
                    series.tagTimestamps.insert(pr.first, now);
            }
        }
        persistSeriesUserMeta(series);
        applyLibraryFilterAndSort();
        if (m_hasDetailSeries && m_detailSeries.seriesMetaKey() == series.seriesMetaKey())
            updateDetailCardUi();
    }
}

// ---------------------------------------------------------------------------
// Discover Tab, Infinite Scroll & Persistent Readability Health (manga_health.json)
// ---------------------------------------------------------------------------

bool MangaDeckWindow::isSeriesInLibrary(const KavitaSeries &series) const {
    const QString extKey = series.externalUniqueKey();
    const QString metaKey = series.seriesMetaKey();
    for (const auto &s : std::as_const(m_allLibrarySeries)) {
        if (!series.externalBackend.isEmpty() && s.externalUniqueKey() == extKey)
            return true;
        if (s.seriesMetaKey() == metaKey)
            return true;
    }
    if (series.externalBackend == QLatin1String("mangayomi_js")) {
        const QString libId = series.externalLibraryId.isEmpty() ? currentExtensionLibraryId() : series.externalLibraryId;
        if (!libId.isEmpty()) {
            const auto saved = KavitaConfigStore::loadSavedJsManga(libId);
            for (const auto &s : saved) {
                if (s.externalUniqueKey() == extKey)
                    return true;
            }
        }
    }
    return false;
}

void MangaDeckWindow::rebuildDiscoverSourceButtons() {
    if (!m_discoverSourcesGrid || !m_discoverSourcesStack)
        return;
    for (QPushButton *b : std::as_const(m_discoverSourceButtons)) {
        b->hide();
        b->setParent(nullptr);
        b->deleteLater();
    }
    m_discoverSourceButtons.clear();

    if (m_extSources.isEmpty()) {
        m_discoverSourcesStack->setCurrentIndex(1); // Friendly empty state CTA -> Settings -> Sources & Repos
        return;
    }
    m_discoverSourcesStack->setCurrentIndex(0);

    auto addPill = [&](const QString &label, const QString &sourceId, int idx) {
        QString safe = label;
        safe.replace(QLatin1Char('&'), QStringLiteral("&&"));
        auto *btn = new QPushButton(safe, m_discoverSourcesWrap);
        btn->setCheckable(true);
        btn->setMinimumHeight(36);
        btn->setChecked(m_discoverSourceId == sourceId);
        connect(btn, &QPushButton::clicked, this, [this, sourceId]() {
            selectDiscoverSource(sourceId, true);
        });
        m_discoverSourcesGrid->addWidget(btn, idx / 3, idx % 3);
        m_discoverSourceButtons.append(btn);
    };

    addPill(QStringLiteral("All Sources"), QString(), 0);
    for (int i = 0; i < m_extSources.size(); ++i) {
        const auto &src = m_extSources.at(i);
        const QString lbl = src.lang.isEmpty() ? src.name : QStringLiteral("%1 (%2)").arg(src.name, src.lang.toUpper());
        addPill(lbl, src.id, i + 1);
    }
}

void MangaDeckWindow::selectDiscoverSource(const QString &sourceId, bool reloadFeed) {
    m_discoverSourceId = sourceId;
    for (int i = 0; i < m_discoverSourceButtons.size(); ++i) {
        const QString btnSid = (i == 0) ? QString() : ((i - 1 < m_extSources.size()) ? m_extSources.at(i - 1).id : QString());
        m_discoverSourceButtons.at(i)->setChecked(btnSid == sourceId);
    }
    if (reloadFeed)
        loadDiscoverFeed(1, false);
}

void MangaDeckWindow::loadDiscoverFeed(int page, bool append) {
    const QString libId = currentExtensionLibraryId();
    const auto type = currentExtensionLibraryType();
    if (libId.isEmpty() || m_extSources.isEmpty()) {
        rebuildDiscoverSourceButtons();
        return;
    }
    m_activeExtLibId = libId;
    m_activeExtType = type;

    if (!append) {
        stopDiscoverReadabilityCheck();
        m_discoverMangas.clear();
        m_discoverSeenKeys.clear();
        m_selectedDiscoverRow = -1;
        if (m_discoverLocalList)
            m_discoverLocalList->clear();
    }
    m_discoverPage = std::max(1, page);
    m_discoverLoadingMore = append;
    setLoading(true);
    if (m_discoverStatusLabel)
        m_discoverStatusLabel->setText(append ? QStringLiteral("Loading more…") : QStringLiteral("Loading…"));

    const bool isSearch = !m_discoverQuery.isEmpty();
    if (type == MangaLibraryType::MangayomiJs) {
        if (m_discoverSourceId.isEmpty()) {
            if (isSearch)
                m_mangayomi->globalSearch(libId, m_discoverQuery);
            else
                m_mangayomi->globalBrowse(libId, m_discoverPage, m_discoverLatest);
        } else {
            const QString mode = isSearch ? QStringLiteral("search")
                                          : (m_discoverLatest ? QStringLiteral("latest") : QStringLiteral("popular"));
            m_mangayomi->fetchMangaList(libId, m_discoverSourceId, mode, m_discoverPage, m_discoverQuery);
        }
    } else {
        const QString mode = isSearch ? QStringLiteral("SEARCH")
                                      : (m_discoverLatest ? QStringLiteral("LATEST") : QStringLiteral("POPULAR"));
        if (m_discoverSourceId.isEmpty()) {
            m_discoverPendingFanout = m_extSources.size();
            for (const auto &src : std::as_const(m_extSources))
                m_suwayomi->fetchSourceManga(src.id, mode, m_discoverPage, m_discoverQuery);
        } else {
            m_discoverPendingFanout = 1;
            m_suwayomi->fetchSourceManga(m_discoverSourceId, mode, m_discoverPage, m_discoverQuery);
        }
    }
}

void MangaDeckWindow::maybeLoadMoreDiscover() {
    if (m_stageContext != StageBrowserContext::Discover &&
        (!m_tabStack || m_tabStack->currentIndex() != TabDiscover)) {
        return;
    }
    if (m_discoverLoadingMore || !m_discoverHasNext || m_discoverMangas.isEmpty())
        return;
    loadDiscoverFeed(m_discoverPage + 1, true);
}

void MangaDeckWindow::updateDiscoverPreviewCard(int row) {
    if (!m_discoverPreviewTitle)
        return;
    const bool valid = (row >= 0 && row < m_discoverMangas.size());
    if (m_discoverOpenBtn)
        m_discoverOpenBtn->setEnabled(valid);
    if (!valid) {
        m_discoverPreviewTitle->setText(QStringLiteral("No Manga Selected"));
        if (m_discoverPreviewLibPill) m_discoverPreviewLibPill->hide();
        if (m_discoverPreviewMeta) m_discoverPreviewMeta->clear();
        m_discoverPreviewCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(40, duoshared::AppId::DuoManga));
        return;
    }
    const auto &s = m_discoverMangas.at(row);
    const bool inLib = isSeriesInLibrary(s);
    const auto h = KavitaConfigStore::lookupMangaHealth(m_mangaHealthMap, s);
    m_discoverPreviewTitle->setText(s.displayTitle());
    if (m_discoverPreviewLibPill)
        m_discoverPreviewLibPill->setVisible(inLib);

    QStringList meta;
    if (!s.externalSourceName.isEmpty()) meta.append(s.externalSourceName);
    if (h.checkedAtEpochMs > 0) {
        meta.append(h.broken ? QStringLiteral("✕ Broken (%1)").arg(h.reason.isEmpty() ? QStringLiteral("Unavailable") : h.reason)
                             : QStringLiteral("✓ Readable"));
    }
    if (m_discoverPreviewMeta)
        m_discoverPreviewMeta->setText(meta.join(QStringLiteral(" · ")));

    const QString cKey = seriesCoverCacheKey(s);
    if (m_coverCache.contains(cKey)) {
        m_discoverPreviewCover->setPixmap(duoshared::roundedCoverPixmap(m_coverCache.value(cKey), QSize(46, 68), 6));
    } else {
        m_discoverPreviewCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(40, duoshared::AppId::DuoManga));
        if (m_client && !s.coverUrl.isEmpty())
            m_client->requestCover(cKey, s.coverUrl, coverHeadersForSeries(s));
    }
}

void MangaDeckWindow::syncDiscoverLibraryBadges() {
    for (int i = 0; i < m_discoverMangas.size(); ++i) {
        const bool inLib = isSeriesInLibrary(m_discoverMangas.at(i));
        m_discoverMangas[i].inLibrary = inLib;
        if (m_stageContext == StageBrowserContext::Discover && m_stageWin)
            m_stageWin->updateBrowserItemInLibrary(i, inLib);
    }
    updateDiscoverPreviewCard(m_selectedDiscoverRow);
}

void MangaDeckWindow::startDiscoverReadabilityCheck(const QVector<KavitaSeries> &targets, bool forceRecheck) {
    if (targets.isEmpty())
        return;
    stopDiscoverReadabilityCheck();

    QVector<KavitaSeries> filtered;
    filtered.reserve(targets.size());
    int skipped = 0;
    for (const auto &s : targets) {
        if (!forceRecheck) {
            const auto existing = KavitaConfigStore::lookupMangaHealth(m_mangaHealthMap, s);
            if (existing.checkedAtEpochMs > 0) {
                ++skipped;
                continue;
            }
        }
        filtered.append(s);
    }

    if (filtered.isEmpty()) {
        if (m_discoverStatusLabel)
            m_discoverStatusLabel->setText(QStringLiteral("All %1 title(s) already checked.").arg(skipped));
        return;
    }

    m_discoverProbing = true;
    m_probeSingleMode = forceRecheck && filtered.size() == 1;
    if (m_discoverCheckReadableBtn)
        m_discoverCheckReadableBtn->setText(QStringLiteral("⏹ Stop Check"));

    if (m_activeExtType == MangaLibraryType::MangayomiJs) {
        if (m_discoverStatusLabel)
            m_discoverStatusLabel->setText(QStringLiteral("Checking %1 title(s)…").arg(filtered.size()));
        m_mangayomi->probeDiscoverMangas(currentExtensionLibraryId(), filtered);
    } else {
        m_suwayomiProbeQueue = filtered;
        m_suwayomiProbeDone = 0;
        m_suwayomiProbeTotal = filtered.size();
        m_suwayomiProbeBroken = 0;
        pumpSuwayomiReadabilityProbe();
    }
}

void MangaDeckWindow::stopDiscoverReadabilityCheck() {
    if (!m_discoverProbing)
        return;
    m_discoverProbing = false;
    m_suwayomiProbeQueue.clear();
    if (m_mangayomi)
        m_mangayomi->cancelDiscoverProbes();
    if (m_discoverCheckReadableBtn)
        m_discoverCheckReadableBtn->setText(QStringLiteral("🔍 Check Readable"));
}

void MangaDeckWindow::pumpSuwayomiReadabilityProbe() {
    if (!m_discoverProbing)
        return;
    if (m_suwayomiProbeQueue.isEmpty()) {
        m_discoverProbing = false;
        if (m_discoverCheckReadableBtn)
            m_discoverCheckReadableBtn->setText(QStringLiteral("🔍 Check Readable"));
        if (m_discoverStatusLabel) {
            m_discoverStatusLabel->setText(
                QStringLiteral("Checked %1: %2 readable, %3 broken.")
                    .arg(m_suwayomiProbeTotal)
                    .arg(m_suwayomiProbeTotal - m_suwayomiProbeBroken)
                    .arg(m_suwayomiProbeBroken));
        }
        return;
    }
    const KavitaSeries s = m_suwayomiProbeQueue.takeFirst();
    const QString key = KavitaConfigStore::readabilityKey(s);
    if (m_discoverStatusLabel)
        m_discoverStatusLabel->setText(QStringLiteral("Checking %1 / %2: %3")
                                           .arg(m_suwayomiProbeDone + 1)
                                           .arg(m_suwayomiProbeTotal)
                                           .arg(s.displayTitle()));
    m_suwayomi->fetchMangaDetailForProbe(s.suwayomiMangaId, key);
}

void MangaDeckWindow::applyHealthResultToUi(const QString &canonicalKey,
                                            const QString &legacyKey,
                                            bool broken,
                                            const QString &reason) {
    MangaHealthRecord rec;
    rec.broken = broken;
    rec.reason = reason;
    rec.checkedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
    if (!canonicalKey.isEmpty())
        m_mangaHealthMap.insert(canonicalKey, rec);
    if (!legacyKey.isEmpty() && legacyKey != canonicalKey)
        m_mangaHealthMap.insert(legacyKey, rec);
    KavitaConfigStore::saveMangaHealthMapAsync(m_mangaHealthMap);

    for (int i = 0; i < m_discoverMangas.size(); ++i) {
        const auto &s = m_discoverMangas.at(i);
        const QString rk = KavitaConfigStore::readabilityKey(s);
        if (rk == canonicalKey || s.externalUniqueKey() == legacyKey || s.externalUniqueKey() == canonicalKey) {
            if (m_stageContext == StageBrowserContext::Discover && m_stageWin)
                m_stageWin->updateBrowserItemBroken(i, broken, reason);
            if (m_discoverLocalList && i < m_discoverLocalList->count()) {
                if (auto *it = m_discoverLocalList->item(i)) {
                    const QString base = formatSeriesRowLine(s);
                    it->setText(broken ? (QStringLiteral("✕ ") + base) : base);
                    it->setForeground(broken ? QBrush(QColor(248, 113, 113)) : QBrush());
                }
            }
        }
    }
    updateDiscoverPreviewCard(m_selectedDiscoverRow);
}

// ---------------------------------------------------------------------------
// Settings Page 0: Sources & Repos
// ---------------------------------------------------------------------------

void MangaDeckWindow::refreshSourcesRepoCombo() {
    if (!m_srcRepoCombo)
        return;
    const QString libId = currentExtensionLibraryId();
    const auto type = currentExtensionLibraryType();
    QStringList urls;
    if (type == MangaLibraryType::Suwayomi) {
        urls = m_suwayomiRepos;
    } else if (const auto *lib = m_cfg.findLibrary(libId)) {
        urls = lib->repoUrls;
    }

    QSignalBlocker blk(m_srcRepoCombo);
    m_srcRepoCombo->clear();
    for (const QString &u : std::as_const(urls))
        m_srcRepoCombo->addItem(formatCompactRepoName(u), u);

    const bool noRepos = urls.isEmpty();
    if (m_srcToggleReposBtn && noRepos && !m_srcToggleReposBtn->isChecked())
        m_srcToggleReposBtn->setChecked(true);
    if (m_srcReposCard && noRepos)
        m_srcReposCard->setVisible(true);
    if (m_srcSyncRepoBtn) m_srcSyncRepoBtn->setEnabled(!noRepos);
    if (m_srcRemoveRepoBtn) m_srcRemoveRepoBtn->setEnabled(!noRepos);
}

void MangaDeckWindow::triggerSourcesAddRepo() {
    if (!m_srcRepoUrlEdit)
        return;
    const QString url = m_srcRepoUrlEdit->text().trimmed();
    if (url.isEmpty())
        return;
    duoshared::DuoOskWatcher::hideOsk();

    QString libId = currentExtensionLibraryId();
    auto type = currentExtensionLibraryType();
    if (libId.isEmpty()) {
        MangaLibraryProfile p;
        p.name = QStringLiteral("Manga Extensions");
        p.type = MangaLibraryType::MangayomiJs;
        libId = addLibraryProfile(p, false);
        type = MangaLibraryType::MangayomiJs;
    }
    m_activeExtLibId = libId;
    m_activeExtType = type;

    if (auto *lib = m_cfg.findLibraryMut(libId)) {
        if (!lib->repoUrls.contains(url)) {
            lib->repoUrls.append(url);
            saveConfigImmediate();
        }
    }
    m_srcRepoUrlEdit->clear();

    if (type == MangaLibraryType::Suwayomi) {
        if (!m_suwayomiRepos.contains(url))
            m_suwayomiRepos.append(url);
        refreshSourcesRepoCombo();
        if (m_srcStatusLabel)
            m_srcStatusLabel->setText(QStringLiteral("Saving Suwayomi repository…"));
        setLoading(true);
        m_suwayomi->saveExtensionRepos(m_suwayomiRepos);
    } else {
        refreshSourcesRepoCombo();
        if (m_srcStatusLabel)
            m_srcStatusLabel->setText(QStringLiteral("Syncing repository…"));
        setLoading(true);
        m_mangayomi->fetchRepository(libId, url);
    }
}

void MangaDeckWindow::applySourcesCatalogFilter() {
    // Rebuild Language Filter Combo preserving preferredLang
    if (m_srcLangCombo) {
        const QString libId = currentExtensionLibraryId();
        QString prefLang;
        if (const auto *lib = m_cfg.findLibrary(libId))
            prefLang = lib->preferredLang.trimmed().toLower();
        QStringList langs;
        for (const auto &e : std::as_const(m_extCatalog)) {
            const QString l = e.lang.trimmed().toLower();
            if (!l.isEmpty() && !langs.contains(l))
                langs.append(l);
        }
        std::sort(langs.begin(), langs.end());

        m_syncingUi = true;
        const QString curData = m_srcLangCombo->currentData().toString().trimmed().toLower();
        const QString targetLang = !prefLang.isEmpty() ? prefLang : curData;
        m_srcLangCombo->clear();
        m_srcLangCombo->addItem(QStringLiteral("All Langs"), QString());
        for (const QString &l : std::as_const(langs))
            m_srcLangCombo->addItem(l.toUpper(), l);
        const int idx = targetLang.isEmpty() ? 0 : m_srcLangCombo->findData(targetLang);
        m_srcLangCombo->setCurrentIndex(idx >= 0 ? idx : 0);
        m_syncingUi = false;
    }

    const QString query = m_srcFilterEdit ? m_srcFilterEdit->text().trimmed().toLower() : QString();
    const QString langFilter = m_srcLangCombo ? m_srcLangCombo->currentData().toString().trimmed().toLower() : QString();

    m_filteredExtCatalog.clear();
    for (const auto &e : std::as_const(m_extCatalog)) {
        if (!langFilter.isEmpty() && e.lang.trimmed().toLower() != langFilter)
            continue;
        if (!query.isEmpty() && !e.name.toLower().contains(query) && !e.id.toLower().contains(query))
            continue;
        m_filteredExtCatalog.append(e);
    }

    if (m_srcSortAlpha) {
        std::sort(m_filteredExtCatalog.begin(), m_filteredExtCatalog.end(),
                  [](const MangaExtensionMeta &a, const MangaExtensionMeta &b) {
                      return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
                  });
    } else {
        std::sort(m_filteredExtCatalog.begin(), m_filteredExtCatalog.end(),
                  [](const MangaExtensionMeta &a, const MangaExtensionMeta &b) {
                      if (a.installed != b.installed)
                          return a.installed > b.installed;
                      return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
                  });
    }

    if (m_srcCatalogLocalList) {
        QSignalBlocker blk(m_srcCatalogLocalList);
        m_srcCatalogLocalList->clear();
        for (const auto &e : std::as_const(m_filteredExtCatalog)) {
            auto *it = new QListWidgetItem(formatExtensionRow(e), m_srcCatalogLocalList);
            it->setSizeHint(QSize(0, 56));
            if (e.installed)
                it->setForeground(QColor(52, 211, 153));
        }
        if (!m_filteredExtCatalog.isEmpty())
            m_srcCatalogLocalList->setCurrentRow(0);
    }

    updateSelectedSourceCard(m_filteredExtCatalog.isEmpty() ? -1 : 0);
    if (m_tabStack && m_tabStack->currentIndex() == TabSettings &&
        m_settingsNavList && m_settingsNavList->currentRow() == SettingsSources) {
        syncStageBrowser();
    }
}

void MangaDeckWindow::updateSelectedSourceCard(int filteredRow) {
    if (!m_srcDetailTitle)
        return;
    const bool valid = (filteredRow >= 0 && filteredRow < m_filteredExtCatalog.size());
    if (!valid) {
        m_srcDetailTitle->setText(QStringLiteral("No Source Selected"));
        m_srcDetailMeta->setText(QStringLiteral("Add a repository URL above to see available sources."));
        m_srcInstallBtn->setEnabled(false);
        m_srcInstallBtn->setText(QStringLiteral("Install"));
        m_srcBrowseBtn->setVisible(false);
        m_srcUninstallBtn->setVisible(false);
        return;
    }

    const auto &e = m_filteredExtCatalog.at(filteredRow);
    m_srcDetailTitle->setText(e.name);
    QStringList meta;
    if (!e.lang.isEmpty()) meta.append(e.lang.toUpper());
    if (!e.version.isEmpty()) meta.append(QStringLiteral("v") + e.version);
    meta.append(e.installed ? (e.hasUpdate ? QStringLiteral("Update Available") : QStringLiteral("Installed ✓"))
                            : QStringLiteral("Not Installed"));
    m_srcDetailMeta->setText(meta.join(QStringLiteral(" · ")));

    m_srcInstallBtn->setEnabled(true);
    if (e.hasUpdate)
        m_srcInstallBtn->setText(QStringLiteral("Update"));
    else if (e.installed)
        m_srcInstallBtn->setText(QStringLiteral("Reinstall"));
    else
        m_srcInstallBtn->setText(QStringLiteral("Install"));

    m_srcBrowseBtn->setVisible(e.installed);
    m_srcBrowseBtn->setEnabled(e.installed);
    m_srcUninstallBtn->setVisible(e.installed);
    m_srcUninstallBtn->setEnabled(e.installed);
}

void MangaDeckWindow::activateSourceCatalogRow(int filteredRow) {
    if (filteredRow < 0 || filteredRow >= m_filteredExtCatalog.size())
        return;
    const auto e = m_filteredExtCatalog.at(filteredRow);
    if (m_srcStatusLabel)
        m_srcStatusLabel->setText(QStringLiteral("Installing %1…").arg(e.name));
    setLoading(true);
    if (e.isSuwayomi)
        m_suwayomi->updateExtension(e.id, !e.installed, e.hasUpdate || e.installed, false);
    else
        m_mangayomi->installExtension(currentExtensionLibraryId(), e);
}

// ---------------------------------------------------------------------------
// Settings Page 1: Libraries & Page 2: Tags
// ---------------------------------------------------------------------------

void MangaDeckWindow::refreshLibraryManagerList() {
    if (!m_libMgrList)
        return;
    QSignalBlocker blk(m_libMgrList);
    m_libMgrList->clear();
    int activeRow = 0;
    for (int i = 0; i < m_cfg.libraries.size(); ++i) {
        const auto &lib = m_cfg.libraries.at(i);
        const bool isAct = (lib.id == m_cfg.activeLibraryId);
        if (isAct)
            activeRow = i;
        const QString lbl = QStringLiteral("%1%2  (%3)")
                                .arg(isAct ? QStringLiteral("● ") : QStringLiteral("   "),
                                     lib.name,
                                     mangaLibraryTypeLabel(lib.type));
        m_libMgrList->addItem(lbl);
    }
    if (!m_cfg.libraries.isEmpty()) {
        m_libMgrList->setCurrentRow(activeRow);
        populateLibraryEditForm(m_cfg.libraries.at(activeRow).id);
    }
}

void MangaDeckWindow::populateLibraryEditForm(const QString &libId) {
    const MangaLibraryProfile *lib = m_cfg.findLibrary(libId);
    if (!lib)
        return;
    m_editingLibId = lib->id;
    if (m_libFormHeadingLabel)
        m_libFormHeadingLabel->setText(QStringLiteral("Edit Library — %1").arg(lib->name));
    if (m_newLibNameEdit)
        m_newLibNameEdit->setText(lib->name);
    if (m_newLibTypeCombo) {
        const int idx = m_newLibTypeCombo->findData(mangaLibraryTypeKey(lib->type));
        if (idx >= 0)
            m_newLibTypeCombo->setCurrentIndex(idx);
    }
    if (m_newLibUrlEdit) {
        if (lib->type == MangaLibraryType::MangayomiJs)
            m_newLibUrlEdit->setText(lib->repoUrls.isEmpty() ? QString() : lib->repoUrls.first());
        else if (lib->type == MangaLibraryType::LocalCbz)
            m_newLibUrlEdit->setText(lib->localDir);
        else if (lib->type == MangaLibraryType::Kavita && lib->authMode == QLatin1String("opds"))
            m_newLibUrlEdit->setText(lib->opdsUrl);
        else
            m_newLibUrlEdit->setText(lib->serverUrl);
    }
    if (m_newLibUserEdit) m_newLibUserEdit->setText(lib->username);
    if (m_newLibPassEdit) m_newLibPassEdit->clear();
    if (m_libSaveBtn) m_libSaveBtn->show();
    if (m_libCreateBtn) m_libCreateBtn->hide();
}

void MangaDeckWindow::enterNewLibraryMode() {
    m_editingLibId.clear();
    if (m_libFormHeadingLabel) m_libFormHeadingLabel->setText(QStringLiteral("New Library"));
    if (m_newLibNameEdit) m_newLibNameEdit->clear();
    if (m_newLibUrlEdit) m_newLibUrlEdit->clear();
    if (m_newLibUserEdit) m_newLibUserEdit->clear();
    if (m_newLibPassEdit) m_newLibPassEdit->clear();
    if (m_libSaveBtn) m_libSaveBtn->hide();
    if (m_libCreateBtn) m_libCreateBtn->show();
}

bool MangaDeckWindow::addCustomTag(const QString &tagName) {
    const QString t = tagName.trimmed();
    if (t.isEmpty() || m_cfg.customTags.contains(t, Qt::CaseInsensitive))
        return false;
    m_cfg.customTags.append(t);
    scheduleConfigSave(true);
    refreshTagsUi();
    return true;
}

bool MangaDeckWindow::removeCustomTag(const QString &tagName) {
    const QString t = tagName.trimmed();
    if (t.isEmpty() || t.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0)
        return false;
    int idx = -1;
    for (int i = 0; i < m_cfg.customTags.size(); ++i) {
        if (m_cfg.customTags.at(i).compare(t, Qt::CaseInsensitive) == 0) {
            idx = i;
            break;
        }
    }
    if (idx < 0)
        return false;
    m_cfg.customTags.removeAt(idx);
    if (m_libTagFilter.compare(t, Qt::CaseInsensitive) == 0)
        m_libTagFilter.clear();
    scheduleConfigSave(true);
    refreshTagsUi();
    applyLibraryFilterAndSort();
    return true;
}

void MangaDeckWindow::toggleSeriesTag(KavitaSeries &series, const QString &tagName) {
    const QString t = tagName.trimmed();
    if (t.isEmpty())
        return;
    const bool already = series.hasTag(t);
    if (already) {
        for (int i = series.tags.size() - 1; i >= 0; --i) {
            if (series.tags.at(i).compare(t, Qt::CaseInsensitive) == 0)
                series.tags.removeAt(i);
        }
        series.tagTimestamps.remove(t);
        if (t.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0)
            series.favorite = false;
    } else {
        series.tags.append(t);
        series.tagTimestamps.insert(t, QDateTime::currentMSecsSinceEpoch());
        if (t.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0)
            series.favorite = true;
    }
    persistSeriesUserMeta(series);
    applyLibraryFilterAndSort();
    if (m_hasDetailSeries && m_detailSeries.seriesMetaKey() == series.seriesMetaKey())
        updateDetailCardUi();
}

void MangaDeckWindow::toggleSeriesFavorite(KavitaSeries &series) {
    series.favorite = !series.favorite;
    if (series.favorite) {
        if (!series.hasTag(QStringLiteral("Favorite")))
            series.tags.prepend(QStringLiteral("Favorite"));
        series.tagTimestamps.insert(QStringLiteral("Favorite"), QDateTime::currentMSecsSinceEpoch());
    } else {
        for (int i = series.tags.size() - 1; i >= 0; --i) {
            if (series.tags.at(i).compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0)
                series.tags.removeAt(i);
        }
    }
    persistSeriesUserMeta(series);
    applyLibraryFilterAndSort();
    if (m_hasDetailSeries && m_detailSeries.seriesMetaKey() == series.seriesMetaKey())
        updateDetailCardUi();
}

void MangaDeckWindow::refreshTagsUi() {
    if (m_tagsManagerList) {
        QSignalBlocker blk(m_tagsManagerList);
        m_tagsManagerList->clear();
        for (const QString &t : std::as_const(m_cfg.customTags))
            m_tagsManagerList->addItem(QStringLiteral("🏷 ") + t);
    }
    if (m_libTagFilterCombo) {
        m_syncingUi = true;
        const QString prev = m_libTagFilter;
        m_libTagFilterCombo->clear();
        m_libTagFilterCombo->addItem(QStringLiteral("All Tags"), QString());
        for (const QString &t : std::as_const(m_cfg.customTags))
            m_libTagFilterCombo->addItem(t, t);
        const int idx = prev.isEmpty() ? 0 : m_libTagFilterCombo->findData(prev);
        m_libTagFilterCombo->setCurrentIndex(idx >= 0 ? idx : 0);
        m_syncingUi = false;
    }
}

// ---------------------------------------------------------------------------
// Reader Deck Metrics, Trackpad Handedness, Controls, Loupe & Dim Overlay
// ---------------------------------------------------------------------------

void MangaDeckWindow::applyTrackpadHandedness() {
    if (!m_readDeckBodyLayout || !m_metricsCard || !m_trackpadCard)
        return;
    while (QLayoutItem *item = m_readDeckBodyLayout->takeAt(0))
        delete item;
    if (m_cfg.trackpadOnLeft) {
        m_readDeckBodyLayout->addWidget(m_trackpadCard, 54);
        m_readDeckBodyLayout->addWidget(m_metricsCard, 46);
    } else {
        m_readDeckBodyLayout->addWidget(m_metricsCard, 46);
        m_readDeckBodyLayout->addWidget(m_trackpadCard, 54);
    }
    m_readDeckBodyLayout->activate();
}

void MangaDeckWindow::setTrackpadAccelValue(int val, bool persist) {
    const int clamped = std::clamp(val, 0, 100);
    m_cfg.trackpadAccel = clamped;
    const QString txt = QStringLiteral("%1%").arg(clamped);
    if (m_readerTrackpadAccelLabel) m_readerTrackpadAccelLabel->setText(txt);
    if (m_settingsTpAccelLabel) m_settingsTpAccelLabel->setText(txt);
    if (m_readerTrackpadAccelSlider && !m_readerTrackpadAccelSlider->isSliderDown()) {
        QSignalBlocker b(m_readerTrackpadAccelSlider);
        m_readerTrackpadAccelSlider->setValue(clamped);
    }
    if (m_settingsTpAccelSlider && !m_settingsTpAccelSlider->isSliderDown()) {
        QSignalBlocker b(m_settingsTpAccelSlider);
        m_settingsTpAccelSlider->setValue(clamped);
    }
    if (m_inlineTrackpad) m_inlineTrackpad->setScrollAcceleration(clamped);
    if (m_darkTrackpad) m_darkTrackpad->setScrollAcceleration(clamped);
    if (m_stageWin) m_stageWin->setTrackpadAccel(clamped);
    if (persist)
        scheduleConfigSave(true);
}

void MangaDeckWindow::syncReaderControlState() {
    m_syncingUi = true;
    const auto vm = parseMangaViewMode(m_cfg.viewMode);
    if (m_viewContBtn) m_viewContBtn->setChecked(vm == MangaViewMode::ContinuousScroll);
    if (m_viewWidthBtn) m_viewWidthBtn->setChecked(vm == MangaViewMode::FitWidth);
    if (m_viewHeightBtn) m_viewHeightBtn->setChecked(vm == MangaViewMode::FitHeight);
    if (m_viewPanelBtn) m_viewPanelBtn->setChecked(vm == MangaViewMode::PanelFlow);
    if (m_loupePanelFlowBtn) m_loupePanelFlowBtn->setChecked(vm == MangaViewMode::PanelFlow);

    const auto rd = parseReadingDirection(m_cfg.readingDirection);
    if (m_dirRtlBtn) m_dirRtlBtn->setChecked(rd == ReadingDirection::Rtl);
    if (m_dirLtrBtn) m_dirLtrBtn->setChecked(rd == ReadingDirection::Ltr);
    if (m_zoomLabel) m_zoomLabel->setText(QStringLiteral("%1%").arg(m_cfg.zoomPercent));

    const QString bgRaw = m_cfg.canvasTheme.trimmed().toLower();
    const QString bg = (bgRaw == QLatin1String("paper") || bgRaw == QLatin1String("white"))
                           ? QStringLiteral("paper")
                           : ((bgRaw == QLatin1String("midnight") || bgRaw == QLatin1String("black") ||
                               bgRaw == QLatin1String("amoled") || bgRaw == QLatin1String("pure_black"))
                                  ? QStringLiteral("midnight")
                                  : QStringLiteral("softdark"));
    if (m_canvasSoftDarkBtn) m_canvasSoftDarkBtn->setChecked(bg == QLatin1String("softdark"));
    if (m_canvasMidnightBtn) m_canvasMidnightBtn->setChecked(bg == QLatin1String("midnight"));
    if (m_canvasPaperBtn) m_canvasPaperBtn->setChecked(bg == QLatin1String("paper"));

    if (m_autoCropBtn) m_autoCropBtn->setChecked(m_cfg.autoCropMargins);
    if (m_antiMoireBtn) m_antiMoireBtn->setChecked(m_cfg.antiMoireFilter);
    if (m_crispInkBtn) m_crispInkBtn->setChecked(m_cfg.crispInkBoost);
    if (m_spreadSplitBtn) m_spreadSplitBtn->setChecked(m_cfg.smartSpreadSplit);
    if (m_grayscaleToolBtn) m_grayscaleToolBtn->setChecked(m_cfg.grayscaleFastPath);
    if (m_warmthBtn) {
        m_warmthBtn->setText(QStringLiteral("🌅 Warmth: %1")
                                 .arg(mangaWarmthPresetLabel(parseMangaWarmthPreset(m_cfg.warmthPreset))));
    }

    if (m_autoScrollSpeedSlider) m_autoScrollSpeedSlider->setValue(m_cfg.autoScrollSpeed);
    if (m_autoScrollSpeedLabel) m_autoScrollSpeedLabel->setText(QStringLiteral("%1 / 10").arg(m_cfg.autoScrollSpeed));
    if (m_readerSpeedSlider) m_readerSpeedSlider->setValue(m_cfg.scrollSpeed);
    if (m_readerSpeedLabel) m_readerSpeedLabel->setText(QStringLiteral("%1 / 10").arg(m_cfg.scrollSpeed));
    if (m_readerAccelSlider) m_readerAccelSlider->setValue(m_cfg.stickAcceleration);
    if (m_readerAccelLabel) m_readerAccelLabel->setText(QStringLiteral("%1%").arg(m_cfg.stickAcceleration));
    if (m_readerTrackpadAccelSlider) m_readerTrackpadAccelSlider->setValue(m_cfg.trackpadAccel);
    if (m_readerTrackpadAccelLabel) m_readerTrackpadAccelLabel->setText(QStringLiteral("%1%").arg(m_cfg.trackpadAccel));

    // Settings combos & DuoToggleCheckBox states
    auto setCombo = [](QComboBox *cb, const QString &data) {
        if (!cb) return;
        const int idx = cb->findData(data);
        if (idx >= 0) cb->setCurrentIndex(idx);
    };
    setCombo(m_settingsViewCombo, mangaViewModeKey(vm));
    setCombo(m_settingsDirCombo, readingDirectionKey(rd));
    setCombo(m_settingsCanvasThemeCombo, bg.isEmpty() ? QStringLiteral("softdark") : bg);
    setCombo(m_settingsWarmthCombo, mangaWarmthPresetKey(parseMangaWarmthPreset(m_cfg.warmthPreset)));
    setCombo(m_settingsThemeCombo, duoshared::themeModeKey(duoshared::parseThemeMode(m_cfg.themeMode)));
    setCombo(m_settingsDlModeCombo, downloadConcurrencyModeKey(parseDownloadConcurrencyMode(m_cfg.downloadConcurrency)));
    setCombo(m_settingsTrackpadSideCombo, m_cfg.trackpadOnLeft ? QStringLiteral("left") : QStringLiteral("right"));
    setCombo(m_settingsStickCombo, scrollStickModeKey(parseScrollStickMode(m_cfg.scrollStick)));
    setCombo(m_settingsDpadCombo, dpadScrollModeKey(parseDpadScrollMode(m_cfg.dpadScrollMode)));
    setCombo(m_settingsPageDpadCombo, pageDpadModeKey(parsePageDpadMode(m_cfg.pageDpadMode)));

    if (m_autoCropChk) m_autoCropChk->setChecked(m_cfg.autoCropMargins);
    if (m_antiMoireChk) m_antiMoireChk->setChecked(m_cfg.antiMoireFilter);
    if (m_crispInkChk) m_crispInkChk->setChecked(m_cfg.crispInkBoost);
    if (m_spreadSplitChk) m_spreadSplitChk->setChecked(m_cfg.smartSpreadSplit);
    if (m_grayscaleChk) m_grayscaleChk->setChecked(m_cfg.grayscaleFastPath);
    if (m_continuousChaptersChk) m_continuousChaptersChk->setChecked(m_cfg.continuousChapters);
    if (m_autoDimDeckChk) m_autoDimDeckChk->setChecked(m_cfg.autoDimDeck);
    if (m_mirrorTopChk) m_mirrorTopChk->setChecked(m_cfg.mirrorTopOnKeyboard);
    if (m_allowSslChk) m_allowSslChk->setChecked(m_cfg.allowSelfSignedSsl);

    if (m_settingsSpeedSlider) m_settingsSpeedSlider->setValue(m_cfg.scrollSpeed);
    if (m_settingsSpeedLabel) m_settingsSpeedLabel->setText(QStringLiteral("%1 / 10").arg(m_cfg.scrollSpeed));
    if (m_settingsAccelSlider) m_settingsAccelSlider->setValue(m_cfg.stickAcceleration);
    if (m_settingsAccelLabel) m_settingsAccelLabel->setText(QStringLiteral("%1%").arg(m_cfg.stickAcceleration));
    if (m_settingsTpAccelSlider) m_settingsTpAccelSlider->setValue(m_cfg.trackpadAccel);
    if (m_settingsTpAccelLabel) m_settingsTpAccelLabel->setText(QStringLiteral("%1%").arg(m_cfg.trackpadAccel));

    const auto dlMode = parseDownloadConcurrencyMode(m_cfg.downloadConcurrency);
    if (m_dlModeSafeBtn) m_dlModeSafeBtn->setChecked(dlMode == DownloadConcurrencyMode::Safe1x);
    if (m_dlModeSmartBtn) m_dlModeSmartBtn->setChecked(dlMode == DownloadConcurrencyMode::Smart2x);
    if (m_dlModeFastBtn) m_dlModeFastBtn->setChecked(dlMode == DownloadConcurrencyMode::Fast3x);

    m_syncingUi = false;
}

void MangaDeckWindow::updateReaderMetricsUi() {
    if (!m_stageWin || !m_stageWin->hasActiveChapter()) {
        if (m_readerTitleLabel) m_readerTitleLabel->setText(QStringLiteral("No Chapter Open"));
        if (m_readerSubtitleLabel) m_readerSubtitleLabel->setText(QStringLiteral("Open a manga from Library."));
        if (m_metricsPosLabel) m_metricsPosLabel->setText(QStringLiteral("Page 0 / 0 · 0%"));
        if (m_metricsProgressBar) m_metricsProgressBar->setValue(0);
        return;
    }

    const int curPg = m_stageWin->currentPage() + 1;
    const int totPg = std::max(1, m_stageWin->totalPages());
    const int pct = std::clamp((curPg * 100) / totPg, 0, 100);
    const QString chTitle = (m_readingChapterRow >= 0 && m_readingChapterRow < m_readingChapters.size())
                                ? m_readingChapters.at(m_readingChapterRow).displayTitle()
                                : QStringLiteral("Chapter");
    const QString serTitle = m_readingSeries.displayTitle().isEmpty()
                                 ? (m_readingChapterRow >= 0 && m_readingChapterRow < m_readingChapters.size()
                                        ? m_readingChapters.at(m_readingChapterRow).seriesTitle
                                        : QStringLiteral("Manga"))
                                 : m_readingSeries.displayTitle();

    if (m_readerTitleLabel)
        m_readerTitleLabel->setText(serTitle.isEmpty() ? chTitle : serTitle);
    if (m_readerSubtitleLabel)
        m_readerSubtitleLabel->setText(chTitle);

    QString posLine = QStringLiteral("Page %1 / %2 · %3%").arg(curPg).arg(totPg).arg(pct);
    if (m_stageWin->viewMode() == MangaViewMode::PanelFlow) {
        const int pCount = std::max(1, m_stageWin->currentPagePanelCount());
        const int pIdx = std::clamp(m_stageWin->currentPanelIndex() + 1, 1, pCount);
        posLine += QStringLiteral(" · Panel %1/%2").arg(pIdx).arg(pCount);
    }
    if (m_metricsPosLabel) m_metricsPosLabel->setText(posLine);
    if (m_metricsProgressBar) m_metricsProgressBar->setValue(pct * 10);
    if (m_toolPagePosLabel) m_toolPagePosLabel->setText(QStringLiteral("Page %1 / %2").arg(curPg).arg(totPg));

    const int chNum = std::max(1, m_readingChapterRow + 1);
    const int chTot = std::max(1, static_cast<int>(m_readingChapters.size()));
    const int chRem = std::max(0, chTot - chNum);
    const QString dirLbl = (m_stageWin->readingDirection() == ReadingDirection::Ltr) ? QStringLiteral("LTR") : QStringLiteral("RTL");
    if (m_metricsMetaLabel) {
        m_metricsMetaLabel->setText(QStringLiteral("Ch %1 / %2 (%3 left) · %4 · %5")
                                        .arg(chNum).arg(chTot).arg(chRem)
                                        .arg(dirLbl, mangaViewModeLabel(m_stageWin->viewMode())));
    }

    const qint64 mins = m_readingSessionTimer.isValid() ? (m_readingSessionTimer.elapsed() / 60000) : 0;
    if (m_metricsSessionLabel) {
        m_metricsSessionLabel->setText(QStringLiteral("Session %1m · %2 page(s) read")
                                           .arg(mins).arg(m_sessionPagesTurned));
    }

    if (m_prevChapterBtn) m_prevChapterBtn->setEnabled(m_readingChapterRow > 0);
    if (m_nextChapterBtn) m_nextChapterBtn->setEnabled(m_readingChapterRow >= 0 && m_readingChapterRow + 1 < m_readingChapters.size());
    if (m_toolFavBtn) m_toolFavBtn->setChecked(m_readingSeries.favorite);
    if (m_toolMigrateBtn) m_toolMigrateBtn->setVisible(!m_readingSeries.externalBackend.isEmpty());
}

void MangaDeckWindow::refreshReaderChaptersList() {
    if (!m_readerChaptersList)
        return;
    QSignalBlocker blk(m_readerChaptersList);
    m_readerChaptersList->clear();
    for (int i = 0; i < m_readingChapters.size(); ++i) {
        const auto &ch = m_readingChapters.at(i);
        auto *it = new QListWidgetItem(formatChapterTitle(ch) + QStringLiteral("  ·  ") + formatChapterSubtitle(ch),
                                       m_readerChaptersList);
        it->setSizeHint(QSize(0, 44));
    }
    if (m_readingChapterRow >= 0 && m_readingChapterRow < m_readerChaptersList->count())
        m_readerChaptersList->setCurrentRow(m_readingChapterRow);
}

void MangaDeckWindow::syncLoupeWidget() {
    if (!m_loupeWidget || !m_stageWin || !m_stageWin->hasActiveChapter()) {
        if (m_loupeWidget) m_loupeWidget->clearPage();
        return;
    }
    const QImage img = m_stageWin->currentPageImage();
    if (img.isNull())
        return;
    const QVector<QRectF> panels = m_stageWin->currentPagePanels();
    m_loupeWidget->setPageData(m_stageWin->currentPage(), img, panels, m_stageWin->currentPanelIndex());
}

void MangaDeckWindow::setDeckSleep(bool asleep) {
    if (asleep == m_deckAsleep)
        return;
    m_deckAsleep = asleep;
    if (m_darkTrackpad)
        m_darkTrackpad->setActive(asleep);
    if (asleep) {
        if (m_readerIdleTimer) m_readerIdleTimer->stop();
    } else {
        resetReaderIdleTimer();
    }
}

void MangaDeckWindow::resetReaderIdleTimer() {
    if (!m_readerIdleTimer)
        return;
    const bool readingActive = (m_cfg.autoDimDeck &&
                                m_rootStack && m_rootStack->currentIndex() == 1 &&
                                m_tabStack && m_tabStack->currentIndex() == TabReader &&
                                m_stageWin && m_stageWin->hasActiveChapter());
    if (readingActive && !m_deckAsleep)
        m_readerIdleTimer->start();
    else
        m_readerIdleTimer->stop();
}

void MangaDeckWindow::syncSmoothScrollInputsToStage() {
    if (!m_stageWin || !m_stageWin->hasActiveChapter()) {
        if (m_stageWin) {
            m_stageWin->setDpadScrollDirection(0);
            m_stageWin->setStickScrollAxes(0.0, 0.0);
        }
        return;
    }
    const int dpadDir = (m_keyScrollY != 0) ? m_keyScrollY : m_dpadHeldY;
    m_stageWin->setDpadScrollDirection(dpadDir);

    const auto stickMode = parseScrollStickMode(m_cfg.scrollStick);
    double ax = 0.0;
    double ay = 0.0;
    if (m_gamepad && stickMode != ScrollStickMode::Off) {
        if (stickMode == ScrollStickMode::Right || stickMode == ScrollStickMode::Both) {
            ax += m_gamepad->rightX();
            ay += m_gamepad->rightY();
        }
        if (stickMode == ScrollStickMode::Left || stickMode == ScrollStickMode::Both) {
            ax += m_gamepad->leftX();
            ay += m_gamepad->leftY();
        }
    }
    m_stageWin->setStickScrollAxes(std::clamp(ax, -1.0, 1.0), std::clamp(ay, -1.0, 1.0));
}

// ---------------------------------------------------------------------------
// 1-Tap Cross-Source Migration (Preserved & Elevated from v3!)
// ---------------------------------------------------------------------------

void MangaDeckWindow::triggerCrossSourceMigration(const KavitaSeries &sourceSeries, bool fromReader) {
    const QString title = sourceSeries.displayTitle().trimmed();
    if (title.isEmpty())
        return;
    m_migrateSourceSeries = sourceSeries;
    m_migrateReturnToReader = fromReader;
    m_migrateCandidates.clear();
    m_migrateTargetChapterNum = -1.0;
    m_migrateTargetPageRead = 0;

    const auto &chList = fromReader ? m_readingChapters : m_detailChapters;
    int bestRow = fromReader ? m_readingChapterRow : m_selectedDetailChapterIdx;
    for (int i = 0; i < chList.size(); ++i) {
        if (chList.at(i).pagesRead > 0)
            bestRow = i;
    }
    if (bestRow >= 0 && bestRow < chList.size()) {
        m_migrateTargetChapterNum = parseChapterNumberValue(chList.at(bestRow));
        m_migrateTargetPageRead = chList.at(bestRow).pagesRead;
    }

    m_migrateSearching = true;
    m_migrateAwaitingDetail = false;
    setLoading(true);
    if (m_detailMetaLabel)
        m_detailMetaLabel->setText(QStringLiteral("Searching alternate sources for \"%1\"…").arg(title));

    if (sourceSeries.externalBackend == QLatin1String("mangayomi_js")) {
        const QString libId = sourceSeries.externalLibraryId.isEmpty() ? currentExtensionLibraryId() : sourceSeries.externalLibraryId;
        m_mangayomi->globalSearch(libId, title);
    } else if (sourceSeries.externalBackend == QLatin1String("suwayomi")) {
        m_migratePendingSuwayomi = 0;
        for (const auto &src : std::as_const(m_extSources)) {
            if (src.id != sourceSeries.externalSourceId) {
                ++m_migratePendingSuwayomi;
                m_suwayomi->fetchSourceManga(src.id, QStringLiteral("SEARCH"), 1, title);
            }
        }
        if (m_migratePendingSuwayomi == 0) {
            m_migrateSearching = false;
            setLoading(false);
            presentMigrationCandidatesDialog();
        }
    }
}

void MangaDeckWindow::presentMigrationCandidatesDialog() {
    if (m_migrateCandidates.isEmpty()) {
        if (m_detailMetaLabel)
            m_detailMetaLabel->setText(QStringLiteral("No alternate source matches found. Install another source first."));
        return;
    }
    if (m_migrateSuppressDialog) {
        applyMigrationToTarget(m_migrateCandidates.first());
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Migrate Source"));
    dlg.setModal(true);
    dlg.setStyleSheet(QStringLiteral("QDialog { background-color: #090C12; border: 1px solid #334155; }"));
    dlg.resize(520, 360);
    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(14, 12, 14, 12);
    lay->setSpacing(8);

    auto *hdr = new QLabel(
        QStringLiteral("Migrate \"%1\" to:").arg(m_migrateSourceSeries.displayTitle()), &dlg);
    hdr->setObjectName(QStringLiteral("SectionHeading"));
    hdr->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700; color: #F8FAFC;"));
    hdr->setWordWrap(true);
    lay->addWidget(hdr);

    auto *list = new QListWidget(&dlg);
    constrainListWidget(list);
    for (const auto &cand : std::as_const(m_migrateCandidates)) {
        const QString srcName = cand.externalSourceName.isEmpty() ? cand.externalSourceId : cand.externalSourceName;
        list->addItem(QStringLiteral("%1  [%2]").arg(cand.displayTitle(), srcName));
    }
    list->setCurrentRow(0);
    lay->addWidget(list, 1);

    int pickedRow = -1;
    auto *btnRow = new QHBoxLayout();
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), &dlg);
    cancelBtn->setMinimumHeight(40);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    auto *migBtn = new QPushButton(QStringLiteral("⇄ Migrate && Transfer Progress"), &dlg);
    migBtn->setObjectName(QStringLiteral("PrimaryButton"));
    migBtn->setMinimumHeight(40);
    connect(migBtn, &QPushButton::clicked, &dlg, [&]() {
        pickedRow = list->currentRow();
        dlg.accept();
    });
    btnRow->addWidget(cancelBtn, 1);
    btnRow->addWidget(migBtn, 2);
    lay->addLayout(btnRow);

    if (dlg.exec() == QDialog::Accepted && pickedRow >= 0 && pickedRow < m_migrateCandidates.size())
        applyMigrationToTarget(m_migrateCandidates.at(pickedRow));
}

void MangaDeckWindow::applyMigrationToTarget(const KavitaSeries &target) {
    m_migrateChosenTarget = target;
    m_migrateAwaitingDetail = true;
    setLoading(true);
    if (target.externalBackend == QLatin1String("suwayomi")) {
        m_suwayomi->fetchMangaDetailAndChapters(target.suwayomiMangaId);
    } else {
        const QString libId = target.externalLibraryId.isEmpty() ? currentExtensionLibraryId() : target.externalLibraryId;
        m_mangayomi->fetchMangaDetail(libId, target.externalSourceId, target.externalUrl);
    }
}

void MangaDeckWindow::finalizeMigrationWithChapters(const KavitaSeries &series, QVector<KavitaChapter> chapters) {
    KavitaSeries migrated = series;
    if (migrated.externalSourceName.isEmpty())
        migrated.externalSourceName = m_migrateChosenTarget.externalSourceName;
    if (migrated.name.isEmpty())
        migrated.name = m_migrateChosenTarget.displayTitle();
    migrated.favorite = m_migrateSourceSeries.favorite;
    migrated.tags = m_migrateSourceSeries.tags;
    migrated.tagTimestamps = m_migrateSourceSeries.tagTimestamps;
    migrated.inLibrary = true;

    int matchedRow = 0;
    double bestDiff = 1e9;
    if (m_migrateTargetChapterNum >= 0.0 && !chapters.isEmpty()) {
        for (int i = 0; i < chapters.size(); ++i) {
            const double num = parseChapterNumberValue(chapters.at(i));
            if (num >= 0.0) {
                const double diff = std::fabs(num - m_migrateTargetChapterNum);
                if (diff < bestDiff) {
                    bestDiff = diff;
                    matchedRow = i;
                }
            }
        }
        for (int i = 0; i < matchedRow; ++i) {
            chapters[i].pagesRead = std::max(1, chapters[i].pages);
            if (migrated.externalBackend == QLatin1String("suwayomi") && chapters[i].suwayomiChapterId > 0)
                m_suwayomi->saveChapterProgress(chapters[i].suwayomiChapterId, chapters[i].pagesRead, true);
        }
        if (matchedRow >= 0 && matchedRow < chapters.size()) {
            chapters[matchedRow].pagesRead = std::max(chapters[matchedRow].pagesRead, m_migrateTargetPageRead);
            if (migrated.externalBackend == QLatin1String("suwayomi") && chapters[matchedRow].suwayomiChapterId > 0)
                m_suwayomi->saveChapterProgress(chapters[matchedRow].suwayomiChapterId, chapters[matchedRow].pagesRead, false);
        }
    }

    const QString libId = migrated.externalLibraryId.isEmpty() ? currentExtensionLibraryId() : migrated.externalLibraryId;
    if (migrated.externalBackend == QLatin1String("mangayomi_js")) {
        if (m_migrateSourceSeries.inLibrary)
            KavitaConfigStore::removeJsManga(libId, m_migrateSourceSeries.externalUniqueKey());
        KavitaConfigStore::saveJsManga(libId, migrated);
        refreshJsSavedLibrary();
    } else if (migrated.externalBackend == QLatin1String("suwayomi")) {
        if (m_migrateSourceSeries.inLibrary && m_migrateSourceSeries.suwayomiMangaId > 0)
            m_suwayomi->setMangaInLibrary(m_migrateSourceSeries.suwayomiMangaId, false);
        if (migrated.suwayomiMangaId > 0)
            m_suwayomi->setMangaInLibrary(migrated.suwayomiMangaId, true);
    }
    persistSeriesUserMeta(migrated);

    m_detailSeries = migrated;
    m_hasDetailSeries = true;
    m_detailChapters = chapters;
    m_selectedDetailChapterIdx = std::clamp(matchedRow, 0, std::max(0, static_cast<int>(m_detailChapters.size()) - 1));
    applyChaptersFilterAndSort();
    updateDetailCardUi();

    if (m_migrateReturnToReader && !m_detailChapters.isEmpty()) {
        openDetailChapterAt(m_selectedDetailChapterIdx, m_migrateTargetPageRead);
    }
}

// ---------------------------------------------------------------------------
// Theme, Config, Telemetry, Screen Routing, Events & Keyboard/Gamepad
// ---------------------------------------------------------------------------

void MangaDeckWindow::setLoading(bool loading) {
    if (m_loadingBar)
        m_loadingBar->setVisible(loading);
}

void MangaDeckWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoManga));
    if (m_headerBar) m_headerBar->setThemeMode(mode);
    if (m_loginThemeBtn) m_loginThemeBtn->setText(duoshared::themeModeDisplayName(mode));
    if (m_stageWin) m_stageWin->applyTheme(mode);
}

void MangaDeckWindow::setThemeMode(duoshared::ThemeMode mode, bool persist) {
    m_cfg.themeMode = duoshared::themeModeKey(mode);
    applyTheme(mode);
    syncReaderControlState();
    if (persist)
        scheduleConfigSave(true);
}

void MangaDeckWindow::scheduleConfigSave(bool immediateAsync) {
    if (immediateAsync) {
        if (m_configSaveTimer && m_configSaveTimer->isActive())
            m_configSaveTimer->stop();
        KavitaConfigStore::saveConfigAsync(m_cfg);
        return;
    }
    if (m_configSaveTimer)
        m_configSaveTimer->start();
}

void MangaDeckWindow::saveConfigImmediate() {
    if (m_configSaveTimer && m_configSaveTimer->isActive())
        m_configSaveTimer->stop();
    KavitaConfigStore::save(m_cfg);
}

void MangaDeckWindow::setScreenSummary(const QString &summary) {
    m_screenSummary = summary;
    if (m_aboutScreenLabel)
        m_aboutScreenLabel->setText(summary);
}

void MangaDeckWindow::updateTelemetry() {
    if (m_headerBar)
        m_headerBar->setUserText(duoshared::readDeviceTelemetry());
}

void MangaDeckWindow::handleAuthErrorInline(const QString &err) {
    // NEVER dump the user out of Library to a Kavita Login screen on startup or non-Kavita auth errors!
    if (m_libMgrStatusLabel)
        m_libMgrStatusLabel->setText(err);
    if (m_libShowcaseMeta)
        m_libShowcaseMeta->setText(err + QStringLiteral(" — Check Settings → Libraries"));
}

void MangaDeckWindow::syncOskMirror() {
    if (!m_stageWin || !m_oskWatcher || !m_rootStack || !m_oskPlaceholder)
        return;
    const bool shouldDock = m_cfg.mirrorTopOnKeyboard && m_oskWatcher->isKeyboardOpen();
    if (shouldDock && !m_stageWin->isDeckDocked()) {
        m_stageWin->dockInteractiveDeck(m_rootStack);
        m_oskPlaceholder->show();
    } else if (!shouldDock && m_stageWin->isDeckDocked()) {
        m_oskPlaceholder->hide();
        m_stageWin->undockInteractiveDeck(m_rootLayout, this);
    }
}

void MangaDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assign) {
    m_lastDualScreen = assign.dualScreen;
    setScreenSummary(assign.summary);
    updateDualScreenListVisibility();
    syncStageBrowser();
}

void MangaDeckWindow::onStageChapterStateChanged(const KavitaChapter &chapter, int currentPage, bool active) {
    if (active) {
        if (m_lastSessionPage >= 0 && currentPage != m_lastSessionPage)
            ++m_sessionPagesTurned;
        m_lastSessionPage = currentPage;

        if (m_readingChapterRow >= 0 && m_readingChapterRow < m_readingChapters.size()) {
            m_readingChapters[m_readingChapterRow].pages = std::max(m_readingChapters[m_readingChapterRow].pages, chapter.pages);
            m_readingChapters[m_readingChapterRow].pagesRead = std::max(m_readingChapters[m_readingChapterRow].pagesRead, currentPage + 1);
            if (chapter.externalBackend == QLatin1String("suwayomi") && chapter.suwayomiChapterId > 0) {
                const bool done = (chapter.pages > 0 && currentPage + 1 >= chapter.pages);
                m_suwayomi->saveChapterProgress(chapter.suwayomiChapterId, currentPage, done);
            }
        }
        m_readingSeries.lastPageRead = currentPage + 1;
        m_readingSeries.lastReadEpochMs = QDateTime::currentMSecsSinceEpoch();
        persistSeriesUserMeta(m_readingSeries);
        syncLoupeWidget();
    }
    updateReaderTabVisibility();
    updateReaderMetricsUi();
}

void MangaDeckWindow::onStageChapterStepRequested(int delta) {
    if (m_readingChapters.isEmpty() || m_readingChapterRow < 0)
        return;
    const int next = m_readingChapterRow + delta;
    if (next < 0 || next >= m_readingChapters.size()) {
        if (m_stageWin)
            m_stageWin->showTransientBanner(delta > 0 ? QStringLiteral("End of Series") : QStringLiteral("First Chapter"));
        return;
    }
    openReadingChapterAt(next, 0);
}

void MangaDeckWindow::onStageAutoChapterFlowRequested(int delta) {
    if (m_readingChapters.isEmpty() || m_readingChapterRow < 0)
        return;
    const int next = m_readingChapterRow + delta;
    if (next < 0 || next >= m_readingChapters.size())
        return;
    if (m_stageWin)
        m_stageWin->showTransientBanner(QStringLiteral("%1 %2").arg(delta > 0 ? QStringLiteral("Next →") : QStringLiteral("← Prev"),
                                                                    m_readingChapters.at(next).displayTitle()));
    openReadingChapterAt(next, delta > 0 ? 0 : -2);
}

void MangaDeckWindow::onStagePrefetchChapterRequested(int delta) {
    if (m_readingChapters.isEmpty() || m_readingChapterRow < 0)
        return;
    const int target = m_readingChapterRow + delta;
    if (target < 0 || target >= m_readingChapters.size())
        return;
    const auto &ch = m_readingChapters.at(target);
    if ((ch.externalBackend == QLatin1String("mangayomi_js") || ch.externalBackend == QLatin1String("suwayomi")) &&
        !ch.isDownloadedOffline && ch.externalPageUrls.isEmpty()) {
        requestExternalChapterPages(ch, target, QStringLiteral("prefetch"), 0);
    } else if (m_client && ch.pages > 0) {
        const int hi = std::min(ch.pages - 1, 2);
        for (int p = 0; p <= hi; ++p)
            m_client->requestPageImage(ch, p);
    }
}

bool MangaDeckWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::Wheel && m_stageWin && m_stageWin->hasActiveChapter() &&
        m_tabStack && m_tabStack->currentIndex() == TabReader) {
        auto *w = qobject_cast<QWidget *>(watched);
        if (w && (w == this || isAncestorOf(w))) {
            auto *we = static_cast<QWheelEvent *>(event);
            m_stageWin->forwardWheelEvent(we);
            we->accept();
            return true;
        }
    }
    if ((event->type() == QEvent::MouseButtonPress || event->type() == QEvent::TouchBegin) &&
        m_cfg.autoDimDeck && !m_deckAsleep) {
        resetReaderIdleTimer();
    }
    return QWidget::eventFilter(watched, event);
}

void MangaDeckWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    if (m_darkTrackpad && m_darkTrackpad->isActive())
        m_darkTrackpad->setGeometry(rect());
}

void MangaDeckWindow::keyPressEvent(QKeyEvent *event) {
    if (m_stageWin && m_stageWin->hasActiveChapter() && m_tabStack && m_tabStack->currentIndex() == TabReader) {
        const auto dpadMode = parseDpadScrollMode(m_cfg.dpadScrollMode);
        switch (event->key()) {
        case Qt::Key_Left:
            m_stageWin->panOrStepHorizontal(-1, 120);
            updateReaderMetricsUi();
            event->accept();
            return;
        case Qt::Key_Right:
            m_stageWin->panOrStepHorizontal(1, 120);
            updateReaderMetricsUi();
            event->accept();
            return;
        case Qt::Key_Up:
            if (m_stageWin->viewMode() != MangaViewMode::ContinuousScroll && m_stageWin->zoomPercent() <= 100 &&
                parsePageDpadMode(m_cfg.pageDpadMode) == PageDpadMode::LrOnly) {
                event->accept();
                return;
            }
            if (dpadMode == DpadScrollMode::Smooth) {
                m_keyScrollY = -1;
                syncSmoothScrollInputsToStage();
            } else if (dpadMode == DpadScrollMode::PageStep) {
                m_stageWin->panOrStepVertical(-1, 160);
            }
            event->accept();
            return;
        case Qt::Key_Down:
            if (m_stageWin->viewMode() != MangaViewMode::ContinuousScroll && m_stageWin->zoomPercent() <= 100 &&
                parsePageDpadMode(m_cfg.pageDpadMode) == PageDpadMode::LrOnly) {
                event->accept();
                return;
            }
            if (dpadMode == DpadScrollMode::Smooth) {
                m_keyScrollY = 1;
                syncSmoothScrollInputsToStage();
            } else if (dpadMode == DpadScrollMode::PageStep) {
                m_stageWin->panOrStepVertical(1, 160);
            }
            event->accept();
            return;
        case Qt::Key_Escape:
            if (m_deckAsleep) {
                setDeckSleep(false);
            } else {
                m_stageWin->closeChapter();
                updateReaderTabVisibility();
                switchTab(TabLibrary);
            }
            event->accept();
            return;
        default:
            break;
        }
    }
    QWidget::keyPressEvent(event);
}

void MangaDeckWindow::keyReleaseEvent(QKeyEvent *event) {
    if (!event->isAutoRepeat() && (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
        m_keyScrollY = 0;
        syncSmoothScrollInputsToStage();
    }
    QWidget::keyReleaseEvent(event);
}

void MangaDeckWindow::closeEvent(QCloseEvent *event) {
    setDeckSleep(false);
    if (m_stageWin)
        m_stageWin->flushReadingProgress();
    KavitaConfigStore::flushAsyncSaves();
    QWidget::closeEvent(event);
}

// ---------------------------------------------------------------------------
// Kavita REST & OPDS Slots
// ---------------------------------------------------------------------------

void MangaDeckWindow::onPingServer() {
    if (!m_client || !m_serverEdit)
        return;
    const QString url = m_serverEdit->text().trimmed();
    if (url.isEmpty())
        return;
    if (m_serverStatusLabel)
        m_serverStatusLabel->setText(QStringLiteral("Checking server…"));
    m_client->pingServer(url, m_cfg.authMode == QLatin1String("opds"));
}

void MangaDeckWindow::onServerPinged(bool ok, const QString &normalizedUrl, const QString &message) {
    if (m_testingLibraryServer) {
        m_testingLibraryServer = false;
        if (m_libMgrStatusLabel)
            m_libMgrStatusLabel->setText(ok ? QStringLiteral("✓ %1 (%2)").arg(message, normalizedUrl) : message);
        return;
    }
    if (ok && m_serverEdit && m_cfg.authMode != QLatin1String("opds"))
        m_serverEdit->setText(normalizedUrl);
    if (m_serverStatusLabel)
        m_serverStatusLabel->setText(message);
}

void MangaDeckWindow::onLogin() {
    if (!m_client)
        return;
    if (m_loginErrorLabel) m_loginErrorLabel->hide();
    const QString url = m_serverEdit ? m_serverEdit->text().trimmed() : QString();
    if (m_cfg.authMode == QLatin1String("opds")) {
        if (url.isEmpty())
            return;
        m_cfg.opdsUrl = url;
        upsertKavitaLibraryProfile();
        m_client->setConfig(m_cfg);
        m_rootStack->setCurrentIndex(1);
        switchTab(TabLibrary);
        navigateOpds(url, false);
        return;
    }
    const QString user = m_userEdit ? m_userEdit->text().trimmed() : QString();
    const QString pass = m_passEdit ? m_passEdit->text() : QString();
    m_client->login(url, user, pass);
}

void MangaDeckWindow::onAuthenticated(bool ok, const QString &username, const QString &token,
                                      const QString &apiKey, const QString &error) {
    setLoading(false);
    if (!ok) {
        if (m_loginErrorLabel) {
            m_loginErrorLabel->setText(error.isEmpty() ? QStringLiteral("Sign-in failed") : error);
            m_loginErrorLabel->show();
        }
        handleAuthErrorInline(error.isEmpty() ? QStringLiteral("Kavita authentication failed") : error);
        return;
    }
    if (m_loginErrorLabel) m_loginErrorLabel->hide();
    m_cfg.username = username;
    m_cfg.token = token;
    m_cfg.apiKey = apiKey;
    if (m_serverEdit && !m_serverEdit->text().trimmed().isEmpty())
        m_cfg.serverUrl = KavitaClient::normalizeUrl(m_serverEdit->text().trimmed());
    upsertKavitaLibraryProfile();
    if (m_client)
        m_client->setConfig(m_cfg);
    if (m_rootStack)
        m_rootStack->setCurrentIndex(1);
    rebuildLibrarySwitcherBar();
    refreshLibraryManagerList();
    updateActiveLibraryHeaderLabel();
    m_allLibrarySeries.clear();
    m_filteredLibrarySeries.clear();
    switchTab(TabLibrary);
    fetchKavitaHome();
}

void MangaDeckWindow::onLibrariesLoaded(bool ok, const QVector<KavitaLibrary> &libs, const QString &error) {
    if (!ok) {
        handleAuthErrorInline(error);
        return;
    }
    m_kavitaShelves = libs;
    if (m_kavitaShelfCombo) {
        m_syncingUi = true;
        m_kavitaShelfCombo->clear();
        m_kavitaShelfCombo->addItem(QStringLiteral("On Deck"), QStringLiteral("on_deck"));
        m_kavitaShelfCombo->addItem(QStringLiteral("All Series"), QStringLiteral("all"));
        for (const auto &l : libs)
            m_kavitaShelfCombo->addItem(l.name, QStringLiteral("lib:%1").arg(l.id));
        const int idx = m_kavitaShelfCombo->findData(m_kavitaShelfMode);
        m_kavitaShelfCombo->setCurrentIndex(idx >= 0 ? idx : 0);
        m_kavitaShelfCombo->setVisible(true);
        m_syncingUi = false;
    }
}

void MangaDeckWindow::onOnDeckLoaded(bool ok, const QVector<KavitaSeries> &series, const QString &error) {
    setLoading(false);
    if (!ok) {
        handleAuthErrorInline(error);
        return;
    }
    if (m_kavitaShelfMode != QLatin1String("on_deck"))
        return;
    m_allLibrarySeries = series;
    applySeriesMetaToList(m_allLibrarySeries);
    applyLibraryFilterAndSort();
}

void MangaDeckWindow::onLibrarySeriesLoaded(int, bool ok, const QVector<KavitaSeries> &series, const QString &error) {
    setLoading(false);
    if (!ok) {
        handleAuthErrorInline(error);
        return;
    }
    m_allLibrarySeries = series;
    applySeriesMetaToList(m_allLibrarySeries);
    applyLibraryFilterAndSort();
}

void MangaDeckWindow::onSearchResultsLoaded(bool ok, const QVector<KavitaSeries> &series, const QString &error) {
    setLoading(false);
    if (!ok) {
        handleAuthErrorInline(error);
        return;
    }
    m_allLibrarySeries = series;
    applySeriesMetaToList(m_allLibrarySeries);
    applyLibraryFilterAndSort();
}

void MangaDeckWindow::onSeriesVolumesLoaded(int seriesId, bool ok, const QVector<KavitaVolume> &volumes, const QString &error) {
    setLoading(false);
    if (!ok) {
        if (m_detailMetaLabel) m_detailMetaLabel->setText(error);
        return;
    }
    if (!m_hasDetailSeries || m_detailSeries.id != seriesId)
        return;
    m_detailChapters.clear();
    for (const auto &vol : volumes) {
        for (auto ch : vol.chapters) {
            if (ch.seriesTitle.isEmpty())
                ch.seriesTitle = m_detailSeries.displayTitle();
            if (ch.volumeName.isEmpty())
                ch.volumeName = vol.name;
            m_detailChapters.append(ch);
        }
    }
    m_detailSeries.totalChapters = m_detailChapters.size();
    applyChaptersFilterAndSort();
    updateDetailCardUi();
}

void MangaDeckWindow::onOpdsCatalogLoaded(const QString &, bool ok, const QVector<KavitaSeries> &entries, const QString &error) {
    setLoading(false);
    if (!ok) {
        handleAuthErrorInline(error);
        return;
    }
    m_currentOpdsUrl = m_pendingOpdsUrl;
    if (m_opdsBackBtn)
        m_opdsBackBtn->setVisible(!m_opdsHistory.isEmpty());
    m_allLibrarySeries = entries;
    applySeriesMetaToList(m_allLibrarySeries);
    applyLibraryFilterAndSort();
}

void MangaDeckWindow::onChapterInfoLoaded(int chapterId, bool ok, int pages, int seriesFormat, const QString &) {
    if (ok && m_stageWin)
        m_stageWin->applyChapterInfo(chapterId, pages, seriesFormat);
}

void MangaDeckWindow::onCoverReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (pixmap.isNull())
        return;
    if (m_coverCache.size() >= 180)
        m_coverCache.clear();
    m_coverCache.insert(cacheKey, pixmap);

    if (m_selectedLibraryRow >= 0 && m_selectedLibraryRow < m_filteredLibrarySeries.size() &&
        seriesCoverCacheKey(m_filteredLibrarySeries.at(m_selectedLibraryRow)) == cacheKey) {
        updateLibraryShowcaseCard(m_selectedLibraryRow);
    }
    if (m_hasDetailSeries && seriesCoverCacheKey(m_detailSeries) == cacheKey)
        updateDetailCardUi();
    if (m_selectedDiscoverRow >= 0 && m_selectedDiscoverRow < m_discoverMangas.size() &&
        seriesCoverCacheKey(m_discoverMangas.at(m_selectedDiscoverRow)) == cacheKey) {
        updateDiscoverPreviewCard(m_selectedDiscoverRow);
    }
}

void MangaDeckWindow::onOfflineDownloadProgress(const QString &, int donePages, int totalPages) {
    const int pct = (totalPages > 0) ? (donePages * 100 / totalPages) : 0;
    if (m_detailDlBar) {
        m_detailDlBar->show();
        m_detailDlBar->setValue(pct);
    }
    if (m_libShowcaseDlBar) {
        m_libShowcaseDlBar->show();
        m_libShowcaseDlBar->setValue(pct);
    }
    refreshDownloadQueueUi();
}

void MangaDeckWindow::onOfflineDownloadFinished(const QString &chapterKey, bool ok, const QString &) {
    if (m_client)
        m_client->refreshOfflineIndex();
    if (ok) {
        for (auto &ch : m_detailChapters) {
            if (ch.uniqueKey() == chapterKey) {
                ch.isDownloadedOffline = true;
                ch.offlineCbzPath = KavitaConfigStore::chapterCbzPath(chapterKey);
            }
        }
        for (auto &ch : m_readingChapters) {
            if (ch.uniqueKey() == chapterKey) {
                ch.isDownloadedOffline = true;
                ch.offlineCbzPath = KavitaConfigStore::chapterCbzPath(chapterKey);
            }
        }
    }
    if (m_client && m_client->pendingDownloadCount() == 0) {
        if (m_detailDlBar) m_detailDlBar->hide();
        if (m_libShowcaseDlBar) m_libShowcaseDlBar->hide();
    }
    refreshOfflineList();
    refreshDownloadQueueUi();
    if (m_hasDetailSeries) {
        applyChaptersFilterAndSort();
        updateDetailCardUi();
    }
    updateLibraryShowcaseCard(m_selectedLibraryRow);
    if (m_stageContext == StageBrowserContext::Library)
        syncStageBrowser();
}

// ---------------------------------------------------------------------------
// Suwayomi Client Slots
// ---------------------------------------------------------------------------

void MangaDeckWindow::onSuwayomiServerPinged(bool ok, const QString &normalizedUrl, const QString &message) {
    m_testingLibraryServer = false;
    if (m_libMgrStatusLabel)
        m_libMgrStatusLabel->setText(ok ? QStringLiteral("✓ %1 (%2)").arg(message, normalizedUrl) : message);
}

void MangaDeckWindow::onSuwayomiReposLoaded(bool ok, const QStringList &repos, const QString &) {
    if (!ok)
        return;
    m_suwayomiRepos = repos;
    refreshSourcesRepoCombo();
}

void MangaDeckWindow::onSuwayomiReposSaved(bool ok, const QStringList &repos, const QString &error) {
    setLoading(false);
    if (!ok) {
        if (m_srcStatusLabel) m_srcStatusLabel->setText(QStringLiteral("Repo error: %1").arg(error));
        return;
    }
    m_suwayomiRepos = repos;
    refreshSourcesRepoCombo();
    m_suwayomi->fetchExtensions();
}

void MangaDeckWindow::onSuwayomiExtensionsLoaded(bool ok, const QVector<MangaExtensionMeta> &extensions, const QString &error) {
    setLoading(false);
    if (!ok) {
        if (m_srcStatusLabel) m_srcStatusLabel->setText(QStringLiteral("Extensions error: %1").arg(error));
        return;
    }
    m_extCatalog = extensions;
    if (m_srcStatusLabel)
        m_srcStatusLabel->setText(QStringLiteral("%1 source(s) available").arg(m_extCatalog.size()));
    applySourcesCatalogFilter();
}

void MangaDeckWindow::onSuwayomiExtensionUpdated(bool ok, const MangaExtensionMeta &ext, const QString &error) {
    setLoading(false);
    if (!ok) {
        if (m_srcStatusLabel) m_srcStatusLabel->setText(QStringLiteral("Update failed: %1").arg(error));
        return;
    }
    for (auto &cur : m_extCatalog) {
        if (cur.id == ext.id) {
            cur = ext;
            break;
        }
    }
    if (m_srcStatusLabel)
        m_srcStatusLabel->setText(ext.installed ? QStringLiteral("Installed %1").arg(ext.name)
                                                : QStringLiteral("Removed %1").arg(ext.name));
    applySourcesCatalogFilter();
    m_suwayomi->fetchSources();
}

void MangaDeckWindow::onSuwayomiSourcesLoaded(bool ok, const QVector<MangaSourceMeta> &sources, const QString &) {
    setLoading(false);
    if (!ok)
        return;
    m_extSources = sources;
    rebuildDiscoverSourceButtons();
    if (m_tabStack && m_tabStack->currentIndex() == TabDiscover && m_discoverMangas.isEmpty() && !m_extSources.isEmpty())
        loadDiscoverFeed(1, false);
}

void MangaDeckWindow::onSuwayomiSourceMangaLoaded(const QString &sourceId, const QString &, int, bool ok,
                                                  const QVector<KavitaSeries> &mangas, bool hasNextPage, const QString &error) {
    if (m_migrateSearching) {
        for (const auto &m : mangas) {
            if (m.externalSourceId != m_migrateSourceSeries.externalSourceId)
                m_migrateCandidates.append(m);
        }
        --m_migratePendingSuwayomi;
        if (m_migratePendingSuwayomi <= 0) {
            m_migrateSearching = false;
            setLoading(false);
            presentMigrationCandidatesDialog();
        }
        return;
    }

    m_discoverPendingFanout = std::max(0, m_discoverPendingFanout - 1);
    if (m_discoverPendingFanout == 0) {
        setLoading(false);
        m_discoverLoadingMore = false;
    }
    if (!ok) {
        if (m_discoverStatusLabel) m_discoverStatusLabel->setText(error);
        return;
    }
    m_discoverHasNext = m_discoverHasNext || hasNextPage;
    QString srcName;
    for (const auto &s : std::as_const(m_extSources)) {
        if (s.id == sourceId) { srcName = s.name; break; }
    }
    QVector<MangaStageListEntry> appendedStage;
    for (auto m : mangas) {
        if (m.externalSourceName.isEmpty()) m.externalSourceName = srcName;
        const QString k = m.externalUniqueKey();
        if (m_discoverSeenKeys.contains(k))
            continue;
        m_discoverSeenKeys.insert(k);
        m.inLibrary = isSeriesInLibrary(m);
        m_discoverMangas.append(m);
        if (m_discoverLocalList) {
            auto *it = new QListWidgetItem(formatSeriesRowLine(m), m_discoverLocalList);
            it->setSizeHint(QSize(0, 68));
        }
        MangaStageListEntry e;
        e.title = m.displayTitle();
        e.subtitle = formatSeriesSubtitle(m);
        e.coverKey = seriesCoverCacheKey(m);
        e.coverUrl = m.coverUrl;
        e.coverHeaders = coverHeadersForSeries(m);
        e.inLibrary = m.inLibrary;
        const auto h = KavitaConfigStore::lookupMangaHealth(m_mangaHealthMap, m);
        if (h.checkedAtEpochMs > 0 && h.broken) { e.broken = true; e.brokenReason = h.reason; }
        appendedStage.append(std::move(e));
    }
    if (m_discoverPageLabel)
        m_discoverPageLabel->setText(QStringLiteral("%1 loaded").arg(m_discoverMangas.size()));
    if (m_discoverStatusLabel)
        m_discoverStatusLabel->setText(QStringLiteral("%1 title(s)").arg(m_discoverMangas.size()));
    if (m_selectedDiscoverRow < 0 && !m_discoverMangas.isEmpty()) {
        m_selectedDiscoverRow = 0;
        if (m_discoverLocalList) m_discoverLocalList->setCurrentRow(0);
    }
    updateDiscoverPreviewCard(m_selectedDiscoverRow);
    if (m_tabStack && m_tabStack->currentIndex() == TabDiscover) {
        if (m_discoverPage > 1 && m_stageContext == StageBrowserContext::Discover && m_stageWin)
            m_stageWin->appendLibraryBrowserEntries(QStringLiteral("%1 loaded").arg(m_discoverMangas.size()), appendedStage);
        else
            syncStageBrowser();
    }
}

void MangaDeckWindow::onSuwayomiLibraryLoaded(bool ok, const QVector<KavitaSeries> &mangas, const QString &error) {
    setLoading(false);
    if (!ok) {
        handleAuthErrorInline(error);
        return;
    }
    const auto *active = m_cfg.activeLibrary();
    if (active && active->type == MangaLibraryType::Suwayomi) {
        m_allLibrarySeries = mangas;
        applySeriesMetaToList(m_allLibrarySeries);
        applyLibraryFilterAndSort();
    }
    syncDiscoverLibraryBadges();
}

void MangaDeckWindow::onSuwayomiMangaDetailLoaded(int mangaId, bool ok, const KavitaSeries &series,
                                                  const QVector<KavitaChapter> &chapters, const QString &error) {
    setLoading(false);
    if (m_migrateAwaitingDetail && m_migrateChosenTarget.suwayomiMangaId == mangaId) {
        m_migrateAwaitingDetail = false;
        if (ok) finalizeMigrationWithChapters(series, chapters);
        return;
    }
    if (!ok) {
        if (m_detailMetaLabel) m_detailMetaLabel->setText(QStringLiteral("Source error: %1").arg(error));
        return;
    }
    if (!m_hasDetailSeries || m_detailSeries.suwayomiMangaId != mangaId)
        return;
    m_detailSeries = series;
    KavitaConfigStore::applySeriesMeta(m_detailSeries, m_seriesMetaMap);
    m_detailChapters = chapters;
    if (m_client) {
        m_client->refreshOfflineIndex();
        for (auto &ch : m_detailChapters) {
            if (m_client->isChapterOffline(ch.uniqueKey()))
                ch.isDownloadedOffline = true;
        }
    }
    m_detailSeries.totalChapters = m_detailChapters.size();
    applyChaptersFilterAndSort();
    updateDetailCardUi();
}

void MangaDeckWindow::onSuwayomiMangaDetailProbed(const QString &probeKey, int mangaId, bool readable,
                                                  int, const QString &reason) {
    ++m_suwayomiProbeDone;
    if (!readable)
        ++m_suwayomiProbeBroken;
    applyHealthResultToUi(probeKey, QStringLiteral("suw_m_%1").arg(mangaId), !readable, reason);
    QTimer::singleShot(40, this, &MangaDeckWindow::pumpSuwayomiReadabilityProbe);
}

void MangaDeckWindow::onSuwayomiLibraryToggled(int mangaId, bool ok, bool inLibrary, const QString &) {
    if (!ok)
        return;
    if (m_hasDetailSeries && m_detailSeries.suwayomiMangaId == mangaId) {
        m_detailSeries.inLibrary = inLibrary;
        updateDetailCardUi();
    }
    m_suwayomi->fetchLibraryMangas();
}

void MangaDeckWindow::onSuwayomiChapterPagesLoaded(int chapterId, const QString &requestTag, bool ok,
                                                   const QStringList &pageUrls, const QString &error) {
    const bool isPrefetch = requestTag.startsWith(QLatin1String("prefetch:"));
    const bool isDownloadAll = requestTag.startsWith(QLatin1String("download_all:"));
    if (!isPrefetch && !isDownloadAll)
        setLoading(false);
    if (!ok || pageUrls.isEmpty()) {
        if (!isPrefetch && m_detailMetaLabel && !error.isEmpty())
            m_detailMetaLabel->setText(QStringLiteral("Page error: %1").arg(error));
        if (isDownloadAll && !m_pendingExtDownloadRows.isEmpty()) {
            const int nextRow = m_pendingExtDownloadRows.takeFirst();
            requestExternalChapterPages(m_detailChapters.at(nextRow), nextRow, QStringLiteral("download_all"), 0);
        }
        return;
    }

    auto patchList = [&](QVector<KavitaChapter> &list) -> int {
        for (int i = 0; i < list.size(); ++i) {
            if (list[i].suwayomiChapterId == chapterId) {
                list[i].externalPageUrls = pageUrls;
                list[i].pages = pageUrls.size();
                list[i].pageHeaders = m_suwayomi->authHeaders();
                return i;
            }
        }
        return -1;
    };
    const int dIdx = patchList(m_detailChapters);
    const int rIdx = patchList(m_readingChapters);

    if (isPrefetch && rIdx >= 0 && m_client) {
        const int hi = std::min(static_cast<int>(pageUrls.size()) - 1, 2);
        for (int p = 0; p <= hi; ++p)
            m_client->requestPageImage(m_readingChapters.at(rIdx), p);
        return;
    }
    if (isDownloadAll) {
        if (dIdx >= 0 && m_client)
            m_client->downloadChapterOffline(m_detailChapters.at(dIdx));
        if (!m_pendingExtDownloadRows.isEmpty()) {
            const int nextRow = m_pendingExtDownloadRows.takeFirst();
            requestExternalChapterPages(m_detailChapters.at(nextRow), nextRow, QStringLiteral("download_all"), 0);
        }
        return;
    }
    if (m_pendingExternalAction == QLatin1String("download") && dIdx >= 0 && m_client) {
        m_pendingExternalAction.clear();
        m_client->downloadChapterOffline(m_detailChapters.at(dIdx));
    } else if (m_pendingExternalAction == QLatin1String("open") && rIdx >= 0) {
        m_pendingExternalAction.clear();
        openReadingChapterAt(rIdx, m_pendingExternalStartPage);
    }
}

// ---------------------------------------------------------------------------
// Mangayomi JS Engine Slots
// ---------------------------------------------------------------------------

void MangaDeckWindow::onJsRepoLoaded(const QString &libraryId, const QString &, bool ok,
                                     const QVector<MangaExtensionMeta> &extensions, const QString &error) {
    if (libraryId != m_activeExtLibId && libraryId != currentExtensionLibraryId())
        return;
    setLoading(false);
    if (!ok) {
        if (m_srcStatusLabel)
            m_srcStatusLabel->setText(error.isEmpty() ? QStringLiteral("Repository load failed.") : error);
        return;
    }
    for (const auto &e : extensions) {
        bool found = false;
        for (auto &cur : m_extCatalog) {
            if (cur.id == e.id) {
                const bool wasInst = cur.installed;
                const QString lp = cur.localPath;
                cur = e;
                if (wasInst) {
                    cur.installed = true;
                    if (cur.localPath.isEmpty()) cur.localPath = lp;
                }
                found = true;
                break;
            }
        }
        if (!found)
            m_extCatalog.append(e);
    }
    if (m_srcStatusLabel)
        m_srcStatusLabel->setText(QStringLiteral("%1 source(s) available").arg(m_extCatalog.size()));
    applySourcesCatalogFilter();
}

void MangaDeckWindow::onJsExtensionInstalled(const QString &libraryId, bool ok,
                                             const MangaExtensionMeta &ext, const QString &error) {
    if (libraryId != m_activeExtLibId && libraryId != currentExtensionLibraryId())
        return;
    setLoading(false);
    if (!ok) {
        if (m_srcStatusLabel) m_srcStatusLabel->setText(QStringLiteral("Install failed: %1").arg(error));
        return;
    }
    bool found = false;
    for (auto &cur : m_extCatalog) {
        if (cur.id == ext.id) {
            cur = ext;
            found = true;
            break;
        }
    }
    if (!found)
        m_extCatalog.append(ext);
    if (m_srcStatusLabel) m_srcStatusLabel->setText(QStringLiteral("Installed %1").arg(ext.name));
    refreshJsInstalledSources();
}

void MangaDeckWindow::onJsExtensionUninstalled(const QString &libraryId, const QString &extId) {
    if (libraryId != m_activeExtLibId && libraryId != currentExtensionLibraryId())
        return;
    setLoading(false);
    for (auto &cur : m_extCatalog) {
        if (cur.id == extId) {
            cur.installed = false;
            cur.hasUpdate = false;
            break;
        }
    }
    if (m_srcStatusLabel) m_srcStatusLabel->setText(QStringLiteral("Removed source."));
    refreshJsInstalledSources();
}

void MangaDeckWindow::onJsMangaListLoaded(const QString &libraryId, const QString &, const QString &, int page,
                                          bool ok, const QVector<KavitaSeries> &mangas, bool hasNextPage, const QString &error) {
    if (libraryId != m_activeExtLibId && libraryId != currentExtensionLibraryId())
        return;
    setLoading(false);
    m_discoverLoadingMore = false;
    if (!ok) {
        if (m_discoverStatusLabel) m_discoverStatusLabel->setText(error);
        return;
    }
    m_discoverHasNext = hasNextPage;
    QVector<MangaStageListEntry> appendedStage;
    for (auto m : mangas) {
        const QString k = m.externalUniqueKey();
        if (m_discoverSeenKeys.contains(k))
            continue;
        m_discoverSeenKeys.insert(k);
        m.inLibrary = isSeriesInLibrary(m);
        m_discoverMangas.append(m);
        if (m_discoverLocalList) {
            const auto h = KavitaConfigStore::lookupMangaHealth(m_mangaHealthMap, m);
            const bool broken = (h.checkedAtEpochMs > 0 && h.broken);
            auto *it = new QListWidgetItem(broken ? (QStringLiteral("✕ ") + formatSeriesRowLine(m)) : formatSeriesRowLine(m),
                                           m_discoverLocalList);
            it->setSizeHint(QSize(0, 68));
            if (broken) it->setForeground(QColor(248, 113, 113));
        }
        MangaStageListEntry e;
        e.title = m.displayTitle();
        e.subtitle = formatSeriesSubtitle(m);
        e.coverKey = seriesCoverCacheKey(m);
        e.coverUrl = m.coverUrl;
        e.inLibrary = m.inLibrary;
        const auto h = KavitaConfigStore::lookupMangaHealth(m_mangaHealthMap, m);
        if (h.checkedAtEpochMs > 0 && h.broken) { e.broken = true; e.brokenReason = h.reason; }
        appendedStage.append(std::move(e));
    }
    if (m_discoverPageLabel)
        m_discoverPageLabel->setText(QStringLiteral("%1 loaded").arg(m_discoverMangas.size()));
    if (m_discoverStatusLabel)
        m_discoverStatusLabel->setText(QStringLiteral("%1 title(s)").arg(m_discoverMangas.size()));
    if (m_selectedDiscoverRow < 0 && !m_discoverMangas.isEmpty()) {
        m_selectedDiscoverRow = 0;
        if (m_discoverLocalList) m_discoverLocalList->setCurrentRow(0);
    }
    updateDiscoverPreviewCard(m_selectedDiscoverRow);
    if (m_tabStack && m_tabStack->currentIndex() == TabDiscover) {
        if (page > 1 && m_stageContext == StageBrowserContext::Discover && m_stageWin)
            m_stageWin->appendLibraryBrowserEntries(QStringLiteral("%1 loaded").arg(m_discoverMangas.size()), appendedStage);
        else
            syncStageBrowser();
    }
}

void MangaDeckWindow::onJsGlobalBrowseChunk(const QString &libraryId, const QString &, const QString &, int page,
                                            bool, const QVector<KavitaSeries> &mangas) {
    if (libraryId != m_activeExtLibId && libraryId != currentExtensionLibraryId())
        return;
    QVector<MangaStageListEntry> appendedStage;
    for (auto m : mangas) {
        const QString k = m.externalUniqueKey();
        if (m_discoverSeenKeys.contains(k))
            continue;
        m_discoverSeenKeys.insert(k);
        m.inLibrary = isSeriesInLibrary(m);
        m_discoverMangas.append(m);
        if (m_discoverLocalList) {
            const auto h = KavitaConfigStore::lookupMangaHealth(m_mangaHealthMap, m);
            const bool broken = (h.checkedAtEpochMs > 0 && h.broken);
            auto *it = new QListWidgetItem(broken ? (QStringLiteral("✕ ") + formatSeriesRowLine(m)) : formatSeriesRowLine(m),
                                           m_discoverLocalList);
            it->setSizeHint(QSize(0, 68));
            if (broken) it->setForeground(QColor(248, 113, 113));
        }
        MangaStageListEntry e;
        e.title = m.displayTitle();
        e.subtitle = formatSeriesSubtitle(m);
        e.coverKey = seriesCoverCacheKey(m);
        e.coverUrl = m.coverUrl;
        e.inLibrary = m.inLibrary;
        const auto h = KavitaConfigStore::lookupMangaHealth(m_mangaHealthMap, m);
        if (h.checkedAtEpochMs > 0 && h.broken) { e.broken = true; e.brokenReason = h.reason; }
        appendedStage.append(std::move(e));
    }
    if (m_discoverPageLabel)
        m_discoverPageLabel->setText(QStringLiteral("%1 loaded").arg(m_discoverMangas.size()));
    if (m_selectedDiscoverRow < 0 && !m_discoverMangas.isEmpty()) {
        m_selectedDiscoverRow = 0;
        if (m_discoverLocalList) m_discoverLocalList->setCurrentRow(0);
    }
    updateDiscoverPreviewCard(m_selectedDiscoverRow);
    if (m_tabStack && m_tabStack->currentIndex() == TabDiscover) {
        if (page > 1 && m_stageContext == StageBrowserContext::Discover && m_stageWin)
            m_stageWin->appendLibraryBrowserEntries(QStringLiteral("%1 loaded").arg(m_discoverMangas.size()), appendedStage);
        else
            syncStageBrowser();
    }
}

void MangaDeckWindow::onJsGlobalBrowseFinished(const QString &libraryId, int, bool, int totalMangas,
                                               int okSources, int failedSources) {
    if (libraryId != m_activeExtLibId && libraryId != currentExtensionLibraryId())
        return;
    setLoading(false);
    m_discoverLoadingMore = false;
    m_discoverHasNext = (totalMangas > 0);
    if (m_discoverStatusLabel) {
        m_discoverStatusLabel->setText(
            failedSources > 0
                ? QStringLiteral("%1 loaded from %2 source(s) (%3 unavailable)").arg(m_discoverMangas.size()).arg(okSources).arg(failedSources)
                : QStringLiteral("%1 loaded from %2 source(s)").arg(m_discoverMangas.size()).arg(okSources));
    }
}

void MangaDeckWindow::onJsGlobalSearchChunk(const QString &libraryId, const QString &extId, const QString &,
                                            const QVector<KavitaSeries> &mangas) {
    if (libraryId != m_activeExtLibId && libraryId != currentExtensionLibraryId())
        return;
    if (m_migrateSearching) {
        if (extId != m_migrateSourceSeries.externalSourceId) {
            for (const auto &m : mangas) {
                if (m.externalSourceId != m_migrateSourceSeries.externalSourceId)
                    m_migrateCandidates.append(m);
            }
        }
        return;
    }
    onJsGlobalBrowseChunk(libraryId, extId, {}, 1, false, mangas);
}

void MangaDeckWindow::onJsGlobalSearchFinished(const QString &libraryId, int totalMatches) {
    if (libraryId != m_activeExtLibId && libraryId != currentExtensionLibraryId())
        return;
    setLoading(false);
    m_discoverLoadingMore = false;
    if (m_migrateSearching) {
        m_migrateSearching = false;
        presentMigrationCandidatesDialog();
        return;
    }
    if (m_discoverStatusLabel)
        m_discoverStatusLabel->setText(QStringLiteral("Found %1 match(es)").arg(totalMatches));
}

void MangaDeckWindow::onJsMangaDetailLoaded(const QString &libraryId, const QString &extId, bool ok,
                                            const KavitaSeries &series, const QVector<KavitaChapter> &chapters,
                                            const QString &error) {
    if (libraryId != m_activeExtLibId && libraryId != currentExtensionLibraryId())
        return;
    setLoading(false);
    if (m_migrateAwaitingDetail && m_migrateChosenTarget.externalSourceId == extId) {
        m_migrateAwaitingDetail = false;
        if (ok) finalizeMigrationWithChapters(series, chapters);
        else if (m_detailMetaLabel) m_detailMetaLabel->setText(QStringLiteral("Migration failed: %1").arg(error));
        return;
    }
    if (!ok) {
        if (m_detailMetaLabel) m_detailMetaLabel->setText(QStringLiteral("Source error: %1 — tap ⇄ Migrate").arg(error));
        return;
    }
    if (!m_hasDetailSeries || m_detailSeries.externalSourceId != extId)
        return;
    m_detailSeries = series;
    KavitaConfigStore::applySeriesMeta(m_detailSeries, m_seriesMetaMap);
    m_detailSeries.inLibrary = isSeriesInLibrary(m_detailSeries) || series.inLibrary;
    m_detailChapters = chapters;
    if (m_client) {
        m_client->refreshOfflineIndex();
        for (auto &ch : m_detailChapters) {
            if (m_client->isChapterOffline(ch.uniqueKey()))
                ch.isDownloadedOffline = true;
        }
    }
    m_detailSeries.totalChapters = m_detailChapters.size();
    applyChaptersFilterAndSort();
    updateDetailCardUi();
}

void MangaDeckWindow::onJsChapterPagesLoaded(const QString &libraryId, const QString &, const QString &chapterUrl,
                                             const QString &requestTag, bool ok, const QStringList &pageUrls,
                                             const QMap<QString, QString> &headers, const QString &error) {
    if (libraryId != m_activeExtLibId && libraryId != currentExtensionLibraryId())
        return;
    const bool isPrefetch = requestTag.startsWith(QLatin1String("prefetch:"));
    const bool isDownloadAll = requestTag.startsWith(QLatin1String("download_all:"));
    if (!isPrefetch && !isDownloadAll)
        setLoading(false);
    if (!ok || pageUrls.isEmpty()) {
        if (!isPrefetch && m_detailMetaLabel && !error.isEmpty())
            m_detailMetaLabel->setText(QStringLiteral("Page error: %1").arg(error));
        if (isDownloadAll && !m_pendingExtDownloadRows.isEmpty()) {
            const int nextRow = m_pendingExtDownloadRows.takeFirst();
            requestExternalChapterPages(m_detailChapters.at(nextRow), nextRow, QStringLiteral("download_all"), 0);
        }
        return;
    }

    auto patchList = [&](QVector<KavitaChapter> &list) -> int {
        for (int i = 0; i < list.size(); ++i) {
            if (list[i].externalChapterUrl == chapterUrl) {
                list[i].externalPageUrls = pageUrls;
                list[i].pages = pageUrls.size();
                list[i].pageHeaders = headers;
                return i;
            }
        }
        return -1;
    };
    const int dIdx = patchList(m_detailChapters);
    const int rIdx = patchList(m_readingChapters);

    if (isPrefetch && rIdx >= 0 && m_client) {
        const int hi = std::min(static_cast<int>(pageUrls.size()) - 1, 2);
        for (int p = 0; p <= hi; ++p)
            m_client->requestPageImage(m_readingChapters.at(rIdx), p);
        return;
    }
    if (isDownloadAll) {
        if (dIdx >= 0 && m_client)
            m_client->downloadChapterOffline(m_detailChapters.at(dIdx));
        if (!m_pendingExtDownloadRows.isEmpty()) {
            const int nextRow = m_pendingExtDownloadRows.takeFirst();
            requestExternalChapterPages(m_detailChapters.at(nextRow), nextRow, QStringLiteral("download_all"), 0);
        }
        return;
    }
    if (m_pendingExternalAction == QLatin1String("download") && dIdx >= 0 && m_client) {
        m_pendingExternalAction.clear();
        m_client->downloadChapterOffline(m_detailChapters.at(dIdx));
    } else if (m_pendingExternalAction == QLatin1String("open") && rIdx >= 0) {
        m_pendingExternalAction.clear();
        openReadingChapterAt(rIdx, m_pendingExternalStartPage);
    }
}

void MangaDeckWindow::onJsMangaHealthProbed(const QString &mangaKey, const QString &sourceId, const QString &url,
                                            bool broken, const QString &reason) {
    KavitaSeries tmp;
    tmp.externalBackend = QStringLiteral("mangayomi_js");
    tmp.externalSourceId = sourceId;
    tmp.externalUrl = url;
    const QString canonical = mangaKey.isEmpty() ? KavitaConfigStore::readabilityKey(tmp) : mangaKey;
    applyHealthResultToUi(canonical, tmp.externalUniqueKey(), broken, reason);
}

void MangaDeckWindow::onJsMangaHealthProbeProgress(int doneCount, int totalCount, int brokenCount) {
    if (m_discoverStatusLabel) {
        m_discoverStatusLabel->setText(
            QStringLiteral("Checking %1 / %2 (%3 broken)…").arg(doneCount).arg(totalCount).arg(brokenCount));
    }
}

void MangaDeckWindow::onJsMangaHealthProbeFinished(int checkedCount, int brokenCount, bool cancelled) {
    m_discoverProbing = false;
    if (m_discoverCheckReadableBtn)
        m_discoverCheckReadableBtn->setText(QStringLiteral("🔍 Check Readable"));
    if (m_discoverStatusLabel) {
        m_discoverStatusLabel->setText(
            cancelled ? QStringLiteral("Check stopped (%1 checked, %2 broken).").arg(checkedCount).arg(brokenCount)
                      : QStringLiteral("Checked %1: %2 readable, %3 broken.")
                            .arg(checkedCount)
                            .arg(std::max(0, checkedCount - brokenCount))
                            .arg(brokenCount));
    }
}

} // namespace duomanga
