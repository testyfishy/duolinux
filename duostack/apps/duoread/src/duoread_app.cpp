#include "duoread_app.h"
#include "calibre_client.h"
#include "calibre_config.h"
#include "duo_dark_trackpad.h"
#include "duo_gamepad.h"
#include "duo_haptics.h"
#include "duo_icon.h"
#include "duo_osk.h"
#include "duo_paths.h"
#include "duo_power.h"
#include "duo_stage_gestures.h"
#include "duo_ui.h"
#include "epub_exporter.h"
#include "lnreader_engine.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QBuffer>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QTextBlock>
#include <QTextDocument>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace duoread {

namespace {

constexpr int kListCoverW = 44;
constexpr int kListCoverH = 64;
constexpr int kStageCoverW = 196;
constexpr int kStageCoverH = 280;
constexpr int kMaxContinuousChapters = 5;

QString formatBookListLine(const CalibreBook &b) {
    if (b.isSubsection) {
        return b.displayTitle() + QLatin1Char('\n') +
               (b.summary.isEmpty() ? QStringLiteral("OPDS Shelf / Sub-Catalog →") : b.summary.left(90));
    }
    QStringList meta;
    if (!b.author.isEmpty())
        meta.append(b.author);
    if (b.isDownloadedOffline)
        meta.append(QStringLiteral("[Offline]"));
    if (b.isRead)
        meta.append(QStringLiteral("[Read]"));
    else if (b.lastChapter > 0)
        meta.append(QStringLiteral("Ch %1").arg(b.lastChapter + 1));
    return meta.isEmpty() ? b.displayTitle() : (b.displayTitle() + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

QString formatLnNovelLine(const LnNovel &n, bool showPlugin = true) {
    QString title = n.displayTitle();
    if (n.favorite)
        title = QStringLiteral("★ ") + title;
    QStringList meta;
    if (showPlugin && !n.pluginName.isEmpty())
        meta.append(n.pluginName);
    if (!n.author.isEmpty())
        meta.append(n.author);
    if (!n.status.isEmpty() && n.status != QLatin1String("Unknown"))
        meta.append(n.status);
    if (!n.chapters.isEmpty()) {
        const int unread = n.unreadCount();
        const int dl = n.downloadedCount();
        meta.append(QStringLiteral("%1 ch (%2 unread)").arg(n.chapters.size()).arg(unread));
        if (dl > 0) {
            meta.append(dl == n.chapters.size()
                            ? QStringLiteral("[Offline ✓]")
                            : QStringLiteral("[%1/%2 offline]").arg(dl).arg(n.chapters.size()));
        }
    }
    if (!n.exportedEpubPath.isEmpty() && QFileInfo::exists(n.exportedEpubPath))
        meta.append(QStringLiteral("[EPUB]"));
    if (!n.uploadedCalibreBookId.isEmpty() || n.uploadedAtEpochMs > 0)
        meta.append(QStringLiteral("[Calibre ✓]"));
    if (n.lastChapter > 0)
        meta.append(QStringLiteral("Resume Ch %1").arg(n.lastChapter + 1));
    if (!n.tags.isEmpty()) {
        QStringList shownTags;
        for (const QString &t : n.tags) {
            if (t.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0 && n.favorite)
                continue;
            shownTags.append(QStringLiteral("#") + t);
            if (shownTags.size() >= 3)
                break;
        }
        if (!shownTags.isEmpty())
            meta.append(shownTags.join(QLatin1Char(' ')));
    }
    if (n.inLibrary && !n.favorite && n.tags.isEmpty())
        meta.append(QStringLiteral("In Library"));
    return meta.isEmpty() ? title : (title + QLatin1Char('\n') + meta.join(QStringLiteral(" · ")));
}

QString formatNovelTagsDetailed(const LnNovel &n) {
    if (n.tags.isEmpty())
        return {};
    QStringList parts;
    for (const QString &t : n.tags) {
        const qint64 ms = n.tagTimestamps.value(t, 0);
        if (ms > 0) {
            const QString dt = QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("MMM d"));
            parts.append(QStringLiteral("%1 (%2)").arg(t, dt));
        } else {
            parts.append(t);
        }
    }
    return parts.join(QStringLiteral(", "));
}

BrowserViewMode parseBrowserViewMode(const QString &mode) {
    const QString m = mode.trimmed().toLower();
    if (m == QLatin1String("cards"))
        return BrowserViewMode::Cards;
    if (m == QLatin1String("compact"))
        return BrowserViewMode::Compact;
    return BrowserViewMode::List;
}

QString browserViewModeKey(BrowserViewMode mode) {
    switch (mode) {
    case BrowserViewMode::Cards: return QStringLiteral("cards");
    case BrowserViewMode::Compact: return QStringLiteral("compact");
    case BrowserViewMode::List: return QStringLiteral("list");
    }
    return QStringLiteral("list");
}

QString elideClean(const QString &raw, int maxChars) {
    const QString s = CalibreConfigStore::cleanScrapedText(raw);
    if (maxChars <= 3 || s.size() <= maxChars)
        return s;
    const QString slice = s.left(maxChars - 1);
    const int sp = slice.lastIndexOf(QLatin1Char(' '));
    const QString base = (sp >= (maxChars * 2) / 3) ? slice.left(sp).trimmed() : slice.trimmed();
    return base + QStringLiteral("…");
}

QPixmap applyOfflineBadgePixmap(const QPixmap &base, int offlineCount, int totalChapters) {
    if (base.isNull() || offlineCount <= 0)
        return base;
    QPixmap dst = base.copy();
    QPainter p(&dst);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    if (dst.width() < 42) {
        // Tiny compact thumbnail: crisp emerald dot in bottom-right corner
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
    // Subtle dark outer halo for contrast on bright covers
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(11, 15, 23, 225));
    p.drawEllipse(r.adjusted(-1.5, -1.5, 1.5, 1.5));
    // Crisp crimson circle
    p.setBrush(QColor(239, 68, 68));
    p.drawEllipse(r);
    // Crisp white X
    const qreal inset = badgeSize * 0.28;
    QPen xPen(QColor(255, 255, 255), std::max(1.8, badgeSize * 0.13), Qt::SolidLine, Qt::RoundCap);
    p.setPen(xPen);
    p.drawLine(QPointF(r.left() + inset, r.top() + inset), QPointF(r.right() - inset, r.bottom() - inset));
    p.drawLine(QPointF(r.right() - inset, r.top() + inset), QPointF(r.left() + inset, r.bottom() - inset));
    return dst;
}

constexpr int kBrowserRoleTitle = Qt::UserRole + 100;
constexpr int kBrowserRoleSubtitle = Qt::UserRole + 101;
constexpr int kBrowserRoleInLibrary = Qt::UserRole + 102;
constexpr int kBrowserRoleOfflineCount = Qt::UserRole + 103;
constexpr int kBrowserRoleTotalChapters = Qt::UserRole + 104;
constexpr int kBrowserRoleBroken = Qt::UserRole + 105;
constexpr int kBrowserRoleBrokenReason = Qt::UserRole + 106;
constexpr int kBrowserRoleHasCovers = Qt::UserRole + 107;

QPixmap applyLibraryBadgePixmap(const QPixmap &base) {
    if (base.isNull())
        return base;
    QPixmap dst = base.copy();
    QPainter p(&dst);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    if (dst.width() < 76) {
        // Compact thumbnail: crisp sapphire blue dot in top-left corner (opposite red X top-right & emerald bottom-right)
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
    const int padX = 7;
    const int padY = 3;
    const int bw = std::min(dst.width() - 40, tw + padX * 2);
    const int bh = th + padY * 2;
    const QRectF pill(4, 4, bw, bh);

    // Subtle dark outer halo for contrast on bright covers
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(11, 15, 23, 210));
    p.drawRoundedRect(pill.adjusted(-1.0, -1.0, 1.0, 1.0), (bh + 2) / 2.0, (bh + 2) / 2.0);
    // Crisp sapphire blue pill (#0284C7) with sky-blue rim (#38BDF8) — clearly distinct from emerald Offline (#10B981)!
    p.setPen(QPen(QColor(56, 189, 248, 235), 1.2));
    p.setBrush(QColor(2, 132, 199, 244));
    p.drawRoundedRect(pill, bh / 2.0, bh / 2.0);
    p.setPen(QColor(255, 255, 255));
    p.drawText(pill, Qt::AlignCenter, label);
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

class BrowserDelegate final : public QStyledItemDelegate {
public:
    explicit BrowserDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent) {}

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        const auto *lv = qobject_cast<const QListView *>(option.widget);
        const bool isCards = (lv && lv->viewMode() == QListView::IconMode);
        const bool hasCovers = index.data(kBrowserRoleHasCovers).toBool();
        const bool inLibrary = index.data(kBrowserRoleInLibrary).toBool();
        const int offlineCount = index.data(kBrowserRoleOfflineCount).toInt();
        const int totalChapters = index.data(kBrowserRoleTotalChapters).toInt();
        const bool broken = index.data(kBrowserRoleBroken).toBool();

        // Cards view paints badges directly on the 134x178 cover pixmap; rows without cover-badge pills use default paint.
        if (isCards || !hasCovers || (!inLibrary && offlineCount <= 0 && !broken)) {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }

        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);

        // 1. Paint exact stylesheet panel / selection / hover background across the full row width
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

        // 2. Paint cover icon on the left
        if (!opt.icon.isNull() && opt.decorationSize.isValid() && !opt.decorationSize.isEmpty()) {
            const QSize icSz = opt.decorationSize;
            const int iy = rowRect.top() + (rowRect.height() - icSz.height()) / 2;
            const QRect icRect(textLeft, iy, icSz.width(), icSz.height());
            opt.icon.paint(painter, icRect, Qt::AlignCenter,
                           (opt.state & QStyle::State_Enabled) ? QIcon::Normal : QIcon::Disabled,
                           (opt.state & QStyle::State_Selected) ? QIcon::On : QIcon::Off);
            textLeft = icRect.right() + 12;
        }

        // 3. Build non-overlapping right-aligned pills (sapphire "✓ Library", emerald "✓ Offline", crimson "✕")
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
        int rightCursor = rowRect.right() - 24; // clears alphabet fast-scroll rail & right margin

        painter->setFont(pillFont);
        for (const auto &pill : pills) {
            const int pw = pillFm.horizontalAdvance(pill.text) + pillPadX * 2;
            const int px = rightCursor - pw;
            if (px < textLeft + 90)
                break; // never crush title below 90px
            const QRectF pr(px, rowRect.top() + (rowRect.height() - pillH) / 2.0, pw, pillH);
            painter->setPen(QPen(pill.border, 1.2));
            painter->setBrush(pill.bg);
            painter->drawRoundedRect(pr, pillH / 2.0, pillH / 2.0);
            painter->setPen(pill.fg);
            painter->drawText(pr, Qt::AlignCenter, pill.text);
            rightCursor = px - pillGap;
        }

        // 4. Paint title & subtitle strictly inside [textLeft, rightCursor - 6] so text NEVER collides with pills!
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

class SearchResultDelegate final : public QStyledItemDelegate {
public:
    explicit SearchResultDelegate(QObject *parent = nullptr)
        : QStyledItemDelegate(parent) {}

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);

        QStyleOptionViewItem bgOpt(opt);
        bgOpt.text.clear();
        bgOpt.features &= ~QStyleOptionViewItem::HasDisplay;
        const QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &bgOpt, painter, opt.widget);

        const QString full = index.data(Qt::DisplayRole).toString();
        const int nl = full.indexOf(QLatin1Char('\n'));
        const QString title = (nl >= 0) ? full.left(nl) : full;
        const QString snippet = (nl >= 0) ? full.mid(nl + 1) : QString();

        painter->save();
        painter->setRenderHint(QPainter::TextAntialiasing, true);
        const QRect r = opt.rect.adjusted(12, 6, -12, -6);

        QFont titleFont = opt.font;
        titleFont.setBold(true);
        const QFontMetrics tfm(titleFont);
        const int titleH = tfm.height() + 2;

        QColor titleColor = (opt.state & QStyle::State_Selected)
                                ? opt.palette.color(QPalette::HighlightedText)
                                : opt.palette.color(QPalette::Text);
        if (!titleColor.isValid())
            titleColor = QColor(241, 245, 249);
        QColor subColor = titleColor;
        subColor.setAlphaF(0.72);

        painter->setFont(titleFont);
        painter->setPen(titleColor);
        const QRect tRect(r.left(), r.top(), r.width(), titleH);
        painter->drawText(tRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                          tfm.elidedText(title, Qt::ElideRight, tRect.width()));

        if (!snippet.isEmpty()) {
            QFont subFont = opt.font;
            subFont.setBold(false);
            if (subFont.pixelSize() > 12)
                subFont.setPixelSize(subFont.pixelSize() - 1);
            else if (subFont.pointSize() > 9)
                subFont.setPointSize(subFont.pointSize() - 1);
            const QFontMetrics sfm(subFont);
            const QRect sRect(r.left(), r.top() + titleH + 2, r.width(), std::max(sfm.height(), r.height() - titleH - 2));
            painter->setFont(subFont);
            painter->setPen(subColor);
            painter->drawText(sRect, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextSingleLine,
                              sfm.elidedText(snippet, Qt::ElideRight, sRect.width()));
        }
        painter->restore();
    }
};

QString formatLnPluginLine(const LnPluginMeta &p) {
    QStringList meta;
    if (!p.lang.isEmpty())
        meta.append(p.lang);
    if (!p.version.isEmpty())
        meta.append(QStringLiteral("v") + p.version);
    if (p.hasUpdate)
        meta.append(QStringLiteral("[Update Available]"));
    else if (p.installed)
        meta.append(QStringLiteral("[Installed ✓]"));
    if (!p.site.isEmpty())
        meta.append(p.site);
    return p.name + QLatin1Char('\n') + meta.join(QStringLiteral(" · "));
}

QString makeLibraryId(const QString &name) {
    QString slug;
    for (const QChar c : name.toLower()) {
        if (c.isLetterOrNumber())
            slug.append(c);
        else if (!slug.isEmpty() && slug.back() != QLatin1Char('-'))
            slug.append(QLatin1Char('-'));
    }
    if (slug.isEmpty())
        slug = QStringLiteral("lib");
    return QStringLiteral("%1-%2").arg(slug.left(20)).arg(QDateTime::currentMSecsSinceEpoch() % 100000);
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

} // namespace

// Single-thread coalescing background worker for non-blocking SQLite FTS5 indexing & search.
// Eliminates main-thread stalls when opening Search or typing, drops stale generations atomically,
// and joins cleanly on ReadDeckWindow destruction.
class FtsSearchWorker {
public:
    struct EpubChapterJob {
        int index = 0;
        QString title;
        QString html;
    };

    explicit FtsSearchWorker(ReadDeckWindow *owner)
        : m_owner(owner) {}

    ~FtsSearchWorker() {
        stop();
    }

    quint64 currentSearchGen() const {
        return m_searchGen.load(std::memory_order_acquire);
    }

    quint64 currentIndexGen() const {
        return m_indexGen.load(std::memory_order_acquire);
    }

    quint64 cancelPendingSearch() {
        const quint64 g = m_searchGen.fetch_add(1, std::memory_order_acq_rel) + 1;
        std::lock_guard<std::mutex> lk(m_mu);
        m_hasSearchJob = false;
        return g;
    }

    quint64 enqueueIndexLnNovel(const LnNovel &novel) {
        const quint64 g = m_indexGen.fetch_add(1, std::memory_order_acq_rel) + 1;
        std::lock_guard<std::mutex> lk(m_mu);
        ensureStartedLocked();
        m_indexLnNovel = novel;
        m_indexEpubBookKey.clear();
        m_indexEpubChapters.clear();
        m_indexJobGen = g;
        m_hasIndexLnJob = true;
        m_hasIndexEpubJob = false;
        m_cv.notify_one();
        return g;
    }

    quint64 enqueueIndexEpub(const QString &bookKey, QVector<EpubChapterJob> chapters) {
        const quint64 g = m_indexGen.fetch_add(1, std::memory_order_acq_rel) + 1;
        std::lock_guard<std::mutex> lk(m_mu);
        ensureStartedLocked();
        m_indexEpubBookKey = bookKey;
        m_indexEpubChapters = std::move(chapters);
        m_indexJobGen = g;
        m_hasIndexEpubJob = true;
        m_hasIndexLnJob = false;
        m_cv.notify_one();
        return g;
    }

    quint64 enqueueSearch(const QString &bookKey, const QString &query, int limit) {
        const quint64 g = m_searchGen.fetch_add(1, std::memory_order_acq_rel) + 1;
        std::lock_guard<std::mutex> lk(m_mu);
        ensureStartedLocked();
        m_searchBookKey = bookKey;
        m_searchQuery = query;
        m_searchLimit = limit;
        m_searchJobGen = g;
        m_hasSearchJob = true;
        m_cv.notify_one();
        return g;
    }

    void stop() {
        m_indexGen.fetch_add(1, std::memory_order_acq_rel);
        m_searchGen.fetch_add(1, std::memory_order_acq_rel);
        {
            std::lock_guard<std::mutex> lk(m_mu);
            m_stopping = true;
            m_hasIndexLnJob = false;
            m_hasIndexEpubJob = false;
            m_hasSearchJob = false;
            m_cv.notify_all();
        }
        if (m_thread.joinable())
            m_thread.join();
    }

private:
    void ensureStartedLocked() {
        if (m_started)
            return;
        m_started = true;
        m_thread = std::thread([this]() { runLoop(); });
    }

    void runLoop() {
        for (;;) {
            bool doLnIdx = false;
            LnNovel lnNovelCopy;
            bool doEpubIdx = false;
            QString epubKeyCopy;
            QVector<EpubChapterJob> epubChCopy;
            quint64 idxGen = 0;

            bool doSearch = false;
            QString sBookKey;
            QString sQuery;
            int sLimit = 40;
            quint64 sGen = 0;

            {
                std::unique_lock<std::mutex> lk(m_mu);
                m_cv.wait(lk, [&]() {
                    return m_stopping || m_hasIndexLnJob || m_hasIndexEpubJob || m_hasSearchJob;
                });
                if (m_stopping)
                    return;
                if (m_hasIndexLnJob) {
                    lnNovelCopy = std::move(m_indexLnNovel);
                    idxGen = m_indexJobGen;
                    m_hasIndexLnJob = false;
                    doLnIdx = true;
                } else if (m_hasIndexEpubJob) {
                    epubKeyCopy = std::move(m_indexEpubBookKey);
                    epubChCopy = std::move(m_indexEpubChapters);
                    idxGen = m_indexJobGen;
                    m_hasIndexEpubJob = false;
                    doEpubIdx = true;
                } else if (m_hasSearchJob) {
                    sBookKey = m_searchBookKey;
                    sQuery = m_searchQuery;
                    sLimit = m_searchLimit;
                    sGen = m_searchJobGen;
                    m_hasSearchJob = false;
                    doSearch = true;
                }
            }

            if (doLnIdx) {
                if (m_indexGen.load(std::memory_order_acquire) != idxGen)
                    continue;
                const QString bKey = lnNovelCopy.uniqueKey();
                const int indexedNow = CalibreConfigStore::ensureNovelIndexedForSearch(lnNovelCopy);
                m_cachedCountBookKey = bKey;
                m_cachedIndexedCount = CalibreConfigStore::chapterFtsStore().chapterCount(bKey);
                if (m_stopping || m_indexGen.load(std::memory_order_acquire) != idxGen)
                    continue;
                QPointer<ReadDeckWindow> guard = m_owner;
                QMetaObject::invokeMethod(
                    m_owner,
                    [guard, idxGen, bKey, indexedNow]() {
                        if (guard)
                            guard->onFtsIndexCompleted(idxGen, bKey, indexedNow);
                    },
                    Qt::QueuedConnection);
            } else if (doEpubIdx) {
                if (m_indexGen.load(std::memory_order_acquire) != idxGen)
                    continue;
                int indexedNow = 0;
                auto &store = CalibreConfigStore::chapterFtsStore();
                if (store.isOpen() && !epubKeyCopy.isEmpty()) {
                    const QSet<QString> existing = store.indexedChapterKeys(epubKeyCopy);
                    QVector<int> missingSlots;
                    for (int i = 0; i < epubChCopy.size(); ++i) {
                        const QString chKey = QStringLiteral("ch_%1").arg(epubChCopy.at(i).index);
                        if (!existing.contains(chKey))
                            missingSlots.append(i);
                    }
                    if (!missingSlots.isEmpty()) {
                        store.beginTransaction();
                        for (int slot : missingSlots) {
                            if (m_stopping)
                                break;
                            const auto &c = epubChCopy.at(slot);
                            const QString chKey = QStringLiteral("ch_%1").arg(c.index);
                            const QString plain = EntityMemoryEngine::htmlToPlainText(c.html);
                            if (!plain.isEmpty() && store.indexChapterText(epubKeyCopy, chKey, c.title, plain))
                                ++indexedNow;
                        }
                        store.commit();
                    }
                }
                if (m_stopping || m_indexGen.load(std::memory_order_acquire) != idxGen)
                    continue;
                QPointer<ReadDeckWindow> guard = m_owner;
                QMetaObject::invokeMethod(
                    m_owner,
                    [guard, idxGen, epubKeyCopy, indexedNow]() {
                        if (guard)
                            guard->onFtsIndexCompleted(idxGen, epubKeyCopy, indexedNow);
                    },
                    Qt::QueuedConnection);
            } else if (doSearch) {
                if (m_searchGen.load(std::memory_order_acquire) != sGen)
                    continue;
                QElapsedTimer t;
                t.start();
                QVector<duoshared::FtsSearchHit> hits = CalibreConfigStore::searchInsideBook(sBookKey, sQuery, sLimit);
                const double elapsedMs = static_cast<double>(t.nsecsElapsed()) / 1e6;
                if (m_cachedCountBookKey != sBookKey || m_cachedIndexedCount <= 0) {
                    m_cachedCountBookKey = sBookKey;
                    m_cachedIndexedCount = CalibreConfigStore::chapterFtsStore().chapterCount(sBookKey);
                }
                const int indexedTotal = m_cachedIndexedCount;
                if (m_stopping || m_searchGen.load(std::memory_order_acquire) != sGen)
                    continue;
                QPointer<ReadDeckWindow> guard = m_owner;
                QMetaObject::invokeMethod(
                    m_owner,
                    [guard, sGen, sBookKey, hits = std::move(hits), indexedTotal, elapsedMs]() {
                        if (guard)
                            guard->onFtsSearchCompleted(sGen, sBookKey, hits, indexedTotal, elapsedMs);
                    },
                    Qt::QueuedConnection);
            }
        }
    }

    ReadDeckWindow *m_owner = nullptr;
    std::mutex m_mu;
    std::condition_variable m_cv;
    std::thread m_thread;
    bool m_started = false;
    bool m_stopping = false;

    std::atomic<quint64> m_indexGen{0};
    std::atomic<quint64> m_searchGen{0};

    bool m_hasIndexLnJob = false;
    LnNovel m_indexLnNovel;
    bool m_hasIndexEpubJob = false;
    QString m_indexEpubBookKey;
    QVector<EpubChapterJob> m_indexEpubChapters;
    quint64 m_indexJobGen = 0;

    bool m_hasSearchJob = false;
    QString m_searchBookKey;
    QString m_searchQuery;
    int m_searchLimit = 40;
    quint64 m_searchJobGen = 0;
    QString m_cachedCountBookKey;
    int m_cachedIndexedCount = 0;
};

// ---------------------------------------------------------------------------
// ReadStageWindow (Top Screen DSI-1 1200x675)
// ---------------------------------------------------------------------------

ReadStageWindow::ReadStageWindow(CalibreClient *client, QWidget *parent)
    : QWidget(parent), m_client(client) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoRead Reader"));

    const CalibreConfig cfg = m_client ? m_client->config() : CalibreConfigStore::loadConfig();
    m_readerTheme = parseReaderTheme(cfg.readerTheme);
    m_fontSizePx = cfg.fontSizePx;
    m_lineHeightPct = cfg.lineHeightPct;
    m_readerFontFamily = cfg.readerFontFamily;
    m_readerMarginPx = cfg.readerMarginPx;
    m_readerTextAlign = cfg.readerTextAlign;
    m_readerParagraphSpacing = cfg.readerParagraphSpacing;
    m_continuousScroll = cfg.continuousScroll;
    m_browserViewMode = parseBrowserViewMode(cfg.libraryViewMode);

    buildUi();
    applyAppTheme(duoshared::parseThemeMode(cfg.themeMode));

    if (m_client)
        connect(m_client, &CalibreClient::coverReady, this, &ReadStageWindow::onCoverReady);
}

void ReadStageWindow::buildUi() {
    auto *rootLay = new QVBoxLayout(this);
    rootLay->setContentsMargins(0, 0, 0, 0);
    rootLay->setSpacing(0);

    m_stack = new QStackedWidget(this);
    rootLay->addWidget(m_stack);

    // Page 0: Welcome / Book or Light Novel Showcase
    auto *idlePage = new QWidget(this);
    idlePage->setObjectName(QStringLiteral("DuoRoot"));
    auto *idleLay = new QHBoxLayout(idlePage);
    idleLay->setContentsMargins(56, 48, 56, 48);
    idleLay->setSpacing(34);

    m_idleCoverLabel = new QLabel(idlePage);
    m_idleCoverLabel->setFixedSize(kStageCoverW, kStageCoverH);
    m_idleCoverLabel->setAlignment(Qt::AlignCenter);
    m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
    idleLay->addWidget(m_idleCoverLabel, 0, Qt::AlignVCenter);

    auto *infoCol = new QVBoxLayout();
    infoCol->setSpacing(10);
    m_idleKickerLabel = new QLabel(QStringLiteral("DUOREAD  ·  MULTI-LIBRARY EBOOK & LIGHT NOVEL READER"), idlePage);
    m_idleKickerLabel->setObjectName(QStringLiteral("AccentText"));

    m_idleTitleLabel = new QLabel(QStringLiteral("Ready for Reading"), idlePage);
    m_idleTitleLabel->setObjectName(QStringLiteral("PageTitle"));
    m_idleTitleLabel->setWordWrap(true);

    m_idleAuthorLabel = new QLabel(
        QStringLiteral("Connect to Calibre-Web OPDS, add LNReader plugin libraries, or open offline EPUBs on the bottom screen."),
        idlePage);
    m_idleAuthorLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_idleAuthorLabel->setWordWrap(true);

    m_idleMetaLabel = new QLabel(
        QStringLiteral("Continuous multi-chapter scroll · Smooth D-Pad & Stick scrolling · Configurable in Settings"),
        idlePage);
    m_idleMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_idleMetaLabel->setWordWrap(true);

    m_idleSummaryLabel = new QLabel(idlePage);
    m_idleSummaryLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_idleSummaryLabel->setWordWrap(true);
    m_idleSummaryLabel->setMaximumHeight(220);

    infoCol->addStretch(1);
    infoCol->addWidget(m_idleKickerLabel);
    infoCol->addWidget(m_idleTitleLabel);
    infoCol->addWidget(m_idleAuthorLabel);
    infoCol->addWidget(m_idleMetaLabel);
    infoCol->addWidget(m_idleSummaryLabel);
    infoCol->addStretch(1);
    idleLay->addLayout(infoCol, 1);
    m_stack->addWidget(idlePage);

    // Page 1: Full-Bleed Pure-Text 60fps GPU Reader Canvas (zero HUD bar on top screen!)
    auto *readerPage = new QWidget(this);
    auto *rLay = new QVBoxLayout(readerPage);
    rLay->setContentsMargins(0, 0, 0, 0);
    rLay->setSpacing(0);

    m_readerCanvas = new SmoothReaderCanvas(readerPage);
    m_readerCanvas->setObjectName(QStringLiteral("DuoReaderCanvas"));
    rLay->addWidget(m_readerCanvas, 1);

    m_stack->addWidget(readerPage);

    // Page 2: Interactive Top-Screen OSK Dock Host
    m_oskDockHost = new duoshared::DuoOskDockHost(duoshared::AppId::DuoRead, this);
    m_stack->addWidget(m_oskDockHost);

    // Page 3: Full-Height Dual-Screen Library & Sources Gallery (DSI-1 1200x675)
    auto *browserPage = new QWidget(this);
    browserPage->setObjectName(QStringLiteral("DuoRoot"));
    auto *bLay = new QVBoxLayout(browserPage);
    bLay->setContentsMargins(18, 12, 18, 12);
    bLay->setSpacing(8);

    auto *bHdr = new QHBoxLayout();
    bHdr->setSpacing(10);
    m_browserKickerLabel = new QLabel(QStringLiteral("LIBRARY"), browserPage);
    m_browserKickerLabel->setObjectName(QStringLiteral("AccentText"));
    m_browserTitleLabel = new QLabel(QStringLiteral("DuoRead"), browserPage);
    m_browserTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
    constrainLabel(m_browserTitleLabel);
    m_browserHintLabel = new QLabel(QStringLiteral("Tap to select  ·  Double-tap to open / install"), browserPage);
    m_browserHintLabel->setObjectName(QStringLiteral("SecondaryText"));
    bHdr->addWidget(m_browserKickerLabel);
    bHdr->addWidget(m_browserTitleLabel, 1);
    bHdr->addWidget(m_browserHintLabel);

    m_browserViewToggleWrap = new QWidget(browserPage);
    auto *vtLay = new QHBoxLayout(m_browserViewToggleWrap);
    vtLay->setContentsMargins(0, 0, 0, 0);
    vtLay->setSpacing(4);
    m_viewCardsBtn = new QPushButton(QStringLiteral("▦ Cards"), m_browserViewToggleWrap);
    m_viewListBtn = new QPushButton(QStringLiteral("☰ List"), m_browserViewToggleWrap);
    m_viewCompactBtn = new QPushButton(QStringLiteral("≡ Compact"), m_browserViewToggleWrap);
    for (QPushButton *b : {m_viewCardsBtn, m_viewListBtn, m_viewCompactBtn}) {
        b->setCheckable(true);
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

    m_browserList = new QListWidget(browserPage);
    m_browserList->setItemDelegate(new BrowserDelegate(m_browserList));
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
        QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex),
        8,
        [this]() { return m_browserScrollIndexMode != StageScrollIndexMode::Off; },
        [this](const QString &text, int row, int) {
            if (m_browserScrollIndexMode == StageScrollIndexMode::FuzzyChapter)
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

    // Right-edge DSI-1-only brightness swipe without interfering with vertical text reading
    const QColor readAccent(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex);
    m_brightnessGesture = new duoshared::DuoStageGestureFilter(
        this, m_readerCanvas, duoshared::DuoStageGestureFilter::Mode::RightEdgeOnly, this);
    m_brightnessGesture->setAccentColor(readAccent);
    m_brightnessGesture->setEnabledCallback([this]() {
        return m_stack && m_stack->currentIndex() == 1 && hasOpenDocument();
    });
    connect(m_brightnessGesture, &duoshared::DuoStageGestureFilter::brightnessChanged,
            this, &ReadStageWindow::topBrightnessChanged);

    m_scrubOverlay = new duoshared::DuoScrubOverlay(this);
    m_scrubOverlay->setAccentColor(readAccent);

    m_scrollEmitTimer = new QTimer(this);
    m_scrollEmitTimer->setSingleShot(true);
    m_scrollEmitTimer->setInterval(250);
    connect(m_scrollEmitTimer, &QTimer::timeout, this, [this]() {
        if (hasOpenDocument())
            Q_EMIT scrollProgressUpdated(m_chapterIdx, currentScrollRatio());
    });

    // Debounce flash disk progress saves until scrolling pauses so QSaveFile::commit() NEVER stalls 60 fps!
    m_saveProgressTimer = new QTimer(this);
    m_saveProgressTimer->setSingleShot(true);
    m_saveProgressTimer->setInterval(1200);
    connect(m_saveProgressTimer, &QTimer::timeout, this, [this]() {
        if (hasOpenDocument())
            Q_EMIT readingPositionChanged(m_book.uniqueKey(), m_chapterIdx, currentScrollRatio());
    });

    // Defer neighbor chapter pre-buffering until after Frame 1 has painted on DSI-1!
    m_continuousBufferTimer = new QTimer(this);
    m_continuousBufferTimer->setSingleShot(true);
    m_continuousBufferTimer->setInterval(350);
    connect(m_continuousBufferTimer, &QTimer::timeout, this, [this]() {
        if (hasOpenDocument() && (m_continuousScroll || m_paginatedMode) && hasChapterHtml(m_chapterIdx))
            ensureContinuousBuffer();
    });
    connect(m_readerCanvas, &SmoothReaderCanvas::scrolled, this, [this](double) {
        onCanvasScrolled();
    });
    connect(m_readerCanvas, &SmoothReaderCanvas::pageTurnRequested, this, [this](int delta) {
        stepPage(delta);
    });
    connect(m_readerCanvas, &SmoothReaderCanvas::pageChanged, this, [this](int, int) {
        if (!m_suppressScrollTracking && hasOpenDocument())
            Q_EMIT scrollProgressUpdated(m_chapterIdx, currentScrollRatio());
    });
    connect(m_readerCanvas, &SmoothReaderCanvas::autoScrollStateChanged,
            this, &ReadStageWindow::autoScrollChanged);

    m_stack->setCurrentIndex(0);
}

void ReadStageWindow::applyAppTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoRead));
    if (m_oskDockHost)
        m_oskDockHost->applyTheme(mode);
    if (hasOpenDocument())
        renderCurrentChapter();
}

void ReadStageWindow::showBookIdle(const CalibreBook &book) {
    m_book = book;
    m_preMirrorPage = 0;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(0);

    m_idleKickerLabel->setText(book.isLnNovel
                                   ? QStringLiteral("LNREADER  ·  %1").arg(book.pluginName.toUpper())
                                   : QStringLiteral("CALIBRE-WEB  ·  EPUB"));
    m_idleTitleLabel->setText(book.displayTitle());
    m_idleAuthorLabel->setText(book.author.isEmpty() ? QStringLiteral("Calibre-Web Ebook") : book.author);
    QStringList flags;
    if (book.isDownloadedOffline) flags.append(QStringLiteral("Offline Ready"));
    if (book.isRead) flags.append(QStringLiteral("Marked Read"));
    if (book.lastChapter > 0) flags.append(QStringLiteral("Resume Ch %1").arg(book.lastChapter + 1));
    m_idleMetaLabel->setText(flags.isEmpty() ? QStringLiteral("Tap Open Book on the bottom deck") : flags.join(QStringLiteral(" · ")));
    m_idleSummaryLabel->setText(book.summary.left(380));

    m_expectedCoverKey = book.uniqueKey();
    if (m_client && !book.coverUrl.isEmpty()) {
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
        m_client->requestCover(book.uniqueKey(), book.coverUrl);
    } else {
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
    }
}

void ReadStageWindow::showLnNovelIdle(const LnNovel &novel) {
    m_book = novel.toReaderBook();
    m_preMirrorPage = 0;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(0);

    m_idleKickerLabel->setText(QStringLiteral("LNREADER  ·  %1").arg(novel.pluginName.isEmpty() ? novel.pluginId : novel.pluginName));
    m_idleTitleLabel->setText(novel.displayTitle());
    m_idleAuthorLabel->setText(novel.author.isEmpty() ? novel.pluginName : novel.author);
    QStringList meta;
    if (!novel.status.isEmpty() && novel.status != QLatin1String("Unknown"))
        meta.append(novel.status);
    if (!novel.genres.isEmpty())
        meta.append(novel.genres);
    if (!novel.chapters.isEmpty())
        meta.append(QStringLiteral("%1 chapters").arg(novel.chapters.size()));
    if (novel.inLibrary)
        meta.append(QStringLiteral("★ In Library"));
    m_idleMetaLabel->setText(meta.join(QStringLiteral(" · ")));
    m_idleSummaryLabel->setText(novel.summary.left(420));

    m_expectedCoverKey = novel.uniqueKey();
    if (m_client && !novel.cover.isEmpty()) {
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
        m_client->requestCover(novel.uniqueKey(), novel.cover);
    } else {
        m_idleCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(140, duoshared::AppId::DuoRead));
    }
}

QSize ReadStageWindow::activeBrowserCoverSize() const {
    if (!m_browserShowCovers)
        return QSize(0, 0);
    switch (m_browserViewMode) {
    case BrowserViewMode::Cards: return QSize(134, 178);
    case BrowserViewMode::Compact: return QSize(28, 40);
    case BrowserViewMode::List: return QSize(50, 72);
    }
    return QSize(50, 72);
}

void ReadStageWindow::setBrowserViewMode(const QString &mode) {
    const BrowserViewMode next = parseBrowserViewMode(mode);
    const bool changed = (m_browserViewMode != next);
    m_browserViewMode = next;
    applyBrowserViewModeUi();
    if (changed && m_browserShowCovers && !m_browserEntries.isEmpty()) {
        const int cur = m_browserList ? m_browserList->currentRow() : 0;
        rebuildBrowserItemsFromEntries(cur, false);
    }
}

QString ReadStageWindow::browserViewMode() const {
    return browserViewModeKey(m_browserViewMode);
}

void ReadStageWindow::applyBrowserViewModeUi() {
    if (m_browserViewToggleWrap)
        m_browserViewToggleWrap->setVisible(m_browserShowCovers);
    if (m_viewCardsBtn)
        m_viewCardsBtn->setChecked(m_browserViewMode == BrowserViewMode::Cards);
    if (m_viewListBtn)
        m_viewListBtn->setChecked(m_browserViewMode == BrowserViewMode::List);
    if (m_viewCompactBtn)
        m_viewCompactBtn->setChecked(m_browserViewMode == BrowserViewMode::Compact);
    if (!m_browserList)
        return;

    if (m_browserShowCovers && m_browserViewMode == BrowserViewMode::Cards) {
        m_browserList->setViewMode(QListView::IconMode);
        m_browserList->setFlow(QListView::LeftToRight);
        m_browserList->setWrapping(true);
        m_browserList->setResizeMode(QListView::Adjust);
        m_browserList->setMovement(QListView::Static);
        m_browserList->setSpacing(10);
        m_browserList->setGridSize(QSize(184, 256));
        m_browserList->setIconSize(QSize(134, 178));
        m_browserList->setWordWrap(true);
    } else if (m_browserShowCovers && m_browserViewMode == BrowserViewMode::Compact) {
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

QListWidgetItem *ReadStageWindow::createBrowserListItem(const StageListEntry &e, bool checkArchivedCovers) {
    QListWidgetItem *it = nullptr;
    if (m_browserShowCovers) {
        const QSize covSize = activeBrowserCoverSize();
        const int radius = (m_browserViewMode == BrowserViewMode::Cards) ? 8 : 5;
        QPixmap covPx;
        if (!e.coverKey.isEmpty() && m_stageCoverCache.contains(e.coverKey)) {
            covPx = duoshared::roundedCoverPixmap(m_stageCoverCache.value(e.coverKey), covSize, radius);
        } else {
            if (checkArchivedCovers && !e.coverKey.isEmpty()) {
                const QByteArray archived = CalibreConfigStore::loadNovelArchivedCover(e.coverKey);
                QPixmap px;
                if (!archived.isEmpty() && px.loadFromData(archived)) {
                    if (m_stageCoverCache.size() >= 140)
                        m_stageCoverCache.clear();
                    m_stageCoverCache.insert(e.coverKey, px);
                    covPx = duoshared::roundedCoverPixmap(px, covSize, radius);
                }
            }
            if (covPx.isNull())
                covPx = duoshared::placeholderCoverIcon(covSize, radius).pixmap(covSize);
        }
        // In Cards mode, paint "✓ Library" top-left, "✕" top-right, and "✓ Offline" bottom-right on the 134x178 cover.
        // In List/Compact mode, BrowserDelegate renders crisp non-overlapping right-aligned pills, so only paint the red ✕ on small covers.
        const bool coverLibBadge = (m_browserViewMode == BrowserViewMode::Cards) && e.inLibrary;
        const int coverOffCount = (m_browserViewMode == BrowserViewMode::Cards) ? e.offlineCount : 0;
        covPx = applyCoverBadges(covPx, e.broken, coverOffCount, e.totalChapters, coverLibBadge);
        const QIcon covIcon(covPx);

        const QString brokenTag = e.broken
                                      ? (e.brokenReason.isEmpty() ? QStringLiteral("✕ Unavailable")
                                                                  : QStringLiteral("✕ %1").arg(e.brokenReason))
                                      : QString();
        const QString effSub = brokenTag.isEmpty()
                                   ? e.subtitle
                                   : (e.subtitle.isEmpty() ? brokenTag : (brokenTag + QStringLiteral(" · ") + e.subtitle));

        if (m_browserViewMode == BrowserViewMode::Cards) {
            const QString cardTitle = e.broken ? (QStringLiteral("✕ ") + e.title) : e.title;
            it = new QListWidgetItem(covIcon, elideClean(cardTitle, 38), m_browserList);
            it->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
            it->setSizeHint(QSize(174, 248));
        } else if (m_browserViewMode == BrowserViewMode::Compact) {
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

void ReadStageWindow::rebuildBrowserItemsFromEntries(int selectedRow, bool checkArchivedCovers) {
    if (!m_browserList)
        return;
    m_suppressBrowserRowSignal = true;
    m_browserList->setUpdatesEnabled(false);
    m_browserList->clear();
    m_browserCoverKeys.clear();
    m_browserCoverRows.clear();
    m_browserCoverKeys.reserve(m_browserEntries.size());
    applyBrowserViewModeUi();

    for (int i = 0; i < m_browserEntries.size(); ++i) {
        const auto &e = m_browserEntries.at(i);
        createBrowserListItem(e, checkArchivedCovers);
        m_browserCoverKeys.append(e.coverKey);
        if (!e.coverKey.isEmpty())
            m_browserCoverRows[e.coverKey].append(i);
        if (m_browserShowCovers && m_client && !e.coverKey.isEmpty() && !e.coverUrl.isEmpty() &&
            !m_stageCoverCache.contains(e.coverKey)) {
            m_client->requestCover(e.coverKey, e.coverUrl);
        }
    }

    if (selectedRow >= 0 && selectedRow < m_browserList->count())
        m_browserList->setCurrentRow(selectedRow);
    m_browserList->setUpdatesEnabled(true);
    m_suppressBrowserRowSignal = false;
}

void ReadStageWindow::showLibraryBrowser(const QString &kicker,
                                         const QString &title,
                                         const QVector<StageListEntry> &entries,
                                         int selectedRow,
                                         StageScrollIndexMode scrollIndexMode,
                                         bool showCovers,
                                         bool checkArchivedCovers) {
    if (!m_browserList)
        return;
    m_browserScrollIndexMode = scrollIndexMode;
    m_browserShowCovers = showCovers;
    if (m_browserOverlay)
        m_browserOverlay->hideImmediate();
    m_browserKickerLabel->setText(kicker.toUpper());
    m_browserTitleLabel->setText(title);
    if (m_browserHintLabel) {
        if (scrollIndexMode == StageScrollIndexMode::FuzzyChapter)
            m_browserHintLabel->setText(QStringLiteral("Side bar: jump chapters  ·  Double-tap: read"));
        else
            m_browserHintLabel->setText(QStringLiteral("Long-press: options  ·  Double-tap: open"));
    }

    m_browserEntries = entries;
    rebuildBrowserItemsFromEntries(selectedRow, checkArchivedCovers);

    m_preMirrorPage = 3;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(3);
}

void ReadStageWindow::appendLibraryBrowserEntries(const QString &title,
                                                  const QVector<StageListEntry> &entries,
                                                  bool checkArchivedCovers) {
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
    m_browserCoverKeys.reserve(baseRow + entries.size());
    for (int i = 0; i < entries.size(); ++i) {
        const auto &e = entries.at(i);
        const int rowIdx = baseRow + i;
        m_browserEntries.append(e);
        createBrowserListItem(e, checkArchivedCovers);
        m_browserCoverKeys.append(e.coverKey);
        if (!e.coverKey.isEmpty())
            m_browserCoverRows[e.coverKey].append(rowIdx);
        if (m_browserShowCovers && m_client && !e.coverKey.isEmpty() && !e.coverUrl.isEmpty() &&
            !m_stageCoverCache.contains(e.coverKey)) {
            m_client->requestCover(e.coverKey, e.coverUrl);
        }
    }
    if (m_browserList->currentRow() < 0 && m_browserList->count() > 0)
        m_browserList->setCurrentRow(0);
    m_browserList->setUpdatesEnabled(true);
    m_suppressBrowserRowSignal = false;
}

void ReadStageWindow::setBrowserTitle(const QString &title) {
    if (m_browserTitleLabel)
        m_browserTitleLabel->setText(title);
}

void ReadStageWindow::showActiveReaderIfOpen() {
    if (!m_stack)
        return;
    if (hasOpenDocument()) {
        m_preMirrorPage = 1;
        if (m_stack->currentIndex() != 2)
            m_stack->setCurrentIndex(1);
    } else {
        m_preMirrorPage = 0;
        if (m_stack->currentIndex() != 2)
            m_stack->setCurrentIndex(0);
    }
}

void ReadStageWindow::setBrowserSelectedRow(int row) {
    if (!m_browserList || row < 0 || row >= m_browserList->count())
        return;
    if (m_browserList->currentRow() == row)
        return;
    m_suppressBrowserRowSignal = true;
    m_browserList->setCurrentRow(row);
    m_suppressBrowserRowSignal = false;
}

void ReadStageWindow::updateBrowserItemText(int row, const QString &text) {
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
    if (m_browserShowCovers && m_browserViewMode == BrowserViewMode::Cards) {
        const bool broken = (row < m_browserEntries.size()) && m_browserEntries.at(row).broken;
        it->setText(elideClean(broken ? (QStringLiteral("✕ ") + titleStr) : titleStr, 38));
    } else if (m_browserShowCovers && m_browserViewMode == BrowserViewMode::Compact) {
        QString flat = text;
        flat.replace(QLatin1Char('\n'), QStringLiteral("  ·  "));
        it->setText(flat);
    } else {
        it->setText(text);
        if (!m_browserShowCovers)
            it->setSizeHint(QSize(0, text.contains(QLatin1Char('\n')) ? 72 : 54));
    }
}

void ReadStageWindow::updateBrowserItemBroken(int row, bool broken, const QString &reason) {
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
        const int radius = (m_browserViewMode == BrowserViewMode::Cards) ? 8 : 5;
        QPixmap covPx = (!e.coverKey.isEmpty() && m_stageCoverCache.contains(e.coverKey))
                            ? duoshared::roundedCoverPixmap(m_stageCoverCache.value(e.coverKey), covSize, radius)
                            : duoshared::placeholderCoverIcon(covSize, radius).pixmap(covSize);
        const bool coverLibBadge = (m_browserViewMode == BrowserViewMode::Cards) && e.inLibrary;
        const int coverOffCount = (m_browserViewMode == BrowserViewMode::Cards) ? e.offlineCount : 0;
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
    if (m_browserShowCovers && m_browserViewMode == BrowserViewMode::Cards) {
        it->setText(elideClean(broken ? (QStringLiteral("✕ ") + e.title) : e.title, 38));
    } else if (m_browserShowCovers && m_browserViewMode == BrowserViewMode::Compact) {
        it->setText(effSub.isEmpty() ? e.title : (e.title + QStringLiteral("  ·  ") + effSub));
    } else {
        it->setText(effSub.isEmpty() ? e.title : (e.title + QLatin1Char('\n') + effSub));
    }
    it->setForeground(broken ? QBrush(QColor(248, 113, 113)) : QBrush());
}

void ReadStageWindow::updateBrowserItemOffline(int row, int offlineCount, int totalChapters) {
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
        const int radius = (m_browserViewMode == BrowserViewMode::Cards) ? 8 : 5;
        QPixmap covPx = (!e.coverKey.isEmpty() && m_stageCoverCache.contains(e.coverKey))
                            ? duoshared::roundedCoverPixmap(m_stageCoverCache.value(e.coverKey), covSize, radius)
                            : duoshared::placeholderCoverIcon(covSize, radius).pixmap(covSize);
        const bool coverLibBadge = (m_browserViewMode == BrowserViewMode::Cards) && e.inLibrary;
        const int coverOffCount = (m_browserViewMode == BrowserViewMode::Cards) ? offlineCount : 0;
        covPx = applyCoverBadges(covPx, e.broken, coverOffCount, totalChapters, coverLibBadge);
        it->setIcon(QIcon(covPx));
    } else {
        it->setForeground(offlineCount > 0 ? QBrush(QColor(52, 211, 153)) : QBrush());
    }
}

void ReadStageWindow::updateBrowserItemInLibrary(int row, bool inLibrary) {
    if (!m_browserList || row < 0 || row >= m_browserEntries.size() || row >= m_browserList->count())
        return;
    m_browserEntries[row].inLibrary = inLibrary;
    const auto &e = m_browserEntries.at(row);
    QListWidgetItem *it = m_browserList->item(row);
    if (!it)
        return;
    it->setData(kBrowserRoleInLibrary, inLibrary);
    if (m_browserShowCovers && m_browserViewMode == BrowserViewMode::Cards) {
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

void ReadStageWindow::onCoverReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (pixmap.isNull())
        return;
    if (m_stageCoverCache.size() >= 140)
        m_stageCoverCache.clear();
    m_stageCoverCache.insert(cacheKey, pixmap);
    if (cacheKey == m_expectedCoverKey)
        m_idleCoverLabel->setPixmap(duoshared::roundedCoverPixmap(pixmap, QSize(kStageCoverW, kStageCoverH), 14));
    if (m_browserList && m_browserShowCovers && m_browserCoverRows.contains(cacheKey)) {
        const QSize covSize = activeBrowserCoverSize();
        const int radius = (m_browserViewMode == BrowserViewMode::Cards) ? 8 : 5;
        const QPixmap normalPx = duoshared::roundedCoverPixmap(pixmap, covSize, radius);
        const QIcon normalIcon(normalPx);
        const QVector<int> rows = m_browserCoverRows.value(cacheKey);
        for (int row : rows) {
            if (row >= 0 && row < m_browserList->count()) {
                if (row < m_browserEntries.size()) {
                    const auto &e = m_browserEntries.at(row);
                    const bool coverLibBadge = (m_browserViewMode == BrowserViewMode::Cards) && e.inLibrary;
                    const int coverOffCount = (m_browserViewMode == BrowserViewMode::Cards) ? e.offlineCount : 0;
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

void ReadStageWindow::openDocument(const CalibreBook &book, const EpubDocument &doc, int chapterIdx, double scrollRatio) {
    m_book = book;
    m_doc = doc;
    m_requestedChapters.clear();
    m_chapterIdx = std::clamp(chapterIdx, 0, std::max(0, static_cast<int>(m_doc.chapters.size()) - 1));
    m_pendingScrollRatio = std::clamp(scrollRatio, 0.0, 1.0);
    m_preMirrorPage = 1;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(1);
    renderCurrentChapter();
}

void ReadStageWindow::openLnNovel(const LnNovel &novel, int chapterIdx, double scrollRatio) {
    EpubDocument doc;
    doc.valid = !novel.chapters.isEmpty();
    doc.title = novel.displayTitle();
    doc.author = novel.author.isEmpty() ? novel.pluginName : novel.author;
    const QString nKey = novel.uniqueKey();
    const int total = static_cast<int>(novel.chapters.size());
    const int targetCh = std::clamp(chapterIdx, 0, std::max(0, total - 1));
    doc.chapters.reserve(total);
    for (int i = 0; i < total; ++i) {
        const auto &src = novel.chapters.at(i);
        EpubChapter ch;
        ch.index = i;
        ch.href = src.path;
        ch.title = src.name.isEmpty() ? QStringLiteral("Chapter %1").arg(i + 1) : src.name;
        // O(1) lazy hydration: load ONLY the target chapter synchronously on open!
        // Neighboring & jumped-to chapters hydrate on demand in < 0.2 ms from the cached .duopack reader.
        if (i == targetCh && !src.path.isEmpty())
            ch.htmlBody = CalibreConfigStore::loadCachedChapterHtml(nKey, src.path);
        doc.chapters.append(std::move(ch));
    }
    openDocument(novel.toReaderBook(), doc, targetCh, scrollRatio);
}

void ReadStageWindow::provideChapterHtml(const QString &bookKey, int chapterIdx, const QString &html, bool isPrefetch) {
    if (!hasOpenDocument() || m_book.uniqueKey() != bookKey)
        return;
    if (chapterIdx < 0 || chapterIdx >= m_doc.chapters.size())
        return;

    m_requestedChapters.remove(chapterIdx);
    const bool wasEmpty = m_doc.chapters[chapterIdx].htmlBody.trimmed().isEmpty();
    m_doc.chapters[chapterIdx].htmlBody = html;
    m_doc.chapters[chapterIdx].sanitizedHtmlBody.clear();

    if (chapterIdx == m_chapterIdx && (wasEmpty || !isPrefetch)) {
        // Current chapter finished loading -> re-render cleanly at pending offset
        const double keepRatio = wasEmpty ? m_pendingScrollRatio : currentScrollRatio();
        m_pendingScrollRatio = keepRatio;
        renderCurrentChapter();
        return;
    }

    if (m_continuousScroll && !m_paginatedMode && !m_loadedSpans.isEmpty()) {
        if (chapterIdx == m_loadedSpans.last().chapterIdx + 1) {
            appendChapterToWindow(chapterIdx);
        } else if (chapterIdx == m_loadedSpans.first().chapterIdx - 1) {
            if (m_readerCanvas && m_readerCanvas->scrollY() < 420.0)
                prependChapterToWindow(chapterIdx);
        }
    }
}

void ReadStageWindow::showChapterError(const QString &bookKey, int chapterIdx, const QString &errorMessage) {
    if (!hasOpenDocument() || m_book.uniqueKey() != bookKey)
        return;
    m_requestedChapters.remove(chapterIdx);
    if (chapterIdx != m_chapterIdx)
        return;

    const QString chTitle = chapterTitleAt(chapterIdx).toHtmlEscaped();
    const QString errEsc = (errorMessage.trimmed().isEmpty()
                                ? QStringLiteral("Unknown plugin or network error.")
                                : errorMessage.trimmed())
                               .toHtmlEscaped();
    const QString errHtml = QStringLiteral(
                                "<div style='padding:48px 36px; text-align:center;'>"
                                "<h2 style='color:#F87171; font-size:24px; margin-bottom:16px;'>Could not load chapter</h2>"
                                "<p style='color:#E5E7EB; font-size:19px; font-weight:600; margin-bottom:12px;'>%1</p>"
                                "<p style='color:#9CA3AF; font-size:17px; margin-bottom:20px;'>%2</p>"
                                "<p style='color:#34D399; font-size:16px;'>"
                                "Tap <b>Retry</b> or <b>⇄ Migrate</b> on the bottom deck, or press D-Pad Left/Right for another chapter."
                                "</p></div>")
                                .arg(chTitle, errEsc);
    m_suppressScrollTracking = true;
    if (m_readerCanvas) {
        m_readerCanvas->stopMotion();
        m_readerCanvas->setDefaultFont(EpubReader::readerDefaultFont(currentReaderStyle()));
        m_readerCanvas->setHtml(errHtml);
    }
    m_suppressScrollTracking = false;
}

void ReadStageWindow::retryCurrentChapter() {
    if (!hasOpenDocument())
        return;
    m_requestedChapters.remove(m_chapterIdx);
    renderCurrentChapter();
}

bool ReadStageWindow::eventFilter(QObject *watched, QEvent *event) {
    if (m_browserList && watched == m_browserList->viewport()) {
        if (event->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                m_browserLongPressTriggered = false;
                m_browserPressPos = me->pos();
                m_browserPressGlobalPos = me->globalPosition().toPoint();
                QListWidgetItem *it = m_browserList->itemAt(m_browserPressPos);
                m_browserPressRow = it ? m_browserList->row(it) : -1;
                if (m_browserPressRow >= 0 && m_browserLongPressTimer)
                    m_browserLongPressTimer->start();
            } else if (m_browserLongPressTimer) {
                m_browserLongPressTimer->stop();
            }
        } else if (event->type() == QEvent::MouseMove) {
            if (m_browserLongPressTimer && m_browserLongPressTimer->isActive()) {
                auto *me = static_cast<QMouseEvent *>(event);
                if ((me->pos() - m_browserPressPos).manhattanLength() > 14)
                    m_browserLongPressTimer->stop();
            }
        } else if (event->type() == QEvent::MouseButtonRelease ||
                   event->type() == QEvent::MouseButtonDblClick) {
            if (m_browserLongPressTimer)
                m_browserLongPressTimer->stop();
            if (m_browserLongPressTriggered) {
                m_browserLongPressTriggered = false;
                return true; // Swallow release/click so long-press NEVER opens the book!
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ReadStageWindow::closeDocument() {
    hideChapterScrub();
    if (m_continuousBufferTimer)
        m_continuousBufferTimer->stop();
    if (m_readerCanvas)
        m_readerCanvas->stopMotion();
    if (hasOpenDocument()) {
        if (m_scrollEmitTimer)
            m_scrollEmitTimer->stop();
        if (m_saveProgressTimer)
            m_saveProgressTimer->stop();
        Q_EMIT readingPositionChanged(m_book.uniqueKey(), m_chapterIdx, currentScrollRatio());
    }
    m_doc = EpubDocument{};
    m_loadedSpans.clear();
    m_requestedChapters.clear();
    m_chapterIdx = 0;
    m_preMirrorPage = (m_browserList && m_browserList->count() > 0) ? 3 : 0;
    if (m_stack->currentIndex() != 2)
        m_stack->setCurrentIndex(m_preMirrorPage);
}

void ReadStageWindow::goToChapter(int chapterIdx, double scrollRatio) {
    if (!hasOpenDocument())
        return;
    if (m_readerCanvas)
        m_readerCanvas->stopMotion();
    m_chapterIdx = std::clamp(chapterIdx, 0, static_cast<int>(m_doc.chapters.size()) - 1);
    m_pendingScrollRatio = std::clamp(scrollRatio, 0.0, 1.0);
    renderCurrentChapter();
    Q_EMIT readingPositionChanged(m_book.uniqueKey(), m_chapterIdx, m_pendingScrollRatio);
}

void ReadStageWindow::stepChapter(int delta) {
    if (!hasOpenDocument() || delta == 0)
        return;
    const int next = std::clamp(m_chapterIdx + delta, 0, static_cast<int>(m_doc.chapters.size()) - 1);
    if (next != m_chapterIdx)
        goToChapter(next, 0.0);
}

void ReadStageWindow::stepPage(int delta) {
    if (!hasOpenDocument() || !m_readerCanvas || delta == 0)
        return;
    if (!m_paginatedMode) {
        scrollVertical(delta > 0 ? 220 : -220);
        return;
    }
    if (m_readerCanvas->stepPage(delta)) {
        const double ratio = currentScrollRatio();
        Q_EMIT scrollProgressUpdated(m_chapterIdx, ratio);
        if (m_saveProgressTimer)
            m_saveProgressTimer->start();
        return;
    }
    // Reached chapter page boundary -> roll over seamlessly to Next Chapter (Page 1) or Prev Chapter (Last Page)!
    if (delta > 0 && m_chapterIdx + 1 < m_doc.chapters.size()) {
        goToChapter(m_chapterIdx + 1, 0.0);
    } else if (delta < 0 && m_chapterIdx - 1 >= 0) {
        goToChapter(m_chapterIdx - 1, 1.0);
    }
}

int ReadStageWindow::currentPageIndex() const {
    return m_readerCanvas ? m_readerCanvas->currentPageIndex() : 0;
}

int ReadStageWindow::pageCount() const {
    return m_readerCanvas ? m_readerCanvas->pageCount() : 1;
}

void ReadStageWindow::setPaginatedMode(bool enabled) {
    if (m_paginatedMode == enabled)
        return;
    const double ratio = currentScrollRatio();
    m_paginatedMode = enabled;
    if (m_readerCanvas)
        m_readerCanvas->setPaginatedMode(enabled);
    if (hasOpenDocument()) {
        m_pendingScrollRatio = ratio;
        renderCurrentChapter();
    }
}

void ReadStageWindow::scrollVertical(int deltaPixels) {
    if (!hasOpenDocument() || !m_readerCanvas || deltaPixels == 0)
        return;
    m_readerCanvas->scrollByPixels(static_cast<double>(deltaPixels));
}

void ReadStageWindow::scrollVerticalF(double deltaPixels) {
    if (!hasOpenDocument() || !m_readerCanvas || std::fabs(deltaPixels) < 0.01)
        return;
    m_readerCanvas->scrollByPixels(deltaPixels);
}

void ReadStageWindow::applyScrollFling(double velPxPerSec) {
    if (!hasOpenDocument() || !m_readerCanvas)
        return;
    m_readerCanvas->applyScrollFling(velPxPerSec);
}

QPair<double, double> ReadStageWindow::chapterVerticalBounds(int chapterIdx) const {
    if (!m_readerCanvas || m_loadedSpans.isEmpty())
        return {0.0, 1.0};
    QTextDocument *doc = m_readerCanvas->document();
    QAbstractTextDocumentLayout *layout = doc ? doc->documentLayout() : nullptr;
    if (!layout)
        return {0.0, 1.0};

    for (int i = 0; i < m_loadedSpans.size(); ++i) {
        if (m_loadedSpans.at(i).chapterIdx == chapterIdx) {
            const double topY = layout->blockBoundingRect(m_loadedSpans.at(i).startAnchor.block()).top();
            double botY = layout->documentSize().height();
            if (i + 1 < m_loadedSpans.size())
                botY = layout->blockBoundingRect(m_loadedSpans.at(i + 1).startAnchor.block()).top();
            return {topY, std::max(topY + 1.0, botY)};
        }
    }
    return {0.0, std::max(1.0, layout->documentSize().height())};
}

int ReadStageWindow::chapterAtDocumentY(double docY) const {
    if (!m_readerCanvas || m_loadedSpans.isEmpty())
        return m_chapterIdx;
    QTextDocument *doc = m_readerCanvas->document();
    QAbstractTextDocumentLayout *layout = doc ? doc->documentLayout() : nullptr;
    if (!layout)
        return m_chapterIdx;

    int active = m_loadedSpans.first().chapterIdx;
    for (const auto &span : m_loadedSpans) {
        const double topY = layout->blockBoundingRect(span.startAnchor.block()).top();
        if (docY >= topY - 12.0)
            active = span.chapterIdx;
        else
            break;
    }
    return active;
}

double ReadStageWindow::currentScrollRatio() const {
    if (!m_readerCanvas || !hasOpenDocument())
        return 0.0;
    if (m_paginatedMode)
        return m_readerCanvas->pageRatio();
    const double curY = m_readerCanvas->scrollY();
    const double maxY = m_readerCanvas->maxScrollY();
    if (!m_continuousScroll || m_loadedSpans.size() <= 1) {
        if (maxY <= 0.5)
            return 0.0;
        return std::clamp(curY / maxY, 0.0, 1.0);
    }
    const auto [topY, botY] = chapterVerticalBounds(m_chapterIdx);
    const double spanH = std::max(1.0, (botY - topY) - static_cast<double>(m_readerCanvas->height()) * 0.35);
    return std::clamp((curY - topY) / spanH, 0.0, 1.0);
}

QString ReadStageWindow::currentChapterTitle() const {
    if (!hasOpenDocument())
        return {};
    return m_doc.chapters.at(m_chapterIdx).title;
}

QString ReadStageWindow::chapterTitleAt(int chapterIdx) const {
    if (!hasOpenDocument() || chapterIdx < 0 || chapterIdx >= m_doc.chapters.size())
        return {};
    return m_doc.chapters.at(chapterIdx).title;
}

QString ReadStageWindow::currentChapterHtml() const {
    if (!hasOpenDocument() || m_chapterIdx < 0 || m_chapterIdx >= m_doc.chapters.size())
        return {};
    return m_doc.chapters.at(m_chapterIdx).htmlBody;
}

QString ReadStageWindow::chapterHtmlAt(int chapterIdx) const {
    if (!hasOpenDocument() || chapterIdx < 0 || chapterIdx >= m_doc.chapters.size())
        return {};
    return m_doc.chapters.at(chapterIdx).htmlBody;
}

QVector<QPair<int, QString>> ReadStageWindow::allAvailableChaptersHtml() const {
    QVector<QPair<int, QString>> out;
    if (!hasOpenDocument())
        return out;
    out.reserve(m_doc.chapters.size());
    for (int i = 0; i < m_doc.chapters.size(); ++i) {
        const QString &body = m_doc.chapters.at(i).htmlBody;
        if (!body.trimmed().isEmpty())
            out.append({i, body});
    }
    return out;
}

QVector<int> ReadStageWindow::loadedChapterIndices() const {
    QVector<int> out;
    out.reserve(m_loadedSpans.size());
    for (const auto &s : m_loadedSpans)
        out.append(s.chapterIdx);
    return out;
}

void ReadStageWindow::showChapterScrub(int chapterIdx) {
    if (!m_scrubOverlay || !hasOpenDocument())
        return;
    const int tot = std::max(1, static_cast<int>(m_doc.chapters.size()));
    const int idx = std::clamp(chapterIdx, 0, tot - 1);
    const double ratio = (tot > 1) ? static_cast<double>(idx) / static_cast<double>(tot - 1) : 1.0;
    const QString chTitle = chapterTitleAt(idx);
    m_scrubOverlay->showLabel(
        QStringLiteral("Ch %1 / %2").arg(idx + 1).arg(tot),
        chTitle.isEmpty() ? m_doc.title : chTitle,
        ratio);
}

void ReadStageWindow::hideChapterScrub() {
    if (m_scrubOverlay)
        m_scrubOverlay->hideOverlay();
}

ReaderStyleOptions ReadStageWindow::currentReaderStyle() const {
    ReaderStyleOptions opt;
    opt.theme = m_readerTheme;
    opt.fontSizePx = m_fontSizePx;
    opt.lineHeightPct = m_lineHeightPct;
    opt.fontFamily = m_readerFontFamily;
    opt.marginPx = m_readerMarginPx;
    opt.textAlign = m_readerTextAlign;
    opt.paragraphSpacing = m_readerParagraphSpacing;
    return opt;
}

void ReadStageWindow::setReaderStyle(const ReaderStyleOptions &style) {
    const ReaderTheme newTheme = style.theme;
    const int newFontSize = std::clamp(style.fontSizePx, 16, 36);
    const int newLineHeight = std::clamp(style.lineHeightPct, 125, 200);
    const QString newFontFamily = style.fontFamily.trimmed().isEmpty() ? QStringLiteral("serif") : style.fontFamily;
    const int newMargin = std::clamp(style.marginPx, 16, 120);
    const QString newAlign = (style.textAlign == QLatin1String("justify")) ? QStringLiteral("justify") : QStringLiteral("left");
    const int newParaSpacing = std::clamp(style.paragraphSpacing, 30, 130);

    if (m_readerTheme == newTheme &&
        m_fontSizePx == newFontSize &&
        m_lineHeightPct == newLineHeight &&
        m_readerFontFamily == newFontFamily &&
        m_readerMarginPx == newMargin &&
        m_readerTextAlign == newAlign &&
        m_readerParagraphSpacing == newParaSpacing) {
        return;
    }

    const double ratio = currentScrollRatio();
    m_readerTheme = newTheme;
    m_fontSizePx = newFontSize;
    m_lineHeightPct = newLineHeight;
    m_readerFontFamily = newFontFamily;
    m_readerMarginPx = newMargin;
    m_readerTextAlign = newAlign;
    m_readerParagraphSpacing = newParaSpacing;
    if (hasOpenDocument()) {
        m_pendingScrollRatio = ratio;
        renderCurrentChapter();
    }
}

void ReadStageWindow::prepareReaderSettings(const ReaderStyleOptions &style,
                                            bool continuousScroll,
                                            bool paginatedMode) {
    m_readerTheme = style.theme;
    m_fontSizePx = std::clamp(style.fontSizePx, 16, 36);
    m_lineHeightPct = std::clamp(style.lineHeightPct, 125, 200);
    m_readerFontFamily = style.fontFamily.trimmed().isEmpty() ? QStringLiteral("serif") : style.fontFamily;
    m_readerMarginPx = std::clamp(style.marginPx, 16, 120);
    m_readerTextAlign = (style.textAlign == QLatin1String("justify")) ? QStringLiteral("justify") : QStringLiteral("left");
    m_readerParagraphSpacing = std::clamp(style.paragraphSpacing, 30, 130);
    m_continuousScroll = continuousScroll;
    if (m_paginatedMode != paginatedMode) {
        m_paginatedMode = paginatedMode;
        if (m_readerCanvas)
            m_readerCanvas->setPaginatedMode(paginatedMode);
    }
}

void ReadStageWindow::setReaderAppearance(ReaderTheme theme, int fontSizePx, int lineHeightPct) {
    ReaderStyleOptions opt = currentReaderStyle();
    opt.theme = theme;
    opt.fontSizePx = fontSizePx;
    opt.lineHeightPct = lineHeightPct;
    setReaderStyle(opt);
}

void ReadStageWindow::showBrightnessFeedback(int percent) {
    if (m_brightnessGesture)
        m_brightnessGesture->showBrightnessHud(percent);
}

void ReadStageWindow::setScrollConfig(int speed, int accel) {
    if (m_readerCanvas)
        m_readerCanvas->setScrollConfig(speed, accel);
}

void ReadStageWindow::setDpadScrollDirection(int dirY) {
    if (m_readerCanvas)
        m_readerCanvas->setDpadDirection(dirY);
}

void ReadStageWindow::setStickScrollAxisY(double axisY) {
    if (m_readerCanvas)
        m_readerCanvas->setStickAxisY(axisY);
}

void ReadStageWindow::setAutoScrollEnabled(bool enabled) {
    if (m_readerCanvas)
        m_readerCanvas->setAutoScrollEnabled(enabled);
}

bool ReadStageWindow::isAutoScrollEnabled() const {
    return m_readerCanvas && m_readerCanvas->isAutoScrollEnabled();
}

void ReadStageWindow::setAutoScrollSpeed(int speed) {
    if (m_readerCanvas)
        m_readerCanvas->setAutoScrollSpeed(speed);
}

void ReadStageWindow::forwardWheelEvent(QWheelEvent *event) {
    if (m_readerCanvas && event)
        m_readerCanvas->handleWheelEvent(event);
}

void ReadStageWindow::stopScrollMotion() {
    if (m_readerCanvas)
        m_readerCanvas->stopMotion();
}

ScrollPerfStats ReadStageWindow::scrollPerfStats() const {
    return m_readerCanvas ? m_readerCanvas->perfStats() : ScrollPerfStats{};
}

void ReadStageWindow::resetScrollPerfStats() {
    if (m_readerCanvas)
        m_readerCanvas->resetPerfStats();
}

void ReadStageWindow::setContinuousScrollEnabled(bool enabled) {
    if (m_continuousScroll == enabled)
        return;
    const double ratio = currentScrollRatio();
    m_continuousScroll = enabled;
    if (hasOpenDocument()) {
        m_pendingScrollRatio = ratio;
        renderCurrentChapter();
    }
}

bool ReadStageWindow::isChapterLoadedInWindow(int chapterIdx) const {
    for (const auto &s : m_loadedSpans) {
        if (s.chapterIdx == chapterIdx)
            return true;
    }
    return false;
}

bool ReadStageWindow::hydrateChapterFromLocalCache(int chapterIdx) {
    if (!hasOpenDocument() || !m_book.isLnNovel)
        return false;
    if (chapterIdx < 0 || chapterIdx >= m_doc.chapters.size())
        return false;
    auto &ch = m_doc.chapters[chapterIdx];
    if (!ch.htmlBody.isEmpty() || ch.href.isEmpty())
        return !ch.htmlBody.trimmed().isEmpty();
    const QString cached = CalibreConfigStore::loadCachedChapterHtml(m_book.uniqueKey(), ch.href);
    if (cached.isEmpty())
        return false;
    ch.htmlBody = cached;
    ch.sanitizedHtmlBody.clear();
    return !ch.htmlBody.trimmed().isEmpty();
}

void ReadStageWindow::ensureChapterSanitized(int chapterIdx) {
    if (!hasOpenDocument() || chapterIdx < 0 || chapterIdx >= m_doc.chapters.size())
        return;
    auto &ch = m_doc.chapters[chapterIdx];
    if (ch.sanitizedHtmlBody.isEmpty() && !ch.htmlBody.isEmpty())
        ch.sanitizedHtmlBody = EpubReader::sanitizeWebChapterHtml(ch.htmlBody);
}

bool ReadStageWindow::hasChapterHtml(int chapterIdx) const {
    if (chapterIdx < 0 || chapterIdx >= m_doc.chapters.size())
        return false;
    return !m_doc.chapters.at(chapterIdx).htmlBody.trimmed().isEmpty();
}

QString ReadStageWindow::buildLoadedWindowHtml() const {
    const ReaderStyleOptions style = currentReaderStyle();
    QString body;
    for (int i = 0; i < m_loadedSpans.size(); ++i) {
        const int idx = m_loadedSpans.at(i).chapterIdx;
        if (idx < 0 || idx >= m_doc.chapters.size())
            continue;
        body += EpubReader::renderChapterFragment(
            m_doc.chapters.at(idx), m_doc, style, i > 0 || idx > 0);
    }
    return QStringLiteral("<!DOCTYPE html><html><head><meta charset=\"utf-8\"><style>%1</style></head><body>%2</body></html>")
        .arg(EpubReader::readerStyleSheet(style), body);
}

bool ReadStageWindow::appendChapterToWindow(int chapterIdx) {
    if (!hasOpenDocument() || !m_readerCanvas || isChapterLoadedInWindow(chapterIdx))
        return false;
    hydrateChapterFromLocalCache(chapterIdx);
    if (!hasChapterHtml(chapterIdx))
        return false;
    ensureChapterSanitized(chapterIdx);

    m_suppressScrollTracking = true;
    QTextDocument *doc = m_readerCanvas->document();
    const double prevH = (doc && doc->documentLayout()) ? doc->documentLayout()->documentSize().height() : 0.0;
    const ReaderStyleOptions style = currentReaderStyle();
    QTextBlockFormat cleanBlkFmt;
    QTextCharFormat cleanCharFmt;
    cleanCharFmt.setFont(EpubReader::readerDefaultFont(style));
    cleanCharFmt.setVerticalAlignment(QTextCharFormat::AlignNormal);

    QTextCursor cur(doc);
    cur.movePosition(QTextCursor::End);
    cur.insertBlock(cleanBlkFmt, cleanCharFmt);
    QTextCursor startAnchor = cur;
    startAnchor.setKeepPositionOnInsert(true);
    cur.insertHtml(EpubReader::renderChapterFragment(
        m_doc.chapters.at(chapterIdx), m_doc, style, true));
    startAnchor.setKeepPositionOnInsert(false);
    cur.movePosition(QTextCursor::End);
    QTextCursor endAnchor = cur;
    m_loadedSpans.append(LoadedChapterSpan{chapterIdx, startAnchor, endAnchor});
    m_readerCanvas->notifyDocumentAppended(prevH, buildLoadedWindowHtml());
    m_suppressScrollTracking = false;
    return true;
}

bool ReadStageWindow::prependChapterToWindow(int chapterIdx) {
    if (!hasOpenDocument() || !m_readerCanvas || isChapterLoadedInWindow(chapterIdx))
        return false;
    hydrateChapterFromLocalCache(chapterIdx);
    if (!hasChapterHtml(chapterIdx))
        return false;
    ensureChapterSanitized(chapterIdx);

    QTextDocument *doc = m_readerCanvas->document();
    QAbstractTextDocumentLayout *layout = doc ? doc->documentLayout() : nullptr;
    if (!doc || !layout)
        return false;

    m_suppressScrollTracking = true;
    const double oldDocH = layout->documentSize().height();
    const double oldScroll = m_readerCanvas->scrollY();
    const ReaderStyleOptions style = currentReaderStyle();
    QTextBlockFormat cleanBlkFmt;
    QTextCharFormat cleanCharFmt;
    cleanCharFmt.setFont(EpubReader::readerDefaultFont(style));
    cleanCharFmt.setVerticalAlignment(QTextCharFormat::AlignNormal);

    QTextCursor cur(doc);
    cur.movePosition(QTextCursor::Start);
    cur.setBlockFormat(cleanBlkFmt);
    cur.setBlockCharFormat(cleanCharFmt);
    cur.setCharFormat(cleanCharFmt);
    cur.insertHtml(EpubReader::renderChapterFragment(
        m_doc.chapters.at(chapterIdx), m_doc, style, chapterIdx > 0));
    cur.insertBlock(cleanBlkFmt, cleanCharFmt);

    QTextCursor startAnchor(doc);
    startAnchor.movePosition(QTextCursor::Start);
    QTextCursor endAnchor = cur;
    m_loadedSpans.prepend(LoadedChapterSpan{chapterIdx, startAnchor, endAnchor});

    m_readerCanvas->notifyDocumentChanged(buildLoadedWindowHtml());
    // Compensate vertical scroll by the exact added pixel height so viewport never jumps!
    const double newDocH = layout->documentSize().height();
    const double delta = std::max(0.0, newDocH - oldDocH);
    m_readerCanvas->setScrollY(oldScroll + delta);
    m_suppressScrollTracking = false;
    return true;
}

void ReadStageWindow::trimDistantChapters() {
    if (!m_continuousScroll || !m_readerCanvas || m_loadedSpans.size() <= kMaxContinuousChapters)
        return;
    QTextDocument *doc = m_readerCanvas->document();
    QAbstractTextDocumentLayout *layout = doc ? doc->documentLayout() : nullptr;
    if (!doc || !layout)
        return;

    // Trim chapters more than 2 behind current chapter to cap memory on 1000+ chapter web novels
    while (m_loadedSpans.size() > kMaxContinuousChapters &&
           m_loadedSpans.first().chapterIdx < m_chapterIdx - 2) {
        m_suppressScrollTracking = true;
        const double oldDocH = layout->documentSize().height();
        const double oldScroll = m_readerCanvas->scrollY();

        const int cutEnd = m_loadedSpans.at(1).startAnchor.position();
        QTextCursor del(doc);
        del.setPosition(0);
        del.setPosition(std::max(0, cutEnd), QTextCursor::KeepAnchor);
        del.removeSelectedText();
        m_loadedSpans.removeFirst();

        m_readerCanvas->notifyDocumentChanged(buildLoadedWindowHtml());
        const double newDocH = layout->documentSize().height();
        const double removed = std::max(0.0, oldDocH - newDocH);
        m_readerCanvas->setScrollY(oldScroll - removed);
        m_suppressScrollTracking = false;
    }
}

void ReadStageWindow::ensureContinuousBuffer() {
    if (!hasOpenDocument() || m_loadedSpans.isEmpty())
        return;

    const int total = m_doc.chapters.size();
    const int nextIdx = m_chapterIdx + 1;
    const int prevIdx = m_chapterIdx - 1;

    // In Page-by-Page mode, keep only the active chapter in the canvas for exact page counts,
    // while still silently prefetching next/prev chapters into memory for 0ms chapter rollover!
    if (m_paginatedMode) {
        if (nextIdx < total) {
            hydrateChapterFromLocalCache(nextIdx);
            if (!hasChapterHtml(nextIdx) && !m_requestedChapters.contains(nextIdx)) {
                m_requestedChapters.insert(nextIdx);
                Q_EMIT chapterContentRequested(m_book.uniqueKey(), nextIdx, true);
            }
        }
        if (prevIdx >= 0) {
            hydrateChapterFromLocalCache(prevIdx);
            if (!hasChapterHtml(prevIdx) && !m_requestedChapters.contains(prevIdx)) {
                m_requestedChapters.insert(prevIdx);
                Q_EMIT chapterContentRequested(m_book.uniqueKey(), prevIdx, true);
            }
        }
        return;
    }

    if (!m_continuousScroll)
        return;

    // Always pre-buffer next chapter (and append immediately once HTML is in memory!)
    if (nextIdx < total && !isChapterLoadedInWindow(nextIdx)) {
        hydrateChapterFromLocalCache(nextIdx);
        if (hasChapterHtml(nextIdx)) {
            if (m_loadedSpans.last().chapterIdx + 1 == nextIdx)
                appendChapterToWindow(nextIdx);
        } else if (!m_requestedChapters.contains(nextIdx)) {
            m_requestedChapters.insert(nextIdx);
            Q_EMIT chapterContentRequested(m_book.uniqueKey(), nextIdx, true);
        }
    }

    // Always pre-buffer previous chapter in the background so scrolling upward is instantaneous!
    if (prevIdx >= 0 && !isChapterLoadedInWindow(prevIdx)) {
        hydrateChapterFromLocalCache(prevIdx);
        if (!hasChapterHtml(prevIdx) && !m_requestedChapters.contains(prevIdx)) {
            m_requestedChapters.insert(prevIdx);
            Q_EMIT chapterContentRequested(m_book.uniqueKey(), prevIdx, true);
        } else if (hasChapterHtml(prevIdx)) {
            if (m_readerCanvas && m_readerCanvas->scrollY() < 360.0 && m_loadedSpans.first().chapterIdx - 1 == prevIdx)
                prependChapterToWindow(prevIdx);
        }
    }

    trimDistantChapters();
}

void ReadStageWindow::onCanvasScrolled() {
    if (m_suppressScrollTracking || !hasOpenDocument() || !m_readerCanvas)
        return;

    const double curY = m_readerCanvas->scrollY();
    const double maxY = m_readerCanvas->maxScrollY();

    if (m_continuousScroll && !m_paginatedMode && !m_loadedSpans.isEmpty()) {
        // Prepend previous chapter smoothly when user approaches top of first loaded chapter
        if (curY < 320.0 && m_loadedSpans.first().chapterIdx > 0) {
            const int prevIdx = m_loadedSpans.first().chapterIdx - 1;
            hydrateChapterFromLocalCache(prevIdx);
            if (hasChapterHtml(prevIdx)) {
                prependChapterToWindow(prevIdx);
            } else if (!m_requestedChapters.contains(prevIdx)) {
                m_requestedChapters.insert(prevIdx);
                Q_EMIT chapterContentRequested(m_book.uniqueKey(), prevIdx, true);
            }
        }

        // Detect crossing seamlessly into the next or previous chapter!
        const double vh = static_cast<double>(m_readerCanvas->height());
        const bool atBottom = (maxY > 0.5 && curY >= maxY - 8.0);
        const double readY = curY + vh * (atBottom ? 0.55 : 0.28);
        const int activeCh = chapterAtDocumentY(readY);
        if (activeCh != m_chapterIdx && activeCh >= 0 && activeCh < m_doc.chapters.size()) {
            m_chapterIdx = activeCh;
            ensureContinuousBuffer();
            const double ratio = currentScrollRatio();
            Q_EMIT scrollProgressUpdated(m_chapterIdx, ratio);
            Q_EMIT readingPositionChanged(m_book.uniqueKey(), m_chapterIdx, ratio);
            return;
        }

        // Ensure next chapter is already appended when approaching bottom of last loaded chapter
        if (maxY > 0.5 && curY > maxY - 600.0) {
            const int tailNext = m_loadedSpans.last().chapterIdx + 1;
            if (tailNext < m_doc.chapters.size()) {
                hydrateChapterFromLocalCache(tailNext);
                if (hasChapterHtml(tailNext))
                    appendChapterToWindow(tailNext);
                else if (!m_requestedChapters.contains(tailNext)) {
                    m_requestedChapters.insert(tailNext);
                    Q_EMIT chapterContentRequested(m_book.uniqueKey(), tailNext, true);
                }
            }
        }
    }

    // Debounce DP-1 label repaints & flash disk saves until scrolling settles so DP-1's
    // Wayland wl_surface::frame callback NEVER contends with DSI-1's locked 60.0 Hz vsync!
    if (m_scrollEmitTimer)
        m_scrollEmitTimer->start();
    if (m_saveProgressTimer)
        m_saveProgressTimer->start();
}

void ReadStageWindow::renderCurrentChapter() {
    if (!hasOpenDocument() || !m_readerCanvas)
        return;

    if (m_continuousBufferTimer)
        m_continuousBufferTimer->stop();

    // Hydrate target chapter on demand in O(1) from cached .duopack before rendering!
    hydrateChapterFromLocalCache(m_chapterIdx);
    ensureChapterSanitized(m_chapterIdx);

    m_suppressScrollTracking = true;
    m_loadedSpans.clear();

    const EpubChapter &ch = m_doc.chapters.at(m_chapterIdx);
    const ReaderStyleOptions style = currentReaderStyle();
    const QString bg = EpubReader::readerBackgroundHex(m_readerTheme);
    m_readerCanvas->setBackgroundColor(QColor(bg));
    m_readerCanvas->setDefaultFont(EpubReader::readerDefaultFont(style));
    m_readerCanvas->setDefaultStyleSheet(EpubReader::readerStyleSheet(style));
    m_readerCanvas->setHtml(EpubReader::renderChapterHtml(ch, m_doc, style));

    QTextDocument *doc = m_readerCanvas->document();
    QTextCursor startAnchor(doc);
    startAnchor.movePosition(QTextCursor::Start);
    QTextCursor endAnchor(doc);
    endAnchor.movePosition(QTextCursor::End);
    m_loadedSpans.append(LoadedChapterSpan{m_chapterIdx, startAnchor, endAnchor});
    m_suppressScrollTracking = false;

    // Request current chapter content if this is an uncached LNReader chapter
    if (!hasChapterHtml(m_chapterIdx) && !m_requestedChapters.contains(m_chapterIdx)) {
        m_requestedChapters.insert(m_chapterIdx);
        Q_EMIT chapterContentRequested(m_book.uniqueKey(), m_chapterIdx, false);
    }

    // Apply target scroll position immediately when canvas is already laid out so Frame 1 renders
    // directly at the saved reading position with zero jump; fall back to singleShot(0) if not yet sized.
    if (m_readerCanvas->height() > 0)
        applyPendingScroll();
    else
        QTimer::singleShot(0, this, &ReadStageWindow::applyPendingScroll);

    // Defer neighbor chapter pre-buffering (25 ms) so Frame 1 lays out & paints ONLY the target chapter!
    if ((m_continuousScroll || m_paginatedMode) && hasChapterHtml(m_chapterIdx)) {
        if (m_continuousBufferTimer)
            m_continuousBufferTimer->start();
        else
            ensureContinuousBuffer();
    }
}

void ReadStageWindow::applyPendingScroll() {
    if (!hasOpenDocument() || !m_readerCanvas)
        return;
    m_suppressScrollTracking = true;
    if (m_paginatedMode) {
        m_readerCanvas->syncPageToRatio(m_pendingScrollRatio);
    } else if (!m_continuousScroll || m_loadedSpans.size() <= 1) {
        const double target = std::clamp(m_pendingScrollRatio, 0.0, 1.0) * m_readerCanvas->maxScrollY();
        m_readerCanvas->setScrollY(target);
    } else {
        const auto [topY, botY] = chapterVerticalBounds(m_chapterIdx);
        const double spanH = std::max(1.0, (botY - topY) - static_cast<double>(m_readerCanvas->height()) * 0.35);
        const double target = topY + std::clamp(m_pendingScrollRatio, 0.0, 1.0) * spanH;
        m_readerCanvas->setScrollY(target);
    }
    m_suppressScrollTracking = false;
    Q_EMIT scrollProgressUpdated(m_chapterIdx, currentScrollRatio());
}

void ReadStageWindow::dockInteractiveDeck(QWidget *deckContent) {
    if (!m_oskDockHost || !m_stack || !deckContent)
        return;
    if (m_stack->currentIndex() != 2)
        m_preMirrorPage = m_stack->currentIndex();
    m_oskDockHost->dockWidget(deckContent);
    m_stack->setCurrentIndex(2);
}

void ReadStageWindow::undockInteractiveDeck(QLayout *originalParentLayout, QWidget *originalParent) {
    if (!m_oskDockHost || !m_stack)
        return;
    if (m_oskDockHost->isDocked())
        m_oskDockHost->undockWidget(originalParentLayout, originalParent);
    if (m_stack->currentIndex() == 2)
        m_stack->setCurrentIndex(m_preMirrorPage);
}

bool ReadStageWindow::isDeckDocked() const {
    return m_oskDockHost && m_oskDockHost->isDocked();
}

// ---------------------------------------------------------------------------
// ReadDeckWindow (Bottom Screen DP-1 800x600)
// ---------------------------------------------------------------------------

ReadDeckWindow::ReadDeckWindow(CalibreClient *client, ReadStageWindow *stage, QWidget *parent)
    : QWidget(parent), m_client(client), m_stage(stage) {
    setObjectName(QStringLiteral("DuoRoot"));
    setWindowTitle(QStringLiteral("DuoRead Deck"));

    m_ftsWorker = std::make_unique<FtsSearchWorker>(this);
    m_cfg = m_client ? m_client->config() : CalibreConfigStore::loadConfig();
    m_novelHealth = CalibreConfigStore::loadNovelHealthMap();
    m_lnEngine = new LnReaderEngine(this);
    m_lnEngine->setAllowSelfSignedSsl(m_cfg.allowSelfSignedSsl);

    buildUi();
    applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));
    qApp->installEventFilter(this);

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
    for (QLineEdit *le : {m_serverEdit, m_userEdit, m_passEdit, m_searchEdit,
                          m_discoverSearchEdit, m_lnRepoUrlEdit,
                          m_lnPluginFilterEdit, m_newLibNameEdit, m_newLibUrlEdit,
                          m_newLibUserEdit, m_newLibPassEdit, m_newTagEdit,
                          m_memFilterEdit, m_quickNoteEdit, m_novelSearchEdit}) {
        if (le)
            connect(le, &QLineEdit::textChanged, this, [this]() { syncOskUiState(); });
    }
    if (!duoshared::DuoOskWatcher::isOskScriptAvailable()) {
        for (QPushButton *b : {m_step0OskBtn, m_step1OskBtn, m_searchOskBtn}) {
            if (b)
                b->hide();
        }
    }

    m_gamepad = new duoshared::DuoGamepad(this);
    connect(m_gamepad, &duoshared::DuoGamepad::buttonPressed, this, [this](duoshared::DuoGamepad::Button b) {
        onGamepadButton(static_cast<int>(b));
    });
    connect(m_gamepad, &duoshared::DuoGamepad::dpadChanged, this, [this](int dx, int dy) {
        handleDpadState(dx, dy);
    });
    connect(m_gamepad, &duoshared::DuoGamepad::axesUpdated, this,
            [this](float lx, float ly, float rx, float ry, float, float) {
                m_lx = lx;
                m_ly = ly;
                m_rx = rx;
                m_ry = ry;
                syncSmoothScrollInputsToStage();
            });

    m_telemetryTimer = new QTimer(this);
    m_telemetryTimer->setInterval(15000);
    connect(m_telemetryTimer, &QTimer::timeout, this, [this]() {
        if (m_headerBar) {
            m_headerBar->setUserText(duoshared::readDeviceTelemetry(
                {m_lastDualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
        }
        if (m_dimOverlay && m_dimOverlay->isVisible())
            updateDimDetails();
    });
    m_telemetryTimer->start();

    if (m_client) {
        connect(m_client, &CalibreClient::serverProbed, this, &ReadDeckWindow::onServerProbed);
        connect(m_client, &CalibreClient::authenticated, this, &ReadDeckWindow::onAuthenticated);
        connect(m_client, &CalibreClient::feedLoaded, this, &ReadDeckWindow::onFeedLoaded);
        connect(m_client, &CalibreClient::bookDownloadFinished, this, &ReadDeckWindow::onBookDownloadFinished);
        connect(m_client, &CalibreClient::coverReady, this, &ReadDeckWindow::onCoverReady);
        connect(m_client, &CalibreClient::readStatusSynced, this, &ReadDeckWindow::onReadStatusSynced);
        connect(m_client, &CalibreClient::epubUploadFinished, this, &ReadDeckWindow::onEpubUploadFinished);
    }
    if (m_stage) {
        m_stage->setContinuousScrollEnabled(m_cfg.continuousScroll);
        m_stage->setBrowserViewMode(m_cfg.libraryViewMode);
        m_stage->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
        m_stage->setAutoScrollSpeed(m_cfg.autoScrollSpeed);
        connect(m_stage, &ReadStageWindow::readingPositionChanged, this, &ReadDeckWindow::onStagePositionChanged);
        connect(m_stage, &ReadStageWindow::scrollProgressUpdated, this, [this](int, double) {
            updateReaderDeckLabels();
        });
        connect(m_stage, &ReadStageWindow::autoScrollChanged, this, [this](bool running) {
            if (m_autoScrollToggleBtn) {
                QSignalBlocker b(m_autoScrollToggleBtn);
                m_autoScrollToggleBtn->setChecked(running);
                m_autoScrollToggleBtn->setText(running ? QStringLiteral("⏸  Pause Auto-Scroll")
                                                       : QStringLiteral("▶  Start Auto-Scroll"));
            }
        });
        connect(m_stage, &ReadStageWindow::chapterContentRequested, this, &ReadDeckWindow::onStageChapterContentRequested);
        connect(m_stage, &ReadStageWindow::browserRowSelected, this, &ReadDeckWindow::onStageBrowserRowSelected);
        connect(m_stage, &ReadStageWindow::browserRowActivated, this, &ReadDeckWindow::onStageBrowserRowActivated);
        connect(m_stage, &ReadStageWindow::browserRowContextMenuRequested, this, &ReadDeckWindow::onStageBrowserContextMenu);
        connect(m_stage, &ReadStageWindow::browserNearBottom, this, &ReadDeckWindow::maybeLoadMoreDiscover);
        connect(m_stage, &ReadStageWindow::browserViewModeChanged, this, [this](const QString &mode) {
            if (m_cfg.libraryViewMode != mode) {
                m_cfg.libraryViewMode = mode;
                CalibreConfigStore::saveConfig(m_cfg);
            }
        });
        connect(m_stage, &ReadStageWindow::topBrightnessChanged, this, [this](int pct) {
            if (m_topBrightnessSlider) {
                QSignalBlocker b(m_topBrightnessSlider);
                m_topBrightnessSlider->setValue(std::clamp(pct, 5, 100));
            }
            if (m_topBrightnessLabel)
                m_topBrightnessLabel->setText(QStringLiteral("%1%").arg(std::clamp(pct, 5, 100)));
        });
    }
    if (m_lnEngine) {
        connect(m_lnEngine, &LnReaderEngine::repositoryLoaded, this, &ReadDeckWindow::onLnRepositoryLoaded);
        connect(m_lnEngine, &LnReaderEngine::pluginInstalled, this, &ReadDeckWindow::onLnPluginInstalled);
        connect(m_lnEngine, &LnReaderEngine::pluginUninstalled, this, &ReadDeckWindow::onLnPluginUninstalled);
        connect(m_lnEngine, &LnReaderEngine::novelsListed, this, &ReadDeckWindow::onLnNovelsListed);
        connect(m_lnEngine, &LnReaderEngine::globalBrowseChunk, this, &ReadDeckWindow::onLnGlobalBrowseChunk);
        connect(m_lnEngine, &LnReaderEngine::globalBrowseFinished, this, &ReadDeckWindow::onLnGlobalBrowseFinished);
        connect(m_lnEngine, &LnReaderEngine::globalSearchChunk, this, &ReadDeckWindow::onLnGlobalSearchChunk);
        connect(m_lnEngine, &LnReaderEngine::globalSearchFinished, this, &ReadDeckWindow::onLnGlobalSearchFinished);
        connect(m_lnEngine, &LnReaderEngine::novelDetailsLoaded, this, &ReadDeckWindow::onLnNovelDetailsLoaded);
        connect(m_lnEngine, &LnReaderEngine::chapterContentLoaded, this, &ReadDeckWindow::onLnChapterContentLoaded);
        connect(m_lnEngine, &LnReaderEngine::chapterPrefetched, this, &ReadDeckWindow::onLnChapterPrefetched);
        connect(m_lnEngine, &LnReaderEngine::novelDownloadProgress, this, &ReadDeckWindow::onLnNovelDownloadProgress);
        connect(m_lnEngine, &LnReaderEngine::novelDownloadFinished, this, &ReadDeckWindow::onLnNovelDownloadFinished);
        connect(m_lnEngine, &LnReaderEngine::novelHealthProbed, this, &ReadDeckWindow::onLnNovelHealthProbed);
        connect(m_lnEngine, &LnReaderEngine::novelHealthProbeProgress, this, &ReadDeckWindow::onLnNovelHealthProbeProgress);
        connect(m_lnEngine, &LnReaderEngine::novelHealthProbeFinished, this, &ReadDeckWindow::onLnNovelHealthProbeFinished);
        connect(m_lnEngine, &LnReaderEngine::migrationCandidatesLoaded, this, &ReadDeckWindow::onLnMigrationCandidatesLoaded);
    }

    // Restore any unfinished/paused downloads from a previous session so nothing is lost on restart!
    m_downloadQueue = CalibreConfigStore::loadDownloadQueue();
    for (auto &j : m_downloadQueue) {
        if (j.status == QLatin1String("Downloading") || j.status == QLatin1String("Queued") || j.status.isEmpty()) {
            j.status = QStringLiteral("Paused");
            if (j.lastNote.isEmpty())
                j.lastNote = QStringLiteral("Restored from last session — tap ▶ Resume");
        }
    }

    rebuildLibrarySwitcherBar();
    updateLibraryHeaderLabel();
    if (m_libraryModeStack)
        m_libraryModeStack->setCurrentIndex(expectedLibraryModeIndex());
    if (m_lnSubStack)
        m_lnSubStack->setCurrentIndex(0);
    updateDualScreenListVisibility();
    refreshUploadCalibreCombo();
    refreshTagsUi();
    syncReaderControlsUi();
    updateReaderTabVisibility();
    updateSettingsLabels();
    refreshDownloadsUi();
}

void ReadDeckWindow::buildUi() {
    setMinimumSize(640, 420);
    m_outerLayout = new QVBoxLayout(this);
    m_outerLayout->setContentsMargins(0, 0, 0, 0);
    m_outerLayout->setSpacing(0);

    m_oskPlaceholder = new duoshared::DuoOskDeckPlaceholder(QStringLiteral("DuoRead"), this);
    m_oskPlaceholder->hide();
    m_outerLayout->addWidget(m_oskPlaceholder);

    m_rootStack = new QStackedWidget(this);
    m_rootStack->addWidget(createLoginPage());
    m_rootStack->addWidget(createMainPage());
    // Always open straight into Library (Calibre-Web setup now lives in Settings -> Libraries!)
    m_rootStack->setCurrentIndex(1);
    m_outerLayout->addWidget(m_rootStack, 1);

    m_dimOverlay = new duoshared::CinemaDimOverlay(this);
    m_dimOverlay->setAccentColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex);
    m_dimOverlay->hide();
    connect(m_dimOverlay, &duoshared::CinemaDimOverlay::wakeRequested, m_dimOverlay, &QWidget::hide);

    // Combined Dim + Full-Screen Capacitive Trackpad with Top-Center Hold-to-Wake Ring & LRA haptics
    m_darkTrackpad = new duoshared::DuoDarkTrackpad(this);
    m_darkTrackpad->setAccentColor(QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex));
    m_darkTrackpad->setScrollAcceleration(m_cfg.trackpadAccel);
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::pageStepRequested, this, [this](int visualDelta) {
        if (!m_stage || !m_stage->hasOpenDocument() || visualDelta == 0)
            return;
        m_stage->stepPage(visualDelta);
        updateReaderDeckLabels();
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::smoothScrollDelta, this, [this](double dyPx) {
        if (!m_stage || !m_stage->hasOpenDocument() || isPageModeActive())
            return;
        if (std::fabs(dyPx) >= 0.01)
            m_stage->scrollVerticalF(dyPx);
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::smoothScrollFling, this, [this](double velPxPerSec) {
        if (!m_stage || !m_stage->hasOpenDocument() || isPageModeActive())
            return;
        m_stage->applyScrollFling(velPxPerSec);
    });
    connect(m_darkTrackpad, &duoshared::DuoDarkTrackpad::wakeUiRequested, this, [this]() {
        resetReaderIdleTimer();
    });

    // Live reading session elapsed timer tick (updates "Session Xm" on Read Deck)
    m_sessionTickTimer = new QTimer(this);
    m_sessionTickTimer->setInterval(15000);
    connect(m_sessionTickTimer, &QTimer::timeout, this, [this]() {
        if (m_tabStack && m_tabStack->currentIndex() == TabReader &&
            m_stage && m_stage->hasOpenDocument()) {
            updateReaderDeckLabels();
        }
    });
    m_sessionTickTimer->start();

    // Debounced live typography preview & config persistence so dragging sliders stays silky 60 fps
    m_typographyApplyTimer = new QTimer(this);
    m_typographyApplyTimer->setSingleShot(true);
    m_typographyApplyTimer->setInterval(130);
    connect(m_typographyApplyTimer, &QTimer::timeout, this, [this]() {
        applyReaderStyleToStage();
    });

    m_configSaveTimer = new QTimer(this);
    m_configSaveTimer->setSingleShot(true);
    m_configSaveTimer->setInterval(200);
    connect(m_configSaveTimer, &QTimer::timeout, this, [this]() {
        CalibreConfigStore::saveConfigAsync(m_cfg);
    });

    m_lnNovelSaveTimer = new QTimer(this);
    m_lnNovelSaveTimer->setSingleShot(true);
    m_lnNovelSaveTimer->setInterval(250);
    connect(m_lnNovelSaveTimer, &QTimer::timeout, this, [this]() {
        if (!m_hasPendingLnNovelSave)
            return;
        const LnNovel toSave = m_pendingLnNovelSave;
        m_hasPendingLnNovelSave = false;
        CalibreConfigStore::saveLnNovelAsync(toSave);
    });

    // Optional auto-dim Dark Trackpad after 15s idle while reading on DSI-1 (OFF by default; user toggles in Settings -> Reading)
    m_readerIdleTimer = new QTimer(this);
    m_readerIdleTimer->setSingleShot(true);
    m_readerIdleTimer->setInterval(15000);
    connect(m_readerIdleTimer, &QTimer::timeout, this, [this]() {
        if (!m_cfg.autoDimDeck)
            return;
        const bool readingActive = (m_rootStack && m_rootStack->currentIndex() == 1 &&
                                    m_tabStack && m_tabStack->currentIndex() == TabReader &&
                                    m_stage && m_stage->hasOpenDocument());
        const bool oskOpen = (m_oskWatcher && m_oskWatcher->isKeyboardOpen());
        const bool modalActive = (QApplication::activeModalWidget() != nullptr);
        const bool typing = (qobject_cast<QLineEdit *>(QApplication::focusWidget()) != nullptr);
        if (readingActive && !oskOpen && !modalActive && !typing &&
            isVisible() && m_darkTrackpad && !m_darkTrackpad->isActive()) {
            activateDarkTrackpad();
        }
    });
}

QWidget *ReadDeckWindow::createLoginPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(24, 18, 24, 18);
    lay->setSpacing(12);

    auto *hdrRow = new QHBoxLayout();
    auto *iconLbl = new QLabel(page);
    iconLbl->setPixmap(duoshared::renderDualScreenAppIconPixmap(44, duoshared::AppId::DuoRead));
    auto *titleLbl = new QLabel(QStringLiteral("DuoRead  ·  Calibre-Web & LNReader"), page);
    titleLbl->setObjectName(QStringLiteral("PageTitle"));
    auto *quitBtn = new QPushButton(QStringLiteral("Quit"), page);
    quitBtn->setMinimumHeight(46);
    connect(quitBtn, &QPushButton::clicked, this, &ReadDeckWindow::quitRequested);
    hdrRow->addWidget(iconLbl);
    hdrRow->addWidget(titleLbl, 1);
    hdrRow->addWidget(quitBtn);
    lay->addLayout(hdrRow);

    m_loginStepStack = new QStackedWidget(page);
    lay->addWidget(m_loginStepStack, 1);

    // Step 0: Calibre-Web Server URL OR quick-start LNReader / Offline library
    auto *step0 = new QFrame(page);
    step0->setObjectName(QStringLiteral("CardFrame"));
    auto *s0Lay = new QVBoxLayout(step0);
    s0Lay->setContentsMargins(20, 18, 20, 18);
    s0Lay->setSpacing(12);

    auto *s0Title = new QLabel(QStringLiteral("Step 1 of 2  ·  Connect Calibre-Web or Create a Library"), step0);
    s0Title->setObjectName(QStringLiteral("SectionHeading"));
    auto *s0Hint = new QLabel(
        QStringLiteral("Enter a Calibre-Web host:port (HTTP/HTTPS probed automatically), or jump straight into an LNReader plugin library."),
        step0);
    s0Hint->setObjectName(QStringLiteral("SecondaryText"));
    s0Hint->setWordWrap(true);

    m_serverEdit = new QLineEdit(step0);
    m_serverEdit->setPlaceholderText(QStringLiteral("calibre.local:8083 or books.example.com"));
    m_serverEdit->setText(m_cfg.serverUrl);
    m_serverEdit->setMinimumHeight(48);
    connect(m_serverEdit, &QLineEdit::returnPressed, this, &ReadDeckWindow::onProbeClicked);

    m_selfSignedCheck = new QCheckBox(QStringLiteral("Allow self-signed HTTPS certificates"), step0);
    m_selfSignedCheck->setChecked(m_cfg.allowSelfSignedSsl);
    connect(m_selfSignedCheck, &QCheckBox::toggled, this, [this](bool on) {
        m_cfg.allowSelfSignedSsl = on;
        if (m_settingsSslCheck && m_settingsSslCheck->isChecked() != on) {
            QSignalBlocker b(m_settingsSslCheck);
            m_settingsSslCheck->setChecked(on);
        }
        CalibreConfigStore::saveConfig(m_cfg);
        if (m_client) m_client->setConfig(m_cfg);
        if (m_lnEngine) m_lnEngine->setAllowSelfSignedSsl(on);
    });

    m_probeStatusLabel = new QLabel(step0);
    m_probeStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_probeStatusLabel->setWordWrap(true);

    auto *s0Btns = new QHBoxLayout();
    m_probeBtn = new QPushButton(QStringLiteral("Check Server →"), step0);
    m_probeBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_probeBtn->setMinimumHeight(50);
    connect(m_probeBtn, &QPushButton::clicked, this, &ReadDeckWindow::onProbeClicked);

    auto *lnQuickBtn = new QPushButton(QStringLiteral("+ LNReader Library"), step0);
    lnQuickBtn->setMinimumHeight(50);
    connect(lnQuickBtn, &QPushButton::clicked, this, [this]() {
        LibraryProfile p;
        p.id = makeLibraryId(QStringLiteral("Light Novels"));
        p.name = QStringLiteral("Light Novels");
        p.type = LibraryType::LnReader;
        addLibraryProfile(p, true);
        m_rootStack->setCurrentIndex(1);
        switchTab(TabLibrary);
        openSettingsCategory(SettingsSources); // Open Sources & Repos ready for user repo URL
    });

    auto *offlineEnterBtn = new QPushButton(QStringLiteral("Offline Library"), step0);
    offlineEnterBtn->setMinimumHeight(50);
    connect(offlineEnterBtn, &QPushButton::clicked, this, [this]() {
        m_rootStack->setCurrentIndex(1);
        switchTab(TabLibrary);
        m_libraryModeStack->setCurrentIndex(0);
        m_catOfflineBtn->click();
    });

    m_step0OskBtn = new QPushButton(QStringLiteral("⌨"), step0);
    m_step0OskBtn->setMinimumSize(54, 50);
    connect(m_step0OskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_serverEdit;
        m_serverEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    s0Btns->addWidget(m_probeBtn, 1);
    s0Btns->addWidget(lnQuickBtn);
    s0Btns->addWidget(offlineEnterBtn);
    s0Btns->addWidget(m_step0OskBtn);

    s0Lay->addWidget(s0Title);
    s0Lay->addWidget(s0Hint);
    s0Lay->addWidget(m_serverEdit);
    s0Lay->addWidget(m_selfSignedCheck);
    s0Lay->addWidget(m_probeStatusLabel);
    s0Lay->addStretch(1);
    s0Lay->addLayout(s0Btns);
    m_loginStepStack->addWidget(step0);

    // Step 1: Username & Password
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
    m_step1ServerLabel = new QLabel(step1);
    m_step1ServerLabel->setObjectName(QStringLiteral("AccentText"));
    s1Top->addWidget(backBtn);
    s1Top->addWidget(m_step1ServerLabel, 1);

    m_userEdit = new QLineEdit(step1);
    m_userEdit->setPlaceholderText(QStringLiteral("Username (leave blank for anonymous OPDS)"));
    m_userEdit->setText(m_cfg.username);
    m_userEdit->setMinimumHeight(46);

    m_passEdit = new QLineEdit(step1);
    m_passEdit->setPlaceholderText(QStringLiteral("Password"));
    m_passEdit->setEchoMode(QLineEdit::Password);
    m_passEdit->setText(m_cfg.password);
    m_passEdit->setMinimumHeight(46);
    connect(m_passEdit, &QLineEdit::returnPressed, this, &ReadDeckWindow::onSignInClicked);

    auto *s1Btns = new QHBoxLayout();
    m_signInBtn = new QPushButton(QStringLiteral("Sign In / Open Library"), step1);
    m_signInBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_signInBtn->setMinimumHeight(50);
    connect(m_signInBtn, &QPushButton::clicked, this, &ReadDeckWindow::onSignInClicked);

    m_step1OskBtn = new QPushButton(QStringLiteral("⌨"), step1);
    m_step1OskBtn->setMinimumSize(54, 50);
    connect(m_step1OskBtn, &QPushButton::clicked, this, [this]() {
        if (!m_activeInput || (m_activeInput != m_userEdit && m_activeInput != m_passEdit))
            m_activeInput = m_userEdit;
        m_activeInput->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });
    s1Btns->addWidget(m_signInBtn, 1);
    s1Btns->addWidget(m_step1OskBtn);

    s1Lay->addLayout(s1Top);
    s1Lay->addWidget(m_userEdit);
    s1Lay->addWidget(m_passEdit);
    s1Lay->addStretch(1);
    s1Lay->addLayout(s1Btns);
    m_loginStepStack->addWidget(step1);

    m_loginErrorLabel = new QLabel(page);
    m_loginErrorLabel->setObjectName(QStringLiteral("ErrorText"));
    m_loginErrorLabel->setWordWrap(true);
    m_loginErrorLabel->hide();
    lay->addWidget(m_loginErrorLabel);

    m_loginStepStack->setCurrentIndex(0);
    return page;
}

QWidget *ReadDeckWindow::createMainPage() {
    auto *page = new QWidget(this);
    page->setObjectName(QStringLiteral("PageContainer"));
    auto *lay = new QVBoxLayout(page);
    lay->setContentsMargins(10, 6, 10, 6);
    lay->setSpacing(6);

    m_headerBar = new duoshared::DuoHeaderBar(page);
    m_headerBar->addTab(TabReader, QStringLiteral("Reader"));
    m_headerBar->addTab(TabLibrary, QStringLiteral("Library"));
    m_headerBar->addTab(TabDiscover, QStringLiteral("Discover"));
    m_headerBar->addTab(TabSettings, QStringLiteral("Settings"));
    m_headerBar->setTabVisible(TabReader, false);
    m_headerBar->setQuitButtonVisible(false);
    m_headerBar->setActiveTab(TabLibrary);

    connect(m_headerBar, &duoshared::DuoHeaderBar::tabSelected, this, &ReadDeckWindow::switchTab);
    connect(m_headerBar, &duoshared::DuoHeaderBar::themeToggleClicked, this, [this]() {
        const auto cur = duoshared::parseThemeMode(m_cfg.themeMode);
        const auto next = (cur == duoshared::ThemeMode::Amoled) ? duoshared::ThemeMode::Midnight : duoshared::ThemeMode::Amoled;
        m_cfg.themeMode = duoshared::themeModeKey(next);
        CalibreConfigStore::saveConfig(m_cfg);
        applyTheme(next);
    });
    connect(m_headerBar, &duoshared::DuoHeaderBar::quitClicked, this, &ReadDeckWindow::quitRequested);
    lay->addWidget(m_headerBar);

    m_loadingBar = duoshared::createLoadingBar(page);
    lay->addWidget(m_loadingBar);

    m_tabStack = new QStackedWidget(page);
    m_tabStack->addWidget(createReaderTab());
    m_tabStack->addWidget(createLibraryTab());
    m_tabStack->addWidget(createDiscoverTab());
    m_tabStack->addWidget(createSettingsTab());
    lay->addWidget(m_tabStack, 1);
    m_tabStack->setCurrentIndex(TabLibrary);
    return page;
}

QWidget *ReadDeckWindow::createReaderTab() {
    auto *tab = new QWidget(this);
    tab->setStyleSheet(QStringLiteral(
        "QPushButton { min-height: 44px; padding: 5px 10px; font-size: 14px; font-weight: 600; border-radius: 10px; }"
        "QPushButton#PrimaryButton { min-height: 44px; padding: 5px 12px; font-size: 14px; font-weight: 700; }"
        "QLineEdit { min-height: 44px; font-size: 14px; padding: 4px 10px; }"
        "QComboBox { min-height: 44px; font-size: 14px; }"
        "QSlider { min-height: 44px; max-height: 48px; background: transparent; }"
        "QSlider::groove:horizontal { height: 14px; border-radius: 7px; }"
        "QSlider::sub-page:horizontal { height: 14px; border-radius: 7px; }"
        "QSlider::handle:horizontal { width: 34px; height: 34px; margin: -10px 0; border-radius: 17px; }"));
    auto *rootLay = new QVBoxLayout(tab);
    rootLay->setContentsMargins(2, 2, 2, 2);
    rootLay->setSpacing(0);

    m_readerViewStack = new QStackedWidget(tab);
    rootLay->addWidget(m_readerViewStack, 1);

    // =========================================================================
    // View 0 (ReaderViewHome): Ultra-Clean 2-Column Read Deck (Full-Height Trackpad!)
    //   - Compact Header (46 px buttons): Book title + ⚙ Tools + 🌙 Dim + ✕ Close
    //   - Left Column (~46%): Full-Height Live Reading Metrics & Quick Nav
    //   - Right Column (~54%): Full-Height Always-Visible Thumb Trackpad + ⇄ Hand-Swap
    //   - NO bottom button bar -> full vertical real estate for the thumb trackpad!
    // =========================================================================
    auto *homeView = new QWidget(m_readerViewStack);
    auto *lay = new QVBoxLayout(homeView);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // Compact Header (46 px buttons)
    auto *hdrRow = new QHBoxLayout();
    hdrRow->setContentsMargins(2, 0, 2, 0);
    hdrRow->setSpacing(6);

    m_readerBookTitle = new QLabel(QStringLiteral("No Book Opened"), homeView);
    m_readerBookTitle->setObjectName(QStringLiteral("SectionHeading"));
    m_readerBookTitle->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700;"));
    constrainLabel(m_readerBookTitle);

    m_retryChapterBtn = new QPushButton(QStringLiteral("↻ Retry"), homeView);
    m_retryChapterBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_retryChapterBtn->setMinimumHeight(46);
    m_retryChapterBtn->hide();
    connect(m_retryChapterBtn, &QPushButton::clicked, this, [this]() {
        m_retryChapterBtn->hide();
        if (m_migrateChapterBtn)
            m_migrateChapterBtn->hide();
        if (m_stage)
            m_stage->retryCurrentChapter();
    });

    m_migrateChapterBtn = new QPushButton(QStringLiteral("⇄ Migrate"), homeView);
    m_migrateChapterBtn->setMinimumHeight(46);
    m_migrateChapterBtn->hide();
    connect(m_migrateChapterBtn, &QPushButton::clicked, this, [this]() {
        if (m_currentBook.isLnNovel && !m_lnReadingNovel.path.isEmpty())
            startSourceMigration(m_lnReadingNovel, true);
    });

    m_readerToolsBtn = new QPushButton(QStringLiteral("⚙"), homeView);
    m_readerToolsBtn->setToolTip(QStringLiteral("Reader Tools (Display, Scroll, Memory, Search)"));
    m_readerToolsBtn->setMinimumSize(46, 46);
    m_readerToolsBtn->setMaximumWidth(52);
    m_readerToolsBtn->setStyleSheet(QStringLiteral("QPushButton { font-size: 18px; padding: 2px; }"));
    connect(m_readerToolsBtn, &QPushButton::clicked, this, [this]() {
        openReaderTools(-1);
    });

    m_dimBtn = new QPushButton(QStringLiteral("🌙 Dim"), homeView);
    m_dimBtn->setMinimumSize(104, 46);
    m_dimBtn->setToolTip(QStringLiteral("Dim + Full-Screen Trackpad (Hold top-center circle to wake)"));
    connect(m_dimBtn, &QPushButton::clicked, this, [this]() {
        activateDarkTrackpad();
    });

    m_closeBookBtn = new QPushButton(QStringLiteral("✕"), homeView);
    m_closeBookBtn->setToolTip(QStringLiteral("Close current book and hide Reader tab"));
    m_closeBookBtn->setMinimumSize(50, 46);
    m_closeBookBtn->setMaximumWidth(56);
    connect(m_closeBookBtn, &QPushButton::clicked, this, [this]() {
        deactivateDarkTrackpad(true);
        if (m_readerIdleTimer)
            m_readerIdleTimer->stop();
        if (m_stage)
            m_stage->closeDocument();
        updateReaderTabVisibility();
        switchTab(TabLibrary);
    });

    hdrRow->addWidget(m_readerBookTitle, 1);
    hdrRow->addWidget(m_retryChapterBtn);
    hdrRow->addWidget(m_migrateChapterBtn);
    hdrRow->addWidget(m_readerToolsBtn);
    hdrRow->addWidget(m_dimBtn);
    hdrRow->addWidget(m_closeBookBtn);
    lay->addLayout(hdrRow);

    // Main 2-Column Body: Metrics & Quick Nav (~46%) + Always-Visible Thumb Trackpad (~54%)
    m_readDeckBodyLayout = new QHBoxLayout();
    m_readDeckBodyLayout->setContentsMargins(0, 0, 0, 0);
    m_readDeckBodyLayout->setSpacing(8);

    // Column A: Useful Live Reading Metrics & Quick Nav
    m_metricsCard = new QFrame(homeView);
    m_metricsCard->setObjectName(QStringLiteral("CardFrame"));
    auto *mcLay = new QVBoxLayout(m_metricsCard);
    mcLay->setContentsMargins(14, 12, 14, 12);
    mcLay->setSpacing(8);

    m_readerChapterMeta = new QLabel(QStringLiteral("Open a book or light novel from Library."), m_metricsCard);
    m_readerChapterMeta->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600; color: #E2E8F0;"));
    constrainLabel(m_readerChapterMeta);

    m_metricsPosLabel = new QLabel(QStringLiteral("Ch 0 / 0 · 0% of Book"), m_metricsCard);
    m_metricsPosLabel->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 700; color: #34D399;"));
    constrainLabel(m_metricsPosLabel);

    m_metricsProgressBar = new QProgressBar(m_metricsCard);
    m_metricsProgressBar->setRange(0, 1000);
    m_metricsProgressBar->setValue(0);
    m_metricsProgressBar->setTextVisible(false);
    m_metricsProgressBar->setFixedHeight(8);
    m_metricsProgressBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: rgba(148,163,184,0.22); border-radius: 4px; border: none; }"
        "QProgressBar::chunk { background-color: #10B981; border-radius: 4px; }"));

    m_metricsProgressSubLabel = new QLabel(QStringLiteral("0% of Chapter"), m_metricsCard);
    m_metricsProgressSubLabel->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 600; color: #CBD5E1;"));
    constrainLabel(m_metricsProgressSubLabel);

    m_metricsReadTimeLabel = new QLabel(QStringLiteral("~1 min left · 0 words"), m_metricsCard);
    m_metricsReadTimeLabel->setStyleSheet(QStringLiteral("font-size: 13px; color: #94A3B8;"));
    constrainLabel(m_metricsReadTimeLabel);

    m_metricsSessionLabel = new QLabel(QStringLiteral("Session 0m"), m_metricsCard);
    m_metricsSessionLabel->setStyleSheet(QStringLiteral("font-size: 12px; color: #64748B;"));
    constrainLabel(m_metricsSessionLabel);

    // Quick Nav Row 1: ◀ Prev Ch | Next Ch ▶ (46 px height — intentional chapter nav, zero accidental scrubber jumps!)
    auto *chNavRow = new QHBoxLayout();
    chNavRow->setSpacing(6);
    m_prevChapterBtn = new QPushButton(QStringLiteral("◀ Prev Ch"), m_metricsCard);
    m_prevChapterBtn->setMinimumHeight(46);
    connect(m_prevChapterBtn, &QPushButton::clicked, this, [this]() {
        if (m_stage && m_stage->hasOpenDocument()) {
            m_stage->stepChapter(-1);
            updateReaderDeckLabels();
        }
    });

    m_nextChapterBtn = new QPushButton(QStringLiteral("Next Ch ▶"), m_metricsCard);
    m_nextChapterBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_nextChapterBtn->setMinimumHeight(46);
    connect(m_nextChapterBtn, &QPushButton::clicked, this, [this]() {
        if (m_stage && m_stage->hasOpenDocument()) {
            m_stage->stepChapter(+1);
            updateReaderDeckLabels();
        }
    });
    chNavRow->addWidget(m_prevChapterBtn, 1);
    chNavRow->addWidget(m_nextChapterBtn, 1);

    // Quick Nav Row 2: ★ Mark | Read ✓ (46 px height)
    auto *quickActRow = new QHBoxLayout();
    quickActRow->setSpacing(6);
    m_bookmarksToggleBtn = new QPushButton(QStringLiteral("★ Mark"), m_metricsCard);
    m_bookmarksToggleBtn->setMinimumHeight(46);
    connect(m_bookmarksToggleBtn, &QPushButton::clicked, this, [this]() {
        refreshBookmarksList();
        openReaderSubsection(ReaderViewBookmarks);
    });

    m_markReadBtn = new QPushButton(QStringLiteral("Mark Read"), m_metricsCard);
    m_markReadBtn->setCheckable(true);
    m_markReadBtn->setMinimumHeight(46);
    connect(m_markReadBtn, &QPushButton::clicked, this, [this]() {
        if (!m_stage || !m_stage->hasOpenDocument())
            return;
        m_currentBook.isRead = !m_currentBook.isRead;
        if (m_currentBook.isLnNovel) {
            const int ch = m_stage->currentChapterIndex();
            if (ch >= 0 && ch < m_lnReadingNovel.chapters.size())
                m_lnReadingNovel.chapters[ch].read = m_currentBook.isRead;
            if (m_lnReadingNovel.inLibrary) {
                CalibreConfigStore::saveLnNovel(m_lnReadingNovel);
                m_lnSavedNovelsDirty = true;
            }
            CalibreConfigStore::saveReadingProgress(m_currentBook.uniqueKey(), ch, m_stage->currentScrollRatio(), m_currentBook.isRead);
        } else if (m_client) {
            m_client->toggleReadStatus(m_currentBook, m_currentBook.isRead);
        }
        syncLocalBookEntry(m_currentBook);
        updateReaderDeckLabels();
    });
    quickActRow->addWidget(m_bookmarksToggleBtn, 1);
    quickActRow->addWidget(m_markReadBtn, 1);

    mcLay->addWidget(m_readerChapterMeta);
    mcLay->addWidget(m_metricsPosLabel);
    mcLay->addWidget(m_metricsProgressBar);
    mcLay->addWidget(m_metricsProgressSubLabel);
    mcLay->addWidget(m_metricsReadTimeLabel);
    mcLay->addWidget(m_metricsSessionLabel);
    mcLay->addStretch(1);
    mcLay->addLayout(chNavRow);
    mcLay->addLayout(quickActRow);

    // Column B: Always-Visible Thumb Trackpad (~54%) + ⇄ Hand-Swap Button
    m_trackpadCard = new QFrame(homeView);
    m_trackpadCard->setObjectName(QStringLiteral("CardFrame"));
    auto *tpLay = new QVBoxLayout(m_trackpadCard);
    tpLay->setContentsMargins(8, 8, 8, 8);
    tpLay->setSpacing(6);

    auto *tpHdr = new QHBoxLayout();
    tpHdr->setContentsMargins(4, 0, 0, 0);
    tpHdr->setSpacing(6);
    auto *tpTitle = new QLabel(QStringLiteral("THUMB TRACKPAD"), m_trackpadCard);
    tpTitle->setStyleSheet(QStringLiteral("font-size: 12px; font-weight: 700; letter-spacing: 0.8px; color: #34D399;"));
    m_trackpadSwapBtn = new QPushButton(QStringLiteral("⇄"), m_trackpadCard);
    m_trackpadSwapBtn->setToolTip(QStringLiteral("Swap Trackpad Left / Right (saved automatically)"));
    m_trackpadSwapBtn->setMinimumSize(46, 44);
    m_trackpadSwapBtn->setMaximumWidth(54);
    connect(m_trackpadSwapBtn, &QPushButton::clicked, this, [this]() {
        m_cfg.trackpadOnLeft = !m_cfg.trackpadOnLeft;
        CalibreConfigStore::saveConfig(m_cfg);
        applyTrackpadHandedness();
    });
    tpHdr->addWidget(tpTitle, 1);
    tpHdr->addWidget(m_trackpadSwapBtn);
    tpLay->addLayout(tpHdr);

    m_inlineTrackpad = new duoshared::DuoInlineTrackpadWidget(m_trackpadCard);
    m_inlineTrackpad->setAccentColor(QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex));
    m_inlineTrackpad->setScrollAcceleration(m_cfg.trackpadAccel);
    connect(m_inlineTrackpad, &duoshared::DuoInlineTrackpadWidget::pageStepRequested, this, [this](int visualDelta) {
        if (!m_stage || !m_stage->hasOpenDocument() || visualDelta == 0)
            return;
        m_stage->stepPage(visualDelta);
        updateReaderDeckLabels();
    });
    connect(m_inlineTrackpad, &duoshared::DuoInlineTrackpadWidget::smoothScrollDelta, this, [this](double dyPx) {
        if (!m_stage || !m_stage->hasOpenDocument() || isPageModeActive())
            return;
        if (std::fabs(dyPx) >= 0.01)
            m_stage->scrollVerticalF(dyPx);
    });
    connect(m_inlineTrackpad, &duoshared::DuoInlineTrackpadWidget::smoothScrollFling, this, [this](double velPxPerSec) {
        if (!m_stage || !m_stage->hasOpenDocument() || isPageModeActive())
            return;
        m_stage->applyScrollFling(velPxPerSec);
    });
    tpLay->addWidget(m_inlineTrackpad, 1);

    applyTrackpadHandedness();
    lay->addLayout(m_readDeckBodyLayout, 1);

    // =========================================================================
    // View 2 (ReaderViewTools): Unified Reader Tools / Settings View
    //   - Single top bar (46 px): ← Back | Aa Display | ⚙ Scroll | 🧠 Memory | 🔍 Search
    //   - 1-tap switching across all 4 Reader subsections inside strict 800x520!
    // =========================================================================
    auto *toolsView = new QWidget(m_readerViewStack);
    auto *toolsRootLay = new QVBoxLayout(toolsView);
    toolsRootLay->setContentsMargins(0, 0, 0, 0);
    toolsRootLay->setSpacing(6);

    auto *toolsTopRow = new QHBoxLayout();
    toolsTopRow->setContentsMargins(0, 0, 0, 0);
    toolsTopRow->setSpacing(6);

    m_readerToolsBackBtn = new QPushButton(QStringLiteral("← Back"), toolsView);
    m_readerToolsBackBtn->setMinimumSize(100, 46);
    m_readerToolsBackBtn->setMaximumWidth(110);
    connect(m_readerToolsBackBtn, &QPushButton::clicked, this, [this]() {
        openReaderSubsection(ReaderViewHome);
    });
    toolsTopRow->addWidget(m_readerToolsBackBtn);

    m_readerSubDisplayBtn = new QPushButton(QStringLiteral("Aa  Display"), toolsView);
    m_readerSubScrollBtn = new QPushButton(QStringLiteral("⚙  Scroll"), toolsView);
    m_readerSubMemoryBtn = new QPushButton(QStringLiteral("🧠  Memory"), toolsView);
    m_readerSearchBtn = new QPushButton(QStringLiteral("🔍  Search"), toolsView);
    m_readerSearchBtn->setToolTip(QStringLiteral("Instant FTS5 full-text search across downloaded chapters"));

    for (QPushButton *b : {m_readerSubDisplayBtn, m_readerSubScrollBtn, m_readerSubMemoryBtn, m_readerSearchBtn}) {
        b->setCheckable(true);
        b->setMinimumHeight(46);
        toolsTopRow->addWidget(b, 1);
    }
    m_readerSubDisplayBtn->setChecked(true);

    connect(m_readerSubDisplayBtn, &QPushButton::clicked, this, [this]() {
        openReaderTools(ReaderToolDisplay);
    });
    connect(m_readerSubScrollBtn, &QPushButton::clicked, this, [this]() {
        openReaderTools(ReaderToolScroll);
    });
    connect(m_readerSubMemoryBtn, &QPushButton::clicked, this, [this]() {
        openReaderTools(ReaderToolMemory);
    });
    connect(m_readerSearchBtn, &QPushButton::clicked, this, [this]() {
        openNovelSearchPane();
    });
    toolsRootLay->addLayout(toolsTopRow);

    m_readerToolsStack = new QStackedWidget(toolsView);
    toolsRootLay->addWidget(m_readerToolsStack, 1);

    // =========================================================================
    // Tool Tab 0 (ReaderToolDisplay): Aa Display & Typography
    // =========================================================================
    auto *displayPane = new QWidget(m_readerToolsStack);
    {
        auto *dRoot = new QVBoxLayout(displayPane);
        dRoot->setContentsMargins(0, 0, 0, 0);
        dRoot->setSpacing(6);

        auto *card = new QFrame(displayPane);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *g = new QGridLayout(card);
        g->setContentsMargins(10, 8, 10, 8);
        g->setHorizontalSpacing(8);
        g->setVerticalSpacing(6);

        // Row 0: Top Screen (DSI-1) Brightness Slider
        const int initBright = duoshared::DuoStageGestureFilter::readTopScreenBrightnessPercent();
        m_topBrightnessSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_topBrightnessSlider->setRange(5, 100);
        m_topBrightnessSlider->setValue(initBright);
        m_topBrightnessSlider->setMinimumHeight(44);
        m_topBrightnessLabel = new QLabel(QStringLiteral("%1%").arg(initBright), card);
        m_topBrightnessLabel->setMinimumWidth(48);
        m_topBrightnessLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_topBrightnessSlider, &QSlider::valueChanged, this, [this](int pct) {
            if (m_topBrightnessLabel)
                m_topBrightnessLabel->setText(QStringLiteral("%1%").arg(pct));
            duoshared::DuoStageGestureFilter::writeTopScreenBrightnessPercent(pct);
            if (m_stage)
                m_stage->showBrightnessFeedback(pct);
        });
        g->addWidget(new QLabel(QStringLiteral("☀ Top Screen"), card), 0, 0);
        g->addWidget(m_topBrightnessSlider, 0, 1);
        g->addWidget(m_topBrightnessLabel, 0, 2);

        // Row 1: Kindle Page Theme Swatches (Soft Dark first for fast IPS LCD GtG response & low eye strain!)
        auto *themeRow = new QHBoxLayout();
        themeRow->setSpacing(6);
        m_themeAntiGhostBtn = new QPushButton(QStringLiteral("Soft Dark"), card);
        m_themeAmoledBtn = new QPushButton(QStringLiteral("Pure Black"), card);
        m_themeMidnightBtn = new QPushButton(QStringLiteral("Midnight"), card);
        m_themeSepiaBtn = new QPushButton(QStringLiteral("Sepia"), card);
        m_themePaperBtn = new QPushButton(QStringLiteral("Paper"), card);
        auto setThemeKey = [this](const QString &key) {
            m_cfg.readerTheme = key;
            CalibreConfigStore::saveConfig(m_cfg);
            applyReaderStyleToStage();
            syncReaderControlsUi();
        };
        for (QPushButton *b : {m_themeAntiGhostBtn, m_themeAmoledBtn, m_themeMidnightBtn, m_themeSepiaBtn, m_themePaperBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(46);
            b->setStyleSheet(QStringLiteral("QPushButton { padding: 4px 6px; font-size: 13px; }"));
            themeRow->addWidget(b, 1);
        }
        connect(m_themeAntiGhostBtn, &QPushButton::clicked, this, [setThemeKey]() { setThemeKey(QStringLiteral("antighost")); });
        connect(m_themeAmoledBtn, &QPushButton::clicked, this, [setThemeKey]() { setThemeKey(QStringLiteral("amoled")); });
        connect(m_themeMidnightBtn, &QPushButton::clicked, this, [setThemeKey]() { setThemeKey(QStringLiteral("midnight")); });
        connect(m_themeSepiaBtn, &QPushButton::clicked, this, [setThemeKey]() { setThemeKey(QStringLiteral("sepia")); });
        connect(m_themePaperBtn, &QPushButton::clicked, this, [setThemeKey]() { setThemeKey(QStringLiteral("paper")); });
        g->addWidget(new QLabel(QStringLiteral("Page Theme"), card), 1, 0);
        g->addLayout(themeRow, 1, 1, 1, 2);

        // Row 2: Font Family + Margins + Text Alignment
        auto *typoRow = new QHBoxLayout();
        typoRow->setSpacing(5);
        m_fontSerifBtn = new QPushButton(QStringLiteral("Serif"), card);
        m_fontSansBtn = new QPushButton(QStringLiteral("Sans"), card);
        m_fontMonoBtn = new QPushButton(QStringLiteral("Mono"), card);
        m_marginNarrowBtn = new QPushButton(QStringLiteral("Narrow"), card);
        m_marginMedBtn = new QPushButton(QStringLiteral("Med"), card);
        m_marginWideBtn = new QPushButton(QStringLiteral("Wide"), card);
        m_alignToggleBtn = new QPushButton(QStringLiteral("Left"), card);
        for (QPushButton *b : {m_fontSerifBtn, m_fontSansBtn, m_fontMonoBtn,
                               m_marginNarrowBtn, m_marginMedBtn, m_marginWideBtn, m_alignToggleBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(46);
            b->setStyleSheet(QStringLiteral("QPushButton { padding: 4px 4px; font-size: 13px; }"));
            typoRow->addWidget(b, 1);
        }

        auto setFontFamily = [this](const QString &fam) {
            m_cfg.readerFontFamily = fam;
            CalibreConfigStore::saveConfig(m_cfg);
            applyReaderStyleToStage();
            syncReaderControlsUi();
        };
        auto setMarginPx = [this](int px) {
            m_cfg.readerMarginPx = px;
            CalibreConfigStore::saveConfig(m_cfg);
            applyReaderStyleToStage();
            syncReaderControlsUi();
        };
        connect(m_fontSerifBtn, &QPushButton::clicked, this, [setFontFamily]() { setFontFamily(QStringLiteral("serif")); });
        connect(m_fontSansBtn, &QPushButton::clicked, this, [setFontFamily]() { setFontFamily(QStringLiteral("sans")); });
        connect(m_fontMonoBtn, &QPushButton::clicked, this, [setFontFamily]() { setFontFamily(QStringLiteral("mono")); });
        connect(m_marginNarrowBtn, &QPushButton::clicked, this, [setMarginPx]() { setMarginPx(24); });
        connect(m_marginMedBtn, &QPushButton::clicked, this, [setMarginPx]() { setMarginPx(56); });
        connect(m_marginWideBtn, &QPushButton::clicked, this, [setMarginPx]() { setMarginPx(96); });
        connect(m_alignToggleBtn, &QPushButton::clicked, this, [this]() {
            m_cfg.readerTextAlign = (m_cfg.readerTextAlign == QLatin1String("justify"))
                                        ? QStringLiteral("left")
                                        : QStringLiteral("justify");
            CalibreConfigStore::saveConfig(m_cfg);
            applyReaderStyleToStage();
            syncReaderControlsUi();
        });
        g->addWidget(new QLabel(QStringLiteral("Font & Layout"), card), 2, 0);
        g->addLayout(typoRow, 2, 1, 1, 2);

        // Row 3: Text Size (A- | 44px touch slider | A+ | px)
        auto *sizeRow = new QHBoxLayout();
        sizeRow->setSpacing(6);
        m_fontDecBtn = new QPushButton(QStringLiteral("A-"), card);
        m_fontDecBtn->setMinimumSize(54, 46);
        m_fontDecBtn->setMaximumWidth(64);
        m_readerFontSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_readerFontSlider->setRange(16, 36);
        m_readerFontSlider->setValue(m_cfg.fontSizePx);
        m_readerFontSlider->setMinimumHeight(44);
        m_fontIncBtn = new QPushButton(QStringLiteral("A+"), card);
        m_fontIncBtn->setMinimumSize(54, 46);
        m_fontIncBtn->setMaximumWidth(64);
        m_readerFontLabel = new QLabel(card);
        m_readerFontLabel->setMinimumWidth(52);
        m_readerFontLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_fontDecBtn, &QPushButton::clicked, this, [this]() {
            const int next = std::max(16, m_cfg.fontSizePx - 2);
            if (next == m_cfg.fontSizePx)
                return;
            m_cfg.fontSizePx = next;
            if (m_readerFontSlider) {
                QSignalBlocker b(m_readerFontSlider);
                m_readerFontSlider->setValue(next);
            }
            if (m_fontSizeSlider) {
                QSignalBlocker b(m_fontSizeSlider);
                m_fontSizeSlider->setValue(next);
            }
            updateTypographyValueLabels();
            scheduleTypographyApply(true);
            scheduleConfigSave(true);
        });
        connect(m_fontIncBtn, &QPushButton::clicked, this, [this]() {
            const int next = std::min(36, m_cfg.fontSizePx + 2);
            if (next == m_cfg.fontSizePx)
                return;
            m_cfg.fontSizePx = next;
            if (m_readerFontSlider) {
                QSignalBlocker b(m_readerFontSlider);
                m_readerFontSlider->setValue(next);
            }
            if (m_fontSizeSlider) {
                QSignalBlocker b(m_fontSizeSlider);
                m_fontSizeSlider->setValue(next);
            }
            updateTypographyValueLabels();
            scheduleTypographyApply(true);
            scheduleConfigSave(true);
        });
        connect(m_readerFontSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_cfg.fontSizePx == val)
                return;
            m_cfg.fontSizePx = val;
            updateTypographyValueLabels();
            if (m_fontSizeSlider && !m_fontSizeSlider->isSliderDown()) {
                QSignalBlocker b(m_fontSizeSlider);
                m_fontSizeSlider->setValue(val);
            }
            if (m_readerFontSlider->isSliderDown()) {
                // Zero eMMC fsync mid-drag; debounce live preview so slider stays silky 60 fps!
                scheduleTypographyApply(false);
            } else {
                scheduleTypographyApply(true);
                scheduleConfigSave(true);
            }
        });
        connect(m_readerFontSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleTypographyApply(true);
            scheduleConfigSave(true);
        });
        sizeRow->addWidget(m_fontDecBtn);
        sizeRow->addWidget(m_readerFontSlider, 1);
        sizeRow->addWidget(m_fontIncBtn);
        g->addWidget(new QLabel(QStringLiteral("Text Size"), card), 3, 0);
        g->addLayout(sizeRow, 3, 1);
        g->addWidget(m_readerFontLabel, 3, 2);

        // Row 4: Line Spacing (- | 44px touch slider | + | %)
        auto *lineRow = new QHBoxLayout();
        lineRow->setSpacing(6);
        m_lineDecBtn = new QPushButton(QStringLiteral("-"), card);
        m_lineDecBtn->setMinimumSize(54, 46);
        m_lineDecBtn->setMaximumWidth(64);
        m_readerLineSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_readerLineSlider->setRange(125, 200);
        m_readerLineSlider->setValue(m_cfg.lineHeightPct);
        m_readerLineSlider->setMinimumHeight(44);
        m_lineIncBtn = new QPushButton(QStringLiteral("+"), card);
        m_lineIncBtn->setMinimumSize(54, 46);
        m_lineIncBtn->setMaximumWidth(64);
        m_readerLineLabel = new QLabel(card);
        m_readerLineLabel->setMinimumWidth(52);
        m_readerLineLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_lineDecBtn, &QPushButton::clicked, this, [this]() {
            const int next = std::max(125, m_cfg.lineHeightPct - 5);
            if (next == m_cfg.lineHeightPct)
                return;
            m_cfg.lineHeightPct = next;
            if (m_readerLineSlider) {
                QSignalBlocker b(m_readerLineSlider);
                m_readerLineSlider->setValue(next);
            }
            if (m_lineHeightSlider) {
                QSignalBlocker b(m_lineHeightSlider);
                m_lineHeightSlider->setValue(next);
            }
            updateTypographyValueLabels();
            scheduleTypographyApply(true);
            scheduleConfigSave(true);
        });
        connect(m_lineIncBtn, &QPushButton::clicked, this, [this]() {
            const int next = std::min(200, m_cfg.lineHeightPct + 5);
            if (next == m_cfg.lineHeightPct)
                return;
            m_cfg.lineHeightPct = next;
            if (m_readerLineSlider) {
                QSignalBlocker b(m_readerLineSlider);
                m_readerLineSlider->setValue(next);
            }
            if (m_lineHeightSlider) {
                QSignalBlocker b(m_lineHeightSlider);
                m_lineHeightSlider->setValue(next);
            }
            updateTypographyValueLabels();
            scheduleTypographyApply(true);
            scheduleConfigSave(true);
        });
        connect(m_readerLineSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_cfg.lineHeightPct == val)
                return;
            m_cfg.lineHeightPct = val;
            updateTypographyValueLabels();
            if (m_lineHeightSlider && !m_lineHeightSlider->isSliderDown()) {
                QSignalBlocker b(m_lineHeightSlider);
                m_lineHeightSlider->setValue(val);
            }
            if (m_readerLineSlider->isSliderDown()) {
                scheduleTypographyApply(false);
            } else {
                scheduleTypographyApply(true);
                scheduleConfigSave(true);
            }
        });
        connect(m_readerLineSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleTypographyApply(true);
            scheduleConfigSave(true);
        });
        lineRow->addWidget(m_lineDecBtn);
        lineRow->addWidget(m_readerLineSlider, 1);
        lineRow->addWidget(m_lineIncBtn);
        g->addWidget(new QLabel(QStringLiteral("Line Spacing"), card), 4, 0);
        g->addLayout(lineRow, 4, 1);
        g->addWidget(m_readerLineLabel, 4, 2);

        // Row 5: Quick Reading Mode (Continuous Scroll vs Crisp Page-by-Page)
        auto *dispModeRow = new QHBoxLayout();
        dispModeRow->setSpacing(6);
        m_displayModeScrollBtn = new QPushButton(QStringLiteral("↕  Continuous Scroll"), card);
        m_displayModePageBtn = new QPushButton(QStringLiteral("📄  Page-by-Page"), card);
        for (QPushButton *b : {m_displayModeScrollBtn, m_displayModePageBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(46);
            dispModeRow->addWidget(b, 1);
        }
        connect(m_displayModeScrollBtn, &QPushButton::clicked, this, [this]() {
            setReadingViewMode(ReadingViewMode::Scroll);
        });
        connect(m_displayModePageBtn, &QPushButton::clicked, this, [this]() {
            setReadingViewMode(ReadingViewMode::Page);
        });
        g->addWidget(new QLabel(QStringLiteral("Page Mode"), card), 5, 0);
        g->addLayout(dispModeRow, 5, 1, 1, 2);

        dRoot->addWidget(card, 1);
    }

    // =========================================================================
    // Tool Tab 1 (ReaderToolScroll): Scroll, Trackpad Velocity, Auto-Read & Page Mode
    // =========================================================================
    auto *scrollPane = new QWidget(m_readerToolsStack);
    {
        auto *sRoot = new QVBoxLayout(scrollPane);
        sRoot->setContentsMargins(0, 0, 0, 0);
        sRoot->setSpacing(6);

        auto *card = new QFrame(scrollPane);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *rootV = new QVBoxLayout(card);
        rootV->setContentsMargins(10, 8, 10, 8);
        rootV->setSpacing(6);

        // Mode switcher row: Continuous Scroll vs Page-by-Page (Zero 60 Hz Blur)
        auto *modeRow = new QHBoxLayout();
        modeRow->setSpacing(8);
        auto *modeLbl = new QLabel(QStringLiteral("View Mode"), card);
        m_viewModeScrollBtn = new QPushButton(QStringLiteral("↕  Continuous Scroll"), card);
        m_viewModePageBtn = new QPushButton(QStringLiteral("📄  Page-by-Page (Crisp)"), card);
        for (QPushButton *b : {m_viewModeScrollBtn, m_viewModePageBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(44);
        }
        connect(m_viewModeScrollBtn, &QPushButton::clicked, this, [this]() {
            setReadingViewMode(ReadingViewMode::Scroll);
        });
        connect(m_viewModePageBtn, &QPushButton::clicked, this, [this]() {
            setReadingViewMode(ReadingViewMode::Page);
        });
        modeRow->addWidget(modeLbl);
        modeRow->addWidget(m_viewModeScrollBtn, 1);
        modeRow->addWidget(m_viewModePageBtn, 1);
        rootV->addLayout(modeRow);

        // Group A: Page-by-Page Controls (shown when Page-by-Page mode is active!)
        m_pageControlsGroup = new QWidget(card);
        auto *pgLay = new QVBoxLayout(m_pageControlsGroup);
        pgLay->setContentsMargins(0, 2, 0, 0);
        pgLay->setSpacing(8);

        auto *turnRow = new QHBoxLayout();
        turnRow->setSpacing(8);
        m_readerPrevPageBtn = new QPushButton(QStringLiteral("◀  Prev Page"), m_pageControlsGroup);
        m_readerPrevPageBtn->setMinimumHeight(46);
        m_readerPrevPageBtn->setStyleSheet(QStringLiteral("QPushButton { font-size: 15px; font-weight: 700; }"));
        connect(m_readerPrevPageBtn, &QPushButton::clicked, this, [this]() {
            if (m_stage) m_stage->stepPage(-1);
            updateReaderDeckLabels();
        });

        m_pageCounterLabel = new QLabel(QStringLiteral("Page 1 / 1"), m_pageControlsGroup);
        m_pageCounterLabel->setAlignment(Qt::AlignCenter);
        m_pageCounterLabel->setMinimumWidth(116);
        m_pageCounterLabel->setStyleSheet(QStringLiteral("QLabel { font-size: 16px; font-weight: 700; color: #34D399; }"));

        m_readerNextPageBtn = new QPushButton(QStringLiteral("Next Page  ▶"), m_pageControlsGroup);
        m_readerNextPageBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_readerNextPageBtn->setMinimumHeight(46);
        m_readerNextPageBtn->setStyleSheet(QStringLiteral("QPushButton { font-size: 15px; font-weight: 700; }"));
        connect(m_readerNextPageBtn, &QPushButton::clicked, this, [this]() {
            if (m_stage) m_stage->stepPage(+1);
            updateReaderDeckLabels();
        });
        turnRow->addWidget(m_readerPrevPageBtn, 1);
        turnRow->addWidget(m_pageCounterLabel);
        turnRow->addWidget(m_readerNextPageBtn, 1);
        pgLay->addLayout(turnRow);

        auto *pgDpadRow = new QHBoxLayout();
        pgDpadRow->setSpacing(8);
        pgDpadRow->addWidget(new QLabel(QStringLiteral("Page D-Pad"), m_pageControlsGroup));
        m_readerPageDpadCombo = new QComboBox(m_pageControlsGroup);
        m_readerPageDpadCombo->addItem(QStringLiteral("Left / Right = Pages (Up / Down Off)"), QStringLiteral("lr_only"));
        m_readerPageDpadCombo->addItem(QStringLiteral("Left / Right = Pages · Up / Down = Chapters"), QStringLiteral("lr_ud_ch"));
        m_readerPageDpadCombo->addItem(QStringLiteral("Up / Down = Pages (Left / Right Off)"), QStringLiteral("ud_only"));
        m_readerPageDpadCombo->addItem(QStringLiteral("Up / Down = Pages · Left / Right = Chapters"), QStringLiteral("ud_lr_ch"));
        m_readerPageDpadCombo->addItem(QStringLiteral("Off (Touch / L1-R1 Only)"), QStringLiteral("off"));
        m_readerPageDpadCombo->setMinimumHeight(46);
        constrainComboBox(m_readerPageDpadCombo, 10);
        connect(m_readerPageDpadCombo, &QComboBox::currentIndexChanged, this, [this]() {
            const QString next = m_readerPageDpadCombo->currentData().toString();
            if (m_cfg.pageDpadMode == next)
                return;
            m_cfg.pageDpadMode = next;
            CalibreConfigStore::saveConfig(m_cfg);
            syncReaderControlsUi();
        });
        pgDpadRow->addWidget(m_readerPageDpadCombo, 1);
        pgLay->addLayout(pgDpadRow);

        auto *pgHint = new QLabel(
            QStringLiteral("Zero 60 Hz scroll blur · Tap left/right or swipe on trackpad · L1/R1 turn pages · Rolls across chapters automatically"),
            m_pageControlsGroup);
        pgHint->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(pgHint);
        pgLay->addWidget(pgHint);
        pgLay->addStretch(1);
        rootV->addWidget(m_pageControlsGroup, 1);

        // Group B: 60fps Smooth Scroll, Trackpad Velocity & Teleprompter Auto-Read (shown when Scroll mode is active!)
        m_scrollControlsGroup = new QWidget(card);
        auto *g = new QGridLayout(m_scrollControlsGroup);
        g->setContentsMargins(0, 0, 0, 0);
        g->setHorizontalSpacing(8);
        g->setVerticalSpacing(5);

        m_autoScrollToggleBtn = new QPushButton(QStringLiteral("▶  Start Auto-Scroll"), m_scrollControlsGroup);
        m_autoScrollToggleBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_autoScrollToggleBtn->setCheckable(true);
        m_autoScrollToggleBtn->setMinimumHeight(44);
        connect(m_autoScrollToggleBtn, &QPushButton::clicked, this, [this](bool on) {
            if (m_stage && m_stage->hasOpenDocument() && !isPageModeActive()) {
                m_stage->setAutoScrollSpeed(m_cfg.autoScrollSpeed);
                m_stage->setAutoScrollEnabled(on);
            } else {
                m_autoScrollToggleBtn->setChecked(false);
            }
        });

        m_autoScrollSpeedSlider = new duoshared::TouchSlider(Qt::Horizontal, m_scrollControlsGroup);
        m_autoScrollSpeedSlider->setRange(1, 10);
        m_autoScrollSpeedSlider->setValue(m_cfg.autoScrollSpeed);
        m_autoScrollSpeedSlider->setMinimumHeight(44);
        m_autoScrollSpeedLabel = new QLabel(m_scrollControlsGroup);
        m_autoScrollSpeedLabel->setMinimumWidth(58);
        m_autoScrollSpeedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_autoScrollSpeedSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_cfg.autoScrollSpeed == val)
                return;
            m_cfg.autoScrollSpeed = val;
            updateScrollSliderValueLabels();
            if (m_stage) m_stage->setAutoScrollSpeed(val);
            if (!m_autoScrollSpeedSlider->isSliderDown())
                scheduleConfigSave(true);
        });
        connect(m_autoScrollSpeedSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleConfigSave(true);
        });

        m_readerScrollSpeedSlider = new duoshared::TouchSlider(Qt::Horizontal, m_scrollControlsGroup);
        m_readerScrollSpeedSlider->setRange(1, 10);
        m_readerScrollSpeedSlider->setValue(m_cfg.scrollSpeed);
        m_readerScrollSpeedSlider->setMinimumHeight(44);
        m_readerScrollSpeedLabel = new QLabel(m_scrollControlsGroup);
        m_readerScrollSpeedLabel->setMinimumWidth(58);
        m_readerScrollSpeedLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_readerScrollSpeedSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_cfg.scrollSpeed == val)
                return;
            m_cfg.scrollSpeed = val;
            updateScrollSliderValueLabels();
            if (m_scrollSpeedSlider && !m_scrollSpeedSlider->isSliderDown()) {
                QSignalBlocker b(m_scrollSpeedSlider);
                m_scrollSpeedSlider->setValue(val);
            }
            if (m_stage) m_stage->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
            if (!m_readerScrollSpeedSlider->isSliderDown())
                scheduleConfigSave(true);
        });
        connect(m_readerScrollSpeedSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleConfigSave(true);
        });

        m_readerAccelSlider = new duoshared::TouchSlider(Qt::Horizontal, m_scrollControlsGroup);
        m_readerAccelSlider->setRange(0, 100);
        m_readerAccelSlider->setValue(m_cfg.stickAcceleration);
        m_readerAccelSlider->setMinimumHeight(44);
        m_readerAccelLabel = new QLabel(m_scrollControlsGroup);
        m_readerAccelLabel->setMinimumWidth(58);
        m_readerAccelLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_readerAccelSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_cfg.stickAcceleration == val)
                return;
            m_cfg.stickAcceleration = val;
            updateScrollSliderValueLabels();
            if (m_stickAccelSlider && !m_stickAccelSlider->isSliderDown()) {
                QSignalBlocker b(m_stickAccelSlider);
                m_stickAccelSlider->setValue(val);
            }
            if (m_stage) m_stage->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
            if (!m_readerAccelSlider->isSliderDown())
                scheduleConfigSave(true);
        });
        connect(m_readerAccelSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleConfigSave(true);
        });

        // Trackpad Velocity / Acceleration Slider with flanking - / + tap buttons (0 ms live % label, save on release!)
        auto *tpAccRow = new QHBoxLayout();
        tpAccRow->setContentsMargins(0, 0, 0, 0);
        tpAccRow->setSpacing(6);
        m_trackpadAccelDecBtn = new QPushButton(QStringLiteral("-"), m_scrollControlsGroup);
        m_trackpadAccelDecBtn->setMinimumSize(46, 44);
        m_trackpadAccelDecBtn->setMaximumWidth(54);
        m_readerTrackpadAccelSlider = new duoshared::TouchSlider(Qt::Horizontal, m_scrollControlsGroup);
        m_readerTrackpadAccelSlider->setRange(0, 100);
        m_readerTrackpadAccelSlider->setValue(m_cfg.trackpadAccel);
        m_readerTrackpadAccelSlider->setMinimumHeight(44);
        m_trackpadAccelIncBtn = new QPushButton(QStringLiteral("+"), m_scrollControlsGroup);
        m_trackpadAccelIncBtn->setMinimumSize(46, 44);
        m_trackpadAccelIncBtn->setMaximumWidth(54);
        m_readerTrackpadAccelLabel = new QLabel(m_scrollControlsGroup);
        m_readerTrackpadAccelLabel->setMinimumWidth(58);
        m_readerTrackpadAccelLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_trackpadAccelDecBtn, &QPushButton::clicked, this, [this]() {
            setTrackpadAccelValue(m_cfg.trackpadAccel - 5, true);
        });
        connect(m_trackpadAccelIncBtn, &QPushButton::clicked, this, [this]() {
            setTrackpadAccelValue(m_cfg.trackpadAccel + 5, true);
        });
        connect(m_readerTrackpadAccelSlider, &QSlider::valueChanged, this, [this](int val) {
            setTrackpadAccelValue(val, !m_readerTrackpadAccelSlider->isSliderDown());
        });
        connect(m_readerTrackpadAccelSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleConfigSave(true);
        });
        tpAccRow->addWidget(m_trackpadAccelDecBtn);
        tpAccRow->addWidget(m_readerTrackpadAccelSlider, 1);
        tpAccRow->addWidget(m_trackpadAccelIncBtn);

        m_readerScrollHintLabel = new QLabel(
            QStringLiteral("Trackpad Accel: 0% gentle 1:1 · 65% snappy glide · 100% rapid flicks + momentum"),
            m_scrollControlsGroup);
        m_readerScrollHintLabel->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_readerScrollHintLabel);

        g->addWidget(m_autoScrollToggleBtn, 0, 0, 1, 3);
        g->addWidget(new QLabel(QStringLiteral("Auto-Scroll Speed"), m_scrollControlsGroup), 1, 0);
        g->addWidget(m_autoScrollSpeedSlider, 1, 1);
        g->addWidget(m_autoScrollSpeedLabel, 1, 2);
        g->addWidget(new QLabel(QStringLiteral("D-Pad Scroll Speed"), m_scrollControlsGroup), 2, 0);
        g->addWidget(m_readerScrollSpeedSlider, 2, 1);
        g->addWidget(m_readerScrollSpeedLabel, 2, 2);
        g->addWidget(new QLabel(QStringLiteral("Smooth Ramp"), m_scrollControlsGroup), 3, 0);
        g->addWidget(m_readerAccelSlider, 3, 1);
        g->addWidget(m_readerAccelLabel, 3, 2);
        g->addWidget(new QLabel(QStringLiteral("Trackpad Accel"), m_scrollControlsGroup), 4, 0);
        g->addLayout(tpAccRow, 4, 1);
        g->addWidget(m_readerTrackpadAccelLabel, 4, 2);
        g->addWidget(m_readerScrollHintLabel, 5, 0, 1, 3);
        rootV->addWidget(m_scrollControlsGroup, 1);

        sRoot->addWidget(card, 1);
    }

    // =========================================================================
    // Tool Tab 2 (ReaderToolMemory): Entity Memory, Art Pinboard & Pinned Notes
    // =========================================================================
    auto *memoryPane = new QWidget(m_readerToolsStack);
    {
        auto *mRoot = new QVBoxLayout(memoryPane);
        mRoot->setContentsMargins(0, 0, 0, 0);
        mRoot->setSpacing(6);

        auto *innerTabRow = new QHBoxLayout();
        innerTabRow->setSpacing(6);

        m_memEntitiesTabBtn = new QPushButton(QStringLiteral("🧠 Entities"), memoryPane);
        m_memArtTabBtn = new QPushButton(QStringLiteral("🖼 Art (0)"), memoryPane);
        m_memNotesTabBtn = new QPushButton(QStringLiteral("📌 Notes (0)"), memoryPane);
        for (QPushButton *b : {m_memEntitiesTabBtn, m_memArtTabBtn, m_memNotesTabBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(46);
            innerTabRow->addWidget(b, 1);
        }
        m_memEntitiesTabBtn->setChecked(true);

        m_memScanBtn = new QPushButton(QStringLiteral("↻ Scan"), memoryPane);
        m_memScanBtn->setMinimumSize(88, 46);
        connect(m_memScanBtn, &QPushButton::clicked, this, [this]() {
            scanEntitiesForCurrentBook(true);
            refreshChapterIllustrations();
        });
        innerTabRow->addWidget(m_memScanBtn);
        mRoot->addLayout(innerTabRow);

        auto *card = new QFrame(memoryPane);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *mLay = new QVBoxLayout(card);
        mLay->setContentsMargins(10, 8, 10, 8);
        mLay->setSpacing(6);

        m_memInnerStack = new QStackedWidget(card);
        mLay->addWidget(m_memInnerStack, 1);
        mRoot->addWidget(card, 1);

        auto switchMemInner = [this](int idx) {
            if (!m_memInnerStack)
                return;
            m_memInnerStack->setCurrentIndex(idx);
            m_memEntitiesTabBtn->setChecked(idx == 0);
            m_memArtTabBtn->setChecked(idx == 1);
            m_memNotesTabBtn->setChecked(idx == 2);
            if (idx == 1)
                renderCurrentIllustration();
        };
        connect(m_memEntitiesTabBtn, &QPushButton::clicked, this, [switchMemInner]() { switchMemInner(0); });
        connect(m_memArtTabBtn, &QPushButton::clicked, this, [switchMemInner]() { switchMemInner(1); });
        connect(m_memNotesTabBtn, &QPushButton::clicked, this, [switchMemInner]() { switchMemInner(2); });

        // Inner Page 0: Extracted Entities (Names, Sects, Techniques, Places)
        {
            auto *ep = new QWidget(m_memInnerStack);
            auto *el = new QVBoxLayout(ep);
            el->setContentsMargins(0, 0, 0, 0);
            el->setSpacing(4);

            auto *actRow = new QHBoxLayout();
            actRow->setSpacing(5);
            m_memFilterEdit = new QLineEdit(ep);
            m_memFilterEdit->setPlaceholderText(QStringLiteral("Filter characters, sects, skills, places..."));
            m_memFilterEdit->setMinimumHeight(46);
            connect(m_memFilterEdit, &QLineEdit::textChanged, this, [this]() {
                populateEntitiesListUi();
            });

            m_memPinEntityBtn = new QPushButton(QStringLiteral("📌 Pin"), ep);
            m_memPinEntityBtn->setMinimumHeight(46);
            connect(m_memPinEntityBtn, &QPushButton::clicked, this, [this]() {
                const int row = m_memEntitiesList ? m_memEntitiesList->currentRow() : -1;
                if (row < 0 || row >= m_filteredEntities.size())
                    return;
                const EntityRecord &rec = m_filteredEntities.at(row);
                const QString snip = rec.snippets.isEmpty()
                                         ? QStringLiteral("%1 · seen Ch %2–%3").arg(rec.category).arg(rec.firstChapter + 1).arg(rec.lastChapter + 1)
                                         : rec.snippets.first();
                pinQuickNote(rec.name, snip);
            });

            m_memJumpEntityBtn = new QPushButton(QStringLiteral("→ 1st Ch"), ep);
            m_memJumpEntityBtn->setMinimumHeight(46);
            connect(m_memJumpEntityBtn, &QPushButton::clicked, this, [this]() {
                const int row = m_memEntitiesList ? m_memEntitiesList->currentRow() : -1;
                if (row >= 0 && row < m_filteredEntities.size() && m_stage && m_stage->hasOpenDocument()) {
                    m_stage->goToChapter(m_filteredEntities.at(row).firstChapter, 0.0);
                    updateReaderDeckLabels();
                }
            });

            actRow->addWidget(m_memFilterEdit, 1);
            actRow->addWidget(m_memPinEntityBtn);
            actRow->addWidget(m_memJumpEntityBtn);
            el->addLayout(actRow);

            m_memEntitiesList = new QListWidget(ep);
            m_memEntitiesList->setMinimumHeight(76);
            constrainListWidget(m_memEntitiesList);
            connect(m_memEntitiesList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
                const int row = m_memEntitiesList->row(it);
                if (row >= 0 && row < m_filteredEntities.size() && m_stage && m_stage->hasOpenDocument()) {
                    m_stage->goToChapter(m_filteredEntities.at(row).firstChapter, 0.0);
                    updateReaderDeckLabels();
                }
            });
            el->addWidget(m_memEntitiesList, 1);
            m_memInnerStack->addWidget(ep);
        }

        // Inner Page 1: Chapter Illustration Pinboard (Full-Width on DP-1 while reading on DSI-1!)
        {
            auto *ap = new QWidget(m_memInnerStack);
            auto *al = new QVBoxLayout(ap);
            al->setContentsMargins(0, 0, 0, 0);
            al->setSpacing(4);

            auto *artNav = new QHBoxLayout();
            artNav->setSpacing(6);
            m_artPrevBtn = new QPushButton(QStringLiteral("◀ Prev"), ap);
            m_artPrevBtn->setMinimumHeight(46);
            connect(m_artPrevBtn, &QPushButton::clicked, this, [this]() {
                if (m_chapterIllustrations.isEmpty())
                    return;
                m_currentArtIndex = (m_currentArtIndex - 1 + m_chapterIllustrations.size()) % m_chapterIllustrations.size();
                renderCurrentIllustration();
            });

            m_artMetaLabel = new QLabel(QStringLiteral("No illustrations in current chapter"), ap);
            m_artMetaLabel->setAlignment(Qt::AlignCenter);
            m_artMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
            constrainLabel(m_artMetaLabel);

            m_artNextBtn = new QPushButton(QStringLiteral("Next ▶"), ap);
            m_artNextBtn->setMinimumHeight(46);
            connect(m_artNextBtn, &QPushButton::clicked, this, [this]() {
                if (m_chapterIllustrations.isEmpty())
                    return;
                m_currentArtIndex = (m_currentArtIndex + 1) % m_chapterIllustrations.size();
                renderCurrentIllustration();
            });

            artNav->addWidget(m_artPrevBtn);
            artNav->addWidget(m_artMetaLabel, 1);
            artNav->addWidget(m_artNextBtn);
            al->addLayout(artNav);

            m_artScrollArea = new QScrollArea(ap);
            m_artScrollArea->setFrameShape(QFrame::NoFrame);
            m_artScrollArea->setWidgetResizable(true);
            m_artScrollArea->setMinimumHeight(76);
            duoshared::enableTouchScroll(m_artScrollArea);

            m_artImageLabel = new QLabel(QStringLiteral("Chapter illustrations pin full-width here while you read on DSI-1."), m_artScrollArea);
            m_artImageLabel->setAlignment(Qt::AlignCenter);
            m_artImageLabel->setWordWrap(true);
            m_artImageLabel->setObjectName(QStringLiteral("SecondaryText"));
            m_artScrollArea->setWidget(m_artImageLabel);
            al->addWidget(m_artScrollArea, 1);
            m_memInnerStack->addWidget(ap);
        }

        // Inner Page 2: 1-Tap Manual Quick-Notes Pinned Per Novel
        {
            auto *np = new QWidget(m_memInnerStack);
            auto *nl = new QVBoxLayout(np);
            nl->setContentsMargins(0, 0, 0, 0);
            nl->setSpacing(4);

            auto *noteRow = new QHBoxLayout();
            noteRow->setSpacing(5);
            m_quickNoteEdit = new QLineEdit(np);
            m_quickNoteEdit->setPlaceholderText(QStringLiteral("Quick note (character, realm, plot)..."));
            m_quickNoteEdit->setMinimumHeight(46);

            auto commitNote = [this]() {
                const QString txt = m_quickNoteEdit ? m_quickNoteEdit->text().trimmed() : QString();
                if (txt.isEmpty())
                    return;
                const int colon = txt.indexOf(QLatin1Char(':'));
                const QString lbl = (colon > 0 && colon < 32) ? txt.left(colon).trimmed() : QStringLiteral("Note");
                const QString body = (colon > 0 && colon < 32) ? txt.mid(colon + 1).trimmed() : txt;
                pinQuickNote(lbl, body);
                m_quickNoteEdit->clear();
            };
            connect(m_quickNoteEdit, &QLineEdit::returnPressed, this, commitNote);

            m_addQuickNoteBtn = new QPushButton(QStringLiteral("📌 Pin"), np);
            m_addQuickNoteBtn->setObjectName(QStringLiteral("PrimaryButton"));
            m_addQuickNoteBtn->setMinimumHeight(46);
            connect(m_addQuickNoteBtn, &QPushButton::clicked, this, commitNote);

            m_delQuickNoteBtn = new QPushButton(QStringLiteral("Delete"), np);
            m_delQuickNoteBtn->setObjectName(QStringLiteral("DangerButton"));
            m_delQuickNoteBtn->setMinimumHeight(46);
            connect(m_delQuickNoteBtn, &QPushButton::clicked, this, [this]() {
                const int row = m_quickNotesList ? m_quickNotesList->currentRow() : -1;
                if (row >= 0 && row < m_manualNotes.size()) {
                    EntityMemoryEngine::removeManualNote(m_currentBook.uniqueKey(), m_manualNotes.at(row).id);
                    refreshManualNotesUi();
                }
            });

            noteRow->addWidget(m_quickNoteEdit, 1);
            noteRow->addWidget(m_addQuickNoteBtn);
            noteRow->addWidget(m_delQuickNoteBtn);
            nl->addLayout(noteRow);

            m_quickNotesList = new QListWidget(np);
            m_quickNotesList->setMinimumHeight(76);
            constrainListWidget(m_quickNotesList);
            connect(m_quickNotesList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *it) {
                const int row = m_quickNotesList->row(it);
                if (row >= 0 && row < m_manualNotes.size() && m_stage && m_stage->hasOpenDocument()) {
                    m_stage->goToChapter(m_manualNotes.at(row).chapterIndex, 0.0);
                    updateReaderDeckLabels();
                }
            });
            nl->addWidget(m_quickNotesList, 1);
            m_memInnerStack->addWidget(np);
        }
    }

    // =========================================================================
    // View 1 (ReaderViewBookmarks): Dedicated Per-Book Bookmarks Pane
    // =========================================================================
    auto *bmPane = new QWidget(m_readerViewStack);
    auto *bmLay = new QVBoxLayout(bmPane);
    bmLay->setContentsMargins(0, 0, 0, 0);
    bmLay->setSpacing(6);

    auto *bmTopRow = new QHBoxLayout();
    bmTopRow->setSpacing(6);
    m_bookmarksBackBtn = new QPushButton(QStringLiteral("← Back"), bmPane);
    m_bookmarksBackBtn->setMinimumSize(104, 46);
    connect(m_bookmarksBackBtn, &QPushButton::clicked, this, [this]() {
        openReaderSubsection(ReaderViewHome);
    });

    m_bookmarksTitleLabel = new QLabel(QStringLiteral("Bookmarks"), bmPane);
    m_bookmarksTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
    constrainLabel(m_bookmarksTitleLabel);

    m_addBookmarkBtn = new QPushButton(QStringLiteral("+ Add Bookmark"), bmPane);
    m_addBookmarkBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_addBookmarkBtn->setMinimumHeight(46);
    connect(m_addBookmarkBtn, &QPushButton::clicked, this, [this]() {
        if (!m_stage || !m_stage->hasOpenDocument())
            return;
        ReadBookmark bm;
        bm.id = QStringLiteral("bm_%1_%2").arg(QDateTime::currentMSecsSinceEpoch()).arg(m_stage->currentChapterIndex());
        bm.bookKey = m_currentBook.uniqueKey();
        bm.chapterIndex = m_stage->currentChapterIndex();
        bm.chapterTitle = m_stage->currentChapterTitle();
        bm.scrollRatio = m_stage->currentScrollRatio();
        bm.note = QStringLiteral("Ch %1 · %2%").arg(bm.chapterIndex + 1).arg(qRound(bm.scrollRatio * 100.0));
        bm.createdEpochMs = QDateTime::currentMSecsSinceEpoch();
        CalibreConfigStore::addBookmark(bm);
        refreshBookmarksList();
    });

    m_removeBookmarkBtn = new QPushButton(QStringLiteral("Delete"), bmPane);
    m_removeBookmarkBtn->setObjectName(QStringLiteral("DangerButton"));
    m_removeBookmarkBtn->setMinimumHeight(46);
    connect(m_removeBookmarkBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_bookmarksList->currentRow();
        if (row >= 0 && row < m_bookmarks.size()) {
            CalibreConfigStore::removeBookmark(m_bookmarks.at(row).id);
            refreshBookmarksList();
        }
    });

    bmTopRow->addWidget(m_bookmarksBackBtn);
    bmTopRow->addWidget(m_bookmarksTitleLabel, 1);
    bmTopRow->addWidget(m_addBookmarkBtn);
    bmTopRow->addWidget(m_removeBookmarkBtn);
    bmLay->addLayout(bmTopRow);

    m_bookmarksList = new QListWidget(bmPane);
    m_bookmarksList->setMinimumHeight(120);
    constrainListWidget(m_bookmarksList);
    auto jumpToBookmark = [this](QListWidgetItem *item) {
        const int idx = m_bookmarksList->row(item);
        if (idx >= 0 && idx < m_bookmarks.size() && m_stage && m_stage->hasOpenDocument()) {
            const ReadBookmark &bm = m_bookmarks.at(idx);
            m_stage->goToChapter(bm.chapterIndex, bm.scrollRatio);
            updateReaderDeckLabels();
            openReaderSubsection(ReaderViewHome);
        }
    };
    connect(m_bookmarksList, &QListWidget::itemActivated, this, jumpToBookmark);
    connect(m_bookmarksList, &QListWidget::itemClicked, this, jumpToBookmark);
    bmLay->addWidget(m_bookmarksList, 1);

    // =========================================================================
    // Tool Tab 3 (ReaderToolSearch): Instant SQLite FTS5 "Search Inside Novel"
    // =========================================================================
    auto *srchPane = new QWidget(m_readerToolsStack);
    {
        auto *sLay = new QVBoxLayout(srchPane);
        sLay->setContentsMargins(0, 0, 0, 0);
        sLay->setSpacing(6);

        auto *sTop = new QHBoxLayout();
        sTop->setSpacing(6);

        m_novelSearchEdit = new QLineEdit(srchPane);
        m_novelSearchEdit->setPlaceholderText(QStringLiteral("🔍 Search inside downloaded chapters (instant FTS5)..."));
        m_novelSearchEdit->setMinimumHeight(46);
        m_novelSearchDebounceTimer = new QTimer(this);
        m_novelSearchDebounceTimer->setSingleShot(true);
        m_novelSearchDebounceTimer->setInterval(120);
        connect(m_novelSearchDebounceTimer, &QTimer::timeout, this, [this]() {
            if (m_novelSearchEdit)
                runNovelFtsSearch(m_novelSearchEdit->text());
        });
        m_novelSearchBusyTimer = new QTimer(this);
        m_novelSearchBusyTimer->setSingleShot(true);
        m_novelSearchBusyTimer->setInterval(150);
        connect(m_novelSearchBusyTimer, &QTimer::timeout, this, [this]() {
            if (m_ftsSearchPending && m_novelSearchStatsLabel && m_novelSearchEdit)
                m_novelSearchStatsLabel->setText(QStringLiteral("Searching \"%1\"…").arg(m_novelSearchEdit->text().trimmed()));
        });
        connect(m_novelSearchEdit, &QLineEdit::textEdited, this, [this](const QString &) {
            // Interactive typing uses 120 ms debounce so typing stays butter-smooth while FTS5 runs off-thread.
            m_novelSearchPendingImmediate = false;
            if (m_novelSearchDebounceTimer)
                m_novelSearchDebounceTimer->start();
        });
        connect(m_novelSearchEdit, &QLineEdit::textChanged, this, [this](const QString &q) {
            // Programmatic setText() does not emit textEdited; schedule 0 ms immediate search if not followed by textEdited.
            m_novelSearchPendingImmediate = true;
            QTimer::singleShot(0, this, [this, q]() {
                if (!m_novelSearchPendingImmediate)
                    return;
                m_novelSearchPendingImmediate = false;
                if (m_novelSearchEdit && m_novelSearchEdit->text() == q)
                    runNovelFtsSearch(q);
            });
        });
        connect(m_novelSearchEdit, &QLineEdit::returnPressed, this, [this]() {
            m_novelSearchPendingImmediate = false;
            if (m_novelSearchDebounceTimer)
                m_novelSearchDebounceTimer->stop();
            duoshared::DuoOskWatcher::hideOsk();
            runNovelFtsSearch(m_novelSearchEdit->text());
        });

        m_novelSearchGoBtn = new QPushButton(QStringLiteral("Search"), srchPane);
        m_novelSearchGoBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_novelSearchGoBtn->setMinimumHeight(46);
        connect(m_novelSearchGoBtn, &QPushButton::clicked, this, [this]() {
            m_novelSearchPendingImmediate = false;
            if (m_novelSearchDebounceTimer)
                m_novelSearchDebounceTimer->stop();
            duoshared::DuoOskWatcher::hideOsk();
            runNovelFtsSearch(m_novelSearchEdit->text());
        });

        sTop->addWidget(m_novelSearchEdit, 1);
        sTop->addWidget(m_novelSearchGoBtn);
        sLay->addLayout(sTop);

        m_novelSearchStatsLabel = new QLabel(QStringLiteral("Type any word or phrase to search all cached chapters instantly."), srchPane);
        m_novelSearchStatsLabel->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_novelSearchStatsLabel);
        sLay->addWidget(m_novelSearchStatsLabel);

        m_novelSearchResultsList = new QListWidget(srchPane);
        m_novelSearchResultsList->setMinimumHeight(110);
        constrainListWidget(m_novelSearchResultsList);
        // Uniform fixed-height 2-line rows (Title + Context Snippet) keep 40-hit FTS5 list population under 1 ms on ARM64!
        m_novelSearchResultsList->setItemDelegate(new SearchResultDelegate(m_novelSearchResultsList));
        m_novelSearchResultsList->setWordWrap(false);
        m_novelSearchResultsList->setUniformItemSizes(true);
        auto jumpToSearchHit = [this](QListWidgetItem *item) {
            const int row = m_novelSearchResultsList->row(item);
            if (row >= 0 && row < m_novelSearchChapterIndices.size() && m_stage && m_stage->hasOpenDocument()) {
                const int chIdx = m_novelSearchChapterIndices.at(row);
                m_stage->goToChapter(chIdx, 0.0);
                updateReaderDeckLabels();
                openReaderSubsection(ReaderViewHome);
            }
        };
        connect(m_novelSearchResultsList, &QListWidget::itemActivated, this, jumpToSearchHit);
        connect(m_novelSearchResultsList, &QListWidget::itemClicked, this, jumpToSearchHit);
        sLay->addWidget(m_novelSearchResultsList, 1);
    }

    // Wire all 4 tools into m_readerToolsStack in exact ReaderToolTab enum order
    m_readerToolsStack->addWidget(displayPane); // 0: ReaderToolDisplay
    m_readerToolsStack->addWidget(scrollPane);  // 1: ReaderToolScroll
    m_readerToolsStack->addWidget(memoryPane);  // 2: ReaderToolMemory
    m_readerToolsStack->addWidget(srchPane);    // 3: ReaderToolSearch
    m_readerToolsStack->setCurrentIndex(ReaderToolDisplay);

    // Wire all 3 reader deck views in exact ReaderViewPage enum order
    m_readerViewStack->addWidget(homeView);  // 0: ReaderViewHome
    m_readerViewStack->addWidget(bmPane);    // 1: ReaderViewBookmarks
    m_readerViewStack->addWidget(toolsView); // 2: ReaderViewTools
    m_readerViewStack->setCurrentIndex(ReaderViewHome);

    return tab;
}

QWidget *ReadDeckWindow::createLibraryTab() {
    auto *tab = new QWidget(this);
    auto *lay = new QVBoxLayout(tab);
    lay->setContentsMargins(4, 2, 4, 4);
    lay->setSpacing(6);

    // Compact Multi-Library Switcher (automatically hidden when <= 1 library exists so zero height is wasted!)
    m_libraryBarWrap = new QWidget(tab);
    m_libraryBarLay = new QHBoxLayout(m_libraryBarWrap);
    m_libraryBarLay->setContentsMargins(0, 0, 0, 0);
    m_libraryBarLay->setSpacing(6);
    lay->addWidget(m_libraryBarWrap);

    // Stacked Library Mode Views: 0=Calibre OPDS, 1=LNReader, 2=Local EPUBs
    // (Library Profile Management & Sources/Repos now live cleanly inside Settings!)
    m_libraryModeStack = new QStackedWidget(tab);
    m_libraryModeStack->addWidget(createCalibreLibraryPane(m_libraryModeStack));
    m_libraryModeStack->addWidget(createLnReaderLibraryPane(m_libraryModeStack));
    m_libraryModeStack->addWidget(createLocalEpubsPane(m_libraryModeStack));
    lay->addWidget(m_libraryModeStack, 1);

    return tab;
}

QWidget *ReadDeckWindow::createCalibreLibraryPane(QWidget *parent) {
    auto *pane = new QWidget(parent);
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // Row 1: Catalog sub-tabs
    auto *catRow = new QHBoxLayout();
    catRow->setSpacing(6);

    m_catAllBtn = new QPushButton(QStringLiteral("Catalog"), pane);
    m_catNewBtn = new QPushButton(QStringLiteral("New"), pane);
    m_catOfflineBtn = new QPushButton(QStringLiteral("Offline Copies"), pane);
    for (QPushButton *b : {m_catAllBtn, m_catNewBtn, m_catOfflineBtn}) {
        b->setCheckable(true);
        b->setMinimumHeight(34);
        catRow->addWidget(b, 1);
    }
    m_catAllBtn->setChecked(true);
    lay->addLayout(catRow);

    connect(m_catAllBtn, &QPushButton::clicked, this, [this]() {
        m_activeCatalogMode = QStringLiteral("all");
        m_catAllBtn->setChecked(true); m_catNewBtn->setChecked(false); m_catOfflineBtn->setChecked(false);
        m_opdsHistory.clear();
        m_nextOpdsUrl.clear();
        navigateOpds(QStringLiteral("/opds"), false);
    });
    connect(m_catNewBtn, &QPushButton::clicked, this, [this]() {
        m_activeCatalogMode = QStringLiteral("new");
        m_catAllBtn->setChecked(false); m_catNewBtn->setChecked(true); m_catOfflineBtn->setChecked(false);
        m_opdsHistory.clear();
        m_nextOpdsUrl.clear();
        navigateOpds(QStringLiteral("/opds/new"), false);
    });
    connect(m_catOfflineBtn, &QPushButton::clicked, this, [this]() {
        m_activeCatalogMode = QStringLiteral("offline");
        m_catAllBtn->setChecked(false); m_catNewBtn->setChecked(false); m_catOfflineBtn->setChecked(true);
        setLoading(false);
        m_opdsBackBtn->hide();
        m_nextPageBtn->hide();
        populateBooksList(m_client->offlineBooks());
    });

    // Row 2: Full-width search bar
    auto *searchRow = new QHBoxLayout();
    searchRow->setSpacing(6);
    m_searchEdit = new QLineEdit(pane);
    m_searchEdit->setPlaceholderText(QStringLiteral("Search Calibre library..."));
    m_searchEdit->setMinimumHeight(42);
    auto runSearch = [this]() {
        const QString q = m_searchEdit->text().trimmed();
        if (q.isEmpty())
            return;
        duoshared::DuoOskWatcher::hideOsk();
        m_activeCatalogMode = QStringLiteral("search");
        m_catAllBtn->setChecked(false); m_catNewBtn->setChecked(false); m_catOfflineBtn->setChecked(false);
        m_opdsHistory.clear();
        m_nextOpdsUrl.clear();
        m_books.clear();
        m_booksList->clear();
        m_openSelectedBtn->setEnabled(false);
        m_downloadSelectedBtn->setEnabled(false);
        setLoading(true);
        m_client->searchOpds(q);
    };
    connect(m_searchEdit, &QLineEdit::returnPressed, this, runSearch);

    m_searchOskBtn = new QPushButton(QStringLiteral("⌨"), pane);
    m_searchOskBtn->setMinimumSize(46, 42);
    connect(m_searchOskBtn, &QPushButton::clicked, this, [this]() {
        m_activeInput = m_searchEdit;
        m_searchEdit->setFocus();
        duoshared::DuoOskWatcher::toggleOsk();
    });

    m_searchBtn = new QPushButton(QStringLiteral("Go"), pane);
    m_searchBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_searchBtn->setMinimumSize(68, 42);
    connect(m_searchBtn, &QPushButton::clicked, this, runSearch);

    searchRow->addWidget(m_searchEdit, 1);
    searchRow->addWidget(m_searchOskBtn);
    searchRow->addWidget(m_searchBtn);
    lay->addLayout(searchRow);

    // Spacious Selected Book Card (shown on DP-1 in dual-screen mode while DSI-1 hosts the full catalog!)
    m_calibrePreviewCard = new QFrame(pane);
    m_calibrePreviewCard->setObjectName(QStringLiteral("CardFrame"));
    auto *cpLay = new QHBoxLayout(m_calibrePreviewCard);
    cpLay->setContentsMargins(14, 12, 14, 12);
    cpLay->setSpacing(14);
    m_calibrePreviewCover = new QLabel(m_calibrePreviewCard);
    m_calibrePreviewCover->setFixedSize(118, 172);
    m_calibrePreviewCover->setAlignment(Qt::AlignCenter);
    m_calibrePreviewCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(92, duoshared::AppId::DuoRead));
    auto *cpText = new QVBoxLayout();
    cpText->setSpacing(6);
    m_calibrePreviewTitle = new QLabel(QStringLiteral("Select a book on the top screen"), m_calibrePreviewCard);
    m_calibrePreviewTitle->setObjectName(QStringLiteral("SectionHeading"));
    m_calibrePreviewTitle->setStyleSheet(QStringLiteral("font-size: 20px; font-weight: 700;"));
    constrainBodyLabel(m_calibrePreviewTitle);
    m_calibrePreviewMeta = new QLabel(QStringLiteral("Tap a book on the top screen to preview, or double-tap to open."), m_calibrePreviewCard);
    m_calibrePreviewMeta->setObjectName(QStringLiteral("AccentText"));
    m_calibrePreviewMeta->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 600;"));
    constrainBodyLabel(m_calibrePreviewMeta);
    m_bookSummaryLabel = new QLabel(QStringLiteral("Pick a book to preview or read."), m_calibrePreviewCard);
    m_bookSummaryLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_bookSummaryLabel->setStyleSheet(QStringLiteral("font-size: 15px;"));
    constrainBodyLabel(m_bookSummaryLabel);
    cpText->addWidget(m_calibrePreviewTitle);
    cpText->addWidget(m_calibrePreviewMeta);
    cpText->addWidget(m_bookSummaryLabel, 1);
    cpLay->addWidget(m_calibrePreviewCover, 0, Qt::AlignTop);
    cpLay->addLayout(cpText, 1);
    lay->addWidget(m_calibrePreviewCard, 1);

    // Local list (hidden in dual-screen mode because DSI-1 renders the full-height catalog!)
    m_booksList = new QListWidget(pane);
    m_booksList->setIconSize(QSize(kListCoverW, kListCoverH));
    m_booksList->setContextMenuPolicy(Qt::CustomContextMenu);
    constrainListWidget(m_booksList);
    connect(m_booksList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *it = m_booksList->itemAt(pos);
        const int row = it ? m_booksList->row(it) : m_booksList->currentRow();
        if (row >= 0 && row < m_books.size())
            showCalibreBookContextMenu(row, m_booksList->viewport()->mapToGlobal(pos), this);
    });
    duoshared::attachAlphabetFastScroll(
        m_booksList,
        QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex),
        8,
        [this]() { return m_activeCatalogMode != QLatin1String("new"); });
    connect(m_booksList, &QListWidget::currentRowChanged, this, [this](int row) {
        updateCalibrePreviewCard(row);
        if (row >= 0 && row < m_books.size()) {
            m_selectedBook = m_books.at(row);
            if (m_stage) {
                if (m_lastDualScreen)
                    m_stage->setBrowserSelectedRow(row);
                else if (!m_stage->hasOpenDocument() && !m_selectedBook.isSubsection)
                    m_stage->showBookIdle(m_selectedBook);
            }
            m_openSelectedBtn->setEnabled(true);
            updateOpenSelectedButtonLabel();
            m_downloadSelectedBtn->setEnabled(!m_selectedBook.isSubsection &&
                                              (!m_selectedBook.downloadUrl.isEmpty() || m_selectedBook.isDownloadedOffline));
            m_downloadSelectedBtn->setText(m_selectedBook.isDownloadedOffline ? QStringLiteral("Delete Offline")
                                                                              : QStringLiteral("Save Offline"));
        } else {
            m_openSelectedBtn->setEnabled(false);
            m_downloadSelectedBtn->setEnabled(false);
        }
    });
    connect(m_booksList, &QListWidget::itemDoubleClicked, this, [this]() {
        m_openSelectedBtn->click();
    });
    lay->addWidget(m_booksList, 1);

    auto *footRow = new QHBoxLayout();
    footRow->setSpacing(6);
    m_opdsBackBtn = new QPushButton(QStringLiteral("← Back"), pane);
    m_opdsBackBtn->setMinimumHeight(42);
    m_opdsBackBtn->hide();
    connect(m_opdsBackBtn, &QPushButton::clicked, this, [this]() {
        if (m_opdsHistory.isEmpty())
            return;
        const QString prev = m_opdsHistory.takeLast();
        navigateOpds(prev, false);
    });

    m_nextPageBtn = new QPushButton(QStringLiteral("Next →"), pane);
    m_nextPageBtn->setMinimumHeight(42);
    m_nextPageBtn->hide();
    connect(m_nextPageBtn, &QPushButton::clicked, this, [this]() {
        if (!m_nextOpdsUrl.isEmpty())
            navigateOpds(m_nextOpdsUrl, true);
    });

    m_downloadSelectedBtn = new QPushButton(QStringLiteral("Save Offline"), pane);
    m_downloadSelectedBtn->setMinimumHeight(42);
    m_downloadSelectedBtn->setEnabled(false);
    connect(m_downloadSelectedBtn, &QPushButton::clicked, this, [this]() {
        if (m_selectedBook.isSubsection)
            return;
        if (m_selectedBook.isDownloadedOffline) {
            CalibreConfigStore::removeOfflineBook(m_selectedBook.uniqueKey());
            m_client->refreshOfflineIndex();
            m_selectedBook.isDownloadedOffline = false;
            m_selectedBook.offlineEpubPath.clear();
            if (m_currentBook.uniqueKey() == m_selectedBook.uniqueKey()) {
                m_currentBook.isDownloadedOffline = false;
                updateReaderDeckLabels();
            }
            if (m_activeCatalogMode == QLatin1String("offline")) {
                populateBooksList(m_client->offlineBooks());
            } else {
                const int row = m_booksList->currentRow();
                if (row >= 0 && row < m_books.size()) {
                    m_books[row].isDownloadedOffline = false;
                    m_books[row].offlineEpubPath.clear();
                    m_booksList->item(row)->setText(formatBookListLine(m_books[row]));
                }
                m_downloadSelectedBtn->setText(QStringLiteral("Save Offline"));
                m_downloadSelectedBtn->setEnabled(!m_selectedBook.downloadUrl.isEmpty());
                updateCalibrePreviewCard(m_booksList->currentRow());
                syncStageLibraryBrowser();
            }
        } else if (!m_selectedBook.downloadUrl.isEmpty()) {
            m_client->downloadBook(m_selectedBook, false);
        }
    });

    m_openSelectedBtn = new QPushButton(QStringLiteral("Open Book"), pane);
    m_openSelectedBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_openSelectedBtn->setMinimumHeight(42);
    m_openSelectedBtn->setEnabled(false);
    connect(m_openSelectedBtn, &QPushButton::clicked, this, [this]() {
        if (m_selectedBook.isSubsection && !m_selectedBook.subsectionUrl.isEmpty()) {
            navigateOpds(m_selectedBook.subsectionUrl, true);
            return;
        }
        if (!m_selectedBook.downloadUrl.isEmpty() ||
            (m_selectedBook.isDownloadedOffline && QFileInfo::exists(m_selectedBook.offlineEpubPath))) {
            openBookInReader(m_selectedBook);
        }
    });

    footRow->addWidget(m_opdsBackBtn);
    footRow->addWidget(m_nextPageBtn);
    footRow->addWidget(m_downloadSelectedBtn, 1);
    footRow->addWidget(m_openSelectedBtn, 2);
    lay->addLayout(footRow);

    return pane;
}

QWidget *ReadDeckWindow::createLnReaderLibraryPane(QWidget *parent) {
    auto *pane = new QWidget(parent);
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(6);

    // 2 focused library views: 0 = My Novels Control Deck, 1 = Novel Detail & Chapters Control Deck
    // (Browse/Global Search live in the dedicated Discover tab; Sources & Repos live in Settings!)
    m_lnSubStack = new QStackedWidget(pane);
    lay->addWidget(m_lnSubStack, 1);

    // --- Sub 0: My Novels Control Deck (zero duplicate list on DP-1 in dual-screen!) ---
    {
        auto *sub = new QWidget(m_lnSubStack);
        auto *sl = new QVBoxLayout(sub);
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(6);

        // Row 1: Filter chips + Tag Filter + Sort (compact height for 800x520 DP-1!)
        auto *filterRow = new QHBoxLayout();
        filterRow->setSpacing(4);
        m_lnFilterAllBtn = new QPushButton(QStringLiteral("All"), sub);
        m_lnFilterFavBtn = new QPushButton(QStringLiteral("★ Favs"), sub);
        m_lnFilterUnreadBtn = new QPushButton(QStringLiteral("Unread"), sub);
        m_lnFilterCachedBtn = new QPushButton(QStringLiteral("Offline"), sub);
        m_lnFilterHistoryBtn = new QPushButton(QStringLiteral("History"), sub);
        for (QPushButton *b : {m_lnFilterAllBtn, m_lnFilterFavBtn, m_lnFilterUnreadBtn, m_lnFilterCachedBtn, m_lnFilterHistoryBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(34);
            filterRow->addWidget(b, 1);
        }
        m_lnFilterAllBtn->setChecked(true);

        auto setSavedFilter = [this](int mode) {
            m_lnSavedFilterMode = mode;
            m_lnFilterAllBtn->setChecked(mode == 0);
            m_lnFilterFavBtn->setChecked(mode == 4);
            m_lnFilterUnreadBtn->setChecked(mode == 1);
            m_lnFilterCachedBtn->setChecked(mode == 2);
            m_lnFilterHistoryBtn->setChecked(mode == 3);
            applyLnSavedFilterAndSort();
        };
        connect(m_lnFilterAllBtn, &QPushButton::clicked, this, [setSavedFilter]() { setSavedFilter(0); });
        connect(m_lnFilterFavBtn, &QPushButton::clicked, this, [setSavedFilter]() { setSavedFilter(4); });
        connect(m_lnFilterUnreadBtn, &QPushButton::clicked, this, [setSavedFilter]() { setSavedFilter(1); });
        connect(m_lnFilterCachedBtn, &QPushButton::clicked, this, [setSavedFilter]() { setSavedFilter(2); });
        connect(m_lnFilterHistoryBtn, &QPushButton::clicked, this, [setSavedFilter]() { setSavedFilter(3); });

        m_lnTagFilterCombo = new QComboBox(sub);
        m_lnTagFilterCombo->setMinimumHeight(34);
        m_lnTagFilterCombo->setMinimumWidth(122);
        m_lnTagFilterCombo->setMaximumWidth(148);
        m_lnTagFilterCombo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        m_lnTagFilterCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        m_lnTagFilterCombo->setMinimumContentsLength(6);
        duoshared::enableTouchCombo(m_lnTagFilterCombo);
        m_lnTagFilterCombo->addItem(QStringLiteral("All Tags"), QString());
        connect(m_lnTagFilterCombo, &QComboBox::currentIndexChanged, this, [this]() {
            m_lnSavedTagFilter = m_lnTagFilterCombo->currentData().toString().trimmed();
            applyLnSavedFilterAndSort();
        });
        filterRow->addWidget(m_lnTagFilterCombo);

        m_lnSavedSortBtn = new QPushButton(QStringLiteral("A–Z"), sub);
        m_lnSavedSortBtn->setMinimumHeight(34);
        m_lnSavedSortBtn->setMinimumWidth(68);
        m_lnSavedSortBtn->setMaximumWidth(84);
        connect(m_lnSavedSortBtn, &QPushButton::clicked, this, [this]() {
            m_lnSavedSortRecent = !m_lnSavedSortRecent;
            m_lnSavedSortBtn->setText(m_lnSavedSortRecent ? QStringLiteral("Recent") : QStringLiteral("A–Z"));
            applyLnSavedFilterAndSort();
        });
        filterRow->addWidget(m_lnSavedSortBtn);
        sl->addLayout(filterRow);

        // Row 2: Spacious Selected Novel Showcase Card (fills DP-1 cleanly with large readable text & direct Download controls!)
        m_lnSavedPreviewCard = new QFrame(sub);
        m_lnSavedPreviewCard->setObjectName(QStringLiteral("CardFrame"));
        auto *pcLay = new QHBoxLayout(m_lnSavedPreviewCard);
        pcLay->setContentsMargins(14, 10, 14, 10);
        pcLay->setSpacing(14);

        auto *covCol = new QVBoxLayout();
        covCol->setSpacing(6);
        m_lnSavedPreviewCover = new QLabel(m_lnSavedPreviewCard);
        m_lnSavedPreviewCover->setFixedSize(118, 172);
        m_lnSavedPreviewCover->setAlignment(Qt::AlignCenter);
        m_lnSavedPreviewCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(92, duoshared::AppId::DuoRead));

        m_lnSavedPreviewOfflinePill = new QLabel(QStringLiteral("Offline: —"), m_lnSavedPreviewCard);
        m_lnSavedPreviewOfflinePill->setAlignment(Qt::AlignCenter);
        m_lnSavedPreviewOfflinePill->setFixedWidth(118);
        m_lnSavedPreviewOfflinePill->setWordWrap(true);
        m_lnSavedPreviewOfflinePill->setStyleSheet(QStringLiteral(
            "QLabel { font-size: 12px; font-weight: 700; padding: 4px 6px; border-radius: 7px;"
            " background: rgba(16,185,129,0.12); color: #34D399; border: 1px solid rgba(16,185,129,0.35); }"));
        covCol->addWidget(m_lnSavedPreviewCover, 0, Qt::AlignHCenter);
        covCol->addWidget(m_lnSavedPreviewOfflinePill, 0, Qt::AlignHCenter);
        covCol->addStretch(1);

        auto *pcText = new QVBoxLayout();
        pcText->setSpacing(5);
        m_lnSavedPreviewTitle = new QLabel(QStringLiteral("No saved novels yet"), m_lnSavedPreviewCard);
        m_lnSavedPreviewTitle->setObjectName(QStringLiteral("SectionHeading"));
        m_lnSavedPreviewTitle->setStyleSheet(QStringLiteral("font-size: 20px; font-weight: 700;"));
        constrainBodyLabel(m_lnSavedPreviewTitle);
        m_lnSavedPreviewMeta = new QLabel(QStringLiteral("Open Discover to browse sources or search for novels."), m_lnSavedPreviewCard);
        m_lnSavedPreviewMeta->setObjectName(QStringLiteral("AccentText"));
        m_lnSavedPreviewMeta->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 600;"));
        constrainBodyLabel(m_lnSavedPreviewMeta);
        m_lnSavedPreviewSummary = new QLabel(
            QStringLiteral("Tap a saved novel on the top screen to inspect its synopsis & offline chapters, or long-press for actions."),
            m_lnSavedPreviewCard);
        m_lnSavedPreviewSummary->setObjectName(QStringLiteral("SecondaryText"));
        m_lnSavedPreviewSummary->setStyleSheet(QStringLiteral("font-size: 15px;"));
        constrainBodyLabel(m_lnSavedPreviewSummary);

        m_lnSavedPreviewDlBar = new QProgressBar(m_lnSavedPreviewCard);
        m_lnSavedPreviewDlBar->setRange(0, 100);
        m_lnSavedPreviewDlBar->setValue(0);
        m_lnSavedPreviewDlBar->setFixedHeight(18);
        m_lnSavedPreviewDlBar->setTextVisible(true);
        m_lnSavedPreviewDlBar->hide();

        // Prominent in-card Download & Queue strip right where your eyes rest on the bottom screen!
        auto *cardDlRow = new QHBoxLayout();
        cardDlRow->setSpacing(8);
        m_lnSavedDownloadBtn = new QPushButton(QStringLiteral("⬇  Download All Chapters"), m_lnSavedPreviewCard);
        m_lnSavedDownloadBtn->setMinimumHeight(40);
        m_lnSavedDownloadBtn->setEnabled(false);
        m_lnSavedDownloadBtn->setStyleSheet(QStringLiteral(
            "QPushButton { font-size: 14px; font-weight: 700; border: 1.5px solid #10B981;"
            " background: rgba(16,185,129,0.14); color: #34D399; border-radius: 10px; padding: 4px 12px; }"
            "QPushButton:hover { background: rgba(16,185,129,0.24); }"
            "QPushButton:disabled { opacity: 0.45; border-color: rgba(148,163,184,0.25); color: #64748B; background: transparent; }"));
        connect(m_lnSavedDownloadBtn, &QPushButton::clicked, this, [this]() {
            const int row = m_lnSavedList->currentRow();
            if (row < 0 || row >= m_lnSavedNovels.size())
                return;
            const auto n = m_lnSavedNovels.at(row);
            const QString key = n.uniqueKey();
            const int qIdx = findDownloadJobIndex(key);
            if (qIdx >= 0) {
                const QString st = m_downloadQueue.at(qIdx).status;
                if (st == QLatin1String("Paused")) {
                    m_downloadQueue[qIdx].status = QStringLiteral("Queued");
                    m_downloadQueue[qIdx].lastNote.clear();
                    persistDownloadQueue();
                    startEligibleDownloadJobs();
                    return;
                }
                // Already Downloading, Queued, or Fetching -> jump straight to Queue view!
                openDownloadsPane();
                return;
            }
            startBatchDownloadNovel(n);
        });

        m_lnDownloadsBtn = new QPushButton(QStringLiteral("⬇  Downloads Queue"), m_lnSavedPreviewCard);
        m_lnDownloadsBtn->setMinimumHeight(40);
        m_lnDownloadsBtn->setStyleSheet(QStringLiteral("QPushButton { font-size: 14px; font-weight: 600; padding: 4px 12px; }"));
        connect(m_lnDownloadsBtn, &QPushButton::clicked, this, &ReadDeckWindow::openDownloadsPane);

        cardDlRow->addWidget(m_lnSavedDownloadBtn, 2);
        cardDlRow->addWidget(m_lnDownloadsBtn, 1);

        pcText->addWidget(m_lnSavedPreviewTitle);
        pcText->addWidget(m_lnSavedPreviewMeta);
        pcText->addWidget(m_lnSavedPreviewSummary, 1);
        pcText->addWidget(m_lnSavedPreviewDlBar);
        pcText->addLayout(cardDlRow);

        pcLay->addLayout(covCol);
        pcLay->addLayout(pcText, 1);
        sl->addWidget(m_lnSavedPreviewCard, 1);

        // Local list (hidden in dual-screen mode; shown in single-screen fallback!)
        m_lnSavedList = new QListWidget(sub);
        m_lnSavedList->setIconSize(QSize(kListCoverW, kListCoverH));
        m_lnSavedList->setContextMenuPolicy(Qt::CustomContextMenu);
        constrainListWidget(m_lnSavedList);
        connect(m_lnSavedList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
            QListWidgetItem *it = m_lnSavedList->itemAt(pos);
            const int row = it ? m_lnSavedList->row(it) : m_lnSavedList->currentRow();
            if (row >= 0 && row < m_lnSavedNovels.size())
                showLnNovelContextMenu(m_lnSavedNovels.at(row), m_lnSavedList->viewport()->mapToGlobal(pos), this);
        });
        duoshared::attachAlphabetFastScroll(
            m_lnSavedList, QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex), 8);
        connect(m_lnSavedList, &QListWidget::currentRowChanged, this, [this](int row) {
            updateLnSavedPreviewCard(row);
            if (row >= 0 && row < m_lnSavedNovels.size() && m_stage) {
                if (m_lastDualScreen)
                    m_stage->setBrowserSelectedRow(row);
                else if (!m_stage->hasOpenDocument())
                    m_stage->showLnNovelIdle(m_lnSavedNovels.at(row));
            }
        });
        connect(m_lnSavedList, &QListWidget::itemDoubleClicked, this, [this]() {
            if (m_lnOpenChaptersBtn && m_lnOpenChaptersBtn->isEnabled())
                m_lnOpenChaptersBtn->click();
        });
        sl->addWidget(m_lnSavedList, 1);

        auto *statusRow = new QHBoxLayout();
        statusRow->setSpacing(8);
        m_lnSavedStatusLabel = new QLabel(QStringLiteral("No saved novels yet. Open Discover to browse or search."), sub);
        m_lnSavedStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_lnSavedStatusLabel);
        m_lnCancelDownloadBtn = new QPushButton(QStringLiteral("⏹ Cancel"), sub);
        m_lnCancelDownloadBtn->setObjectName(QStringLiteral("DangerButton"));
        m_lnCancelDownloadBtn->setMinimumHeight(34);
        m_lnCancelDownloadBtn->hide();
        connect(m_lnCancelDownloadBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnEngine)
                m_lnEngine->cancelDownloadAll();
        });
        statusRow->addWidget(m_lnSavedStatusLabel, 1);
        statusRow->addWidget(m_lnCancelDownloadBtn);
        sl->addLayout(statusRow);

        auto *foot = new QHBoxLayout();
        foot->setSpacing(6);
        m_lnRefreshAllBtn = new QPushButton(QStringLiteral("↻ Updates"), sub);
        m_lnRefreshAllBtn->setMinimumHeight(42);
        connect(m_lnRefreshAllBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnAllSavedNovels.isEmpty())
                return;
            setLoading(true);
            m_lnSavedStatusLabel->setText(QStringLiteral("Checking %1 saved novels for new chapters…").arg(m_lnAllSavedNovels.size()));
            for (const auto &n : m_lnAllSavedNovels)
                m_lnEngine->fetchNovelDetails(n.libraryId, n.pluginId, n.path);
        });

        m_lnRemoveSavedBtn = new QPushButton(QStringLiteral("✕ Remove"), sub);
        m_lnRemoveSavedBtn->setObjectName(QStringLiteral("DangerButton"));
        m_lnRemoveSavedBtn->setMinimumHeight(42);
        m_lnRemoveSavedBtn->setEnabled(false);
        connect(m_lnRemoveSavedBtn, &QPushButton::clicked, this, [this]() {
            const int row = m_lnSavedList->currentRow();
            if (row < 0 || row >= m_lnSavedNovels.size())
                return;
            confirmAndRemoveLnNovel(m_lnSavedNovels.at(row), this);
        });

        m_lnOpenChaptersBtn = new QPushButton(QStringLiteral("Chapters"), sub);
        m_lnOpenChaptersBtn->setMinimumHeight(42);
        m_lnOpenChaptersBtn->setEnabled(false);
        connect(m_lnOpenChaptersBtn, &QPushButton::clicked, this, [this]() {
            const int row = m_lnSavedList->currentRow();
            if (row >= 0 && row < m_lnSavedNovels.size())
                openLnNovelDetail(m_lnSavedNovels.at(row), TabLibrary);
        });

        m_lnOpenSavedBtn = new QPushButton(QStringLiteral("▶ Continue"), sub);
        m_lnOpenSavedBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_lnOpenSavedBtn->setMinimumHeight(42);
        m_lnOpenSavedBtn->setEnabled(false);
        connect(m_lnOpenSavedBtn, &QPushButton::clicked, this, [this]() {
            const int row = m_lnSavedList->currentRow();
            if (row < 0 || row >= m_lnSavedNovels.size())
                return;
            const auto n = m_lnSavedNovels.at(row);
            if (!n.chapters.isEmpty())
                startReadingLnNovel(n, n.lastChapter, n.lastScrollRatio);
            else
                openLnNovelDetail(n, TabLibrary);
        });

        foot->addWidget(m_lnRefreshAllBtn);
        foot->addWidget(m_lnRemoveSavedBtn);
        foot->addWidget(m_lnOpenChaptersBtn, 1);
        foot->addWidget(m_lnOpenSavedBtn, 2);
        sl->addLayout(foot);
        m_lnSubStack->addWidget(sub);
    }

    // --- Sub 1: Novel Detail & Chapters Control Deck (zero duplicate chapter list on DP-1!) ---
    {
        auto *sub = new QWidget(m_lnSubStack);
        auto *sl = new QVBoxLayout(sub);
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(6);

        // Row 1: Back + Title + Save/In Library toggle
        auto *top = new QHBoxLayout();
        top->setSpacing(6);
        m_lnDetailBackBtn = new QPushButton(QStringLiteral("← Back"), sub);
        m_lnDetailBackBtn->setMinimumHeight(36);
        connect(m_lnDetailBackBtn, &QPushButton::clicked, this, [this]() {
            switchLnLibrarySubPage(0);
            if (m_lnDetailReturnTab == TabDiscover)
                switchTab(TabDiscover);
        });
        m_lnDetailTitleLabel = new QLabel(QStringLiteral("Novel"), sub);
        m_lnDetailTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
        m_lnDetailTitleLabel->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 700;"));
        constrainLabel(m_lnDetailTitleLabel);
        m_lnMigrateBtn = new QPushButton(QStringLiteral("⇄ Migrate"), sub);
        m_lnMigrateBtn->setMinimumHeight(36);
        m_lnMigrateBtn->setToolTip(QStringLiteral("Search other installed plugins and transfer progress, bookmarks, tags & offline chapters"));
        connect(m_lnMigrateBtn, &QPushButton::clicked, this, [this]() {
            if (!m_lnActiveNovel.path.isEmpty())
                startSourceMigration(m_lnActiveNovel, true);
        });
        m_lnToggleLibraryBtn = new QPushButton(QStringLiteral("+ Library"), sub);
        m_lnToggleLibraryBtn->setMinimumHeight(36);
        connect(m_lnToggleLibraryBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnActiveNovel.path.isEmpty())
                return;
            if (m_lnActiveNovel.inLibrary) {
                if (confirmAndRemoveLnNovel(m_lnActiveNovel, this)) {
                    m_lnActiveNovel.inLibrary = false;
                    populateLnNovelDetailUi();
                }
            } else {
                m_lnActiveNovel.inLibrary = true;
                CalibreConfigStore::saveLnNovel(m_lnActiveNovel);
                refreshLnSavedNovels();
                populateLnNovelDetailUi();
            }
        });
        top->addWidget(m_lnDetailBackBtn);
        top->addWidget(m_lnDetailTitleLabel, 1);
        top->addWidget(m_lnMigrateBtn);
        top->addWidget(m_lnToggleLibraryBtn);
        sl->addLayout(top);

        // Row 2: Rich Novel Info Card (large cover + large readable metadata & synopsis — DSI-1 displays chapters!)
        m_lnDetailCard = new QFrame(sub);
        m_lnDetailCard->setObjectName(QStringLiteral("CardFrame"));
        auto *dcLay = new QHBoxLayout(m_lnDetailCard);
        dcLay->setContentsMargins(14, 10, 14, 10);
        dcLay->setSpacing(14);

        m_lnDetailCoverLabel = new QLabel(m_lnDetailCard);
        m_lnDetailCoverLabel->setFixedSize(96, 140);
        m_lnDetailCoverLabel->setAlignment(Qt::AlignCenter);
        m_lnDetailCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(76, duoshared::AppId::DuoRead));

        auto *dcText = new QVBoxLayout();
        dcText->setSpacing(5);
        m_lnDetailMetaLabel = new QLabel(m_lnDetailCard);
        m_lnDetailMetaLabel->setObjectName(QStringLiteral("AccentText"));
        m_lnDetailMetaLabel->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 600;"));
        constrainBodyLabel(m_lnDetailMetaLabel);
        m_lnDetailSummaryLabel = new QLabel(
            QStringLiteral("Select a chapter on the top screen (drag the side bar for fuzzy chapter jump), or double-tap to read."),
            m_lnDetailCard);
        m_lnDetailSummaryLabel->setObjectName(QStringLiteral("SecondaryText"));
        m_lnDetailSummaryLabel->setStyleSheet(QStringLiteral("font-size: 15px;"));
        constrainBodyLabel(m_lnDetailSummaryLabel);
        m_lnDetailDlBar = new QProgressBar(m_lnDetailCard);
        m_lnDetailDlBar->setRange(0, 100);
        m_lnDetailDlBar->setValue(0);
        m_lnDetailDlBar->setFixedHeight(18);
        m_lnDetailDlBar->setTextVisible(true);
        m_lnDetailDlBar->hide();
        dcText->addWidget(m_lnDetailMetaLabel);
        dcText->addWidget(m_lnDetailSummaryLabel, 1);
        dcText->addWidget(m_lnDetailDlBar);

        dcLay->addWidget(m_lnDetailCoverLabel, 0, Qt::AlignTop);
        dcLay->addLayout(dcText, 1);
        sl->addWidget(m_lnDetailCard, 1);

        // Row 3: Chapter List Filter, Sort & Jump to Unread
        auto *chCtrlRow = new QHBoxLayout();
        chCtrlRow->setSpacing(6);
        m_lnChFilterAllBtn = new QPushButton(QStringLiteral("All"), sub);
        m_lnChFilterUnreadBtn = new QPushButton(QStringLiteral("Unread"), sub);
        m_lnChFilterCachedBtn = new QPushButton(QStringLiteral("Cached"), sub);
        for (QPushButton *b : {m_lnChFilterAllBtn, m_lnChFilterUnreadBtn, m_lnChFilterCachedBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(34);
            chCtrlRow->addWidget(b, 1);
        }
        m_lnChFilterAllBtn->setChecked(true);
        auto setChFilter = [this](int mode) {
            m_lnChFilterMode = mode;
            m_lnChFilterAllBtn->setChecked(mode == 0);
            m_lnChFilterUnreadBtn->setChecked(mode == 1);
            m_lnChFilterCachedBtn->setChecked(mode == 2);
            rebuildVisibleChaptersList();
        };
        connect(m_lnChFilterAllBtn, &QPushButton::clicked, this, [setChFilter]() { setChFilter(0); });
        connect(m_lnChFilterUnreadBtn, &QPushButton::clicked, this, [setChFilter]() { setChFilter(1); });
        connect(m_lnChFilterCachedBtn, &QPushButton::clicked, this, [setChFilter]() { setChFilter(2); });

        m_lnChSortBtn = new QPushButton(QStringLiteral("Oldest ↑"), sub);
        m_lnChSortBtn->setMinimumHeight(34);
        connect(m_lnChSortBtn, &QPushButton::clicked, this, [this]() {
            m_lnChSortDesc = !m_lnChSortDesc;
            m_lnChSortBtn->setText(m_lnChSortDesc ? QStringLiteral("Newest ↓") : QStringLiteral("Oldest ↑"));
            rebuildVisibleChaptersList();
        });

        m_lnJumpUnreadBtn = new QPushButton(QStringLiteral("Jump Unread"), sub);
        m_lnJumpUnreadBtn->setMinimumHeight(34);
        connect(m_lnJumpUnreadBtn, &QPushButton::clicked, this, [this]() {
            for (int r = 0; r < m_lnVisibleChapterIndices.size(); ++r) {
                const int chIdx = m_lnVisibleChapterIndices.at(r);
                if (chIdx >= 0 && chIdx < m_lnActiveNovel.chapters.size() && !m_lnActiveNovel.chapters.at(chIdx).read) {
                    m_lnChaptersList->setCurrentRow(r);
                    if (m_lastDualScreen && m_stage)
                        m_stage->setBrowserSelectedRow(r);
                    break;
                }
            }
        });

        chCtrlRow->addWidget(m_lnChSortBtn);
        chCtrlRow->addWidget(m_lnJumpUnreadBtn);
        sl->addLayout(chCtrlRow);

        // Local chapter list (hidden in dual-screen mode so DP-1 NEVER clips action buttons!)
        m_lnChaptersList = new QListWidget(sub);
        m_lnChaptersList->setContextMenuPolicy(Qt::CustomContextMenu);
        constrainListWidget(m_lnChaptersList);
        connect(m_lnChaptersList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
            QListWidgetItem *it = m_lnChaptersList->itemAt(pos);
            const int row = it ? m_lnChaptersList->row(it) : m_lnChaptersList->currentRow();
            if (row >= 0 && row < m_lnVisibleChapterIndices.size())
                showLnChapterContextMenu(row, m_lnChaptersList->viewport()->mapToGlobal(pos), this);
        });
        duoshared::attachAlphabetFastScroll(
            m_lnChaptersList,
            QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex),
            8,
            []() { return true; },
            [](const QString &text, int row, int) {
                return duoshared::fuzzyChapterJumpLabel(text, row);
            });
        connect(m_lnChaptersList, &QListWidget::currentRowChanged, this, [this](int row) {
            updateLnDetailChapterActionButton();
            if (m_lastDualScreen && m_stage && row >= 0)
                m_stage->setBrowserSelectedRow(row);
        });
        connect(m_lnChaptersList, &QListWidget::itemDoubleClicked, this, [this]() {
            m_lnReadChapterBtn->click();
        });
        sl->addWidget(m_lnChaptersList, 1);

        // Row 4: Spacious Bottom Action Row (prominent Download All + Read Chapter always 100% visible inside DP-1!)
        auto *foot = new QHBoxLayout();
        foot->setSpacing(6);
        m_lnDownloadChaptersBtn = new QPushButton(QStringLiteral("⬇  Download All"), sub);
        m_lnDownloadChaptersBtn->setMinimumHeight(44);
        m_lnDownloadChaptersBtn->setStyleSheet(QStringLiteral(
            "QPushButton { font-size: 14px; font-weight: 700; border: 1.5px solid #10B981;"
            " background: rgba(16,185,129,0.14); color: #34D399; border-radius: 10px; padding: 4px 12px; }"
            "QPushButton:hover { background: rgba(16,185,129,0.24); }"));
        connect(m_lnDownloadChaptersBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnActiveNovel.path.isEmpty())
                return;
            const QString key = m_lnActiveNovel.uniqueKey();
            const int qIdx = findDownloadJobIndex(key);
            if (qIdx >= 0) {
                const QString st = m_downloadQueue.at(qIdx).status;
                if (st == QLatin1String("Downloading")) {
                    if (m_lnEngine)
                        m_lnEngine->cancelDownload(key);
                    return;
                }
                if (st == QLatin1String("Paused")) {
                    m_downloadQueue[qIdx].status = QStringLiteral("Queued");
                    m_downloadQueue[qIdx].lastNote.clear();
                    persistDownloadQueue();
                    startEligibleDownloadJobs();
                    return;
                }
                openDownloadsPane();
                return;
            }
            startBatchDownloadNovel(m_lnActiveNovel);
        });

        m_lnDetailDownloadsBtn = new QPushButton(QStringLiteral("⬇ Queue"), sub);
        m_lnDetailDownloadsBtn->setMinimumHeight(44);
        connect(m_lnDetailDownloadsBtn, &QPushButton::clicked, this, &ReadDeckWindow::openDownloadsPane);

        m_lnRefreshNovelBtn = new QPushButton(QStringLiteral("↻"), sub);
        m_lnRefreshNovelBtn->setMinimumSize(44, 44);
        connect(m_lnRefreshNovelBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnActiveNovel.path.isEmpty())
                return;
            setLoading(true);
            m_lnEngine->fetchNovelDetails(m_lnActiveNovel.libraryId, m_lnActiveNovel.pluginId, m_lnActiveNovel.path);
        });

        m_lnReadChapterBtn = new QPushButton(QStringLiteral("▶ Read Chapter"), sub);
        m_lnReadChapterBtn->setObjectName(QStringLiteral("PrimaryButton"));
        m_lnReadChapterBtn->setMinimumHeight(44);
        connect(m_lnReadChapterBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnActiveNovel.chapters.isEmpty())
                return;
            const int visRow = m_lnChaptersList->currentRow();
            const int chIdx = (visRow >= 0 && visRow < m_lnVisibleChapterIndices.size())
                                  ? m_lnVisibleChapterIndices.at(visRow)
                                  : std::clamp(m_lnActiveNovel.lastChapter, 0, static_cast<int>(m_lnActiveNovel.chapters.size()) - 1);
            startReadingLnNovel(m_lnActiveNovel, chIdx,
                                (chIdx == m_lnActiveNovel.lastChapter) ? m_lnActiveNovel.lastScrollRatio : 0.0);
        });

        foot->addWidget(m_lnDownloadChaptersBtn, 2);
        foot->addWidget(m_lnDetailDownloadsBtn, 1);
        foot->addWidget(m_lnRefreshNovelBtn);
        foot->addWidget(m_lnReadChapterBtn, 2);
        sl->addLayout(foot);
        m_lnSubStack->addWidget(sub);
    }

    // --- Sub 2: Active Downloads Queue & Smart Offline Recovery Manager ---
    {
        auto *sub = new QWidget(m_lnSubStack);
        auto *sl = new QVBoxLayout(sub);
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(6);

        auto *top = new QHBoxLayout();
        top->setSpacing(8);
        m_dlBackBtn = new QPushButton(QStringLiteral("← Back"), sub);
        m_dlBackBtn->setMinimumHeight(36);
        connect(m_dlBackBtn, &QPushButton::clicked, this, [this]() {
            switchLnLibrarySubPage(m_dlReturnSubPage == 1 ? 1 : 0);
        });
        auto *dlTitle = new QLabel(QStringLiteral("⬇ Active Downloads & Offline Queue"), sub);
        dlTitle->setObjectName(QStringLiteral("SectionHeading"));
        dlTitle->setStyleSheet(QStringLiteral("font-size: 17px; font-weight: 700;"));
        m_dlRetryFailedBtn = new QPushButton(QStringLiteral("↻ Retry Failed"), sub);
        m_dlRetryFailedBtn->setMinimumHeight(36);
        m_dlRetryFailedBtn->setEnabled(false);
        connect(m_dlRetryFailedBtn, &QPushButton::clicked, this, &ReadDeckWindow::retryFailedDownloads);
        m_dlClearDoneBtn = new QPushButton(QStringLiteral("Clear History"), sub);
        m_dlClearDoneBtn->setMinimumHeight(36);
        connect(m_dlClearDoneBtn, &QPushButton::clicked, this, [this]() {
            m_downloadHistory.clear();
            refreshDownloadsUi();
        });
        top->addWidget(m_dlBackBtn);
        top->addWidget(dlTitle, 1);
        top->addWidget(m_dlRetryFailedBtn);
        top->addWidget(m_dlClearDoneBtn);
        sl->addLayout(top);

        // Parallel Speed / Anti-Block Mode selector (persisted to config.json!)
        auto *speedRow = new QHBoxLayout();
        speedRow->setSpacing(6);
        auto *speedLbl = new QLabel(QStringLiteral("Mode"), sub);
        speedLbl->setObjectName(QStringLiteral("SecondaryText"));
        m_dlSpeedSafeBtn = new QPushButton(QStringLiteral("Safe (1×)"), sub);
        m_dlSpeedSmartBtn = new QPushButton(QStringLiteral("⚡ Smart Parallel (2×)"), sub);
        m_dlSpeedFastBtn = new QPushButton(QStringLiteral("Fast (3×)"), sub);
        for (QPushButton *b : {m_dlSpeedSafeBtn, m_dlSpeedSmartBtn, m_dlSpeedFastBtn}) {
            b->setCheckable(true);
            b->setMinimumHeight(30);
        }
        connect(m_dlSpeedSafeBtn, &QPushButton::clicked, this, [this]() {
            setDownloadConcurrencyMode(DownloadConcurrencyMode::Safe);
        });
        connect(m_dlSpeedSmartBtn, &QPushButton::clicked, this, [this]() {
            setDownloadConcurrencyMode(DownloadConcurrencyMode::Smart);
        });
        connect(m_dlSpeedFastBtn, &QPushButton::clicked, this, [this]() {
            setDownloadConcurrencyMode(DownloadConcurrencyMode::Fast);
        });
        speedRow->addWidget(speedLbl);
        speedRow->addWidget(m_dlSpeedSafeBtn, 1);
        speedRow->addWidget(m_dlSpeedSmartBtn, 2);
        speedRow->addWidget(m_dlSpeedFastBtn, 1);
        sl->addLayout(speedRow);

        // Active Download Card with real progress bar + Pause/Resume + Cancel + Smart Retry Status
        auto *activeCard = new QFrame(sub);
        activeCard->setObjectName(QStringLiteral("CardFrame"));
        auto *acLay = new QVBoxLayout(activeCard);
        acLay->setContentsMargins(14, 8, 14, 8);
        acLay->setSpacing(5);

        auto *acTop = new QHBoxLayout();
        acTop->setSpacing(8);
        m_dlActiveTitleLabel = new QLabel(QStringLiteral("No active downloads"), activeCard);
        m_dlActiveTitleLabel->setObjectName(QStringLiteral("SectionHeading"));
        m_dlActiveTitleLabel->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700;"));
        constrainLabel(m_dlActiveTitleLabel);

        m_dlPauseResumeBtn = new QPushButton(QStringLiteral("⏸ Pause"), activeCard);
        m_dlPauseResumeBtn->setMinimumHeight(34);
        m_dlPauseResumeBtn->setEnabled(false);
        connect(m_dlPauseResumeBtn, &QPushButton::clicked, this, &ReadDeckWindow::togglePauseResumeDownload);

        m_dlCancelActiveBtn = new QPushButton(QStringLiteral("⏹ Cancel"), activeCard);
        m_dlCancelActiveBtn->setObjectName(QStringLiteral("DangerButton"));
        m_dlCancelActiveBtn->setMinimumHeight(34);
        m_dlCancelActiveBtn->setEnabled(false);
        connect(m_dlCancelActiveBtn, &QPushButton::clicked, this, [this]() {
            if (m_lnEngine && hasActiveDownloads()) {
                // Cancel all active downloads (or currently selected queued item if clicked in list)
                m_lnEngine->cancelDownloadAll();
            } else if (!m_downloadQueue.isEmpty()) {
                DownloadJob cancelled = m_downloadQueue.takeFirst();
                cancelled.status = QStringLiteral("Cancelled");
                cancelled.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
                m_downloadHistory.append(cancelled);
                persistDownloadQueue();
                refreshDownloadsUi();
            }
        });
        acTop->addWidget(m_dlActiveTitleLabel, 1);
        acTop->addWidget(m_dlPauseResumeBtn);
        acTop->addWidget(m_dlCancelActiveBtn);

        m_dlActiveMetaLabel = new QLabel(
            QStringLiteral("Auto-retries flaky chapters (3× backoff + cool-down pass) & auto-pauses if Wi-Fi drops."), activeCard);
        m_dlActiveMetaLabel->setObjectName(QStringLiteral("SecondaryText"));
        m_dlActiveMetaLabel->setStyleSheet(QStringLiteral("font-size: 14px;"));
        constrainBodyLabel(m_dlActiveMetaLabel);

        m_dlActiveBar = new QProgressBar(activeCard);
        m_dlActiveBar->setRange(0, 100);
        m_dlActiveBar->setValue(0);
        m_dlActiveBar->setTextVisible(true);
        m_dlActiveBar->setFixedHeight(24);

        acLay->addLayout(acTop);
        acLay->addWidget(m_dlActiveMetaLabel);
        acLay->addWidget(m_dlActiveBar);
        sl->addWidget(activeCard);

        m_dlQueueList = new QListWidget(sub);
        constrainListWidget(m_dlQueueList);
        sl->addWidget(m_dlQueueList, 1);

        m_dlSummaryLabel = new QLabel(
            QStringLiteral("Offline chapters save atomically to ~/DuoLibrary/Novels/chapters/ and resume seamlessly after restarts."), sub);
        m_dlSummaryLabel->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_dlSummaryLabel);
        sl->addWidget(m_dlSummaryLabel);

        m_lnSubStack->addWidget(sub);
    }

    switchLnLibrarySubPage(0);
    return pane;
}

QWidget *ReadDeckWindow::createLocalEpubsPane(QWidget *parent) {
    auto *pane = new QWidget(parent);
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(8);

    m_localPreviewCard = new QFrame(pane);
    m_localPreviewCard->setObjectName(QStringLiteral("CardFrame"));
    auto *lpLay = new QVBoxLayout(m_localPreviewCard);
    lpLay->setContentsMargins(16, 14, 16, 14);
    lpLay->setSpacing(10);
    m_localPreviewTitle = new QLabel(QStringLiteral("Local EPUB Library"), m_localPreviewCard);
    m_localPreviewTitle->setObjectName(QStringLiteral("SectionHeading"));
    m_localPreviewTitle->setStyleSheet(QStringLiteral("font-size: 20px; font-weight: 700;"));
    constrainBodyLabel(m_localPreviewTitle);
    m_localPreviewMeta = new QLabel(QStringLiteral("Select an EPUB on the top screen, or double-tap to read."), m_localPreviewCard);
    m_localPreviewMeta->setObjectName(QStringLiteral("SecondaryText"));
    m_localPreviewMeta->setStyleSheet(QStringLiteral("font-size: 15px;"));
    constrainBodyLabel(m_localPreviewMeta);
    lpLay->addWidget(m_localPreviewTitle);
    lpLay->addWidget(m_localPreviewMeta, 1);
    lay->addWidget(m_localPreviewCard, 1);

    m_localEpubsList = new QListWidget(pane);
    m_localEpubsList->setContextMenuPolicy(Qt::CustomContextMenu);
    constrainListWidget(m_localEpubsList);
    connect(m_localEpubsList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *it = m_localEpubsList->itemAt(pos);
        const int row = it ? m_localEpubsList->row(it) : m_localEpubsList->currentRow();
        if (row >= 0 && row < m_localEpubBooks.size())
            showLocalEpubContextMenu(row, m_localEpubsList->viewport()->mapToGlobal(pos), this);
    });
    connect(m_localEpubsList, &QListWidget::currentRowChanged, this, [this](int row) {
        updateLocalEpubPreviewCard(row);
        if (m_lastDualScreen && m_stage && row >= 0)
            m_stage->setBrowserSelectedRow(row);
    });
    connect(m_localEpubsList, &QListWidget::itemDoubleClicked, this, [this]() {
        m_localOpenBtn->click();
    });
    lay->addWidget(m_localEpubsList, 1);

    auto *foot = new QHBoxLayout();
    foot->setSpacing(8);
    m_localRefreshBtn = new QPushButton(QStringLiteral("↻ Rescan Folder"), pane);
    m_localRefreshBtn->setMinimumHeight(48);
    connect(m_localRefreshBtn, &QPushButton::clicked, this, [this]() { refreshLocalEpubsList(); });
    m_localOpenBtn = new QPushButton(QStringLiteral("Open EPUB"), pane);
    m_localOpenBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_localOpenBtn->setMinimumHeight(48);
    connect(m_localOpenBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_localEpubsList->currentRow();
        if (row >= 0 && row < m_localEpubBooks.size())
            openLocalEpubPath(m_localEpubBooks.at(row).offlineEpubPath, m_localEpubBooks.at(row).title, false);
    });
    foot->addWidget(m_localRefreshBtn);
    foot->addWidget(m_localOpenBtn, 1);
    lay->addLayout(foot);
    return pane;
}

QWidget *ReadDeckWindow::createDiscoverTab() {
    auto *tab = new QWidget(this);
    auto *lay = new QVBoxLayout(tab);
    lay->setContentsMargins(2, 2, 2, 2);
    lay->setSpacing(6);

    // Row 1: Unified Search Bar (works for Global Search OR selected single source!)
    auto *srchRow = new QHBoxLayout();
    srchRow->setSpacing(6);
    m_discoverSearchEdit = new QLineEdit(tab);
    m_discoverSearchEdit->setPlaceholderText(QStringLiteral("Search across All Sources (or selected source below)..."));
    m_discoverSearchEdit->setMinimumHeight(36);
    auto runDiscoverSearch = [this]() {
        m_discoverQuery = m_discoverSearchEdit->text().trimmed();
        duoshared::DuoOskWatcher::hideOsk();
        loadDiscoverFeed(1);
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
            loadDiscoverFeed(1);
        }
    });

    srchRow->addWidget(m_discoverSearchEdit, 1);
    srchRow->addWidget(m_discoverSearchBtn);
    srchRow->addWidget(m_discoverClearBtn);
    lay->addLayout(srchRow);

    // Row 2: Popular / Latest + Check Readable + Infinite Scroll status/More + Manage Sources
    auto *modeRow = new QHBoxLayout();
    modeRow->setSpacing(6);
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
        } else if (!m_discoverNovels.isEmpty()) {
            startDiscoverReadabilityCheck(m_discoverNovels, false);
        }
    });

    // Hidden legacy Prev button retained for compatibility; infinite scroll handles paging seamlessly
    m_discoverPrevBtn = new QPushButton(QStringLiteral("←"), tab);
    m_discoverPrevBtn->hide();

    m_discoverPageLabel = new QLabel(QStringLiteral("0 loaded"), tab);
    m_discoverPageLabel->setObjectName(QStringLiteral("SecondaryText"));
    m_discoverPageLabel->setAlignment(Qt::AlignCenter);
    m_discoverPageLabel->setMinimumWidth(64);

    m_discoverNextBtn = new QPushButton(QStringLiteral("+ More"), tab);
    m_discoverNextBtn->setMinimumHeight(34);
    connect(m_discoverNextBtn, &QPushButton::clicked, this, [this]() {
        if (!m_discoverLoadingMore)
            loadDiscoverFeed(m_discoverPage + 1, true);
    });

    m_discoverManageSourcesBtn = new QPushButton(QStringLiteral("⚙ Sources"), tab);
    m_discoverManageSourcesBtn->setMinimumHeight(34);
    connect(m_discoverManageSourcesBtn, &QPushButton::clicked, this, [this]() {
        openSettingsCategory(SettingsSources);
    });

    modeRow->addWidget(m_discoverPopularBtn, 1);
    modeRow->addWidget(m_discoverLatestBtn, 1);
    modeRow->addWidget(m_discoverCheckReadableBtn);
    modeRow->addWidget(m_discoverPageLabel);
    modeRow->addWidget(m_discoverNextBtn);
    modeRow->addWidget(m_discoverManageSourcesBtn);
    lay->addLayout(modeRow);

    // Row 3: Visible Installed Sources Grid right on DP-1 (hard-clamped to fit 800x520 taskbar-adjusted DP-1!)
    auto *srcCard = new QFrame(tab);
    srcCard->setObjectName(QStringLiteral("CardFrame"));
    auto *scOuter = new QVBoxLayout(srcCard);
    scOuter->setContentsMargins(8, 6, 8, 6);
    scOuter->setSpacing(4);
    auto *scHdr = new QLabel(QStringLiteral("Installed Sources (All Sources = Global Browse)"), srcCard);
    scHdr->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(scHdr);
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
    lay->addWidget(srcCard, 1);

    // Local results list (hidden in dual-screen mode since DSI-1 shows full-height results!)
    m_discoverList = new QListWidget(tab);
    m_discoverList->setIconSize(QSize(kListCoverW, kListCoverH));
    m_discoverList->setContextMenuPolicy(Qt::CustomContextMenu);
    constrainListWidget(m_discoverList);
    connect(m_discoverList, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        QListWidgetItem *it = m_discoverList->itemAt(pos);
        const int row = it ? m_discoverList->row(it) : m_discoverList->currentRow();
        if (row >= 0 && row < m_discoverNovels.size())
            showDiscoverNovelContextMenu(m_discoverNovels.at(row), m_discoverList->viewport()->mapToGlobal(pos), this);
    });
    connect(m_discoverList, &QListWidget::currentRowChanged, this, [this](int row) {
        updateDiscoverPreviewCard(row);
        if (row >= 0 && row < m_discoverNovels.size() && m_stage) {
            if (m_lastDualScreen)
                m_stage->setBrowserSelectedRow(row);
            else if (!m_stage->hasOpenDocument())
                m_stage->showLnNovelIdle(m_discoverNovels.at(row));
        }
    });
    connect(m_discoverList, &QListWidget::itemDoubleClicked, this, [this]() {
        if (m_discoverOpenBtn && m_discoverOpenBtn->isEnabled())
            m_discoverOpenBtn->click();
    });
    if (QScrollBar *dvsb = m_discoverList->verticalScrollBar()) {
        connect(dvsb, &QScrollBar::valueChanged, this, [this, dvsb](int val) {
            const int mx = dvsb->maximum();
            if (mx > 0 && val >= mx - 120)
                maybeLoadMoreDiscover();
        });
    }
    lay->addWidget(m_discoverList, 1);

    // Row 4: Compact Selected Novel Preview & Action Bar (guaranteed inside 800x520!)
    m_discoverPreviewCard = new QFrame(tab);
    m_discoverPreviewCard->setObjectName(QStringLiteral("CardFrame"));
    auto *dpLay = new QHBoxLayout(m_discoverPreviewCard);
    dpLay->setContentsMargins(10, 6, 10, 6);
    dpLay->setSpacing(10);

    m_discoverPreviewCover = new QLabel(m_discoverPreviewCard);
    m_discoverPreviewCover->setFixedSize(46, 68);
    m_discoverPreviewCover->setAlignment(Qt::AlignCenter);
    m_discoverPreviewCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(40, duoshared::AppId::DuoRead));

    auto *dpText = new QVBoxLayout();
    dpText->setSpacing(2);
    auto *dpTitleRow = new QHBoxLayout();
    dpTitleRow->setContentsMargins(0, 0, 0, 0);
    dpTitleRow->setSpacing(6);
    m_discoverPreviewTitle = new QLabel(QStringLiteral("Select a novel on the top screen"), m_discoverPreviewCard);
    m_discoverPreviewTitle->setObjectName(QStringLiteral("SectionHeading"));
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
    m_discoverPreviewMeta = new QLabel(QStringLiteral("Long-press on top screen to save or tag."), m_discoverPreviewCard);
    m_discoverPreviewMeta->setObjectName(QStringLiteral("AccentText"));
    constrainLabel(m_discoverPreviewMeta);
    m_discoverStatusLabel = new QLabel(QStringLiteral("Ready to browse installed sources."), m_discoverPreviewCard);
    m_discoverStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_discoverStatusLabel);
    dpText->addLayout(dpTitleRow);
    dpText->addWidget(m_discoverPreviewMeta);
    dpText->addWidget(m_discoverStatusLabel);

    m_discoverOpenBtn = new QPushButton(QStringLiteral("Open Novel"), m_discoverPreviewCard);
    m_discoverOpenBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_discoverOpenBtn->setMinimumSize(116, 42);
    m_discoverOpenBtn->setEnabled(false);
    connect(m_discoverOpenBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_discoverList->currentRow();
        if (row >= 0 && row < m_discoverNovels.size())
            openLnNovelDetail(m_discoverNovels.at(row), TabDiscover);
    });

    dpLay->addWidget(m_discoverPreviewCover, 0, Qt::AlignVCenter);
    dpLay->addLayout(dpText, 1);
    dpLay->addWidget(m_discoverOpenBtn, 0, Qt::AlignVCenter);
    lay->addWidget(m_discoverPreviewCard);

    return tab;
}

QWidget *ReadDeckWindow::createSettingsTab() {
    auto *tab = new QWidget(this);
    auto *rootLay = new QHBoxLayout(tab);
    rootLay->setContentsMargins(4, 2, 4, 4);
    rootLay->setSpacing(8);

    // Left Category Sidebar (2-column handheld Settings pattern matching DuoFin!)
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
         }) {
        auto *it = new QListWidgetItem(lbl, m_settingsNavList);
        it->setSizeHint(QSize(0, 44));
    }
    rootLay->addWidget(m_settingsNavList);

    m_settingsPagesStack = new QStackedWidget(tab);
    rootLay->addWidget(m_settingsPagesStack, 1);

    // Page 0: Sources & Repos
    m_settingsPagesStack->addWidget(createSourcesSettingsPage(m_settingsPagesStack));
    // Page 1: Libraries Manager
    m_settingsPagesStack->addWidget(createLibrariesSettingsPage(m_settingsPagesStack));
    // Page 2: Custom Novel Tags Manager
    m_settingsPagesStack->addWidget(createTagsSettingsPage(m_settingsPagesStack));

    // Page 2: Reading & Typography
    {
        auto *scroll = new QScrollArea(m_settingsPagesStack);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        duoshared::enableTouchScroll(scroll);
        auto *page = new QWidget(scroll);
        page->setObjectName(QStringLiteral("ScrollContent"));
        auto *lay = new QVBoxLayout(page);
        lay->setContentsMargins(4, 4, 4, 4);
        lay->setSpacing(10);

        auto *card = new QFrame(page);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *grid = new QGridLayout(card);
        grid->setContentsMargins(14, 12, 14, 12);
        grid->setSpacing(10);

        m_fontSizeSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_fontSizeSlider->setRange(16, 36);
        m_fontSizeSlider->setValue(m_cfg.fontSizePx);
        m_fontSizeSlider->setMinimumHeight(44);
        m_fontSizeLabel = new QLabel(card);
        connect(m_fontSizeSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_cfg.fontSizePx == val)
                return;
            m_cfg.fontSizePx = val;
            updateTypographyValueLabels();
            if (m_readerFontSlider && !m_readerFontSlider->isSliderDown()) {
                QSignalBlocker b(m_readerFontSlider);
                m_readerFontSlider->setValue(val);
            }
            if (m_fontSizeSlider->isSliderDown()) {
                scheduleTypographyApply(false);
            } else {
                scheduleTypographyApply(true);
                scheduleConfigSave(true);
            }
        });
        connect(m_fontSizeSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleTypographyApply(true);
            scheduleConfigSave(true);
        });

        m_lineHeightSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_lineHeightSlider->setRange(125, 200);
        m_lineHeightSlider->setValue(m_cfg.lineHeightPct);
        m_lineHeightSlider->setMinimumHeight(44);
        m_lineHeightLabel = new QLabel(card);
        connect(m_lineHeightSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_cfg.lineHeightPct == val)
                return;
            m_cfg.lineHeightPct = val;
            updateTypographyValueLabels();
            if (m_readerLineSlider && !m_readerLineSlider->isSliderDown()) {
                QSignalBlocker b(m_readerLineSlider);
                m_readerLineSlider->setValue(val);
            }
            if (m_lineHeightSlider->isSliderDown()) {
                scheduleTypographyApply(false);
            } else {
                scheduleTypographyApply(true);
                scheduleConfigSave(true);
            }
        });
        connect(m_lineHeightSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleTypographyApply(true);
            scheduleConfigSave(true);
        });

        m_readerThemeCombo = new QComboBox(card);
        m_readerThemeCombo->addItem(QStringLiteral("Soft Dark (Low-Ghost LCD)"), QStringLiteral("antighost"));
        m_readerThemeCombo->addItem(QStringLiteral("Pure Black"), QStringLiteral("amoled"));
        m_readerThemeCombo->addItem(QStringLiteral("Midnight Slate"), QStringLiteral("midnight"));
        m_readerThemeCombo->addItem(QStringLiteral("Warm Sepia"), QStringLiteral("sepia"));
        m_readerThemeCombo->addItem(QStringLiteral("Crisp Paper"), QStringLiteral("paper"));
        constrainComboBox(m_readerThemeCombo, 10);
        {
            const int idx = m_readerThemeCombo->findData(m_cfg.readerTheme);
            if (idx >= 0) m_readerThemeCombo->setCurrentIndex(idx);
        }
        connect(m_readerThemeCombo, &QComboBox::currentIndexChanged, this, [this]() {
            const QString next = m_readerThemeCombo->currentData().toString();
            if (m_cfg.readerTheme == next)
                return;
            m_cfg.readerTheme = next;
            CalibreConfigStore::saveConfig(m_cfg);
            applyReaderStyleToStage();
            syncReaderControlsUi();
        });

        m_appThemeCombo = new QComboBox(card);
        m_appThemeCombo->addItem(QStringLiteral("AMOLED Black"), QStringLiteral("amoled"));
        m_appThemeCombo->addItem(QStringLiteral("Midnight Slate"), QStringLiteral("midnight"));
        constrainComboBox(m_appThemeCombo, 10);
        m_appThemeCombo->setCurrentIndex(duoshared::parseThemeMode(m_cfg.themeMode) == duoshared::ThemeMode::Midnight ? 1 : 0);
        connect(m_appThemeCombo, &QComboBox::currentIndexChanged, this, [this]() {
            m_cfg.themeMode = m_appThemeCombo->currentData().toString();
            CalibreConfigStore::saveConfig(m_cfg);
            applyTheme(duoshared::parseThemeMode(m_cfg.themeMode));
        });

        m_readingViewCombo = new QComboBox(card);
        m_readingViewCombo->addItem(QStringLiteral("Continuous Scroll (60 fps Smooth)"), QStringLiteral("scroll"));
        m_readingViewCombo->addItem(QStringLiteral("Page-by-Page (Zero 60 Hz Blur)"), QStringLiteral("page"));
        constrainComboBox(m_readingViewCombo, 10);
        {
            const int idx = m_readingViewCombo->findData(readingViewModeKey(parseReadingViewMode(m_cfg.readingViewMode)));
            if (idx >= 0) m_readingViewCombo->setCurrentIndex(idx);
        }
        connect(m_readingViewCombo, &QComboBox::currentIndexChanged, this, [this]() {
            setReadingViewMode(parseReadingViewMode(m_readingViewCombo->currentData().toString()));
        });

        m_continuousScrollCheck = new QCheckBox(
            QStringLiteral("Continuous multi-chapter scroll (pre-buffer prev && next chapters)"), card);
        m_continuousScrollCheck->setChecked(m_cfg.continuousScroll);
        connect(m_continuousScrollCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_cfg.continuousScroll == on)
                return;
            m_cfg.continuousScroll = on;
            CalibreConfigStore::saveConfig(m_cfg);
            if (m_stage) m_stage->setContinuousScrollEnabled(on);
            syncReaderControlsUi();
        });

        m_autoDimDeckCheck = new QCheckBox(
            QStringLiteral("Auto-dim bottom screen after idle in Reader (default: Off)"), card);
        m_autoDimDeckCheck->setChecked(m_cfg.autoDimDeck);
        connect(m_autoDimDeckCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_cfg.autoDimDeck == on)
                return;
            m_cfg.autoDimDeck = on;
            CalibreConfigStore::saveConfig(m_cfg);
            resetReaderIdleTimer();
            syncReaderControlsUi();
        });

        m_offlineBtn = new QPushButton(QStringLiteral("Cache +10 Chapters Offline (Active Book)"), card);
        m_offlineBtn->setMinimumHeight(38);
        connect(m_offlineBtn, &QPushButton::clicked, this, [this]() {
            if (!m_stage || !m_stage->hasOpenDocument())
                return;
            if (m_currentBook.isLnNovel) {
                const int cur = m_stage->currentChapterIndex();
                const int end = std::min(static_cast<int>(m_lnReadingNovel.chapters.size()), cur + 10);
                for (int i = cur; i < end; ++i) {
                    m_lnEngine->prefetchChapter(m_lnReadingNovel.libraryId,
                                                m_lnReadingNovel.pluginId,
                                                m_lnReadingNovel.uniqueKey(),
                                                m_lnReadingNovel.chapters.at(i).path,
                                                i);
                }
                m_readerChapterMeta->setText(QStringLiteral("Caching Ch %1–%2 for offline reading…").arg(cur + 1).arg(end));
                return;
            }
            if (m_currentBook.isDownloadedOffline) {
                if (!m_currentBook.downloadUrl.isEmpty() || !m_currentBook.offlineEpubPath.isEmpty()) {
                    CalibreConfigStore::removeOfflineBook(m_currentBook.uniqueKey());
                    m_client->refreshOfflineIndex();
                    m_currentBook.isDownloadedOffline = false;
                    updateReaderDeckLabels();
                }
            } else if (!m_currentBook.downloadUrl.isEmpty()) {
                m_client->downloadBook(m_currentBook, false);
            }
        });

        auto *readSaveStatus = new QLabel(QStringLiteral("Changes save automatically — tap Save Settings anytime to confirm."), card);
        readSaveStatus->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(readSaveStatus);
        auto *readSaveBtn = new QPushButton(QStringLiteral("💾 Save Settings"), card);
        readSaveBtn->setObjectName(QStringLiteral("PrimaryButton"));
        readSaveBtn->setMinimumHeight(38);
        connect(readSaveBtn, &QPushButton::clicked, this, [this, readSaveStatus]() {
            const bool ok = CalibreConfigStore::saveConfig(m_cfg);
            readSaveStatus->setText(ok ? QStringLiteral("✓ Reading settings saved to config.json")
                                       : QStringLiteral("✗ Failed to write config.json"));
        });

        int r = 0;
        grid->addWidget(new QLabel(QStringLiteral("Reading View"), card), r, 0);
        grid->addWidget(m_readingViewCombo, r++, 1, 1, 2);
        grid->addWidget(new QLabel(QStringLiteral("Font Size"), card), r, 0);
        grid->addWidget(m_fontSizeSlider, r, 1);
        grid->addWidget(m_fontSizeLabel, r++, 2);
        grid->addWidget(new QLabel(QStringLiteral("Line Height"), card), r, 0);
        grid->addWidget(m_lineHeightSlider, r, 1);
        grid->addWidget(m_lineHeightLabel, r++, 2);
        grid->addWidget(new QLabel(QStringLiteral("Reader Theme"), card), r, 0);
        grid->addWidget(m_readerThemeCombo, r++, 1, 1, 2);
        grid->addWidget(new QLabel(QStringLiteral("Deck UI Theme"), card), r, 0);
        grid->addWidget(m_appThemeCombo, r++, 1, 1, 2);
        grid->addWidget(m_continuousScrollCheck, r++, 0, 1, 3);
        grid->addWidget(m_autoDimDeckCheck, r++, 0, 1, 3);
        grid->addWidget(m_offlineBtn, r++, 0, 1, 3);
        grid->addWidget(readSaveBtn, r++, 0, 1, 3);
        grid->addWidget(readSaveStatus, r++, 0, 1, 3);
        lay->addWidget(card);
        lay->addStretch(1);
        scroll->setWidget(page);
        m_settingsPagesStack->addWidget(scroll);
    }

    // Page 3: Controls & Smooth Scroll
    {
        auto *scroll = new QScrollArea(m_settingsPagesStack);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        duoshared::enableTouchScroll(scroll);
        auto *page = new QWidget(scroll);
        page->setObjectName(QStringLiteral("ScrollContent"));
        auto *lay = new QVBoxLayout(page);
        lay->setContentsMargins(4, 4, 4, 4);
        lay->setSpacing(10);

        auto *card = new QFrame(page);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *grid = new QGridLayout(card);
        grid->setContentsMargins(14, 12, 14, 12);
        grid->setSpacing(10);

        m_stickCombo = new QComboBox(card);
        m_stickCombo->addItem(QStringLiteral("Right Stick scrolls"), QStringLiteral("right"));
        m_stickCombo->addItem(QStringLiteral("Left Stick scrolls"), QStringLiteral("left"));
        m_stickCombo->addItem(QStringLiteral("Off (Joystick disabled)"), QStringLiteral("off"));
        constrainComboBox(m_stickCombo, 10);
        {
            const int idx = m_stickCombo->findData(scrollStickKey(parseScrollStick(m_cfg.scrollStick)));
            if (idx >= 0) m_stickCombo->setCurrentIndex(idx);
        }
        connect(m_stickCombo, &QComboBox::currentIndexChanged, this, [this]() {
            const QString next = m_stickCombo->currentData().toString();
            if (m_cfg.scrollStick == next)
                return;
            m_cfg.scrollStick = next;
            CalibreConfigStore::saveConfig(m_cfg);
            syncReaderControlsUi();
        });

        m_dpadModeCombo = new QComboBox(card);
        m_dpadModeCombo->addItem(QStringLiteral("Smooth Scroll (Hold Up/Down)"), QStringLiteral("smooth"));
        m_dpadModeCombo->addItem(QStringLiteral("Page Step (Jump on Tap)"), QStringLiteral("page"));
        m_dpadModeCombo->addItem(QStringLiteral("Off (D-Pad disabled)"), QStringLiteral("off"));
        constrainComboBox(m_dpadModeCombo, 10);
        {
            const int idx = m_dpadModeCombo->findData(dpadScrollModeKey(parseDpadScrollMode(m_cfg.dpadScrollMode)));
            if (idx >= 0) m_dpadModeCombo->setCurrentIndex(idx);
        }
        connect(m_dpadModeCombo, &QComboBox::currentIndexChanged, this, [this]() {
            const QString next = m_dpadModeCombo->currentData().toString();
            if (m_cfg.dpadScrollMode == next)
                return;
            m_cfg.dpadScrollMode = next;
            CalibreConfigStore::saveConfig(m_cfg);
            syncReaderControlsUi();
        });

        m_pageDpadModeCombo = new QComboBox(card);
        m_pageDpadModeCombo->addItem(QStringLiteral("Left / Right = Pages (Up / Down Off)"), QStringLiteral("lr_only"));
        m_pageDpadModeCombo->addItem(QStringLiteral("Left / Right = Pages · Up / Down = Chapters"), QStringLiteral("lr_ud_ch"));
        m_pageDpadModeCombo->addItem(QStringLiteral("Up / Down = Pages (Left / Right Off)"), QStringLiteral("ud_only"));
        m_pageDpadModeCombo->addItem(QStringLiteral("Up / Down = Pages · Left / Right = Chapters"), QStringLiteral("ud_lr_ch"));
        m_pageDpadModeCombo->addItem(QStringLiteral("Off (D-Pad disabled in Page Mode)"), QStringLiteral("off"));
        constrainComboBox(m_pageDpadModeCombo, 10);
        {
            const int idx = m_pageDpadModeCombo->findData(pageDpadModeKey(parsePageDpadMode(m_cfg.pageDpadMode)));
            if (idx >= 0) m_pageDpadModeCombo->setCurrentIndex(idx);
        }
        connect(m_pageDpadModeCombo, &QComboBox::currentIndexChanged, this, [this]() {
            const QString next = m_pageDpadModeCombo->currentData().toString();
            if (m_cfg.pageDpadMode == next)
                return;
            m_cfg.pageDpadMode = next;
            CalibreConfigStore::saveConfig(m_cfg);
            syncReaderControlsUi();
        });

        m_scrollSpeedSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_scrollSpeedSlider->setRange(1, 10);
        m_scrollSpeedSlider->setValue(m_cfg.scrollSpeed);
        m_scrollSpeedSlider->setMinimumHeight(44);
        m_scrollSpeedLabel = new QLabel(card);
        connect(m_scrollSpeedSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_cfg.scrollSpeed == val)
                return;
            m_cfg.scrollSpeed = val;
            updateScrollSliderValueLabels();
            if (m_readerScrollSpeedSlider && !m_readerScrollSpeedSlider->isSliderDown()) {
                QSignalBlocker b(m_readerScrollSpeedSlider);
                m_readerScrollSpeedSlider->setValue(val);
            }
            if (m_stage) m_stage->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
            if (!m_scrollSpeedSlider->isSliderDown())
                scheduleConfigSave(true);
        });
        connect(m_scrollSpeedSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleConfigSave(true);
        });

        m_stickAccelSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_stickAccelSlider->setRange(0, 100);
        m_stickAccelSlider->setValue(m_cfg.stickAcceleration);
        m_stickAccelSlider->setMinimumHeight(44);
        m_stickAccelLabel = new QLabel(card);
        connect(m_stickAccelSlider, &QSlider::valueChanged, this, [this](int val) {
            if (m_cfg.stickAcceleration == val)
                return;
            m_cfg.stickAcceleration = val;
            updateScrollSliderValueLabels();
            if (m_readerAccelSlider && !m_readerAccelSlider->isSliderDown()) {
                QSignalBlocker b(m_readerAccelSlider);
                m_readerAccelSlider->setValue(val);
            }
            if (m_stage) m_stage->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
            if (!m_stickAccelSlider->isSliderDown())
                scheduleConfigSave(true);
        });
        connect(m_stickAccelSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleConfigSave(true);
        });

        auto *settingsTpAccRow = new QHBoxLayout();
        settingsTpAccRow->setContentsMargins(0, 0, 0, 0);
        settingsTpAccRow->setSpacing(6);
        m_settingsTrackpadAccelDecBtn = new QPushButton(QStringLiteral("-"), card);
        m_settingsTrackpadAccelDecBtn->setMinimumSize(44, 44);
        m_settingsTrackpadAccelDecBtn->setMaximumWidth(50);
        m_settingsTrackpadAccelSlider = new duoshared::TouchSlider(Qt::Horizontal, card);
        m_settingsTrackpadAccelSlider->setRange(0, 100);
        m_settingsTrackpadAccelSlider->setValue(m_cfg.trackpadAccel);
        m_settingsTrackpadAccelSlider->setMinimumHeight(44);
        m_settingsTrackpadAccelIncBtn = new QPushButton(QStringLiteral("+"), card);
        m_settingsTrackpadAccelIncBtn->setMinimumSize(44, 44);
        m_settingsTrackpadAccelIncBtn->setMaximumWidth(50);
        m_settingsTrackpadAccelLabel = new QLabel(card);
        m_settingsTrackpadAccelLabel->setMinimumWidth(52);
        m_settingsTrackpadAccelLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(m_settingsTrackpadAccelDecBtn, &QPushButton::clicked, this, [this]() {
            setTrackpadAccelValue(m_cfg.trackpadAccel - 5, true);
        });
        connect(m_settingsTrackpadAccelIncBtn, &QPushButton::clicked, this, [this]() {
            setTrackpadAccelValue(m_cfg.trackpadAccel + 5, true);
        });
        connect(m_settingsTrackpadAccelSlider, &QSlider::valueChanged, this, [this](int val) {
            setTrackpadAccelValue(val, !m_settingsTrackpadAccelSlider->isSliderDown());
        });
        connect(m_settingsTrackpadAccelSlider, &QSlider::sliderReleased, this, [this]() {
            scheduleConfigSave(true);
        });
        settingsTpAccRow->addWidget(m_settingsTrackpadAccelDecBtn);
        settingsTpAccRow->addWidget(m_settingsTrackpadAccelSlider, 1);
        settingsTpAccRow->addWidget(m_settingsTrackpadAccelIncBtn);

        auto *ctrlSaveStatus = new QLabel(QStringLiteral("Changes save automatically — tap Save Controls anytime to confirm."), card);
        ctrlSaveStatus->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(ctrlSaveStatus);
        auto *ctrlSaveBtn = new QPushButton(QStringLiteral("💾 Save Controls"), card);
        ctrlSaveBtn->setObjectName(QStringLiteral("PrimaryButton"));
        ctrlSaveBtn->setMinimumHeight(40);
        connect(ctrlSaveBtn, &QPushButton::clicked, this, [this, ctrlSaveStatus]() {
            const bool ok = CalibreConfigStore::saveConfig(m_cfg);
            ctrlSaveStatus->setText(ok ? QStringLiteral("✓ Control settings saved to config.json")
                                       : QStringLiteral("✗ Failed to write config.json"));
        });

        int r = 0;
        grid->addWidget(new QLabel(QStringLiteral("Page Mode D-Pad"), card), r, 0);
        grid->addWidget(m_pageDpadModeCombo, r++, 1, 1, 2);
        grid->addWidget(new QLabel(QStringLiteral("Scroll Mode D-Pad"), card), r, 0);
        grid->addWidget(m_dpadModeCombo, r++, 1, 1, 2);
        grid->addWidget(new QLabel(QStringLiteral("Analog Stick"), card), r, 0);
        grid->addWidget(m_stickCombo, r++, 1, 1, 2);
        grid->addWidget(new QLabel(QStringLiteral("Scroll Speed"), card), r, 0);
        grid->addWidget(m_scrollSpeedSlider, r, 1);
        grid->addWidget(m_scrollSpeedLabel, r++, 2);
        grid->addWidget(new QLabel(QStringLiteral("Stick Accel"), card), r, 0);
        grid->addWidget(m_stickAccelSlider, r, 1);
        grid->addWidget(m_stickAccelLabel, r++, 2);
        grid->addWidget(new QLabel(QStringLiteral("Trackpad Accel"), card), r, 0);
        grid->addLayout(settingsTpAccRow, r, 1);
        grid->addWidget(m_settingsTrackpadAccelLabel, r++, 2);
        grid->addWidget(ctrlSaveBtn, r++, 0, 1, 3);
        grid->addWidget(ctrlSaveStatus, r++, 0, 1, 3);
        lay->addWidget(card);
        lay->addStretch(1);
        scroll->setWidget(page);
        m_settingsPagesStack->addWidget(scroll);
    }

    // Page 4: Backup, Sync & Account
    {
        auto *scroll = new QScrollArea(m_settingsPagesStack);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        duoshared::enableTouchScroll(scroll);
        auto *page = new QWidget(scroll);
        page->setObjectName(QStringLiteral("ScrollContent"));
        auto *lay = new QVBoxLayout(page);
        lay->setContentsMargins(4, 4, 4, 4);
        lay->setSpacing(10);

        auto *card = new QFrame(page);
        card->setObjectName(QStringLiteral("CardFrame"));
        auto *cLay = new QVBoxLayout(card);
        cLay->setContentsMargins(14, 12, 14, 12);
        cLay->setSpacing(10);

        m_mirrorOskCheck = new QCheckBox(QStringLiteral("Dock interactive deck on top screen while keyboard is open"), card);
        m_mirrorOskCheck->setChecked(m_cfg.mirrorOskToTop);
        connect(m_mirrorOskCheck, &QCheckBox::toggled, this, [this](bool on) {
            m_cfg.mirrorOskToTop = on;
            CalibreConfigStore::saveConfig(m_cfg);
            syncOskUiState();
        });

        m_autoSyncCheck = new QCheckBox(QStringLiteral("Sync Calibre read status && progress automatically"), card);
        m_autoSyncCheck->setChecked(m_cfg.autoSyncReadState);
        connect(m_autoSyncCheck, &QCheckBox::toggled, this, [this](bool on) {
            m_cfg.autoSyncReadState = on;
            CalibreConfigStore::saveConfig(m_cfg);
        });

        m_autoExportEpubCheck = new QCheckBox(
            QStringLiteral("Auto-export completed novels to local EPUB"), card);
        m_autoExportEpubCheck->setChecked(m_cfg.autoExportCompletedEpub);
        connect(m_autoExportEpubCheck, &QCheckBox::toggled, this, [this](bool on) {
            m_cfg.autoExportCompletedEpub = on;
            CalibreConfigStore::saveConfig(m_cfg);
        });

        m_autoUploadCalibreCheck = new QCheckBox(
            QStringLiteral("Auto-upload completed EPUBs to Calibre (one-way)"), card);
        m_autoUploadCalibreCheck->setChecked(m_cfg.autoUploadCompletedEpub);
        connect(m_autoUploadCalibreCheck, &QCheckBox::toggled, this, [this](bool on) {
            m_cfg.autoUploadCompletedEpub = on;
            CalibreConfigStore::saveConfig(m_cfg);
        });

        auto *uploadTargetRow = new QHBoxLayout();
        uploadTargetRow->setSpacing(8);
        auto *uploadTargetLbl = new QLabel(QStringLiteral("Calibre Upload Target"), card);
        uploadTargetLbl->setObjectName(QStringLiteral("SecondaryText"));
        m_uploadCalibreCombo = new QComboBox(card);
        m_uploadCalibreCombo->setMinimumHeight(40);
        constrainComboBox(m_uploadCalibreCombo, 10);
        connect(m_uploadCalibreCombo, &QComboBox::currentIndexChanged, this, [this]() {
            const QString id = m_uploadCalibreCombo->currentData().toString();
            if (m_cfg.uploadCalibreLibraryId != id) {
                m_cfg.uploadCalibreLibraryId = id;
                CalibreConfigStore::saveConfig(m_cfg);
            }
        });
        uploadTargetRow->addWidget(uploadTargetLbl);
        uploadTargetRow->addWidget(m_uploadCalibreCombo, 1);

        m_settingsSslCheck = new QCheckBox(QStringLiteral("Allow self-signed HTTPS certificates"), card);
        m_settingsSslCheck->setChecked(m_cfg.allowSelfSignedSsl);
        connect(m_settingsSslCheck, &QCheckBox::toggled, this, [this](bool on) {
            m_cfg.allowSelfSignedSsl = on;
            if (m_selfSignedCheck && m_selfSignedCheck->isChecked() != on) {
                QSignalBlocker b(m_selfSignedCheck);
                m_selfSignedCheck->setChecked(on);
            }
            CalibreConfigStore::saveConfig(m_cfg);
            if (m_client) m_client->setConfig(m_cfg);
            if (m_lnEngine) m_lnEngine->setAllowSelfSignedSsl(on);
        });

        cLay->addWidget(m_mirrorOskCheck);
        cLay->addWidget(m_autoSyncCheck);
        cLay->addWidget(m_autoExportEpubCheck);
        cLay->addWidget(m_autoUploadCalibreCheck);
        cLay->addLayout(uploadTargetRow);
        cLay->addWidget(m_settingsSslCheck);

        // Local Backup & Restore (upstream LNReader Backup/Restore!)
        auto *bakRow = new QHBoxLayout();
        bakRow->setSpacing(8);
        auto *exportBtn = new QPushButton(QStringLiteral("Export Backup JSON"), card);
        exportBtn->setMinimumHeight(44);
        connect(exportBtn, &QPushButton::clicked, this, [this]() { exportLocalBackup(); });
        auto *importBtn = new QPushButton(QStringLiteral("Restore Backup"), card);
        importBtn->setMinimumHeight(44);
        connect(importBtn, &QPushButton::clicked, this, [this]() { importLocalBackup(); });
        bakRow->addWidget(exportBtn, 1);
        bakRow->addWidget(importBtn, 1);
        cLay->addLayout(bakRow);

        m_backupStatusLabel = new QLabel(QStringLiteral("Backups save libraries, saved novels, progress & bookmarks locally."), card);
        m_backupStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_backupStatusLabel);
        cLay->addWidget(m_backupStatusLabel);

        m_settingsStatusLabel = new QLabel(card);
        m_settingsStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
        constrainLabel(m_settingsStatusLabel);
        cLay->addWidget(m_settingsStatusLabel);

        auto *bakActionRow = new QHBoxLayout();
        bakActionRow->setSpacing(8);
        auto *saveAllBtn = new QPushButton(QStringLiteral("💾 Save Settings"), card);
        saveAllBtn->setObjectName(QStringLiteral("PrimaryButton"));
        saveAllBtn->setMinimumHeight(42);
        connect(saveAllBtn, &QPushButton::clicked, this, [this]() {
            const bool ok = CalibreConfigStore::saveConfig(m_cfg);
            if (m_backupStatusLabel) {
                m_backupStatusLabel->setText(ok ? QStringLiteral("✓ All settings saved to config.json")
                                                : QStringLiteral("✗ Failed to write config.json"));
            }
        });
        auto *manageLibsBtn = new QPushButton(QStringLiteral("Manage Calibre && Libraries →"), card);
        manageLibsBtn->setMinimumHeight(42);
        connect(manageLibsBtn, &QPushButton::clicked, this, [this]() {
            openSettingsCategory(SettingsLibraries);
        });
        bakActionRow->addWidget(saveAllBtn, 1);
        bakActionRow->addWidget(manageLibsBtn, 1);
        cLay->addLayout(bakActionRow);

        lay->addWidget(card);
        lay->addStretch(1);
        scroll->setWidget(page);
        m_settingsPagesStack->addWidget(scroll);
    }

    connect(m_settingsNavList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= m_settingsPagesStack->count())
            return;
        m_settingsPagesStack->setCurrentIndex(row);
        if (row == SettingsSources) {
            refreshLnRepoCombo();
            const QString libId = currentLnLibraryId();
            const LibraryProfile *lib = m_cfg.findLibrary(libId);
            if (m_lnRepoPlugins.isEmpty() && lib && !lib->repoUrls.isEmpty() && m_lnEngine) {
                m_lnPluginStatusLabel->setText(QStringLiteral("Syncing plugin repository…"));
                setLoading(true);
                m_lnEngine->fetchRepository(libId, lib->repoUrls.first());
            } else {
                applyLnPluginFilter();
            }
            syncStageLibraryBrowser();
        } else if (row == SettingsLibraries) {
            refreshLibraryManagerList();
        } else if (row == SettingsTags) {
            refreshTagsUi();
        }
    });
    m_settingsNavList->setCurrentRow(SettingsSources);

    return tab;
}

QWidget *ReadDeckWindow::createSourcesSettingsPage(QWidget *parent) {
    auto *sub = new QWidget(parent);
    auto *sl = new QVBoxLayout(sub);
    sl->setContentsMargins(0, 0, 0, 0);
    sl->setSpacing(6);

    // Row 1: Filter + Persistent Language Filter + Alphabetical Sort + Collapsible Repos Toggle
    auto *filterRow = new QHBoxLayout();
    filterRow->setSpacing(6);

    m_lnPluginFilterEdit = new QLineEdit(sub);
    m_lnPluginFilterEdit->setPlaceholderText(QStringLiteral("Filter sources..."));
    m_lnPluginFilterEdit->setMinimumHeight(36);
    m_lnPluginFilterEdit->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    connect(m_lnPluginFilterEdit, &QLineEdit::textChanged, this, [this]() { applyLnPluginFilter(); });

    m_lnLangCombo = new QComboBox(sub);
    m_lnLangCombo->setMinimumHeight(36);
    m_lnLangCombo->setMinimumWidth(106);
    m_lnLangCombo->setMaximumWidth(134);
    m_lnLangCombo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_lnLangCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_lnLangCombo->setMinimumContentsLength(6);
    m_lnLangCombo->addItem(QStringLiteral("All Langs"), QString());
    connect(m_lnLangCombo, &QComboBox::currentIndexChanged, this, [this]() {
        const QString libId = currentLnLibraryId();
        if (auto *lib = m_cfg.findLibraryMut(libId)) {
            const QString lang = m_lnLangCombo->currentData().toString().trimmed();
            if (lib->preferredLang != lang) {
                lib->preferredLang = lang;
                CalibreConfigStore::saveConfig(m_cfg);
            }
        }
        applyLnPluginFilter();
    });

    m_lnSortBtn = new QPushButton(QStringLiteral("A–Z"), sub);
    m_lnSortBtn->setMinimumHeight(36);
    m_lnSortBtn->setMaximumWidth(86);
    connect(m_lnSortBtn, &QPushButton::clicked, this, [this]() {
        m_lnSortAlpha = !m_lnSortAlpha;
        m_lnSortBtn->setText(m_lnSortAlpha ? QStringLiteral("A–Z") : QStringLiteral("Installed ↑"));
        applyLnPluginFilter();
    });

    m_lnToggleReposBtn = new QPushButton(QStringLiteral("Repos ▾"), sub);
    m_lnToggleReposBtn->setCheckable(true);
    m_lnToggleReposBtn->setMinimumHeight(36);
    m_lnToggleReposBtn->setMinimumWidth(98);
    connect(m_lnToggleReposBtn, &QPushButton::toggled, this, [this](bool on) {
        if (m_lnReposCard)
            m_lnReposCard->setVisible(on);
    });

    filterRow->addWidget(m_lnPluginFilterEdit, 1);
    filterRow->addWidget(m_lnLangCombo);
    filterRow->addWidget(m_lnSortBtn);
    filterRow->addWidget(m_lnToggleReposBtn);
    sl->addLayout(filterRow);

    // Collapsible Repository URL Card
    m_lnReposCard = new QFrame(sub);
    m_lnReposCard->setObjectName(QStringLiteral("CardFrame"));
    auto *rLay = new QVBoxLayout(m_lnReposCard);
    rLay->setContentsMargins(10, 8, 10, 8);
    rLay->setSpacing(6);

    auto *addRepoRow = new QHBoxLayout();
    addRepoRow->setSpacing(6);
    m_lnRepoUrlEdit = new QLineEdit(m_lnReposCard);
    m_lnRepoUrlEdit->setPlaceholderText(QStringLiteral("Paste LNReader plugins.min.json URL..."));
    m_lnRepoUrlEdit->setMinimumHeight(38);
    auto addRepoAction = [this]() {
        const QString url = m_lnRepoUrlEdit->text().trimmed();
        QString libId = currentLnLibraryId();
        if (url.isEmpty())
            return;
        if (libId.isEmpty()) {
            LibraryProfile ln;
            ln.name = QStringLiteral("Light Novels");
            ln.type = LibraryType::LnReader;
            libId = addLibraryProfile(ln, false);
        }
        duoshared::DuoOskWatcher::hideOsk();
        if (auto *lib = m_cfg.findLibraryMut(libId)) {
            if (!lib->repoUrls.contains(url)) {
                lib->repoUrls.append(url);
                CalibreConfigStore::saveConfig(m_cfg);
            }
        }
        m_lnRepoUrlEdit->clear();
        refreshLnRepoCombo();
        m_lnPluginStatusLabel->setText(QStringLiteral("Syncing plugin repository…"));
        setLoading(true);
        m_lnEngine->fetchRepository(libId, url);
    };
    connect(m_lnRepoUrlEdit, &QLineEdit::returnPressed, this, addRepoAction);

    m_lnAddRepoBtn = new QPushButton(QStringLiteral("+ Add"), m_lnReposCard);
    m_lnAddRepoBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_lnAddRepoBtn->setMinimumHeight(38);
    connect(m_lnAddRepoBtn, &QPushButton::clicked, this, addRepoAction);
    addRepoRow->addWidget(m_lnRepoUrlEdit, 1);
    addRepoRow->addWidget(m_lnAddRepoBtn);
    rLay->addLayout(addRepoRow);

    auto *repoCtrlRow = new QHBoxLayout();
    repoCtrlRow->setSpacing(6);
    m_lnRepoCombo = new QComboBox(m_lnReposCard);
    m_lnRepoCombo->setMinimumHeight(38);
    constrainComboBox(m_lnRepoCombo, 8);

    m_lnRefreshRepoBtn = new QPushButton(QStringLiteral("↻ Sync"), m_lnReposCard);
    m_lnRefreshRepoBtn->setMinimumHeight(38);
    connect(m_lnRefreshRepoBtn, &QPushButton::clicked, this, [this]() {
        const QString libId = currentLnLibraryId();
        const QString url = m_lnRepoCombo->currentData().toString().trimmed();
        const QString effUrl = url.isEmpty() ? m_lnRepoCombo->currentText().trimmed() : url;
        if (libId.isEmpty() || effUrl.isEmpty())
            return;
        m_lnPluginStatusLabel->setText(QStringLiteral("Refreshing plugins.min.json…"));
        setLoading(true);
        m_lnEngine->fetchRepository(libId, effUrl);
    });

    m_lnRemoveRepoBtn = new QPushButton(QStringLiteral("Remove"), m_lnReposCard);
    m_lnRemoveRepoBtn->setObjectName(QStringLiteral("DangerButton"));
    m_lnRemoveRepoBtn->setMinimumHeight(38);
    connect(m_lnRemoveRepoBtn, &QPushButton::clicked, this, [this]() {
        const QString libId = currentLnLibraryId();
        const QString url = m_lnRepoCombo->currentData().toString().trimmed();
        const QString effUrl = url.isEmpty() ? m_lnRepoCombo->currentText().trimmed() : url;
        if (auto *lib = m_cfg.findLibraryMut(libId)) {
            lib->repoUrls.removeAll(effUrl);
            CalibreConfigStore::saveConfig(m_cfg);
            refreshLnRepoCombo();
        }
    });

    repoCtrlRow->addWidget(m_lnRepoCombo, 1);
    repoCtrlRow->addWidget(m_lnRefreshRepoBtn);
    repoCtrlRow->addWidget(m_lnRemoveRepoBtn);
    rLay->addLayout(repoCtrlRow);
    sl->addWidget(m_lnReposCard);

    // Selected Source Touch Action Card
    m_lnPluginDetailCard = new QFrame(sub);
    m_lnPluginDetailCard->setObjectName(QStringLiteral("CardFrame"));
    auto *dLay = new QVBoxLayout(m_lnPluginDetailCard);
    dLay->setContentsMargins(10, 8, 10, 8);
    dLay->setSpacing(6);

    m_lnPluginDetailTitle = new QLabel(QStringLiteral("Select a source on the top screen"), m_lnPluginDetailCard);
    m_lnPluginDetailTitle->setObjectName(QStringLiteral("SectionHeading"));
    constrainLabel(m_lnPluginDetailTitle);

    m_lnPluginDetailMeta = new QLabel(
        QStringLiteral("Tap a source on the top screen to inspect it, or double-tap any source to install / browse."),
        m_lnPluginDetailCard);
    m_lnPluginDetailMeta->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_lnPluginDetailMeta);

    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(6);

    m_lnInstallPluginBtn = new QPushButton(QStringLiteral("Install Source"), m_lnPluginDetailCard);
    m_lnInstallPluginBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_lnInstallPluginBtn->setMinimumHeight(40);
    m_lnInstallPluginBtn->setEnabled(false);
    connect(m_lnInstallPluginBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_lnPluginsList->currentRow();
        const QString libId = currentLnLibraryId();
        if (row < 0 || row >= m_lnFilteredRepoPlugins.size() || libId.isEmpty())
            return;
        const auto meta = m_lnFilteredRepoPlugins.at(row);
        m_lnPluginStatusLabel->setText(QStringLiteral("Downloading & verifying %1 in QuickJS…").arg(meta.name));
        setLoading(true);
        m_lnEngine->installPlugin(libId, meta);
    });

    m_lnBrowseThisPluginBtn = new QPushButton(QStringLiteral("Browse →"), m_lnPluginDetailCard);
    m_lnBrowseThisPluginBtn->setMinimumHeight(40);
    m_lnBrowseThisPluginBtn->setEnabled(false);
    m_lnBrowseThisPluginBtn->hide();
    connect(m_lnBrowseThisPluginBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_lnPluginsList->currentRow();
        if (row < 0 || row >= m_lnFilteredRepoPlugins.size())
            return;
        const auto &p = m_lnFilteredRepoPlugins.at(row);
        if (!p.installed)
            return;
        switchTab(TabDiscover);
        selectDiscoverSource(p.id, true);
    });

    m_lnUninstallPluginBtn = new QPushButton(QStringLiteral("Uninstall"), m_lnPluginDetailCard);
    m_lnUninstallPluginBtn->setObjectName(QStringLiteral("DangerButton"));
    m_lnUninstallPluginBtn->setMinimumHeight(40);
    m_lnUninstallPluginBtn->setEnabled(false);
    m_lnUninstallPluginBtn->hide();
    connect(m_lnUninstallPluginBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_lnPluginsList->currentRow();
        const QString libId = currentLnLibraryId();
        if (row < 0 || row >= m_lnFilteredRepoPlugins.size() || libId.isEmpty())
            return;
        m_lnEngine->uninstallPlugin(libId, m_lnFilteredRepoPlugins.at(row).id);
    });

    actRow->addWidget(m_lnInstallPluginBtn, 2);
    actRow->addWidget(m_lnBrowseThisPluginBtn, 2);
    actRow->addWidget(m_lnUninstallPluginBtn, 1);

    dLay->addWidget(m_lnPluginDetailTitle);
    dLay->addWidget(m_lnPluginDetailMeta);
    dLay->addLayout(actRow);
    sl->addWidget(m_lnPluginDetailCard);

    // Local list (hidden in dual-screen mode since DSI-1 shows full-screen catalog!)
    m_lnPluginsList = new QListWidget(sub);
    constrainListWidget(m_lnPluginsList);
    duoshared::attachAlphabetFastScroll(
        m_lnPluginsList, QColor(duoshared::appBrand(duoshared::AppId::DuoRead).accentHex), 8);
    connect(m_lnPluginsList, &QListWidget::currentRowChanged, this, [this](int row) {
        updateSelectedLnPluginCard(row);
        if (m_lastDualScreen && m_stage && row >= 0)
            m_stage->setBrowserSelectedRow(row);
    });
    connect(m_lnPluginsList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (item)
            activateLnPluginRow(m_lnPluginsList->row(item));
    });
    sl->addWidget(m_lnPluginsList, 1);

    m_lnPluginStatusLabel = new QLabel(
        QStringLiteral("No plugins are pre-installed. Tap Repos above to add a plugins.min.json URL."), sub);
    m_lnPluginStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_lnPluginStatusLabel);
    sl->addWidget(m_lnPluginStatusLabel);
    sl->addStretch(0);

    return sub;
}

QWidget *ReadDeckWindow::createLibrariesSettingsPage(QWidget *parent) {
    auto *scroll = new QScrollArea(parent);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    duoshared::enableTouchScroll(scroll);

    auto *pane = new QWidget(scroll);
    pane->setObjectName(QStringLiteral("ScrollContent"));
    pane->setStyleSheet(QStringLiteral(
        "QPushButton { min-height: 32px; padding: 3px 10px; font-size: 13px; }"
        "QLineEdit, QComboBox { min-height: 30px; max-height: 34px; padding: 2px 8px; font-size: 13px; }"));
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(4, 2, 4, 4);
    lay->setSpacing(5);

    auto *hdr = new QLabel(QStringLiteral("Your Libraries (tap a library to edit below, or + New Library)"), pane);
    hdr->setObjectName(QStringLiteral("SectionHeading"));
    constrainLabel(hdr);
    lay->addWidget(hdr);

    m_libManagerList = new QListWidget(pane);
    m_libManagerList->setMinimumHeight(74);
    m_libManagerList->setMaximumHeight(88);
    constrainListWidget(m_libManagerList);
    connect(m_libManagerList, &QListWidget::currentRowChanged, this, [this](int row) {
        populateLibraryEditForm(row);
    });
    lay->addWidget(m_libManagerList);

    auto *actRow = new QHBoxLayout();
    actRow->setSpacing(6);
    m_setActiveLibBtn = new QPushButton(QStringLiteral("Open Selected"), pane);
    m_setActiveLibBtn->setMinimumHeight(34);
    connect(m_setActiveLibBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_libManagerList->currentRow();
        if (row >= 0 && row < m_cfg.libraries.size()) {
            selectLibraryProfile(m_cfg.libraries.at(row).id);
            switchTab(TabLibrary);
        }
    });

    m_newLibModeBtn = new QPushButton(QStringLiteral("+ New Library"), pane);
    m_newLibModeBtn->setMinimumHeight(34);
    connect(m_newLibModeBtn, &QPushButton::clicked, this, &ReadDeckWindow::enterNewLibraryMode);

    m_deleteLibBtn = new QPushButton(QStringLiteral("Delete"), pane);
    m_deleteLibBtn->setObjectName(QStringLiteral("DangerButton"));
    m_deleteLibBtn->setMinimumHeight(34);
    connect(m_deleteLibBtn, &QPushButton::clicked, this, [this]() {
        const int row = m_libManagerList->currentRow();
        if (row >= 0 && row < m_cfg.libraries.size()) {
            const QString removedName = m_cfg.libraries.at(row).name;
            removeLibraryProfile(m_cfg.libraries.at(row).id);
            refreshLibraryManagerList();
            m_libManagerStatusLabel->setText(QStringLiteral("Deleted library \"%1\".").arg(removedName));
        }
    });
    actRow->addWidget(m_setActiveLibBtn, 2);
    actRow->addWidget(m_newLibModeBtn, 2);
    actRow->addWidget(m_deleteLibBtn, 1);
    lay->addLayout(actRow);

    m_libManagerStatusLabel = new QLabel(QStringLiteral("Edit the selected library below and tap Save Changes, or tap + New Library."), pane);
    m_libManagerStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_libManagerStatusLabel);
    lay->addWidget(m_libManagerStatusLabel);

    auto *formCard = new QFrame(pane);
    formCard->setObjectName(QStringLiteral("CardFrame"));
    auto *grid = new QGridLayout(formCard);
    grid->setContentsMargins(10, 6, 10, 8);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(5);

    m_libFormHeadingLabel = new QLabel(QStringLiteral("Edit Selected Library"), formCard);
    m_libFormHeadingLabel->setObjectName(QStringLiteral("AccentText"));
    constrainLabel(m_libFormHeadingLabel);

    m_newLibNameEdit = new QLineEdit(formCard);
    m_newLibNameEdit->setPlaceholderText(QStringLiteral("Library Name (e.g. LNs, Home Calibre, Local EPUBs)"));
    m_newLibNameEdit->setFixedHeight(32);

    m_newLibTypeCombo = new QComboBox(formCard);
    m_newLibTypeCombo->addItem(QStringLiteral("Calibre-Web OPDS Server"), QStringLiteral("calibre"));
    m_newLibTypeCombo->addItem(QStringLiteral("LNReader Plugins (plugins.min.json)"), QStringLiteral("lnreader"));
    m_newLibTypeCombo->addItem(QStringLiteral("Local EPUB Folder"), QStringLiteral("local"));
    m_newLibTypeCombo->setFixedHeight(32);
    constrainComboBox(m_newLibTypeCombo, 10);

    m_newLibUrlEdit = new QLineEdit(formCard);
    m_newLibUrlEdit->setPlaceholderText(QStringLiteral("http://calibre.local:8083"));
    m_newLibUrlEdit->setFixedHeight(32);

    m_newLibUserEdit = new QLineEdit(formCard);
    m_newLibUserEdit->setPlaceholderText(QStringLiteral("Calibre Username (optional)"));
    m_newLibUserEdit->setFixedHeight(32);

    m_newLibPassEdit = new QLineEdit(formCard);
    m_newLibPassEdit->setPlaceholderText(QStringLiteral("Calibre Password (optional)"));
    m_newLibPassEdit->setEchoMode(QLineEdit::Password);
    m_newLibPassEdit->setFixedHeight(32);

    connect(m_newLibTypeCombo, &QComboBox::currentIndexChanged, this, [this]() {
        const auto t = parseLibraryType(m_newLibTypeCombo->currentData().toString());
        if (t == LibraryType::CalibreOpds) {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("http://calibre.local:8083"));
            m_newLibUserEdit->show();
            m_newLibPassEdit->show();
            if (m_testLibServerBtn) m_testLibServerBtn->show();
        } else if (t == LibraryType::LnReader) {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("Optional plugins.min.json URL (managed in Sources & Repos)"));
            m_newLibUserEdit->hide();
            m_newLibPassEdit->hide();
            if (m_testLibServerBtn) m_testLibServerBtn->hide();
        } else {
            m_newLibUrlEdit->setPlaceholderText(QStringLiteral("Folder path (default: ~/DuoLibrary/Books)"));
            m_newLibUserEdit->hide();
            m_newLibPassEdit->hide();
            if (m_testLibServerBtn) m_testLibServerBtn->hide();
        }
    });

    m_testLibServerBtn = new QPushButton(QStringLiteral("Test Server"), formCard);
    m_testLibServerBtn->setMinimumHeight(40);
    connect(m_testLibServerBtn, &QPushButton::clicked, this, [this]() {
        const QString url = m_newLibUrlEdit->text().trimmed();
        if (url.isEmpty()) {
            m_libManagerStatusLabel->setText(QStringLiteral("Enter a Calibre-Web URL first (e.g. http://calibre.local:8083)."));
            return;
        }
        m_libManagerStatusLabel->setText(QStringLiteral("Probing Calibre-Web server %1…").arg(url));
        m_testLibServerBtn->setEnabled(false);
        if (m_client)
            m_client->probeServer(url);
    });

    m_saveLibChangesBtn = new QPushButton(QStringLiteral("💾 Save Changes"), formCard);
    m_saveLibChangesBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_saveLibChangesBtn->setMinimumHeight(40);
    connect(m_saveLibChangesBtn, &QPushButton::clicked, this, [this]() {
        if (m_editingLibraryId.isEmpty())
            return;
        LibraryProfile *lib = m_cfg.findLibraryMut(m_editingLibraryId);
        if (!lib)
            return;
        duoshared::DuoOskWatcher::hideOsk();
        const QString name = m_newLibNameEdit->text().trimmed();
        const auto type = parseLibraryType(m_newLibTypeCombo->currentData().toString());
        const QString urlOrDir = m_newLibUrlEdit->text().trimmed();
        if (type == LibraryType::CalibreOpds && urlOrDir.isEmpty()) {
            m_libManagerStatusLabel->setText(QStringLiteral("Please enter a Calibre-Web URL before saving."));
            return;
        }
        lib->name = name.isEmpty() ? libraryTypeLabel(type) : name;
        lib->type = type;
        if (type == LibraryType::CalibreOpds) {
            lib->serverUrl = urlOrDir;
            lib->username = m_newLibUserEdit->text().trimmed();
            lib->password = m_newLibPassEdit->text();
            lib->allowSelfSignedSsl = m_cfg.allowSelfSignedSsl;
        } else if (type == LibraryType::LnReader) {
            if (!urlOrDir.isEmpty() && !lib->repoUrls.contains(urlOrDir))
                lib->repoUrls.prepend(urlOrDir);
        } else {
            lib->localDir = urlOrDir;
        }
        const QString savedName = lib->name;
        const bool isActive = (lib->id == m_cfg.activeLibraryId);
        const bool savedOk = CalibreConfigStore::saveConfig(m_cfg);
        rebuildLibrarySwitcherBar();
        updateLibraryHeaderLabel();
        refreshLibraryManagerList();
        if (isActive)
            activateCurrentLibraryView();
        m_libManagerStatusLabel->setText(
            savedOk ? QStringLiteral("✓ Saved changes to \"%1\" (persisted to config.json).").arg(savedName)
                    : QStringLiteral("✗ Failed to save config.json"));
    });

    m_addLibConfirmBtn = new QPushButton(QStringLiteral("+ Create Library"), formCard);
    m_addLibConfirmBtn->setObjectName(QStringLiteral("PrimaryButton"));
    m_addLibConfirmBtn->setMinimumHeight(40);
    m_addLibConfirmBtn->hide();
    connect(m_addLibConfirmBtn, &QPushButton::clicked, this, [this]() {
        duoshared::DuoOskWatcher::hideOsk();
        const QString name = m_newLibNameEdit->text().trimmed();
        const auto type = parseLibraryType(m_newLibTypeCombo->currentData().toString());
        LibraryProfile p;
        p.name = name.isEmpty() ? libraryTypeLabel(type) : name;
        p.id = makeLibraryId(p.name);
        p.type = type;
        const QString urlOrDir = m_newLibUrlEdit->text().trimmed();
        if (type == LibraryType::CalibreOpds) {
            if (urlOrDir.isEmpty()) {
                m_libManagerStatusLabel->setText(QStringLiteral("Please enter a Calibre-Web URL."));
                return;
            }
            p.serverUrl = urlOrDir;
            p.username = m_newLibUserEdit->text().trimmed();
            p.password = m_newLibPassEdit->text();
            p.allowSelfSignedSsl = m_cfg.allowSelfSignedSsl;
        } else if (type == LibraryType::LnReader) {
            if (!urlOrDir.isEmpty())
                p.repoUrls.append(urlOrDir);
        } else {
            p.localDir = urlOrDir;
        }
        addLibraryProfile(p, true);
        refreshLibraryManagerList();
        m_libManagerStatusLabel->setText(QStringLiteral("✓ Created & saved library \"%1\".").arg(p.name));
    });

    auto *createBtns = new QHBoxLayout();
    createBtns->setSpacing(8);
    createBtns->addWidget(m_testLibServerBtn, 1);
    createBtns->addWidget(m_saveLibChangesBtn, 2);
    createBtns->addWidget(m_addLibConfirmBtn, 2);

    grid->addWidget(m_libFormHeadingLabel, 0, 0, 1, 2);
    grid->addWidget(new QLabel(QStringLiteral("Name"), formCard), 1, 0);
    grid->addWidget(m_newLibNameEdit, 1, 1);
    grid->addWidget(new QLabel(QStringLiteral("Type"), formCard), 2, 0);
    grid->addWidget(m_newLibTypeCombo, 2, 1);
    grid->addWidget(new QLabel(QStringLiteral("URL / Path"), formCard), 3, 0);
    grid->addWidget(m_newLibUrlEdit, 3, 1);
    grid->addWidget(m_newLibUserEdit, 4, 0, 1, 2);
    grid->addWidget(m_newLibPassEdit, 5, 0, 1, 2);
    grid->addLayout(createBtns, 6, 0, 1, 2);
    lay->addWidget(formCard);
    lay->addStretch(1);

    scroll->setWidget(pane);
    return scroll;
}

QWidget *ReadDeckWindow::createTagsSettingsPage(QWidget *parent) {
    auto *pane = new QWidget(parent);
    auto *lay = new QVBoxLayout(pane);
    lay->setContentsMargins(4, 2, 4, 2);
    lay->setSpacing(6);

    auto *hdr = new QLabel(QStringLiteral("Custom Novel Tags (long-press any novel in Discover or Library to tag)"), pane);
    hdr->setObjectName(QStringLiteral("SectionHeading"));
    constrainLabel(hdr);
    lay->addWidget(hdr);

    auto *addRow = new QHBoxLayout();
    addRow->setSpacing(6);
    m_newTagEdit = new QLineEdit(pane);
    m_newTagEdit->setPlaceholderText(QStringLiteral("New tag name (e.g. Must Read, Isekai, Finished)..."));
    m_newTagEdit->setMinimumHeight(38);
    auto doAddTag = [this]() {
        const QString name = m_newTagEdit->text().trimmed();
        if (name.isEmpty())
            return;
        duoshared::DuoOskWatcher::hideOsk();
        if (addCustomTag(name)) {
            m_newTagEdit->clear();
            if (m_tagsStatusLabel)
                m_tagsStatusLabel->setText(QStringLiteral("Created tag \"%1\". Long-press any novel to apply it.").arg(name));
        } else if (m_tagsStatusLabel) {
            m_tagsStatusLabel->setText(QStringLiteral("Tag \"%1\" already exists.").arg(name));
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
                m_tagsStatusLabel->setText(QStringLiteral("The built-in \"Favorite\" tag cannot be deleted."));
            return;
        }
        if (removeCustomTag(tag) && m_tagsStatusLabel)
            m_tagsStatusLabel->setText(QStringLiteral("Deleted tag \"%1\".").arg(tag));
    });

    m_resetTagsBtn = new QPushButton(QStringLiteral("Restore Defaults"), pane);
    m_resetTagsBtn->setMinimumHeight(40);
    connect(m_resetTagsBtn, &QPushButton::clicked, this, [this]() {
        for (const QString &defTag : CalibreConfig::defaultCustomTags()) {
            if (!m_cfg.customTags.contains(defTag, Qt::CaseInsensitive))
                m_cfg.customTags.append(defTag);
        }
        CalibreConfigStore::saveConfig(m_cfg);
        refreshTagsUi();
        if (m_tagsStatusLabel)
            m_tagsStatusLabel->setText(QStringLiteral("Restored default tags."));
    });
    actRow->addWidget(m_deleteTagBtn, 1);
    actRow->addWidget(m_resetTagsBtn, 1);
    lay->addLayout(actRow);

    m_tagsStatusLabel = new QLabel(
        QStringLiteral("Tagging a novel in Discover automatically saves it with its source & timestamp."), pane);
    m_tagsStatusLabel->setObjectName(QStringLiteral("SecondaryText"));
    constrainLabel(m_tagsStatusLabel);
    lay->addWidget(m_tagsStatusLabel);

    return pane;
}

bool ReadDeckWindow::addCustomTag(const QString &tagName) {
    const QString trimmed = tagName.trimmed();
    if (trimmed.isEmpty() || m_cfg.customTags.contains(trimmed, Qt::CaseInsensitive))
        return false;
    m_cfg.customTags.append(trimmed);
    CalibreConfigStore::saveConfig(m_cfg);
    refreshTagsUi();
    return true;
}

bool ReadDeckWindow::removeCustomTag(const QString &tagName) {
    const QString trimmed = tagName.trimmed();
    if (trimmed.isEmpty() || trimmed.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0)
        return false;
    for (int i = 0; i < m_cfg.customTags.size(); ++i) {
        if (m_cfg.customTags.at(i).compare(trimmed, Qt::CaseInsensitive) == 0) {
            m_cfg.customTags.removeAt(i);
            CalibreConfigStore::saveConfig(m_cfg);
            if (m_lnSavedTagFilter.compare(trimmed, Qt::CaseInsensitive) == 0)
                m_lnSavedTagFilter.clear();
            refreshTagsUi();
            applyLnSavedFilterAndSort();
            return true;
        }
    }
    return false;
}

void ReadDeckWindow::refreshTagsUi() {
    if (m_cfg.customTags.isEmpty())
        m_cfg.customTags = CalibreConfig::defaultCustomTags();

    // Update Settings -> Tags list with live novel counts
    if (m_tagsManagerList) {
        const int prevRow = m_tagsManagerList->currentRow();
        m_tagsManagerList->clear();
        for (const QString &tag : m_cfg.customTags) {
            int count = 0;
            for (const auto &n : m_lnAllSavedNovels) {
                if (n.hasTag(tag) || (tag.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0 && n.favorite))
                    ++count;
            }
            const QString label = QStringLiteral("🏷  %1  ·  %2 %3")
                                      .arg(tag)
                                      .arg(count)
                                      .arg(count == 1 ? QStringLiteral("novel") : QStringLiteral("novels"));
            auto *it = new QListWidgetItem(label, m_tagsManagerList);
            it->setSizeHint(QSize(0, 42));
        }
        if (m_tagsManagerList->count() > 0)
            m_tagsManagerList->setCurrentRow(std::clamp(prevRow, 0, m_tagsManagerList->count() - 1));
    }

    // Sync My Novels Tag Filter dropdown cleanly
    if (m_lnTagFilterCombo) {
        QSignalBlocker block(m_lnTagFilterCombo);
        m_lnTagFilterCombo->clear();
        m_lnTagFilterCombo->addItem(QStringLiteral("All Tags"), QString());
        int selIdx = 0;
        for (int i = 0; i < m_cfg.customTags.size(); ++i) {
            const QString &t = m_cfg.customTags.at(i);
            m_lnTagFilterCombo->addItem(QStringLiteral("🏷 ") + t, t);
            if (!m_lnSavedTagFilter.isEmpty() && t.compare(m_lnSavedTagFilter, Qt::CaseInsensitive) == 0)
                selIdx = i + 1;
        }
        m_lnTagFilterCombo->setCurrentIndex(selIdx);
    }
}

void ReadDeckWindow::toggleLnNovelTag(const LnNovel &novel, const QString &tagName) {
    const QString tag = tagName.trimmed();
    QString libId = novel.libraryId.isEmpty() ? currentLnLibraryId() : novel.libraryId;
    if (tag.isEmpty() || libId.isEmpty() || novel.pluginId.isEmpty() || novel.path.isEmpty())
        return;

    const QString key = novel.uniqueKey();
    LnNovel target = novel;
    target.libraryId = libId;
    for (const auto &sv : m_lnAllSavedNovels) {
        if (sv.uniqueKey() == key) {
            target = sv;
            break;
        }
    }
    target.inLibrary = true;
    if (target.pluginName.isEmpty())
        target.pluginName = novel.pluginName;

    bool removed = false;
    for (int i = 0; i < target.tags.size(); ++i) {
        if (target.tags.at(i).compare(tag, Qt::CaseInsensitive) == 0) {
            const QString exact = target.tags.at(i);
            target.tags.removeAt(i);
            target.tagTimestamps.remove(exact);
            removed = true;
            break;
        }
    }
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (!removed) {
        target.tags.append(tag);
        target.tagTimestamps.insert(tag, nowMs);
    }
    if (tag.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0)
        target.favorite = !removed;

    CalibreConfigStore::saveLnNovel(target);

    // Sync in-memory Discover results & active detail novel
    for (int i = 0; i < m_discoverNovels.size(); ++i) {
        if (m_discoverNovels.at(i).uniqueKey() == key) {
            m_discoverNovels[i].inLibrary = true;
            m_discoverNovels[i].favorite = target.favorite;
            m_discoverNovels[i].tags = target.tags;
            m_discoverNovels[i].tagTimestamps = target.tagTimestamps;
            const QString line = formatLnNovelLine(m_discoverNovels[i], m_discoverSourceId.isEmpty());
            if (i < m_discoverList->count())
                m_discoverList->item(i)->setText(line);
            if (m_stage && m_lastDualScreen && m_tabStack && m_tabStack->currentIndex() == TabDiscover)
                m_stage->updateBrowserItemText(i, line);
        }
    }
    if (m_lnActiveNovel.uniqueKey() == key) {
        m_lnActiveNovel.inLibrary = true;
        m_lnActiveNovel.favorite = target.favorite;
        m_lnActiveNovel.tags = target.tags;
        m_lnActiveNovel.tagTimestamps = target.tagTimestamps;
        populateLnNovelDetailUi();
    }

    // Refresh saved list in background (only sync stage if currently on Library tab!)
    m_lnAllSavedNovels = CalibreConfigStore::loadLnNovels(libId);
    refreshTagsUi();
    if (m_tabStack && m_tabStack->currentIndex() == TabLibrary) {
        applyLnSavedFilterAndSort();
    } else if (m_tabStack && m_tabStack->currentIndex() == TabDiscover) {
        if (m_discoverList)
            updateDiscoverPreviewCard(m_discoverList->currentRow());
    }

    const QString statusMsg = removed
                                  ? QStringLiteral("Removed tag \"%1\" from \"%2\".").arg(tag, target.displayTitle())
                                  : QStringLiteral("🏷 Tagged \"%1\" as \"%2\" (saved from %3).")
                                        .arg(target.displayTitle(), tag,
                                             target.pluginName.isEmpty() ? target.pluginId : target.pluginName);
    if (m_lnSavedStatusLabel)
        m_lnSavedStatusLabel->setText(statusMsg);
    if (m_discoverStatusLabel && m_tabStack && m_tabStack->currentIndex() == TabDiscover)
        m_discoverStatusLabel->setText(statusMsg);
}

// ---------------------------------------------------------------------------
// Multi-Library Profile Management
// ---------------------------------------------------------------------------

QString ReadDeckWindow::addLibraryProfile(const LibraryProfile &profile, bool activate) {
    LibraryProfile p = profile;
    if (p.id.isEmpty())
        p.id = makeLibraryId(p.name.isEmpty() ? libraryTypeLabel(p.type) : p.name);
    if (p.name.isEmpty())
        p.name = libraryTypeLabel(p.type);
    m_cfg.libraries.append(p);
    if (activate || m_cfg.activeLibraryId.isEmpty())
        m_cfg.activeLibraryId = p.id;
    if (p.type == LibraryType::CalibreOpds && m_cfg.serverUrl.isEmpty()) {
        m_cfg.serverUrl = p.serverUrl;
        m_cfg.username = p.username;
        m_cfg.password = p.password;
        m_cfg.allowSelfSignedSsl = p.allowSelfSignedSsl;
    }
    CalibreConfigStore::saveConfig(m_cfg);
    rebuildLibrarySwitcherBar();
    refreshLibraryManagerList();
    updateSettingsLabels();
    if (activate)
        activateCurrentLibraryView();
    return p.id;
}

bool ReadDeckWindow::removeLibraryProfile(const QString &libraryId) {
    for (int i = 0; i < m_cfg.libraries.size(); ++i) {
        if (m_cfg.libraries.at(i).id == libraryId) {
            m_cfg.libraries.removeAt(i);
            if (m_cfg.activeLibraryId == libraryId)
                m_cfg.activeLibraryId = m_cfg.libraries.isEmpty() ? QString() : m_cfg.libraries.first().id;
            CalibreConfigStore::saveConfig(m_cfg);
            rebuildLibrarySwitcherBar();
            refreshLibraryManagerList();
            updateSettingsLabels();
            activateCurrentLibraryView();
            return true;
        }
    }
    return false;
}

void ReadDeckWindow::selectLibraryProfile(const QString &libraryId) {
    if (!m_cfg.findLibrary(libraryId))
        return;
    m_cfg.activeLibraryId = libraryId;
    CalibreConfigStore::saveConfig(m_cfg);
    rebuildLibrarySwitcherBar();
    refreshLibraryManagerList();
    activateCurrentLibraryView();
}

void ReadDeckWindow::rebuildLibrarySwitcherBar() {
    updateLibraryHeaderLabel();
    if (!m_libraryBarLay || !m_libraryBarWrap)
        return;
    while (QLayoutItem *item = m_libraryBarLay->takeAt(0)) {
        if (QWidget *w = item->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete item;
    }
    m_libraryTabButtons.clear();

    // Hide redundant switcher strip when user only has 1 library (saves 44px vertical space!)
    if (m_cfg.libraries.size() <= 1) {
        m_libraryBarWrap->hide();
        return;
    }

    for (const auto &lib : m_cfg.libraries) {
        const QString badge = (lib.type == LibraryType::LnReader)
                                  ? QStringLiteral("📖 ")
                                  : ((lib.type == LibraryType::LocalEpubs) ? QStringLiteral("📁 ") : QStringLiteral("📚 "));
        auto *btn = new QPushButton(badge + lib.name, m_libraryBarWrap);
        btn->setCheckable(true);
        btn->setMinimumHeight(36);
        btn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        btn->setChecked(lib.id == m_cfg.activeLibraryId);
        const QString libId = lib.id;
        connect(btn, &QPushButton::clicked, this, [this, libId]() {
            selectLibraryProfile(libId);
        });
        m_libraryBarLay->addWidget(btn, 1);
        m_libraryTabButtons.append(btn);
    }
    m_libraryBarWrap->show();
}

void ReadDeckWindow::refreshLibraryManagerList() {
    if (!m_libManagerList)
        return;
    {
        QSignalBlocker blk(m_libManagerList);
        m_libManagerList->clear();
        int activeRow = 0;
        for (int i = 0; i < m_cfg.libraries.size(); ++i) {
            const auto &lib = m_cfg.libraries.at(i);
            const bool isActive = (lib.id == m_cfg.activeLibraryId);
            if (isActive)
                activeRow = i;
            QString desc = libraryTypeLabel(lib.type);
            if (lib.type == LibraryType::CalibreOpds)
                desc += QStringLiteral(" · ") + lib.serverUrl;
            else if (lib.type == LibraryType::LnReader)
                desc += QStringLiteral(" · %1 repos · %2 plugins")
                            .arg(lib.repoUrls.size())
                            .arg(CalibreConfigStore::loadInstalledPlugins(lib.id).size());
            else
                desc += QStringLiteral(" · ") + (lib.localDir.isEmpty() ? CalibreConfigStore::offlineBooksDir() : lib.localDir);
            const QString activeTag = isActive ? QStringLiteral(" [Active]") : QString();
            auto *it = new QListWidgetItem(QStringLiteral("%1%2  ·  %3").arg(lib.name, activeTag, desc), m_libManagerList);
            it->setSizeHint(QSize(0, 44));
        }
        if (m_libManagerList->count() > 0)
            m_libManagerList->setCurrentRow(activeRow);
    }
    if (m_libManagerList->count() > 0)
        populateLibraryEditForm(m_libManagerList->currentRow());
    else
        enterNewLibraryMode();
    if (m_setActiveLibBtn)
        m_setActiveLibBtn->setEnabled(m_libManagerList->count() > 0);
    if (m_deleteLibBtn)
        m_deleteLibBtn->setEnabled(m_libManagerList->count() > 0);
    refreshUploadCalibreCombo();
}

void ReadDeckWindow::populateLibraryEditForm(int row) {
    if (row < 0 || row >= m_cfg.libraries.size()) {
        enterNewLibraryMode();
        return;
    }
    const auto &lib = m_cfg.libraries.at(row);
    m_editingLibraryId = lib.id;
    if (m_libFormHeadingLabel)
        m_libFormHeadingLabel->setText(QStringLiteral("Edit Selected Library: %1").arg(lib.name));
    if (m_newLibNameEdit)
        m_newLibNameEdit->setText(lib.name);
    if (m_newLibTypeCombo) {
        const QString key = libraryTypeKey(lib.type);
        const int idx = m_newLibTypeCombo->findData(key);
        if (idx >= 0)
            m_newLibTypeCombo->setCurrentIndex(idx);
    }
    const bool isCal = (lib.type == LibraryType::CalibreOpds);
    if (m_newLibUrlEdit) {
        if (isCal)
            m_newLibUrlEdit->setText(lib.serverUrl);
        else if (lib.type == LibraryType::LnReader)
            m_newLibUrlEdit->setText(lib.repoUrls.isEmpty() ? QString() : lib.repoUrls.first());
        else
            m_newLibUrlEdit->setText(lib.localDir.isEmpty() ? CalibreConfigStore::offlineBooksDir() : lib.localDir);
    }
    if (m_newLibUserEdit) {
        m_newLibUserEdit->setText(isCal ? lib.username : QString());
        m_newLibUserEdit->setVisible(isCal);
    }
    if (m_newLibPassEdit) {
        m_newLibPassEdit->setText(isCal ? lib.password : QString());
        m_newLibPassEdit->setVisible(isCal);
    }
    if (m_testLibServerBtn)
        m_testLibServerBtn->setVisible(isCal);
    if (m_saveLibChangesBtn)
        m_saveLibChangesBtn->show();
    if (m_addLibConfirmBtn)
        m_addLibConfirmBtn->hide();
}

void ReadDeckWindow::enterNewLibraryMode() {
    m_editingLibraryId.clear();
    if (m_libFormHeadingLabel)
        m_libFormHeadingLabel->setText(QStringLiteral("Create New Library"));
    if (m_newLibNameEdit)
        m_newLibNameEdit->clear();
    if (m_newLibTypeCombo)
        m_newLibTypeCombo->setCurrentIndex(0); // Calibre-Web OPDS Server (or switch to LNReader / Local)
    if (m_newLibUrlEdit)
        m_newLibUrlEdit->clear();
    if (m_newLibUserEdit) {
        m_newLibUserEdit->clear();
        m_newLibUserEdit->show();
    }
    if (m_newLibPassEdit) {
        m_newLibPassEdit->clear();
        m_newLibPassEdit->show();
    }
    if (m_testLibServerBtn)
        m_testLibServerBtn->show();
    if (m_saveLibChangesBtn)
        m_saveLibChangesBtn->hide();
    if (m_addLibConfirmBtn)
        m_addLibConfirmBtn->show();
    if (m_libManagerStatusLabel)
        m_libManagerStatusLabel->setText(QStringLiteral("Fill in details below and tap + Create Library."));
}

int ReadDeckWindow::expectedLibraryModeIndex() const {
    const LibraryProfile *lib = m_cfg.activeLibrary();
    if (!lib)
        return 0;
    if (lib->type == LibraryType::LnReader)
        return 1;
    if (lib->type == LibraryType::LocalEpubs)
        return 2;
    return 0;
}

void ReadDeckWindow::activateCurrentLibraryView() {
    const LibraryProfile *lib = m_cfg.activeLibrary();
    if (!lib) {
        m_activatedLibraryId.clear();
        m_libraryModeStack->setCurrentIndex(0);
        return;
    }

    if (lib->type == LibraryType::CalibreOpds) {
        m_libraryModeStack->setCurrentIndex(0);
        if (!lib->serverUrl.isEmpty() && m_client) {
            m_cfg.serverUrl = lib->serverUrl;
            m_cfg.username = lib->username;
            m_cfg.password = lib->password;
            m_cfg.allowSelfSignedSsl = lib->allowSelfSignedSsl;
            m_client->setConfig(m_cfg);
            m_opdsHistory.clear();
            navigateOpds(QStringLiteral("/opds"), false);
        }
    } else if (lib->type == LibraryType::LnReader) {
        m_libraryModeStack->setCurrentIndex(1);
        refreshLnRepoCombo();
        refreshLnInstalledPluginsUi();
        if (m_lnSubStack)
            switchLnLibrarySubPage(0);
        else
            refreshLnSavedNovels();
    } else {
        m_libraryModeStack->setCurrentIndex(2);
        refreshLocalEpubsList();
    }
    m_activatedLibraryId = lib->id;
    updateLibraryHeaderLabel();
    updateDualScreenListVisibility();
    updateSettingsLabels();
    syncStageLibraryBrowser();
}

void ReadDeckWindow::updateLibraryHeaderLabel() {
    if (!m_headerBar)
        return;
    if (QPushButton *libBtn = m_headerBar->tabButton(TabLibrary)) {
        const LibraryProfile *lib = m_cfg.activeLibrary();
        QString label = QStringLiteral("Library");
        if (lib && !lib->name.trimmed().isEmpty()) {
            const QString shortName = elideClean(lib->name, 16);
            label = QStringLiteral("Library · %1").arg(shortName);
        }
        libBtn->setText(label);
        libBtn->setMinimumWidth(libBtn->fontMetrics().horizontalAdvance(label) + 32);
        libBtn->updateGeometry();
    }
}

void ReadDeckWindow::refreshLocalEpubsList() {
    m_localEpubBooks.clear();
    m_localEpubsList->clear();
    const LibraryProfile *lib = m_cfg.activeLibrary();
    const QString dirPath = (lib && !lib->localDir.isEmpty()) ? lib->localDir : CalibreConfigStore::offlineBooksDir();
    const QDir dir(dirPath);
    const QFileInfoList files = dir.entryInfoList({QStringLiteral("*.epub")}, QDir::Files, QDir::Name);
    for (const auto &fi : files) {
        CalibreBook b;
        b.title = fi.completeBaseName();
        b.offlineEpubPath = fi.absoluteFilePath();
        b.isDownloadedOffline = true;
        CalibreConfigStore::loadReadingProgress(b.uniqueKey(), &b.lastChapter, &b.lastScrollRatio, &b.isRead);
        m_localEpubBooks.append(b);
        m_localEpubsList->addItem(formatBookListLine(b));
    }
    if (!m_localEpubBooks.isEmpty())
        m_localEpubsList->setCurrentRow(0);
    else
        updateLocalEpubPreviewCard(-1);
    syncStageLibraryBrowser();
}

// ---------------------------------------------------------------------------
// Bottom-Deck Preview Card Updaters
// ---------------------------------------------------------------------------

void ReadDeckWindow::updateCalibrePreviewCard(int row) {
    if (!m_calibrePreviewTitle)
        return;
    if (row < 0 || row >= m_books.size()) {
        m_calibrePreviewTitle->setText(QStringLiteral("No books shown"));
        m_calibrePreviewMeta->setText(QStringLiteral("Browse Catalog, New, Offline Copies, or search above."));
        m_bookSummaryLabel->setText(QString());
        m_calibrePreviewCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(92, duoshared::AppId::DuoRead));
        return;
    }
    const auto &b = m_books.at(row);
    m_calibrePreviewTitle->setText(elideClean(b.displayTitle(), 76));
    QStringList meta;
    if (!b.author.isEmpty()) meta.append(b.author);
    if (b.isSubsection) meta.append(QStringLiteral("Shelf"));
    if (b.isDownloadedOffline) meta.append(QStringLiteral("✓ Offline Ready"));
    if (b.isRead) meta.append(QStringLiteral("✓ Read"));
    else if (b.lastChapter > 0) meta.append(QStringLiteral("Ch %1").arg(b.lastChapter + 1));
    m_calibrePreviewMeta->setText(meta.isEmpty() ? QStringLiteral("Calibre-Web OPDS") : meta.join(QStringLiteral("  ·  ")));
    m_bookSummaryLabel->setText(b.summary.isEmpty()
                                    ? QStringLiteral("Tap Open Book below (or double-tap on top screen) to start reading.")
                                    : elideClean(b.summary, 320));
    const QString key = b.uniqueKey();
    if (m_coverPixmaps.contains(key))
        m_calibrePreviewCover->setPixmap(duoshared::roundedCoverPixmap(m_coverPixmaps.value(key), QSize(118, 172), 8));
    else
        m_calibrePreviewCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(92, duoshared::AppId::DuoRead));
}

void ReadDeckWindow::updateLnSavedPreviewCard(int row) {
    const bool valid = (row >= 0 && row < m_lnSavedNovels.size());
    if (m_lnOpenSavedBtn) m_lnOpenSavedBtn->setEnabled(valid);
    if (m_lnOpenChaptersBtn) m_lnOpenChaptersBtn->setEnabled(valid);
    if (m_lnRemoveSavedBtn) m_lnRemoveSavedBtn->setEnabled(valid);
    if (m_lnSavedDownloadBtn) m_lnSavedDownloadBtn->setEnabled(valid);
    if (!m_lnSavedPreviewTitle)
        return;
    if (!valid) {
        m_lnSavedPreviewTitle->setText(m_lnAllSavedNovels.isEmpty()
                                           ? QStringLiteral("No saved novels yet")
                                           : QStringLiteral("No novels match this filter"));
        m_lnSavedPreviewMeta->setText(m_lnAllSavedNovels.isEmpty()
                                          ? QStringLiteral("Open Discover to browse sources or search novels.")
                                          : QStringLiteral("Try switching filter to All above."));
        m_lnSavedPreviewSummary->setText(QStringLiteral("Double-tap any novel on the top screen to open its chapter list."));
        m_lnSavedPreviewCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(92, duoshared::AppId::DuoRead));
        if (m_lnSavedPreviewOfflinePill) {
            m_lnSavedPreviewOfflinePill->setText(QStringLiteral("Offline: —"));
            m_lnSavedPreviewOfflinePill->setStyleSheet(QStringLiteral(
                "QLabel { font-size: 12px; font-weight: 700; padding: 4px 6px; border-radius: 7px;"
                " background: rgba(148,163,184,0.10); color: #94A3B8; border: 1px solid rgba(148,163,184,0.22); }"));
        }
        if (m_lnSavedPreviewDlBar) m_lnSavedPreviewDlBar->hide();
        if (m_lnSavedDownloadBtn) m_lnSavedDownloadBtn->setText(QStringLiteral("⬇  Download All Chapters"));
        if (m_lnOpenSavedBtn) m_lnOpenSavedBtn->setText(QStringLiteral("▶ Continue"));
        return;
    }
    const auto &n = m_lnSavedNovels.at(row);
    const QString key = n.uniqueKey();
    const int totalCh = n.chapters.size();
    const int dlCh = totalCh > 0 ? n.downloadedCount() : CalibreConfigStore::countCachedChaptersForNovel(key);
    const qint64 dlBytes = dlCh > 0 ? CalibreConfigStore::cachedBytesForNovel(key) : 0;
    const bool hasEpub = !n.exportedEpubPath.isEmpty() && QFileInfo::exists(n.exportedEpubPath);

    m_lnSavedPreviewTitle->setText(elideClean((n.favorite ? QStringLiteral("★ ") : QString()) + n.displayTitle(), 76));
    QStringList meta;
    if (!n.pluginName.isEmpty()) meta.append(n.pluginName);
    if (!n.author.isEmpty()) meta.append(n.author);
    if (!n.status.isEmpty() && n.status != QLatin1String("Unknown")) meta.append(n.status);
    if (totalCh > 0)
        meta.append(QStringLiteral("%1 ch (%2 unread)").arg(totalCh).arg(n.unreadCount()));
    if (hasEpub)
        meta.append(QStringLiteral("EPUB ✓"));
    if (!n.uploadedCalibreBookId.isEmpty() || n.uploadedAtEpochMs > 0)
        meta.append(QStringLiteral("Calibre ✓"));
    m_lnSavedPreviewMeta->setText(meta.join(QStringLiteral("  ·  ")));

    if (m_lnSavedPreviewOfflinePill) {
        if (totalCh > 0 && dlCh >= totalCh) {
            m_lnSavedPreviewOfflinePill->setText(
                QStringLiteral("✓ %1/%2 Offline\n%3").arg(dlCh).arg(totalCh).arg(CalibreConfigStore::formatByteSize(dlBytes)));
            m_lnSavedPreviewOfflinePill->setStyleSheet(QStringLiteral(
                "QLabel { font-size: 12px; font-weight: 700; padding: 4px 6px; border-radius: 7px;"
                " background: rgba(16,185,129,0.16); color: #34D399; border: 1px solid rgba(16,185,129,0.45); }"));
        } else if (dlCh > 0) {
            m_lnSavedPreviewOfflinePill->setText(
                QStringLiteral("⬇ %1/%2 Offline\n%3").arg(dlCh).arg(std::max(totalCh, dlCh)).arg(CalibreConfigStore::formatByteSize(dlBytes)));
            m_lnSavedPreviewOfflinePill->setStyleSheet(QStringLiteral(
                "QLabel { font-size: 12px; font-weight: 700; padding: 4px 6px; border-radius: 7px;"
                " background: rgba(16,185,129,0.12); color: #6EE7B7; border: 1px solid rgba(16,185,129,0.32); }"));
        } else {
            m_lnSavedPreviewOfflinePill->setText(QStringLiteral("Online Only\n0 offline"));
            m_lnSavedPreviewOfflinePill->setStyleSheet(QStringLiteral(
                "QLabel { font-size: 12px; font-weight: 600; padding: 4px 6px; border-radius: 7px;"
                " background: rgba(148,163,184,0.10); color: #94A3B8; border: 1px solid rgba(148,163,184,0.25); }"));
        }
    }

    const QString tagDetails = formatNovelTagsDetailed(n);
    QString summaryText = n.summary.isEmpty()
                              ? QStringLiteral("Tap Download All below to save chapters offline, or open Chapters to pick specific chapters.")
                              : elideClean(n.summary, 290);
    if (!tagDetails.isEmpty())
        summaryText = QStringLiteral("🏷 %1\n%2").arg(tagDetails, summaryText);
    m_lnSavedPreviewSummary->setText(summaryText);

    if (!m_coverPixmaps.contains(key)) {
        const QByteArray archived = CalibreConfigStore::loadNovelArchivedCover(key);
        QPixmap px;
        if (!archived.isEmpty() && px.loadFromData(archived))
            m_coverPixmaps.insert(key, px);
    }
    if (m_coverPixmaps.contains(key))
        m_lnSavedPreviewCover->setPixmap(duoshared::roundedCoverPixmap(m_coverPixmaps.value(key), QSize(118, 172), 8));
    else
        m_lnSavedPreviewCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(92, duoshared::AppId::DuoRead));

    // Sync inline Download button & live progress bar for THIS selected novel (supports parallel & queued jobs!)
    const int qIdx = findDownloadJobIndex(key);
    const bool inQueue = (qIdx >= 0);
    const QString qStatus = inQueue ? m_downloadQueue.at(qIdx).status : QString();
    const bool downloadingThis = (inQueue && qStatus == QLatin1String("Downloading"));
    const bool pausedThis = (inQueue && qStatus == QLatin1String("Paused"));
    const bool queuedThis = (inQueue && qStatus == QLatin1String("Queued"));
    const bool fetchingThis = (inQueue && qStatus == QLatin1String("Fetching"));
    if (m_lnSavedPreviewDlBar) {
        if (inQueue) {
            const auto &job = m_downloadQueue.at(qIdx);
            m_lnSavedPreviewDlBar->setRange(0, std::max(1, job.totalCount));
            m_lnSavedPreviewDlBar->setValue(job.doneCount);
            if (downloadingThis) {
                const QString wTag = job.throttled ? QStringLiteral("1× polite")
                                                   : QStringLiteral("%1×").arg(std::max(1, job.activeWorkers));
                m_lnSavedPreviewDlBar->setFormat(
                    QStringLiteral("⬇ %1 / %2 ch (%p%) · %3").arg(job.doneCount).arg(job.totalCount).arg(wTag));
            } else if (pausedThis) {
                m_lnSavedPreviewDlBar->setFormat(QStringLiteral("⏸ Paused: %1 / %2 ch").arg(job.doneCount).arg(job.totalCount));
            } else if (fetchingThis) {
                m_lnSavedPreviewDlBar->setFormat(QStringLiteral("⏳ Fetching chapter list…"));
            } else {
                m_lnSavedPreviewDlBar->setFormat(QStringLiteral("⏳ Queued (#%1 in queue)").arg(qIdx + 1));
            }
            m_lnSavedPreviewDlBar->show();
        } else {
            m_lnSavedPreviewDlBar->hide();
        }
    }
    if (m_lnSavedDownloadBtn) {
        if (downloadingThis) {
            const auto &job = m_downloadQueue.at(qIdx);
            const int pct = (job.totalCount > 0) ? std::clamp((job.doneCount * 100) / job.totalCount, 0, 100) : 0;
            m_lnSavedDownloadBtn->setText(QStringLiteral("⬇  Downloading %1% (View Queue)").arg(pct));
        } else if (fetchingThis) {
            m_lnSavedDownloadBtn->setText(QStringLiteral("⏳  Fetching Chapters… (Queue)"));
        } else if (queuedThis) {
            m_lnSavedDownloadBtn->setText(QStringLiteral("⏳  Queued (#%1) — View Queue").arg(qIdx + 1));
        } else if (pausedThis) {
            m_lnSavedDownloadBtn->setText(QStringLiteral("▶  Resume Download"));
        } else if (totalCh == 0) {
            m_lnSavedDownloadBtn->setText(QStringLiteral("⬇  Queue && Download All"));
        } else if (dlCh >= totalCh) {
            m_lnSavedDownloadBtn->setText(QStringLiteral("✓  All %1 Ch Offline (Verify)").arg(totalCh));
        } else if (dlCh > 0) {
            m_lnSavedDownloadBtn->setText(QStringLiteral("⬇  Download Remaining (%1)").arg(totalCh - dlCh));
        } else {
            m_lnSavedDownloadBtn->setText(QStringLiteral("⬇  Download All (%1 ch)").arg(totalCh));
        }
    }
    if (m_lnOpenSavedBtn) {
        if (!n.chapters.isEmpty() && n.lastChapter > 0)
            m_lnOpenSavedBtn->setText(QStringLiteral("▶ Resume Ch %1").arg(n.lastChapter + 1));
        else
            m_lnOpenSavedBtn->setText(QStringLiteral("▶ Read Ch 1"));
    }
}

void ReadDeckWindow::updateLocalEpubPreviewCard(int row) {
    const bool valid = (row >= 0 && row < m_localEpubBooks.size());
    if (m_localOpenBtn) m_localOpenBtn->setEnabled(valid);
    if (!m_localPreviewTitle)
        return;
    if (!valid) {
        m_localPreviewTitle->setText(QStringLiteral("No local EPUB files found"));
        m_localPreviewMeta->setText(QStringLiteral("Copy .epub files into ~/DuoLibrary/Books and tap Rescan Folder."));
        return;
    }
    const auto &b = m_localEpubBooks.at(row);
    m_localPreviewTitle->setText(b.displayTitle());
    m_localPreviewMeta->setText(QStringLiteral("%1\n%2")
                                    .arg(b.lastChapter > 0 ? QStringLiteral("Resume Chapter %1").arg(b.lastChapter + 1)
                                                           : QStringLiteral("Ready to read offline"),
                                         b.offlineEpubPath));
}

void ReadDeckWindow::updateDiscoverPreviewCard(int row) {
    const bool valid = (row >= 0 && row < m_discoverNovels.size());
    if (m_discoverOpenBtn) m_discoverOpenBtn->setEnabled(valid);
    if (!m_discoverPreviewTitle)
        return;
    if (!valid) {
        m_discoverPreviewTitle->setText(QStringLiteral("Select a novel on the top screen"));
        if (m_discoverPreviewLibPill) m_discoverPreviewLibPill->hide();
        m_discoverPreviewMeta->setText(QStringLiteral("Long-press any result on top screen to Save or Tag."));
        m_discoverPreviewCover->setPixmap(duoshared::renderDualScreenAppIconPixmap(40, duoshared::AppId::DuoRead));
        return;
    }
    const auto &n = m_discoverNovels.at(row);
    const QString key = n.uniqueKey();
    const auto h = CalibreConfigStore::lookupNovelHealth(m_novelHealth, n);
    const bool inLib = n.inLibrary || isNovelInSavedLibrary(n);
    const LnNovel *saved = findSavedLnNovel(n);
    const int dlCount = saved ? saved->downloadedCount()
                              : (n.chapters.isEmpty() ? CalibreConfigStore::countCachedChaptersForNovel(key) : n.downloadedCount());
    const int totalCh = saved ? static_cast<int>(saved->chapters.size()) : static_cast<int>(n.chapters.size());

    m_discoverPreviewTitle->setText((h.broken ? QStringLiteral("✕ ") : QString()) +
                                    (n.favorite ? QStringLiteral("★ ") : QString()) + n.displayTitle());
    if (m_discoverPreviewLibPill)
        m_discoverPreviewLibPill->setVisible(inLib);

    QStringList meta;
    if (h.broken) {
        meta.append(h.reason.isEmpty() ? QStringLiteral("✕ Unavailable / 404")
                                       : QStringLiteral("✕ Unavailable (%1)").arg(h.reason));
    }
    if (!n.pluginName.isEmpty()) meta.append(n.pluginName);
    if (dlCount > 0) {
        meta.append((totalCh <= 0 || dlCount >= totalCh)
                        ? QStringLiteral("✓ Offline")
                        : QStringLiteral("⬇ %1/%2 offline").arg(dlCount).arg(totalCh));
    }
    const QString tagStr = formatNovelTagsDetailed(saved ? *saved : n);
    if (!tagStr.isEmpty()) meta.append(QStringLiteral("🏷 ") + tagStr);
    m_discoverPreviewMeta->setText(meta.isEmpty() ? n.path : meta.join(QStringLiteral("  ·  ")));
    QPixmap covPx = m_coverPixmaps.contains(key)
                        ? duoshared::roundedCoverPixmap(m_coverPixmaps.value(key), QSize(46, 68), 5)
                        : duoshared::renderDualScreenAppIconPixmap(40, duoshared::AppId::DuoRead);
    if (h.broken || dlCount > 0)
        covPx = applyCoverBadges(covPx, h.broken, dlCount, totalCh, false);
    m_discoverPreviewCover->setPixmap(covPx);
}

void ReadDeckWindow::updateLnDetailChapterActionButton() {
    if (!m_lnReadChapterBtn)
        return;
    if (m_lnActiveNovel.chapters.isEmpty()) {
        m_lnReadChapterBtn->setEnabled(false);
        m_lnReadChapterBtn->setText(QStringLiteral("▶ Read Chapter"));
        return;
    }
    m_lnReadChapterBtn->setEnabled(true);
    const int visRow = m_lnChaptersList ? m_lnChaptersList->currentRow() : -1;
    const int chIdx = (visRow >= 0 && visRow < m_lnVisibleChapterIndices.size())
                          ? m_lnVisibleChapterIndices.at(visRow)
                          : std::clamp(m_lnActiveNovel.lastChapter, 0, static_cast<int>(m_lnActiveNovel.chapters.size()) - 1);
    const QString label = duoshared::fuzzyChapterJumpLabel(m_lnActiveNovel.chapters.at(chIdx).name, chIdx);
    m_lnReadChapterBtn->setText(QStringLiteral("▶ Read %1").arg(label));
}

// ---------------------------------------------------------------------------
// LNReader Library, Discover & Engine Wiring
// ---------------------------------------------------------------------------

QString ReadDeckWindow::currentLnLibraryId() const {
    const LibraryProfile *lib = m_cfg.activeLibrary();
    if (lib && lib->type == LibraryType::LnReader)
        return lib->id;
    for (const auto &l : m_cfg.libraries) {
        if (l.type == LibraryType::LnReader)
            return l.id;
    }
    return {};
}

void ReadDeckWindow::openSettingsCategory(int catIdx) {
    switchTab(TabSettings);
    if (m_settingsNavList && catIdx >= 0 && catIdx < m_settingsNavList->count())
        m_settingsNavList->setCurrentRow(catIdx);
}

void ReadDeckWindow::switchLnLibrarySubPage(int idx) {
    if (!m_lnSubStack)
        return;
    m_lnSubStack->setCurrentIndex(std::clamp(idx, 0, std::max(0, m_lnSubStack->count() - 1)));
    if (idx == 0)
        refreshLnSavedNovels();
    updateDualScreenListVisibility();
    syncStageLibraryBrowser();
}

const LnNovel *ReadDeckWindow::findSavedLnNovel(const LnNovel &novel) const {
    const QString normKey = normalizedNovelIdentityKey(novel.pluginId, novel.path);
    const QString uniqKey = novel.uniqueKey();
    for (const auto &sv : m_lnAllSavedNovels) {
        if (!normKey.isEmpty() && normalizedNovelIdentityKey(sv.pluginId, sv.path) == normKey)
            return &sv;
        if (!uniqKey.isEmpty() && sv.uniqueKey() == uniqKey)
            return &sv;
    }
    return nullptr;
}

bool ReadDeckWindow::isNovelInSavedLibrary(const LnNovel &novel) const {
    return findSavedLnNovel(novel) != nullptr;
}

void ReadDeckWindow::syncDiscoverLibraryBadges() {
    if (m_discoverNovels.isEmpty()) {
        if (m_discoverList)
            updateDiscoverPreviewCard(m_discoverList->currentRow());
        return;
    }

    QHash<QString, const LnNovel *> savedByNorm;
    QHash<QString, const LnNovel *> savedByUnique;
    savedByNorm.reserve(m_lnAllSavedNovels.size());
    savedByUnique.reserve(m_lnAllSavedNovels.size());
    for (const auto &sv : m_lnAllSavedNovels) {
        const QString nk = normalizedNovelIdentityKey(sv.pluginId, sv.path);
        if (!nk.isEmpty())
            savedByNorm.insert(nk, &sv);
        const QString uk = sv.uniqueKey();
        if (!uk.isEmpty())
            savedByUnique.insert(uk, &sv);
    }

    const bool showSrcTag = m_discoverSourceId.isEmpty();
    const bool stageOnDiscover = (m_stage && m_lastDualScreen && m_tabStack && m_tabStack->currentIndex() == TabDiscover);
    for (int i = 0; i < m_discoverNovels.size(); ++i) {
        auto &n = m_discoverNovels[i];
        const QString nk = normalizedNovelIdentityKey(n.pluginId, n.path);
        const QString uk = n.uniqueKey();
        const LnNovel *sv = (!nk.isEmpty() && savedByNorm.contains(nk))
                                ? savedByNorm.value(nk)
                                : savedByUnique.value(uk, nullptr);
        const bool nowInLib = (sv != nullptr);
        n.inLibrary = nowInLib;
        int dlCount = 0;
        int totalCh = 0;
        if (sv) {
            n.favorite = sv->favorite;
            n.tags = sv->tags;
            n.tagTimestamps = sv->tagTimestamps;
            if (!sv->chapters.isEmpty())
                n.chapters = sv->chapters;
            dlCount = sv->downloadedCount();
            totalCh = static_cast<int>(sv->chapters.size());
        } else {
            n.favorite = false;
            n.tags.clear();
            n.tagTimestamps.clear();
            dlCount = CalibreConfigStore::countCachedChaptersForNovel(uk);
            totalCh = static_cast<int>(n.chapters.size());
        }
        const QString line = formatLnNovelLine(n, showSrcTag);
        if (m_discoverList && i < m_discoverList->count()) {
            QListWidgetItem *item = m_discoverList->item(i);
            item->setText(line);
            if (!m_lastDualScreen) {
                const auto h = CalibreConfigStore::lookupNovelHealth(m_novelHealth, n);
                QPixmap covPx = m_coverPixmaps.contains(uk)
                                    ? duoshared::roundedCoverPixmap(m_coverPixmaps.value(uk), QSize(kListCoverW, kListCoverH), 6)
                                    : duoshared::placeholderCoverIcon(QSize(kListCoverW, kListCoverH), 6).pixmap(kListCoverW, kListCoverH);
                item->setIcon(QIcon(applyCoverBadges(covPx, h.broken, dlCount, totalCh, nowInLib)));
            }
        }
        if (stageOnDiscover) {
            m_stage->updateBrowserItemText(i, line);
            m_stage->updateBrowserItemOffline(i, dlCount, totalCh);
            m_stage->updateBrowserItemInLibrary(i, nowInLib);
        }
    }
    if (m_discoverList)
        updateDiscoverPreviewCard(m_discoverList->currentRow());
}

void ReadDeckWindow::refreshLnSavedNovels() {
    flushPendingLnNovelSave();
    const QString libId = currentLnLibraryId();
    m_lnAllSavedNovels = libId.isEmpty() ? QVector<LnNovel>{} : CalibreConfigStore::loadLnNovels(libId);
    m_lnSavedNovelsDirty = false;
    refreshTagsUi();
    applyLnSavedFilterAndSort();
    syncDiscoverLibraryBadges();
}

void ReadDeckWindow::applyLnSavedFilterAndSort() {
    m_lnSavedNovels.clear();
    m_lnSavedList->clear();

    for (const auto &n : m_lnAllSavedNovels) {
        if (m_lnSavedFilterMode == 4 && !n.favorite)
            continue;
        if (m_lnSavedFilterMode == 1 && n.unreadCount() <= 0)
            continue;
        if (m_lnSavedFilterMode == 2 && n.downloadedCount() <= 0)
            continue;
        if (m_lnSavedFilterMode == 3 && n.lastReadEpochMs <= 0)
            continue;
        if (!m_lnSavedTagFilter.isEmpty()) {
            const bool isFavMatch = (m_lnSavedTagFilter.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0 && n.favorite);
            if (!n.hasTag(m_lnSavedTagFilter) && !isFavMatch)
                continue;
        }
        m_lnSavedNovels.append(n);
    }

    std::sort(m_lnSavedNovels.begin(), m_lnSavedNovels.end(),
              [this](const LnNovel &a, const LnNovel &b) {
                  if (m_lnSavedSortRecent || m_lnSavedFilterMode == 3) {
                      if (a.lastReadEpochMs != b.lastReadEpochMs)
                          return a.lastReadEpochMs > b.lastReadEpochMs;
                  }
                  return a.displayTitle().compare(b.displayTitle(), Qt::CaseInsensitive) < 0;
              });

    for (const auto &n : m_lnSavedNovels) {
        if (m_lastDualScreen) {
            m_lnSavedList->addItem(formatLnNovelLine(n, true));
        } else {
            const QString key = n.uniqueKey();
            if (!m_coverPixmaps.contains(key)) {
                const QByteArray archived = CalibreConfigStore::loadNovelArchivedCover(key);
                QPixmap px;
                if (!archived.isEmpty() && px.loadFromData(archived))
                    m_coverPixmaps.insert(key, px);
            }
            const QIcon ic = m_coverPixmaps.contains(key)
                                 ? QIcon(duoshared::roundedCoverPixmap(m_coverPixmaps.value(key), QSize(kListCoverW, kListCoverH), 6))
                                 : duoshared::placeholderCoverIcon(kListCoverW, 6);
            auto *item = new QListWidgetItem(ic, formatLnNovelLine(n, true), m_lnSavedList);
            item->setSizeHint(QSize(0, 74));
            if (m_client && !n.cover.isEmpty() && !m_coverPixmaps.contains(key))
                m_client->requestCover(key, n.cover);
        }
    }

    if (!m_lnSavedNovels.isEmpty()) {
        m_lnSavedList->setCurrentRow(0);
        updateLnSavedPreviewCard(0);
        m_lnSavedStatusLabel->setText(QStringLiteral("%1 of %2 saved novels shown")
                                          .arg(m_lnSavedNovels.size())
                                          .arg(m_lnAllSavedNovels.size()));
    } else {
        updateLnSavedPreviewCard(-1);
        m_lnSavedStatusLabel->setText(m_lnAllSavedNovels.isEmpty()
                                          ? QStringLiteral("No saved novels yet. Open Discover to browse or search.")
                                          : QStringLiteral("No novels match this filter (%1 total in library).").arg(m_lnAllSavedNovels.size()));
    }
    syncStageLibraryBrowser();
}

void ReadDeckWindow::ensureDiscoverSourcesLoaded() {
    const QString libId = currentLnLibraryId();
    if (m_discoverLoadedLibId != libId) {
        m_discoverLoadedLibId = libId;
        m_lnInstalledPlugins = libId.isEmpty() ? QVector<LnPluginMeta>{} : CalibreConfigStore::loadInstalledPlugins(libId);
    }
    QStringList ids;
    ids.reserve(m_lnInstalledPlugins.size());
    for (const auto &p : m_lnInstalledPlugins)
        ids.append(p.id);
    if (!m_discoverSourceId.isEmpty() && !ids.contains(m_discoverSourceId))
        m_discoverSourceId.clear();
    if (m_discoverRenderedPluginIds != ids || m_discoverSourceButtons.isEmpty())
        rebuildDiscoverSourceChips();
}

QString ReadDeckWindow::buildDiscoverStageTitle() const {
    if (!m_discoverQuery.isEmpty()) {
        return QStringLiteral("Search \"%1\" (%2 results)").arg(m_discoverQuery).arg(m_discoverNovels.size());
    }
    const QString pageText = (m_discoverPage > 1)
                                 ? QStringLiteral("Pages 1–%1").arg(m_discoverPage)
                                 : QStringLiteral("Page 1");
    return QStringLiteral("%1 · %2 (%3 novels)")
        .arg(m_discoverLatest ? QStringLiteral("Latest") : QStringLiteral("Popular"), pageText)
        .arg(m_discoverNovels.size());
}

void ReadDeckWindow::refreshLnInstalledPluginsUi() {
    const QString libId = currentLnLibraryId();
    m_discoverLoadedLibId = libId;
    m_lnInstalledPlugins = libId.isEmpty() ? QVector<LnPluginMeta>{} : CalibreConfigStore::loadInstalledPlugins(libId);

    // If selected Discover source was uninstalled, revert cleanly to Global ("")
    if (!m_discoverSourceId.isEmpty()) {
        bool stillPresent = false;
        for (const auto &p : m_lnInstalledPlugins) {
            if (p.id == m_discoverSourceId) { stillPresent = true; break; }
        }
        if (!stillPresent)
            m_discoverSourceId.clear();
    }
    rebuildDiscoverSourceChips();

    if (m_lnRepoPlugins.isEmpty() && !m_lnInstalledPlugins.isEmpty())
        m_lnRepoPlugins = m_lnInstalledPlugins;
    rebuildLnLangCombo();
    applyLnPluginFilter();
}

void ReadDeckWindow::rebuildDiscoverSourceChips() {
    if (!m_discoverSourcesGrid || !m_discoverSourcesWrap)
        return;
    while (QLayoutItem *it = m_discoverSourcesGrid->takeAt(0)) {
        if (QWidget *w = it->widget()) {
            w->hide();
            w->setParent(nullptr);
            w->deleteLater();
        }
        delete it;
    }
    m_discoverSourceButtons.clear();
    m_discoverRenderedPluginIds.clear();
    for (const auto &p : m_lnInstalledPlugins)
        m_discoverRenderedPluginIds.append(p.id);

    if (m_lnInstalledPlugins.isEmpty()) {
        auto *emptyBtn = new QPushButton(QStringLiteral("+ Install Sources in Settings → Sources & Repos"), m_discoverSourcesWrap);
        emptyBtn->setObjectName(QStringLiteral("PrimaryButton"));
        emptyBtn->setMinimumHeight(40);
        connect(emptyBtn, &QPushButton::clicked, this, [this]() { openSettingsCategory(SettingsSources); });
        m_discoverSourcesGrid->addWidget(emptyBtn, 0, 0, 1, 3);
        m_discoverSourceButtons.append(emptyBtn);
        return;
    }

    constexpr int kCols = 3;
    int idx = 0;
    auto addChip = [&](const QString &label, const QString &pluginId) {
        auto *btn = new QPushButton(label, m_discoverSourcesWrap);
        btn->setCheckable(true);
        btn->setMinimumHeight(36);
        btn->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
        btn->setChecked(m_discoverSourceId == pluginId);
        connect(btn, &QPushButton::clicked, this, [this, pluginId]() {
            selectDiscoverSource(pluginId, true);
        });
        m_discoverSourcesGrid->addWidget(btn, idx / kCols, idx % kCols);
        m_discoverSourceButtons.append(btn);
        ++idx;
    };

    addChip(QStringLiteral("🌐 All Sources (%1)").arg(m_lnInstalledPlugins.size()), QString());
    for (const auto &p : m_lnInstalledPlugins) {
        const QString langTag = p.lang.isEmpty() ? QString() : (QStringLiteral(" · ") + p.lang.left(2).toUpper());
        addChip(p.name + langTag, p.id);
    }
}

void ReadDeckWindow::selectDiscoverSource(const QString &pluginId, bool reload) {
    m_discoverSourceId = pluginId;
    rebuildDiscoverSourceChips();
    if (reload)
        loadDiscoverFeed(1);
}

void ReadDeckWindow::loadDiscoverFeed(int pageNo, bool append) {
    const QString libId = currentLnLibraryId();
    if (libId.isEmpty() || m_lnInstalledPlugins.isEmpty()) {
        m_discoverStatusLabel->setText(QStringLiteral("No sources installed yet. Tap ⚙ Sources above to add a repo & install."));
        return;
    }
    if (m_discoverProbing)
        stopDiscoverReadabilityCheck();

    m_discoverPage = std::max(1, pageNo);
    m_discoverAppendMode = append && (m_discoverPage > 1);
    m_discoverLoadingMore = true;
    if (!m_discoverAppendMode) {
        m_discoverHasMore = true;
        m_discoverSeenKeys.clear();
        if (m_client)
            m_client->clearPendingCoverQueue();
        m_discoverNovels.clear();
        m_discoverList->clear();
        updateDiscoverPreviewCard(-1);
    }
    if (m_discoverPrevBtn) m_discoverPrevBtn->setEnabled(m_discoverPage > 1);
    if (m_discoverPageLabel) {
        m_discoverPageLabel->setText(m_discoverAppendMode
                                         ? QStringLiteral("%1+ loading…").arg(m_discoverNovels.size())
                                         : QStringLiteral("Loading…"));
    }
    setLoading(true);

    if (m_discoverSourceId.isEmpty()) {
        // Consolidated Global Mode across ALL installed sources!
        if (!m_discoverQuery.isEmpty()) {
            m_discoverHasMore = false;
            m_discoverStatusLabel->setText(QStringLiteral("Global Search \"%1\" across %2 sources…")
                                               .arg(m_discoverQuery)
                                               .arg(m_lnInstalledPlugins.size()));
            m_lnEngine->globalSearch(libId, m_discoverQuery);
        } else {
            m_discoverStatusLabel->setText(QStringLiteral("%1 · Loading page %2 across %3 sources…")
                                               .arg(m_discoverLatest ? QStringLiteral("Latest") : QStringLiteral("Popular"))
                                               .arg(m_discoverPage)
                                               .arg(m_lnInstalledPlugins.size()));
            m_lnEngine->globalBrowse(libId, m_discoverPage, m_discoverLatest);
        }
    } else {
        if (!m_discoverQuery.isEmpty()) {
            m_discoverStatusLabel->setText(QStringLiteral("Searching \"%1\" (page %2)…").arg(m_discoverQuery).arg(m_discoverPage));
            m_lnEngine->searchNovels(libId, m_discoverSourceId, m_discoverQuery, m_discoverPage);
        } else {
            m_discoverStatusLabel->setText(QStringLiteral("Loading %1 page %2…")
                                               .arg(m_discoverLatest ? QStringLiteral("latest") : QStringLiteral("popular"))
                                               .arg(m_discoverPage));
            m_lnEngine->fetchPopularNovels(libId, m_discoverSourceId, m_discoverPage, m_discoverLatest);
        }
    }
    if (!m_discoverAppendMode)
        syncStageLibraryBrowser();
    else if (m_stage && m_lastDualScreen && m_tabStack && m_tabStack->currentIndex() == TabDiscover)
        m_stage->setBrowserTitle(buildDiscoverStageTitle() + QStringLiteral("  ·  Loading more…"));
}

void ReadDeckWindow::maybeLoadMoreDiscover() {
    if (!m_tabStack || m_tabStack->currentIndex() != TabDiscover)
        return;
    if (m_discoverLoadingMore || !m_discoverHasMore || m_discoverProbing)
        return;
    if (m_discoverNovels.isEmpty() || m_lnInstalledPlugins.isEmpty())
        return;
    if (m_discoverSourceId.isEmpty() && !m_discoverQuery.isEmpty())
        return; // Global search does not paginate
    loadDiscoverFeed(m_discoverPage + 1, true);
}

void ReadDeckWindow::startDiscoverReadabilityCheck(const QVector<LnNovel> &targets, bool singleNovel) {
    if (!m_lnEngine || targets.isEmpty())
        return;
    const QString libId = currentLnLibraryId();
    if (libId.isEmpty())
        return;

    QVector<LnNovel> toProbe;
    toProbe.reserve(targets.size());
    int skipped = 0;
    int skippedBroken = 0;
    m_probeKeyToIdentity.clear();

    if (singleNovel) {
        // Manual long-press "Check if Readable" always forces a fresh re-probe and overwrites persisted state.
        toProbe = targets;
    } else {
        // Batch "Check Readable" skips novels that already have a persisted readability result.
        for (const auto &n : targets) {
            const auto existing = CalibreConfigStore::lookupNovelHealth(m_novelHealth, n);
            if (existing.checkedAtEpochMs > 0) {
                ++skipped;
                if (existing.broken)
                    ++skippedBroken;
                continue;
            }
            toProbe.append(n);
        }
    }

    if (toProbe.isEmpty()) {
        m_discoverProbing = false;
        m_probeSkippedCount = skipped;
        m_probeSkippedBrokenCount = skippedBroken;
        if (m_discoverCheckReadableBtn)
            m_discoverCheckReadableBtn->setText(QStringLiteral("🔍 Check Readable"));
        if (m_discoverStatusLabel) {
            m_discoverStatusLabel->setText(
                QStringLiteral("✓ All %1 novels already checked (%2 readable · %3 marked ✕) — long-press any novel to re-check.")
                    .arg(skipped)
                    .arg(std::max(0, skipped - skippedBroken))
                    .arg(skippedBroken));
        }
        return;
    }

    for (const auto &n : toProbe)
        m_probeKeyToIdentity.insert(n.uniqueKey(), qMakePair(n.pluginId, n.path));

    m_discoverProbing = true;
    m_probeSkippedCount = skipped;
    m_probeSkippedBrokenCount = skippedBroken;
    m_singleProbeNovelKey = singleNovel ? toProbe.first().uniqueKey() : QString();
    m_singleProbeNovelTitle = singleNovel ? toProbe.first().displayTitle() : QString();
    if (m_discoverCheckReadableBtn)
        m_discoverCheckReadableBtn->setText(singleNovel ? QStringLiteral("⏹ Checking…")
                                                        : QStringLiteral("⏹ Stop (0/%1)").arg(toProbe.size()));
    if (m_discoverStatusLabel) {
        if (singleNovel) {
            m_discoverStatusLabel->setText(QStringLiteral("🔍 Checking chapters of \"%1\"…").arg(m_singleProbeNovelTitle));
        } else if (skipped > 0) {
            m_discoverStatusLabel->setText(
                QStringLiteral("🔍 Checking %1 unchecked novels (%2 already verified, skipped)…")
                    .arg(toProbe.size()).arg(skipped));
        } else {
            m_discoverStatusLabel->setText(
                QStringLiteral("🔍 Verifying readable chapters for %1 novels…").arg(toProbe.size()));
        }
    }
    setLoading(true);
    m_lnEngine->probeDiscoverNovels(libId, toProbe);
}

void ReadDeckWindow::stopDiscoverReadabilityCheck() {
    if (m_lnEngine)
        m_lnEngine->cancelDiscoverProbes();
    m_discoverProbing = false;
    m_singleProbeNovelKey.clear();
    m_singleProbeNovelTitle.clear();
    m_probeSkippedCount = 0;
    m_probeSkippedBrokenCount = 0;
    setLoading(false);
    if (m_discoverCheckReadableBtn)
        m_discoverCheckReadableBtn->setText(QStringLiteral("🔍 Check Readable"));
}

void ReadDeckWindow::refreshLnRepoCombo() {
    if (!m_lnRepoCombo)
        return;
    const QString libId = currentLnLibraryId();
    const LibraryProfile *lib = m_cfg.findLibrary(libId);
    QSignalBlocker block(m_lnRepoCombo);
    m_lnRepoCombo->clear();
    int repoCount = 0;
    if (lib) {
        for (const QString &u : lib->repoUrls) {
            m_lnRepoCombo->addItem(formatCompactRepoName(u), u);
            ++repoCount;
        }
    }
    if (m_lnToggleReposBtn) {
        m_lnToggleReposBtn->setText(repoCount > 0 ? QStringLiteral("Repos (%1)").arg(repoCount)
                                                  : QStringLiteral("+ Repo"));
        const bool expand = (repoCount == 0);
        if (m_lnReposCard && expand && !m_lnReposCard->isVisible()) {
            m_lnToggleReposBtn->setChecked(true);
            m_lnReposCard->setVisible(true);
        } else if (m_lnReposCard && repoCount > 0 && !m_lnRepoPlugins.isEmpty()) {
            m_lnToggleReposBtn->setChecked(false);
            m_lnReposCard->setVisible(false);
        }
    }
}

void ReadDeckWindow::rebuildLnLangCombo() {
    if (!m_lnLangCombo)
        return;
    const QString libId = currentLnLibraryId();
    const LibraryProfile *lib = m_cfg.findLibrary(libId);
    QString desiredLang = m_lnLangCombo->currentData().toString().trimmed();
    if (desiredLang.isEmpty() && lib && !lib->preferredLang.isEmpty())
        desiredLang = lib->preferredLang.trimmed();

    QSet<QString> langSet;
    for (const auto &p : m_lnRepoPlugins) {
        const QString l = p.lang.trimmed();
        if (!l.isEmpty())
            langSet.insert(l);
    }
    QStringList langs = langSet.values();
    std::sort(langs.begin(), langs.end(), [](const QString &a, const QString &b) {
        if (a.compare(QLatin1String("English"), Qt::CaseInsensitive) == 0) return true;
        if (b.compare(QLatin1String("English"), Qt::CaseInsensitive) == 0) return false;
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });

    QSignalBlocker block(m_lnLangCombo);
    m_lnLangCombo->clear();
    m_lnLangCombo->addItem(QStringLiteral("All Langs"), QString());
    for (const QString &l : langs)
        m_lnLangCombo->addItem(l, l);
    const int idx = m_lnLangCombo->findData(desiredLang);
    m_lnLangCombo->setCurrentIndex(idx >= 0 ? idx : 0);
}

void ReadDeckWindow::updateSelectedLnPluginCard(int row) {
    const bool valid = (row >= 0 && row < m_lnFilteredRepoPlugins.size());
    const bool installed = valid && m_lnFilteredRepoPlugins.at(row).installed;
    if (m_lnInstallPluginBtn)
        m_lnInstallPluginBtn->setEnabled(valid);
    if (m_lnUninstallPluginBtn) {
        m_lnUninstallPluginBtn->setVisible(installed);
        m_lnUninstallPluginBtn->setEnabled(installed);
    }
    if (m_lnBrowseThisPluginBtn) {
        m_lnBrowseThisPluginBtn->setVisible(installed);
        m_lnBrowseThisPluginBtn->setEnabled(installed);
    }

    if (!valid) {
        if (m_lnPluginDetailTitle)
            m_lnPluginDetailTitle->setText(m_lnRepoPlugins.isEmpty()
                                               ? QStringLiteral("No Plugin Repository Synced")
                                               : QStringLiteral("No matching sources"));
        if (m_lnPluginDetailMeta)
            m_lnPluginDetailMeta->setText(
                QStringLiteral("Tap Repos above to add a plugins.min.json URL, or clear your search/language filter."));
        if (m_lnInstallPluginBtn)
            m_lnInstallPluginBtn->setText(QStringLiteral("Install Source"));
        return;
    }

    const auto &p = m_lnFilteredRepoPlugins.at(row);
    if (m_lnPluginDetailTitle)
        m_lnPluginDetailTitle->setText(p.name + (p.installed ? QStringLiteral("  [Installed ✓]") : QString()));
    QStringList meta;
    if (!p.lang.isEmpty()) meta.append(p.lang);
    if (!p.version.isEmpty()) meta.append(QStringLiteral("v") + p.version);
    if (!p.site.isEmpty()) meta.append(p.site);
    if (p.hasUpdate) meta.append(QStringLiteral("Update Available"));
    if (m_lnPluginDetailMeta)
        m_lnPluginDetailMeta->setText(meta.join(QStringLiteral("  ·  ")));
    if (m_lnInstallPluginBtn) {
        m_lnInstallPluginBtn->setText(p.hasUpdate ? QStringLiteral("Update Source")
                                                  : (p.installed ? QStringLiteral("Reinstall") : QStringLiteral("Install Source")));
    }
}

void ReadDeckWindow::activateLnPluginRow(int row) {
    if (row < 0 || row >= m_lnFilteredRepoPlugins.size())
        return;
    m_lnPluginsList->setCurrentRow(row);
    const auto &p = m_lnFilteredRepoPlugins.at(row);
    if (p.installed && !p.hasUpdate) {
        if (m_lnBrowseThisPluginBtn)
            m_lnBrowseThisPluginBtn->click();
    } else {
        if (m_lnInstallPluginBtn)
            m_lnInstallPluginBtn->click();
    }
}

void ReadDeckWindow::applyLnPluginFilter() {
    if (!m_lnPluginsList)
        return;
    const QString q = m_lnPluginFilterEdit ? m_lnPluginFilterEdit->text().trimmed().toLower() : QString();
    const QString langFilter = m_lnLangCombo ? m_lnLangCombo->currentData().toString().trimmed() : QString();
    const QString prevSelectedId = (m_lnPluginsList->currentRow() >= 0 &&
                                    m_lnPluginsList->currentRow() < m_lnFilteredRepoPlugins.size())
                                       ? m_lnFilteredRepoPlugins.at(m_lnPluginsList->currentRow()).id
                                       : QString();

    m_lnFilteredRepoPlugins.clear();
    m_lnPluginsList->clear();

    QSet<QString> installedIds;
    for (const auto &ip : m_lnInstalledPlugins)
        installedIds.insert(ip.id);

    for (auto p : m_lnRepoPlugins) {
        p.installed = installedIds.contains(p.id);
        if (!langFilter.isEmpty() && p.lang.compare(langFilter, Qt::CaseInsensitive) != 0)
            continue;
        if (!q.isEmpty()) {
            const bool match = p.name.toLower().contains(q) ||
                               p.id.toLower().contains(q) ||
                               p.lang.toLower().contains(q) ||
                               p.site.toLower().contains(q);
            if (!match)
                continue;
        }
        m_lnFilteredRepoPlugins.append(p);
    }

    std::sort(m_lnFilteredRepoPlugins.begin(), m_lnFilteredRepoPlugins.end(),
              [this](const LnPluginMeta &a, const LnPluginMeta &b) {
                  if (!m_lnSortAlpha && a.installed != b.installed)
                      return a.installed;
                  const int cmp = a.name.compare(b.name, Qt::CaseInsensitive);
                  return (cmp != 0) ? (cmp < 0) : (a.lang.compare(b.lang, Qt::CaseInsensitive) < 0);
              });

    int restoreRow = 0;
    for (int i = 0; i < m_lnFilteredRepoPlugins.size(); ++i) {
        const auto &p = m_lnFilteredRepoPlugins.at(i);
        if (!prevSelectedId.isEmpty() && p.id == prevSelectedId)
            restoreRow = i;
        auto *it = new QListWidgetItem(formatLnPluginLine(p), m_lnPluginsList);
        it->setSizeHint(QSize(0, 58));
    }

    if (!m_lnFilteredRepoPlugins.isEmpty()) {
        m_lnPluginsList->setCurrentRow(restoreRow);
        updateSelectedLnPluginCard(restoreRow);
    } else {
        updateSelectedLnPluginCard(-1);
    }
    syncStageLibraryBrowser();
}

void ReadDeckWindow::openLnNovelDetail(const LnNovel &novel, int returnTab) {
    m_lnActiveNovel = novel;
    m_lnDetailReturnTab = returnTab;
    if (m_tabStack->currentIndex() != TabLibrary) {
        m_tabStack->setCurrentIndex(TabLibrary);
        m_headerBar->setActiveTab(TabLibrary);
    }
    if (m_libraryModeStack->currentIndex() != 1)
        m_libraryModeStack->setCurrentIndex(1);
    m_lnSubStack->setCurrentIndex(1);
    m_lnChFilterMode = 0;
    if (m_lnChFilterAllBtn) m_lnChFilterAllBtn->setChecked(true);
    if (m_lnChFilterUnreadBtn) m_lnChFilterUnreadBtn->setChecked(false);
    if (m_lnChFilterCachedBtn) m_lnChFilterCachedBtn->setChecked(false);
    populateLnNovelDetailUi();
    updateDualScreenListVisibility();
    setLoading(true);
    m_lnEngine->fetchNovelDetails(novel.libraryId, novel.pluginId, novel.path);
}

void ReadDeckWindow::populateLnNovelDetailUi() {
    m_lnDetailTitleLabel->setText(m_lnActiveNovel.displayTitle());
    const QString key = m_lnActiveNovel.uniqueKey();
    const int totalCh = m_lnActiveNovel.chapters.size();
    const int dlCount = m_lnActiveNovel.downloadedCount();
    const qint64 dlBytes = dlCount > 0 ? CalibreConfigStore::cachedBytesForNovel(key) : 0;

    QStringList meta;
    if (!m_lnActiveNovel.pluginName.isEmpty()) meta.append(m_lnActiveNovel.pluginName);
    if (!m_lnActiveNovel.author.isEmpty()) meta.append(m_lnActiveNovel.author);
    if (!m_lnActiveNovel.status.isEmpty() && m_lnActiveNovel.status != QLatin1String("Unknown"))
        meta.append(m_lnActiveNovel.status);
    meta.append(QStringLiteral("%1 ch (%2 unread)").arg(totalCh).arg(m_lnActiveNovel.unreadCount()));
    if (dlCount > 0) {
        meta.append(dlCount >= totalCh
                        ? QStringLiteral("✓ Offline (%1)").arg(CalibreConfigStore::formatByteSize(dlBytes))
                        : QStringLiteral("☑ %1/%2 offline (%3)").arg(dlCount).arg(totalCh).arg(CalibreConfigStore::formatByteSize(dlBytes)));
    }
    m_lnDetailMetaLabel->setText(meta.join(QStringLiteral("  ·  ")));

    QString body = elideClean(m_lnActiveNovel.summary, 320);
    if (!m_lnActiveNovel.genres.trimmed().isEmpty()) {
        body = QStringLiteral("Genres: %1\n%2")
                   .arg(elideClean(m_lnActiveNovel.genres, 96),
                        body.isEmpty() ? QStringLiteral("Drag the top screen's side bar to jump chapters.") : body);
    } else if (body.isEmpty()) {
        body = QStringLiteral("Tap a chapter on the top screen, or long-press a chapter for offline download options.");
    }
    m_lnDetailSummaryLabel->setText(body);
    m_lnToggleLibraryBtn->setText(m_lnActiveNovel.inLibrary ? QStringLiteral("★ In Library") : QStringLiteral("+ Library"));

    if (m_coverPixmaps.contains(key)) {
        m_lnDetailCoverLabel->setPixmap(duoshared::roundedCoverPixmap(m_coverPixmaps.value(key), QSize(96, 140), 7));
    } else {
        m_lnDetailCoverLabel->setPixmap(duoshared::renderDualScreenAppIconPixmap(76, duoshared::AppId::DuoRead));
        if (m_client && !m_lnActiveNovel.cover.isEmpty())
            m_client->requestCover(key, m_lnActiveNovel.cover);
    }
    const int qIdx = findDownloadJobIndex(key);
    const bool inQueue = (qIdx >= 0);
    const QString qStatus = inQueue ? m_downloadQueue.at(qIdx).status : QString();
    const bool isDownloadingThis = (inQueue && qStatus == QLatin1String("Downloading"));
    if (m_lnDetailDlBar) {
        if (inQueue) {
            const auto &job = m_downloadQueue.at(qIdx);
            m_lnDetailDlBar->setRange(0, std::max(1, job.totalCount));
            m_lnDetailDlBar->setValue(job.doneCount);
            if (isDownloadingThis) {
                m_lnDetailDlBar->setFormat(QStringLiteral("⬇ %1 / %2 ch (%p%)").arg(job.doneCount).arg(job.totalCount));
            } else if (qStatus == QLatin1String("Paused")) {
                m_lnDetailDlBar->setFormat(QStringLiteral("⏸ Paused: %1 / %2 ch").arg(job.doneCount).arg(job.totalCount));
            } else {
                m_lnDetailDlBar->setFormat(QStringLiteral("⏳ Queued (#%1 in queue)").arg(qIdx + 1));
            }
            m_lnDetailDlBar->show();
        } else {
            m_lnDetailDlBar->hide();
        }
    }
    if (m_lnDownloadChaptersBtn) {
        if (isDownloadingThis) {
            m_lnDownloadChaptersBtn->setText(QStringLiteral("⏹ Cancel Download"));
        } else if (inQueue && qStatus == QLatin1String("Paused")) {
            m_lnDownloadChaptersBtn->setText(QStringLiteral("▶ Resume Download"));
        } else if (inQueue) {
            m_lnDownloadChaptersBtn->setText(QStringLiteral("⏳ Queued (#%1) — Queue").arg(qIdx + 1));
        } else if (totalCh > 0 && dlCount >= totalCh) {
            m_lnDownloadChaptersBtn->setText(QStringLiteral("✓ All %1 Offline").arg(totalCh));
        } else if (dlCount > 0 && totalCh > dlCount) {
            m_lnDownloadChaptersBtn->setText(QStringLiteral("⬇ Download Remaining (%1)").arg(totalCh - dlCount));
        } else if (totalCh > 0) {
            m_lnDownloadChaptersBtn->setText(QStringLiteral("⬇ Download All (%1)").arg(totalCh));
        } else {
            m_lnDownloadChaptersBtn->setText(QStringLiteral("⬇ Download All"));
        }
    }
    rebuildVisibleChaptersList();
}

void ReadDeckWindow::rebuildVisibleChaptersList() {
    m_lnVisibleChapterIndices.clear();
    m_lnChaptersList->setUpdatesEnabled(false);
    m_lnChaptersList->clear();

    const int total = m_lnActiveNovel.chapters.size();
    m_lnVisibleChapterIndices.reserve(total);
    for (int k = 0; k < total; ++k) {
        const int idx = m_lnChSortDesc ? (total - 1 - k) : k;
        const auto &ch = m_lnActiveNovel.chapters.at(idx);
        if (m_lnChFilterMode == 1 && ch.read)
            continue;
        if (m_lnChFilterMode == 2 && !ch.downloaded)
            continue;
        m_lnVisibleChapterIndices.append(idx);
        const QString checkBox = ch.downloaded ? QStringLiteral("☑  ") : QStringLiteral("☐  ");
        QString label = checkBox + (ch.name.isEmpty() ? QStringLiteral("Chapter %1").arg(idx + 1) : ch.name);
        QStringList tags;
        tags.append(ch.downloaded ? QStringLiteral("Offline copy") : QStringLiteral("Online"));
        if (ch.read) tags.append(QStringLiteral("✓ Read"));
        if (!ch.releaseTime.isEmpty()) tags.append(ch.releaseTime);
        label += QLatin1Char('\n') + tags.join(QStringLiteral(" · "));
        auto *it = new QListWidgetItem(label, m_lnChaptersList);
        it->setSizeHint(QSize(0, 62));
        if (ch.downloaded)
            it->setForeground(QColor(52, 211, 153));
    }

    if (!m_lnVisibleChapterIndices.isEmpty()) {
        int selVisRow = 0;
        for (int r = 0; r < m_lnVisibleChapterIndices.size(); ++r) {
            if (m_lnVisibleChapterIndices.at(r) == m_lnActiveNovel.lastChapter) {
                selVisRow = r;
                break;
            }
        }
        m_lnChaptersList->setCurrentRow(selVisRow);
    }
    m_lnChaptersList->setUpdatesEnabled(true);
    updateLnDetailChapterActionButton();
    syncStageLibraryBrowser();
}

void ReadDeckWindow::startReadingLnNovel(const LnNovel &novel, int chapterIdx, double scrollRatio) {
    if (novel.chapters.isEmpty())
        return;
    m_lnReadingNovel = novel;
    m_lnReadingNovel.lastReadEpochMs = QDateTime::currentMSecsSinceEpoch();
    m_currentBook = novel.toReaderBook();

    int savedCh = chapterIdx;
    double savedRatio = scrollRatio;
    bool isRead = false;
    if (CalibreConfigStore::loadReadingProgress(m_currentBook.uniqueKey(), &savedCh, &savedRatio, &isRead) &&
        chapterIdx == novel.lastChapter && scrollRatio == novel.lastScrollRatio) {
        m_currentBook.isRead = isRead;
    }
    const int targetCh = std::clamp(chapterIdx, 0, static_cast<int>(novel.chapters.size()) - 1);
    m_currentBook.lastChapter = targetCh;
    m_currentBook.lastScrollRatio = scrollRatio;

    // Defer non-critical config & novel lastReadEpochMs writes until after Frame 1 paints!
    m_cfg.lastBookKey = m_currentBook.uniqueKey();
    scheduleConfigSave(false);
    if (m_lnReadingNovel.inLibrary) {
        scheduleLnNovelSave(m_lnReadingNovel, false);
        m_lnSavedNovelsDirty = true;
    }

    if (m_stage) {
        m_stage->prepareReaderSettings(buildCurrentReaderStyle(), m_cfg.continuousScroll, isPageModeActive());
        m_stage->openLnNovel(m_lnReadingNovel, targetCh, scrollRatio);
    }
    updateReaderTabVisibility();
    startOrResetReadingSession();
    openReaderSubsection(ReaderViewHome);
    switchTab(TabReader);
    if (m_retryChapterBtn)
        m_retryChapterBtn->hide();
    if (m_migrateChapterBtn)
        m_migrateChapterBtn->hide();
    refreshBookmarksList();
    refreshManualNotesUi();
    refreshChapterIllustrations();
    // Defer Entity Memory extraction lazily until the user actually opens Reader Tools -> Memory!
    if (m_lastEntitiesBookKey != m_currentBook.uniqueKey()) {
        m_entities.clear();
        m_filteredEntities.clear();
        m_lastEntitiesBookKey.clear();
        if (m_memEntitiesTabBtn)
            m_memEntitiesTabBtn->setText(QStringLiteral("🧠 Entities"));
    }
    updateReaderDeckLabels();
}

void ReadDeckWindow::exportLocalBackup() {
    const QString outDir = duoshared::DuoPaths::backupsDir();
    QDir().mkpath(outDir);
    const QString outPath = outDir + QStringLiteral("/duoread-backup.json");

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("exportedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));

    auto loadRaw = [](const QString &p) -> QJsonObject {
        QFile f(p);
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject{};
    };
    root.insert(QStringLiteral("config"), loadRaw(CalibreConfigStore::configPath()));
    root.insert(QStringLiteral("readingState"), loadRaw(CalibreConfigStore::statePath()));

    QJsonObject lnNovelsByLib;
    for (const auto &lib : m_cfg.libraries) {
        if (lib.type == LibraryType::LnReader)
            lnNovelsByLib.insert(lib.id, loadRaw(CalibreConfigStore::lnReaderLibraryNovelsFile(lib.id)));
    }
    root.insert(QStringLiteral("lnNovels"), lnNovelsByLib);

    QSaveFile f(outPath);
    if (f.open(QIODevice::WriteOnly)) {
        const QByteArray bytes = QJsonDocument(root).toJson(QJsonDocument::Indented);
        if (f.write(bytes) == bytes.size() && f.commit()) {
            if (m_backupStatusLabel)
                m_backupStatusLabel->setText(QStringLiteral("Backup saved to %1").arg(outPath));
            return;
        }
    }
    if (m_backupStatusLabel)
        m_backupStatusLabel->setText(QStringLiteral("Backup export failed."));
}

void ReadDeckWindow::importLocalBackup() {
    QString inPath = duoshared::DuoPaths::backupsDir() + QStringLiteral("/duoread-backup.json");
    if (!QFileInfo::exists(inPath))
        inPath = duoshared::DuoPaths::xdgDataHome() + QStringLiteral("/duoread/backup.json");
    QFile f(inPath);
    if (!f.open(QIODevice::ReadOnly)) {
        if (m_backupStatusLabel)
            m_backupStatusLabel->setText(QStringLiteral("No backup found at %1").arg(inPath));
        return;
    }
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    auto writeRaw = [](const QString &p, const QJsonObject &obj) {
        if (obj.isEmpty())
            return;
        QDir().mkpath(QFileInfo(p).absolutePath());
        QSaveFile sf(p);
        if (sf.open(QIODevice::WriteOnly)) {
            const QByteArray bytes = QJsonDocument(obj).toJson(QJsonDocument::Indented);
            if (sf.write(bytes) == bytes.size())
                sf.commit();
        }
    };
    writeRaw(CalibreConfigStore::configPath(), root.value(QStringLiteral("config")).toObject());
    writeRaw(CalibreConfigStore::statePath(), root.value(QStringLiteral("readingState")).toObject());
    const QJsonObject lnMap = root.value(QStringLiteral("lnNovels")).toObject();
    for (auto it = lnMap.begin(); it != lnMap.end(); ++it)
        writeRaw(CalibreConfigStore::lnReaderLibraryNovelsFile(it.key()), it.value().toObject());

    m_cfg = CalibreConfigStore::loadConfig();
    rebuildLibrarySwitcherBar();
    refreshLibraryManagerList();
    refreshLnSavedNovels();
    if (m_backupStatusLabel)
        m_backupStatusLabel->setText(QStringLiteral("Restored backup from %1").arg(inPath));
}

// --- LNReader Engine Signal Handlers ---

void ReadDeckWindow::onLnRepositoryLoaded(const QString &libraryId,
                                          const QString &repoUrl,
                                          bool ok,
                                          const QVector<LnPluginMeta> &plugins,
                                          const QString &error) {
    Q_UNUSED(repoUrl);
    setLoading(false);
    if (libraryId != currentLnLibraryId())
        return;
    if (!ok) {
        m_lnPluginStatusLabel->setText(QStringLiteral("Repo sync failed: ") + error);
        return;
    }
    m_lnRepoPlugins = plugins;
    m_lnPluginStatusLabel->setText(QStringLiteral("Synced %1 available sources from repository.").arg(plugins.size()));
    rebuildLnLangCombo();
    refreshLnRepoCombo();
    applyLnPluginFilter();
}

void ReadDeckWindow::onLnPluginInstalled(const QString &libraryId,
                                         bool ok,
                                         const LnPluginMeta &plugin,
                                         const QString &error) {
    setLoading(false);
    if (libraryId != currentLnLibraryId())
        return;
    if (!ok) {
        m_lnPluginStatusLabel->setText(QStringLiteral("Install failed: ") + error);
        return;
    }
    m_lnPluginStatusLabel->setText(QStringLiteral("Installed %1 (v%2) cleanly!").arg(plugin.name, plugin.version));
    refreshLnInstalledPluginsUi();
}

void ReadDeckWindow::onLnPluginUninstalled(const QString &libraryId, const QString &pluginId) {
    if (libraryId != currentLnLibraryId())
        return;
    m_lnPluginStatusLabel->setText(QStringLiteral("Uninstalled plugin %1.").arg(pluginId));
    refreshLnInstalledPluginsUi();
}

void ReadDeckWindow::onLnNovelsListed(const QString &libraryId,
                                      const QString &pluginId,
                                      const QString &mode,
                                      int pageNo,
                                      bool ok,
                                      const QVector<LnNovel> &novels,
                                      const QString &error) {
    setLoading(false);
    m_discoverLoadingMore = false;
    if (libraryId != currentLnLibraryId())
        return;
    if (!m_discoverSourceId.isEmpty() && pluginId != m_discoverSourceId)
        return;
    if (!ok) {
        if (m_discoverAppendMode)
            m_discoverHasMore = false;
        m_discoverStatusLabel->setText(QStringLiteral("Source error: ") + error);
        if (m_discoverPageLabel)
            m_discoverPageLabel->setText(QStringLiteral("%1 loaded").arg(m_discoverNovels.size()));
        return;
    }
    // Hydrate saved tags/favorite/offline/library state onto incoming Discover novels in O(1) lookup!
    QHash<QString, LnNovel> savedByNorm;
    QHash<QString, LnNovel> savedByKey;
    for (const auto &sv : m_lnAllSavedNovels) {
        const QString nk = normalizedNovelIdentityKey(sv.pluginId, sv.path);
        if (!nk.isEmpty())
            savedByNorm.insert(nk, sv);
        savedByKey.insert(sv.uniqueKey(), sv);
    }

    const bool appending = m_discoverAppendMode && (pageNo > 1);
    if (!appending) {
        m_discoverNovels.clear();
        m_discoverSeenKeys.clear();
        m_discoverList->clear();
    }

    QVector<StageListEntry> appendedEntries;
    appendedEntries.reserve(novels.size());
    int addedCount = 0;

    for (auto n : novels) {
        const QString key = n.uniqueKey();
        if (m_discoverSeenKeys.contains(key))
            continue;
        m_discoverSeenKeys.insert(key);
        int dlCount = 0;
        int totalCh = 0;
        const QString normKey = normalizedNovelIdentityKey(n.pluginId, n.path);
        const bool inLib = (!normKey.isEmpty() && savedByNorm.contains(normKey)) || savedByKey.contains(key);
        if (inLib) {
            const auto &sv = (!normKey.isEmpty() && savedByNorm.contains(normKey))
                                 ? savedByNorm.value(normKey)
                                 : savedByKey.value(key);
            n.inLibrary = true;
            n.favorite = sv.favorite;
            n.tags = sv.tags;
            n.tagTimestamps = sv.tagTimestamps;
            n.chapters = sv.chapters;
            dlCount = sv.downloadedCount();
            totalCh = sv.chapters.size();
        } else {
            n.inLibrary = false;
            dlCount = CalibreConfigStore::countCachedChaptersForNovel(key);
        }
        const auto h = CalibreConfigStore::lookupNovelHealth(m_novelHealth, n);
        m_discoverNovels.append(n);
        ++addedCount;
        const QString line = formatLnNovelLine(n, false);
        if (m_lastDualScreen) {
            m_discoverList->addItem(line);
        } else {
            QPixmap covPx = m_coverPixmaps.contains(key)
                                ? duoshared::roundedCoverPixmap(m_coverPixmaps.value(key), QSize(kListCoverW, kListCoverH), 6)
                                : duoshared::placeholderCoverIcon(QSize(kListCoverW, kListCoverH), 6).pixmap(kListCoverW, kListCoverH);
            const QIcon ic(applyCoverBadges(covPx, h.broken, dlCount, totalCh, n.inLibrary));
            auto *item = new QListWidgetItem(ic, line, m_discoverList);
            item->setSizeHint(QSize(0, 74));
            if (m_client && !n.cover.isEmpty() && !m_coverPixmaps.contains(key))
                m_client->requestCover(key, n.cover);
        }
        if (appending) {
            const int nl = line.indexOf(QLatin1Char('\n'));
            appendedEntries.append(StageListEntry{
                nl >= 0 ? line.left(nl) : line,
                nl >= 0 ? line.mid(nl + 1) : QString(),
                key, n.cover, h.broken, h.reason, dlCount, totalCh, n.inLibrary});
        }
    }

    if (addedCount == 0)
        m_discoverHasMore = false;
    if (m_discoverPageLabel)
        m_discoverPageLabel->setText(QStringLiteral("%1 loaded").arg(m_discoverNovels.size()));

    if (!appending) {
        if (!m_discoverNovels.isEmpty()) {
            m_discoverList->setCurrentRow(0);
            updateDiscoverPreviewCard(0);
        } else {
            updateDiscoverPreviewCard(-1);
        }
        syncStageLibraryBrowser();
    } else if (m_stage && m_lastDualScreen && m_tabStack && m_tabStack->currentIndex() == TabDiscover) {
        m_stage->appendLibraryBrowserEntries(buildDiscoverStageTitle(), appendedEntries, false);
    }
    m_discoverStatusLabel->setText(
        QStringLiteral("%1 · Pages 1–%2 (%3 novels%4)")
            .arg(mode)
            .arg(pageNo)
            .arg(m_discoverNovels.size())
            .arg(m_discoverHasMore ? QStringLiteral(" · Scroll down for more") : QStringLiteral(" · End of feed")));
}

void ReadDeckWindow::onLnGlobalBrowseChunk(const QString &libraryId,
                                           const QString &pluginId,
                                           const QString &pluginName,
                                           int pageNo,
                                           bool showLatest,
                                           const QVector<LnNovel> &novels) {
    Q_UNUSED(pluginId);
    Q_UNUSED(pluginName);
    if (libraryId != currentLnLibraryId() || !m_discoverSourceId.isEmpty() || !m_discoverQuery.isEmpty())
        return;
    if (pageNo != m_discoverPage || showLatest != m_discoverLatest)
        return;
    QHash<QString, LnNovel> savedByNorm;
    QHash<QString, LnNovel> savedByKey;
    for (const auto &sv : m_lnAllSavedNovels) {
        const QString nk = normalizedNovelIdentityKey(sv.pluginId, sv.path);
        if (!nk.isEmpty())
            savedByNorm.insert(nk, sv);
        savedByKey.insert(sv.uniqueKey(), sv);
    }

    QVector<StageListEntry> chunkEntries;
    chunkEntries.reserve(novels.size());
    for (auto n : novels) {
        const QString key = n.uniqueKey();
        if (m_discoverSeenKeys.contains(key))
            continue;
        m_discoverSeenKeys.insert(key);
        int dlCount = 0;
        int totalCh = 0;
        const QString normKey = normalizedNovelIdentityKey(n.pluginId, n.path);
        const bool inLib = (!normKey.isEmpty() && savedByNorm.contains(normKey)) || savedByKey.contains(key);
        if (inLib) {
            const auto &sv = (!normKey.isEmpty() && savedByNorm.contains(normKey))
                                 ? savedByNorm.value(normKey)
                                 : savedByKey.value(key);
            n.inLibrary = true;
            n.favorite = sv.favorite;
            n.tags = sv.tags;
            n.tagTimestamps = sv.tagTimestamps;
            n.chapters = sv.chapters;
            dlCount = sv.downloadedCount();
            totalCh = sv.chapters.size();
        } else {
            n.inLibrary = false;
            dlCount = CalibreConfigStore::countCachedChaptersForNovel(key);
        }
        const auto h = CalibreConfigStore::lookupNovelHealth(m_novelHealth, n);
        m_discoverNovels.append(n);
        const QString line = formatLnNovelLine(n, true);
        if (m_lastDualScreen) {
            m_discoverList->addItem(line);
        } else {
            QPixmap covPx = m_coverPixmaps.contains(key)
                                ? duoshared::roundedCoverPixmap(m_coverPixmaps.value(key), QSize(kListCoverW, kListCoverH), 6)
                                : duoshared::placeholderCoverIcon(QSize(kListCoverW, kListCoverH), 6).pixmap(kListCoverW, kListCoverH);
            const QIcon ic(applyCoverBadges(covPx, h.broken, dlCount, totalCh, n.inLibrary));
            auto *item = new QListWidgetItem(ic, line, m_discoverList);
            item->setSizeHint(QSize(0, 74));
            if (m_client && !n.cover.isEmpty() && !m_coverPixmaps.contains(key))
                m_client->requestCover(key, n.cover);
        }
        const int nl = line.indexOf(QLatin1Char('\n'));
        chunkEntries.append(StageListEntry{
            nl >= 0 ? line.left(nl) : line,
            nl >= 0 ? line.mid(nl + 1) : QString(),
            key, n.cover, h.broken, h.reason, dlCount, totalCh, n.inLibrary});
    }
    if (m_discoverPageLabel)
        m_discoverPageLabel->setText(QStringLiteral("%1 loaded").arg(m_discoverNovels.size()));
    if (m_discoverList->currentRow() < 0 && !m_discoverNovels.isEmpty()) {
        m_discoverList->setCurrentRow(0);
        updateDiscoverPreviewCard(0);
    }
    if (m_stage && m_lastDualScreen && m_tabStack && m_tabStack->currentIndex() == TabDiscover)
        m_stage->appendLibraryBrowserEntries(buildDiscoverStageTitle(), chunkEntries, false);
}

void ReadDeckWindow::onLnGlobalBrowseFinished(const QString &libraryId,
                                              int pageNo,
                                              bool showLatest,
                                              int totalNovels,
                                              int okSources,
                                              int failedSources) {
    setLoading(false);
    m_discoverLoadingMore = false;
    if (libraryId != currentLnLibraryId() || !m_discoverSourceId.isEmpty() || !m_discoverQuery.isEmpty())
        return;
    if (totalNovels <= 0)
        m_discoverHasMore = false;
    if (m_discoverPageLabel)
        m_discoverPageLabel->setText(QStringLiteral("%1 loaded").arg(m_discoverNovels.size()));
    const QString mode = showLatest ? QStringLiteral("Latest") : QStringLiteral("Popular");
    if (failedSources > 0) {
        m_discoverStatusLabel->setText(
            QStringLiteral("Global %1 · Pages 1–%2 · %3 novels (%4/%5 sources ok)")
                .arg(mode).arg(pageNo).arg(m_discoverNovels.size()).arg(okSources).arg(okSources + failedSources));
    } else {
        m_discoverStatusLabel->setText(
            QStringLiteral("Global %1 · Pages 1–%2 · %3 novels (%4 %5 · scroll for more)")
                .arg(mode).arg(pageNo).arg(m_discoverNovels.size()).arg(okSources)
                .arg(okSources == 1 ? QStringLiteral("source") : QStringLiteral("sources")));
    }
    if (m_stage && m_lastDualScreen && m_tabStack && m_tabStack->currentIndex() == TabDiscover)
        m_stage->setBrowserTitle(buildDiscoverStageTitle());
}

void ReadDeckWindow::onLnGlobalSearchChunk(const QString &libraryId,
                                           const QString &pluginId,
                                           const QString &pluginName,
                                           const QVector<LnNovel> &novels) {
    Q_UNUSED(pluginId);
    Q_UNUSED(pluginName);
    if (libraryId != currentLnLibraryId() || !m_discoverSourceId.isEmpty() || m_discoverQuery.isEmpty())
        return;
    QHash<QString, LnNovel> savedByNorm;
    QHash<QString, LnNovel> savedByKey;
    for (const auto &sv : m_lnAllSavedNovels) {
        const QString nk = normalizedNovelIdentityKey(sv.pluginId, sv.path);
        if (!nk.isEmpty())
            savedByNorm.insert(nk, sv);
        savedByKey.insert(sv.uniqueKey(), sv);
    }

    QVector<StageListEntry> chunkEntries;
    chunkEntries.reserve(novels.size());
    for (auto n : novels) {
        const QString key = n.uniqueKey();
        if (m_discoverSeenKeys.contains(key))
            continue;
        m_discoverSeenKeys.insert(key);
        int dlCount = 0;
        int totalCh = 0;
        const QString normKey = normalizedNovelIdentityKey(n.pluginId, n.path);
        const bool inLib = (!normKey.isEmpty() && savedByNorm.contains(normKey)) || savedByKey.contains(key);
        if (inLib) {
            const auto &sv = (!normKey.isEmpty() && savedByNorm.contains(normKey))
                                 ? savedByNorm.value(normKey)
                                 : savedByKey.value(key);
            n.inLibrary = true;
            n.favorite = sv.favorite;
            n.tags = sv.tags;
            n.tagTimestamps = sv.tagTimestamps;
            n.chapters = sv.chapters;
            dlCount = sv.downloadedCount();
            totalCh = sv.chapters.size();
        } else {
            n.inLibrary = false;
            dlCount = CalibreConfigStore::countCachedChaptersForNovel(key);
        }
        const auto h = CalibreConfigStore::lookupNovelHealth(m_novelHealth, n);
        m_discoverNovels.append(n);
        const QString line = formatLnNovelLine(n, true);
        if (m_lastDualScreen) {
            m_discoverList->addItem(line);
        } else {
            QPixmap covPx = m_coverPixmaps.contains(key)
                                ? duoshared::roundedCoverPixmap(m_coverPixmaps.value(key), QSize(kListCoverW, kListCoverH), 6)
                                : duoshared::placeholderCoverIcon(QSize(kListCoverW, kListCoverH), 6).pixmap(kListCoverW, kListCoverH);
            const QIcon ic(applyCoverBadges(covPx, h.broken, dlCount, totalCh, n.inLibrary));
            auto *item = new QListWidgetItem(ic, line, m_discoverList);
            item->setSizeHint(QSize(0, 74));
            if (m_client && !n.cover.isEmpty() && !m_coverPixmaps.contains(key))
                m_client->requestCover(key, n.cover);
        }
        const int nl = line.indexOf(QLatin1Char('\n'));
        chunkEntries.append(StageListEntry{
            nl >= 0 ? line.left(nl) : line,
            nl >= 0 ? line.mid(nl + 1) : QString(),
            key, n.cover, h.broken, h.reason, dlCount, totalCh, n.inLibrary});
    }
    if (m_discoverPageLabel)
        m_discoverPageLabel->setText(QStringLiteral("%1 found").arg(m_discoverNovels.size()));
    if (m_discoverList->currentRow() < 0 && !m_discoverNovels.isEmpty()) {
        m_discoverList->setCurrentRow(0);
        updateDiscoverPreviewCard(0);
    }
    if (m_stage && m_lastDualScreen && m_tabStack && m_tabStack->currentIndex() == TabDiscover)
        m_stage->appendLibraryBrowserEntries(buildDiscoverStageTitle(), chunkEntries, false);
}

void ReadDeckWindow::onLnGlobalSearchFinished(const QString &libraryId, int totalMatches) {
    setLoading(false);
    m_discoverLoadingMore = false;
    m_discoverHasMore = false;
    if (libraryId != currentLnLibraryId() || !m_discoverSourceId.isEmpty() || m_discoverQuery.isEmpty())
        return;
    if (m_discoverPageLabel)
        m_discoverPageLabel->setText(QStringLiteral("%1 found").arg(m_discoverNovels.size()));
    m_discoverStatusLabel->setText(QStringLiteral("Found %1 matches across installed sources.").arg(totalMatches));
    if (m_stage && m_lastDualScreen && m_tabStack && m_tabStack->currentIndex() == TabDiscover)
        m_stage->setBrowserTitle(buildDiscoverStageTitle());
}

void ReadDeckWindow::onLnNovelDetailsLoaded(const QString &libraryId,
                                            const QString &pluginId,
                                            bool ok,
                                            const LnNovel &novel,
                                            const QString &error) {
    Q_UNUSED(pluginId);
    setLoading(false);
    if (libraryId != currentLnLibraryId())
        return;
    if (!ok) {
        if (m_awaitingMigrationDetails && pluginId == m_migrationTargetCandidate.pluginId) {
            m_awaitingMigrationDetails = false;
            m_migrationInProgress = false;
            const QString msg = QStringLiteral("Migration failed: target source error (%1)").arg(error);
            if (m_lnSavedStatusLabel) m_lnSavedStatusLabel->setText(msg);
            if (m_lnDetailMetaLabel) m_lnDetailMetaLabel->setText(msg);
            if (m_readerChapterMeta) m_readerChapterMeta->setText(msg);
            return;
        }
        // Resolve any queued job that was waiting for chapter details to fail cleanly
        for (int i = m_downloadQueue.size() - 1; i >= 0; --i) {
            if (m_downloadQueue.at(i).status == QLatin1String("Fetching") &&
                m_downloadQueue.at(i).pluginId == pluginId) {
                DownloadJob failedJob = m_downloadQueue.takeAt(i);
                failedJob.status = QStringLiteral("Failed");
                failedJob.lastNote = QStringLiteral("Could not fetch chapter list: ") + error;
                failedJob.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
                m_downloadHistory.append(failedJob);
                persistDownloadQueue();
                refreshDownloadsUi();
                break;
            }
        }
        if (!m_lnActiveNovel.path.isEmpty() && m_lnActiveNovel.chapters.isEmpty())
            setNovelHealth(m_lnActiveNovel.pluginId, m_lnActiveNovel.path, m_lnActiveNovel.uniqueKey(), true, error.isEmpty() ? QStringLiteral("Load failed") : error.left(32));
        // NEVER wipe or break locally saved offline archives if the remote source went dead!
        if (!m_lnActiveNovel.chapters.isEmpty()) {
            const int dl = m_lnActiveNovel.downloadedCount();
            m_lnDetailMetaLabel->setText(
                QStringLiteral("Offline Archive (%1/%2 chapters saved locally)  ·  Source unreachable: %3")
                    .arg(dl)
                    .arg(m_lnActiveNovel.chapters.size())
                    .arg(error));
        } else {
            m_lnDetailMetaLabel->setText(QStringLiteral("Failed to load novel: ") + error);
        }
        return;
    }
    if (novel.chapters.isEmpty())
        setNovelHealth(novel.pluginId, novel.path, novel.uniqueKey(), true, QStringLiteral("No chapters"));
    else
        setNovelHealth(novel.pluginId, novel.path, novel.uniqueKey(), false, {});

    // Complete pending 1-Tap Cross-Source Migration once target novel details arrive!
    if (m_awaitingMigrationDetails &&
        novel.pluginId == m_migrationTargetCandidate.pluginId &&
        novel.path == m_migrationTargetCandidate.path) {
        m_awaitingMigrationDetails = false;
        m_migrationInProgress = false;
        LnNovel migrated;
        if (migrateLnNovelToTarget(m_migrationSourceNovel, novel, &migrated)) {
            if (m_lnActiveNovel.uniqueKey() == m_migrationSourceNovel.uniqueKey()) {
                m_lnActiveNovel = migrated;
                populateLnNovelDetailUi();
            }
            if (m_currentBook.isLnNovel && m_lnReadingNovel.uniqueKey() == m_migrationSourceNovel.uniqueKey()) {
                startReadingLnNovel(migrated, migrated.lastChapter, migrated.lastScrollRatio);
            }
        }
        return;
    }

    if (m_lnActiveNovel.uniqueKey() == novel.uniqueKey()) {
        m_lnActiveNovel = novel;
        populateLnNovelDetailUi();
    }
    if (novel.inLibrary)
        refreshLnSavedNovels();

    // If this novel was queued for download before its chapter list was fetched, populate & start it now!
    const int fetchIdx = findDownloadJobIndex(novel.uniqueKey());
    if (fetchIdx >= 0 && m_downloadQueue.at(fetchIdx).status == QLatin1String("Fetching")) {
        if (!novel.chapters.isEmpty()) {
            DownloadJob &job = m_downloadQueue[fetchIdx];
            job.chapters = novel.chapters;
            job.totalCount = novel.chapters.size();
            job.title = novel.displayTitle();
            job.fetchingDetails = false;
            job.status = QStringLiteral("Queued");
            job.lastNote.clear();
            job.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
            persistDownloadQueue();
            startEligibleDownloadJobs();
        } else {
            DownloadJob failedJob = m_downloadQueue.takeAt(fetchIdx);
            failedJob.status = QStringLiteral("Failed");
            failedJob.lastNote = QStringLiteral("Source returned 0 chapters");
            failedJob.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
            m_downloadHistory.append(failedJob);
            persistDownloadQueue();
            refreshDownloadsUi();
        }
    }
}

void ReadDeckWindow::onLnChapterContentLoaded(const QString &novelKey,
                                              int chapterIndex,
                                              const QString &chapterPath,
                                              const QString &requestTag,
                                              bool ok,
                                              const QString &html,
                                              const QString &error) {
    Q_UNUSED(chapterPath);
    Q_UNUSED(requestTag);
    setLoading(false);
    if (!ok) {
        setNovelHealth(novelKey, true, error.isEmpty() ? QStringLiteral("Chapter 404") : error.left(32));
        m_readerChapterMeta->setText(QStringLiteral("Chapter %1 load failed: %2 — tap ⇄ Migrate to switch source")
                                         .arg(chapterIndex + 1).arg(error));
        if (m_retryChapterBtn)
            m_retryChapterBtn->show();
        if (m_migrateChapterBtn && m_currentBook.isLnNovel)
            m_migrateChapterBtn->show();
        if (m_stage)
            m_stage->showChapterError(novelKey, chapterIndex, error);
        return;
    }
    setNovelHealth(novelKey, false, {});
    if (m_retryChapterBtn)
        m_retryChapterBtn->hide();
    if (m_migrateChapterBtn)
        m_migrateChapterBtn->hide();
    if (m_lnReadingNovel.uniqueKey() == novelKey && chapterIndex >= 0 && chapterIndex < m_lnReadingNovel.chapters.size())
        m_lnReadingNovel.chapters[chapterIndex].downloaded = true;
    if (m_stage)
        m_stage->provideChapterHtml(novelKey, chapterIndex, html, false);
    refreshChapterIllustrations();
    updateReaderDeckLabels();
}

void ReadDeckWindow::onLnChapterPrefetched(const QString &novelKey,
                                           int chapterIndex,
                                           const QString &chapterPath,
                                           bool ok,
                                           const QString &html) {
    if (!ok)
        return;
    if (m_lnReadingNovel.uniqueKey() == novelKey) {
        if (chapterIndex >= 0 && chapterIndex < m_lnReadingNovel.chapters.size() &&
            m_lnReadingNovel.chapters.at(chapterIndex).path == chapterPath) {
            m_lnReadingNovel.chapters[chapterIndex].downloaded = true;
        } else {
            for (auto &ch : m_lnReadingNovel.chapters) {
                if (ch.path == chapterPath) {
                    ch.downloaded = true;
                    break;
                }
            }
        }
    }
    if (m_lnActiveNovel.uniqueKey() == novelKey) {
        int matchedIdx = -1;
        if (chapterIndex >= 0 && chapterIndex < m_lnActiveNovel.chapters.size() &&
            m_lnActiveNovel.chapters.at(chapterIndex).path == chapterPath) {
            matchedIdx = chapterIndex;
        } else {
            for (int i = 0; i < m_lnActiveNovel.chapters.size(); ++i) {
                if (m_lnActiveNovel.chapters.at(i).path == chapterPath) {
                    matchedIdx = i;
                    break;
                }
            }
        }
        if (matchedIdx >= 0) {
            m_lnActiveNovel.chapters[matchedIdx].downloaded = true;
            for (int r = 0; r < m_lnVisibleChapterIndices.size(); ++r) {
                if (m_lnVisibleChapterIndices.at(r) == matchedIdx && r < m_lnChaptersList->count()) {
                    const auto &ch = m_lnActiveNovel.chapters.at(matchedIdx);
                    const QString title = QStringLiteral("☑  ") +
                                          (ch.name.isEmpty() ? QStringLiteral("Chapter %1").arg(matchedIdx + 1) : ch.name);
                    QStringList tags;
                    tags.append(QStringLiteral("Offline copy"));
                    if (ch.read) tags.append(QStringLiteral("✓ Read"));
                    if (!ch.releaseTime.isEmpty()) tags.append(ch.releaseTime);
                    const QString lbl = title + QLatin1Char('\n') + tags.join(QStringLiteral(" · "));
                    m_lnChaptersList->item(r)->setText(lbl);
                    m_lnChaptersList->item(r)->setForeground(QColor(52, 211, 153));
                    if (m_stage && m_lastDualScreen && m_tabStack->currentIndex() == TabLibrary &&
                        m_libraryModeStack->currentIndex() == 1 && m_lnSubStack->currentIndex() == 1) {
                        m_stage->updateBrowserItemText(r, lbl);
                        m_stage->updateBrowserItemOffline(r, 1, 1);
                    }
                    break;
                }
            }
        }
    }
    if (m_stage)
        m_stage->provideChapterHtml(novelKey, chapterIndex, html, true);
}

void ReadDeckWindow::onStageChapterContentRequested(const QString &bookKey, int chapterIdx, bool isPrefetch) {
    if (!m_currentBook.isLnNovel || m_lnReadingNovel.uniqueKey() != bookKey)
        return;
    if (chapterIdx < 0 || chapterIdx >= m_lnReadingNovel.chapters.size())
        return;
    const QString chPath = m_lnReadingNovel.chapters.at(chapterIdx).path;
    if (isPrefetch) {
        m_lnEngine->prefetchChapter(m_lnReadingNovel.libraryId, m_lnReadingNovel.pluginId, bookKey, chPath, chapterIdx);
    } else {
        setLoading(true);
        m_lnEngine->fetchChapterContent(m_lnReadingNovel.libraryId, m_lnReadingNovel.pluginId,
                                        bookKey, chPath, chapterIdx, QStringLiteral("active"));
    }
}

void ReadDeckWindow::toggleLnNovelFavorite(const QString &novelKey) {
    const QString libId = currentLnLibraryId();
    if (libId.isEmpty() || novelKey.isEmpty())
        return;
    for (const auto &n : m_lnAllSavedNovels) {
        if (n.uniqueKey() == novelKey) {
            toggleLnNovelTag(n, QStringLiteral("Favorite"));
            return;
        }
    }
}

void ReadDeckWindow::markLnNovelAllRead(const QString &novelKey, bool read) {
    const QString libId = currentLnLibraryId();
    if (libId.isEmpty() || novelKey.isEmpty())
        return;
    for (auto &n : m_lnAllSavedNovels) {
        if (n.uniqueKey() == novelKey) {
            for (auto &ch : n.chapters)
                ch.read = read;
            CalibreConfigStore::saveLnNovel(n);
            if (m_lnActiveNovel.uniqueKey() == novelKey) {
                m_lnActiveNovel = n;
                populateLnNovelDetailUi();
            }
            refreshLnSavedNovels();
            if (m_lnSavedStatusLabel) {
                m_lnSavedStatusLabel->setText(
                    read ? QStringLiteral("✓ Marked all %1 chapters of \"%2\" as read.").arg(n.chapters.size()).arg(n.displayTitle())
                         : QStringLiteral("○ Marked all %1 chapters of \"%2\" as unread.").arg(n.chapters.size()).arg(n.displayTitle()));
            }
            return;
        }
    }
}

int ReadDeckWindow::findDownloadJobIndex(const QString &novelKey) const {
    if (novelKey.isEmpty())
        return -1;
    for (int i = 0; i < m_downloadQueue.size(); ++i) {
        if (m_downloadQueue.at(i).novelKey == novelKey)
            return i;
    }
    return -1;
}

bool ReadDeckWindow::hasActiveDownloads() const {
    for (const auto &j : m_downloadQueue) {
        if (j.status == QLatin1String("Downloading"))
            return true;
    }
    return false;
}

bool ReadDeckWindow::isNovelDownloading(const QString &novelKey) const {
    const int idx = findDownloadJobIndex(novelKey);
    return idx >= 0 && m_downloadQueue.at(idx).status == QLatin1String("Downloading");
}

void ReadDeckWindow::setDownloadConcurrencyMode(DownloadConcurrencyMode mode) {
    const QString key = downloadConcurrencyKey(mode);
    if (m_cfg.downloadConcurrency != key) {
        m_cfg.downloadConcurrency = key;
        CalibreConfigStore::saveConfig(m_cfg);
    }
    refreshDownloadsUi();
    startEligibleDownloadJobs();
}

void ReadDeckWindow::persistDownloadQueue() {
    CalibreConfigStore::saveDownloadQueue(m_downloadQueue);
}

void ReadDeckWindow::startBatchDownloadNovel(const LnNovel &novel, const QVector<LnChapterItem> &subsetChapters) {
    if (!m_lnEngine || novel.path.isEmpty() || novel.pluginId.isEmpty())
        return;

    LnNovel target = novel;
    if (target.libraryId.isEmpty())
        target.libraryId = currentLnLibraryId();

    // Hydrate chapters from saved library copy if the passed LnNovel object only had summary metadata
    const QString nKey = target.uniqueKey();
    if (target.chapters.isEmpty() && subsetChapters.isEmpty()) {
        for (const auto &sv : m_lnAllSavedNovels) {
            if (sv.uniqueKey() == nKey && !sv.chapters.isEmpty()) {
                target = sv;
                break;
            }
        }
    }

    if (!target.inLibrary) {
        target.inLibrary = true;
        CalibreConfigStore::saveLnNovel(target);
        if (m_lnActiveNovel.uniqueKey() == nKey) {
            m_lnActiveNovel.inLibrary = true;
            if (m_lnToggleLibraryBtn)
                m_lnToggleLibraryBtn->setText(QStringLiteral("★ In Library"));
        }
        refreshLnSavedNovels();
    }

    // Avoid duplicate queued entry for the exact same novel (unless explicit chapter subset)
    const int existingIdx = findDownloadJobIndex(nKey);
    if (existingIdx >= 0 && subsetChapters.isEmpty()) {
        if (m_downloadQueue.at(existingIdx).status == QLatin1String("Paused")) {
            m_downloadQueue[existingIdx].status = QStringLiteral("Queued");
            m_downloadQueue[existingIdx].lastNote.clear();
            persistDownloadQueue();
            startEligibleDownloadJobs();
            return;
        }
        if (m_lnSavedStatusLabel) {
            m_lnSavedStatusLabel->setText(
                QStringLiteral("\"%1\" is already in the download queue (#%2 · %3).")
                    .arg(target.displayTitle())
                    .arg(existingIdx + 1)
                    .arg(m_downloadQueue.at(existingIdx).status));
        }
        refreshDownloadsUi();
        return;
    }

    const QVector<LnChapterItem> targetCh = subsetChapters.isEmpty() ? target.chapters : subsetChapters;

    DownloadJob job;
    job.novelKey = nKey;
    job.libraryId = target.libraryId;
    job.pluginId = target.pluginId;
    job.novelPath = target.path;
    job.title = subsetChapters.isEmpty()
                    ? target.displayTitle()
                    : QStringLiteral("%1 (%2 ch)").arg(target.displayTitle()).arg(targetCh.size());
    job.chapters = targetCh;
    job.totalCount = targetCh.size();
    job.updatedAtMs = QDateTime::currentMSecsSinceEpoch();

    if (targetCh.isEmpty()) {
        // Chapters not yet fetched -> queue immediately AND fetch details on non-blocking interactive thread!
        job.fetchingDetails = true;
        job.status = QStringLiteral("Fetching");
        job.lastNote = QStringLiteral("Fetching chapter list before queueing…");
        m_downloadQueue.append(job);
        persistDownloadQueue();
        const QString msg = QStringLiteral("⏳ Queued \"%1\" — fetching chapter list (#%2 in queue)…")
                                .arg(job.title).arg(m_downloadQueue.size());
        if (m_lnSavedStatusLabel) m_lnSavedStatusLabel->setText(msg);
        if (m_lnDetailMetaLabel && m_lnActiveNovel.uniqueKey() == nKey) m_lnDetailMetaLabel->setText(msg);
        if (m_lnSavedList && m_lnSavedList->currentRow() >= 0)
            updateLnSavedPreviewCard(m_lnSavedList->currentRow());
        refreshDownloadsUi();
        m_lnEngine->fetchNovelDetails(job.libraryId, job.pluginId, target.path);
        return;
    }

    job.status = QStringLiteral("Queued");
    m_downloadQueue.append(job);
    persistDownloadQueue();
    startEligibleDownloadJobs();

    // Always surface unmistakable confirmation feedback on status bar + preview card!
    const int idxNow = findDownloadJobIndex(nKey);
    if (idxNow >= 0 && m_downloadQueue.at(idxNow).status == QLatin1String("Queued")) {
        const QString note = m_downloadQueue.at(idxNow).lastNote;
        const QString msg = note.isEmpty()
                                ? QStringLiteral("⏳ Queued \"%1\" (%2 ch · #%3 in queue)").arg(job.title).arg(job.totalCount).arg(idxNow + 1)
                                : QStringLiteral("⏳ Queued \"%1\" (#%2 · %3)").arg(job.title).arg(idxNow + 1).arg(note);
        if (m_lnSavedStatusLabel) m_lnSavedStatusLabel->setText(msg);
        if (m_lnDetailMetaLabel && m_lnActiveNovel.uniqueKey() == nKey) m_lnDetailMetaLabel->setText(msg);
    }
    if (m_lnSavedList && m_lnSavedList->currentRow() >= 0)
        updateLnSavedPreviewCard(m_lnSavedList->currentRow());
    if (m_lnActiveNovel.uniqueKey() == nKey)
        populateLnNovelDetailUi();
    refreshDownloadsUi();
}

void ReadDeckWindow::startEligibleDownloadJobs() {
    if (!m_lnEngine)
        return;

    const DownloadConcurrencyMode mode = parseDownloadConcurrency(m_cfg.downloadConcurrency);
    const int maxParallelNovels = (mode == DownloadConcurrencyMode::Safe)
                                      ? 1
                                      : (mode == DownloadConcurrencyMode::Fast ? 3 : 2);
    const int maxWorkersPerNovel = (mode == DownloadConcurrencyMode::Safe)
                                       ? 1
                                       : (mode == DownloadConcurrencyMode::Fast ? 3 : 2);

    QSet<QString> busyPlugins;
    int activeNovels = 0;
    for (const auto &j : m_downloadQueue) {
        if (j.status == QLatin1String("Downloading")) {
            ++activeNovels;
            busyPlugins.insert(j.pluginId);
        }
    }

    bool startedAny = false;
    for (int i = 0; i < m_downloadQueue.size(); ++i) {
        DownloadJob &job = m_downloadQueue[i];
        if (job.status != QLatin1String("Queued") || job.chapters.isEmpty())
            continue;

        // Per-source anti-block fairness: never run 2 novels from the exact same site simultaneously!
        if (busyPlugins.contains(job.pluginId)) {
            job.lastNote = QStringLiteral("Queued behind active download on same source (anti-block)");
            continue;
        }
        if (activeNovels >= maxParallelNovels || m_lnEngine->freeDownloadSlotCount() <= 0) {
            job.lastNote = QStringLiteral("Waiting for a free download slot (#%1 in queue)").arg(i + 1);
            continue;
        }

        // Count how many OTHER distinct-source queued jobs can also run right now so we share pool slots fairly
        QSet<QString> futurePlugins = busyPlugins;
        futurePlugins.insert(job.pluginId);
        int otherDistinctQueued = 0;
        for (int k = i + 1; k < m_downloadQueue.size(); ++k) {
            const auto &oj = m_downloadQueue.at(k);
            if (oj.status == QLatin1String("Queued") && !oj.chapters.isEmpty() && !futurePlugins.contains(oj.pluginId)) {
                futurePlugins.insert(oj.pluginId);
                ++otherDistinctQueued;
            }
        }
        const int slotsToReserveForOthers = std::min(otherDistinctQueued, std::max(0, maxParallelNovels - activeNovels - 1));
        const int availSlots = m_lnEngine->freeDownloadSlotCount();
        const int workersToUse = std::clamp(availSlots - slotsToReserveForOthers, 1, maxWorkersPerNovel);

        job.status = QStringLiteral("Downloading");
        job.activeWorkers = workersToUse;
        job.throttled = false;
        job.lastNote.clear();
        job.failedChapters.clear();
        job.failedCount = 0;
        job.retriesUsed = 0;
        job.startedAtMs = QDateTime::currentMSecsSinceEpoch();
        job.updatedAtMs = job.startedAtMs;

        busyPlugins.insert(job.pluginId);
        ++activeNovels;
        startedAny = true;

        m_activeBatchDownloadKey = job.novelKey;
        m_activeBatchDownloadTitle = job.title;
        setLoading(true);
        if (m_lnCancelDownloadBtn)
            m_lnCancelDownloadBtn->show();
        if (m_lnDownloadChaptersBtn && m_lnActiveNovel.uniqueKey() == job.novelKey)
            m_lnDownloadChaptersBtn->setText(QStringLiteral("⏹ Cancel Download"));

        const QString msg = QStringLiteral("⬇ Downloading \"%1\" (%2 ch · %3× parallel)…")
                                .arg(job.title)
                                .arg(job.totalCount)
                                .arg(workersToUse);
        if (m_lnSavedStatusLabel)
            m_lnSavedStatusLabel->setText(msg);
        if (m_lnDetailMetaLabel && m_lnActiveNovel.uniqueKey() == job.novelKey)
            m_lnDetailMetaLabel->setText(msg);

        m_lnEngine->downloadAllChapters(job.libraryId, job.pluginId, job.novelKey, job.chapters, workersToUse);
    }

    if (startedAny)
        persistDownloadQueue();
    syncDownloadPowerKeepAwake();
    refreshDownloadsUi();
}

void ReadDeckWindow::startNextDownloadJob() {
    startEligibleDownloadJobs();
}

void ReadDeckWindow::togglePauseResumeDownload() {
    if (!m_lnEngine)
        return;
    if (hasActiveDownloads()) {
        for (auto &j : m_downloadQueue) {
            if (j.status == QLatin1String("Downloading"))
                j.lastNote = QStringLiteral("Pausing after current request…");
        }
        m_lnEngine->pauseDownloadAll();
        refreshDownloadsUi();
        return;
    }
    bool resumedAny = false;
    for (auto &j : m_downloadQueue) {
        if (j.status == QLatin1String("Paused")) {
            j.status = QStringLiteral("Queued");
            j.lastNote.clear();
            resumedAny = true;
        }
    }
    if (resumedAny || !m_downloadQueue.isEmpty()) {
        persistDownloadQueue();
        startEligibleDownloadJobs();
    }
}

void ReadDeckWindow::retryFailedDownloads() {
    int requeued = 0;
    for (int i = m_downloadHistory.size() - 1; i >= 0; --i) {
        const auto &h = m_downloadHistory.at(i);
        if (h.failedChapters.isEmpty() && h.status != QLatin1String("Failed") && h.status != QLatin1String("Partial"))
            continue;
        QVector<LnChapterItem> retryCh = h.failedChapters.isEmpty() ? h.chapters : h.failedChapters;
        if (retryCh.isEmpty())
            continue;
        DownloadJob job;
        job.novelKey = h.novelKey;
        job.libraryId = h.libraryId;
        job.pluginId = h.pluginId;
        job.novelPath = h.novelPath;
        job.title = QStringLiteral("Retry: %1 (%2 ch)").arg(h.title).arg(retryCh.size());
        job.chapters = retryCh;
        job.totalCount = retryCh.size();
        job.status = QStringLiteral("Queued");
        job.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
        m_downloadQueue.append(job);
        m_downloadHistory.removeAt(i);
        ++requeued;
    }
    if (requeued > 0) {
        persistDownloadQueue();
        startEligibleDownloadJobs();
    }
}

void ReadDeckWindow::openDownloadsPane() {
    if (!m_lnSubStack)
        return;
    if (m_tabStack && m_tabStack->currentIndex() != TabLibrary) {
        m_tabStack->setCurrentIndex(TabLibrary);
        if (m_headerBar) m_headerBar->setActiveTab(TabLibrary);
    }
    if (m_libraryModeStack && m_libraryModeStack->currentIndex() != 1)
        m_libraryModeStack->setCurrentIndex(1);
    const int cur = m_lnSubStack->currentIndex();
    if (cur == 0 || cur == 1)
        m_dlReturnSubPage = cur;
    refreshDownloadsUi();
    switchLnLibrarySubPage(2);
}

QString ReadDeckWindow::describeNovelRemovalDownloads(const LnNovel &novel,
                                                      int *cachedChaptersOut,
                                                      qint64 *cachedBytesOut,
                                                      bool *hasEpubOut) const {
    const QString key = novel.uniqueKey();
    const int cached = CalibreConfigStore::countCachedChaptersForNovel(key);
    const qint64 bytes = cached > 0 ? CalibreConfigStore::cachedBytesForNovel(key) : 0;
    const bool hasEpub = !novel.exportedEpubPath.isEmpty() && QFileInfo::exists(novel.exportedEpubPath);
    if (cachedChaptersOut) *cachedChaptersOut = cached;
    if (cachedBytesOut) *cachedBytesOut = bytes;
    if (hasEpubOut) *hasEpubOut = hasEpub;

    QStringList lines;
    if (cached > 0) {
        lines.append(QStringLiteral("• %1 downloaded chapters stored offline (%2)")
                         .arg(cached)
                         .arg(CalibreConfigStore::formatByteSize(bytes)));
    } else {
        lines.append(QStringLiteral("• 0 downloaded chapters on disk"));
    }
    if (hasEpub) {
        lines.append(QStringLiteral("• Exported EPUB: %1").arg(QFileInfo(novel.exportedEpubPath).fileName()));
    }
    for (const auto &j : m_downloadQueue) {
        if (j.novelKey == key) {
            lines.append(QStringLiteral("• Currently in download queue (%1) — will be cancelled").arg(j.status));
            break;
        }
    }
    return QStringLiteral("Offline downloads verified:\n") + lines.join(QLatin1Char('\n'));
}

bool ReadDeckWindow::removeLnNovelWithOption(const LnNovel &novel, bool deleteOfflineFiles) {
    const QString key = novel.uniqueKey();
    if (key.isEmpty())
        return false;
    if (m_hasPendingLnNovelSave && m_pendingLnNovelSave.uniqueKey() == key) {
        m_hasPendingLnNovelSave = false;
        if (m_lnNovelSaveTimer)
            m_lnNovelSaveTimer->stop();
    }
    CalibreConfigStore::cancelPendingLnNovelSave(key);

    // Cancel ONLY this novel's active or queued download (other novels keep downloading!)
    if (isNovelDownloading(key) && m_lnEngine)
        m_lnEngine->cancelDownload(key);
    bool queueChanged = false;
    for (int i = m_downloadQueue.size() - 1; i >= 0; --i) {
        if (m_downloadQueue.at(i).novelKey == key && m_downloadQueue.at(i).status != QLatin1String("Downloading")) {
            m_downloadQueue.removeAt(i);
            queueChanged = true;
        }
    }
    if (queueChanged)
        persistDownloadQueue();

    int removedChapters = 0;
    if (deleteOfflineFiles) {
        removedChapters = CalibreConfigStore::removeCachedChaptersForNovel(key);
        if (!novel.exportedEpubPath.isEmpty() && QFileInfo::exists(novel.exportedEpubPath))
            QFile::remove(novel.exportedEpubPath);
    }

    const QString libId = novel.libraryId.isEmpty() ? currentLnLibraryId() : novel.libraryId;
    CalibreConfigStore::removeLnNovel(libId, key);

    for (int i = 0; i < m_discoverNovels.size(); ++i) {
        if (m_discoverNovels.at(i).uniqueKey() == key) {
            m_discoverNovels[i].inLibrary = false;
            m_discoverNovels[i].favorite = false;
            m_discoverNovels[i].tags.clear();
            m_discoverNovels[i].tagTimestamps.clear();
            const QString line = formatLnNovelLine(m_discoverNovels[i], m_discoverSourceId.isEmpty());
            if (i < m_discoverList->count()) m_discoverList->item(i)->setText(line);
            if (m_stage && m_lastDualScreen && m_tabStack && m_tabStack->currentIndex() == TabDiscover)
                m_stage->updateBrowserItemText(i, line);
        }
    }

    refreshLnSavedNovels();
    refreshDownloadsUi();
    if (m_lnSavedStatusLabel) {
        m_lnSavedStatusLabel->setText(
            deleteOfflineFiles
                ? QStringLiteral("Removed \"%1\" & deleted %2 offline chapters.").arg(novel.displayTitle()).arg(removedChapters)
                : QStringLiteral("Removed \"%1\" from Library (offline chapters kept on disk).").arg(novel.displayTitle()));
    }
    return true;
}

bool ReadDeckWindow::confirmAndRemoveLnNovel(const LnNovel &novel, QWidget *dialogParent) {
    int cached = 0;
    qint64 bytes = 0;
    bool hasEpub = false;
    const QString details = describeNovelRemovalDownloads(novel, &cached, &bytes, &hasEpub);

    QMessageBox box(dialogParent ? dialogParent : this);
    box.setWindowTitle(QStringLiteral("Remove from Library?"));
    box.setIcon(QMessageBox::Warning);
    box.setText(QStringLiteral("Remove \"%1\" from your library?").arg(novel.displayTitle()));
    box.setInformativeText(details);
    box.setStyleSheet(QStringLiteral(
        "QMessageBox { background: #0F172A; color: #F1F5F9; }"
        "QLabel { color: #E2E8F0; font-size: 15px; }"
        "QPushButton { min-height: 40px; min-width: 110px; padding: 6px 14px; font-size: 14px; font-weight: 600; border-radius: 8px; }"));

    QPushButton *cancelBtn = box.addButton(QStringLiteral("Cancel"), QMessageBox::RejectRole);
    QPushButton *deleteBtn = nullptr;
    if (cached > 0 || hasEpub) {
        box.addButton(QStringLiteral("Remove (Keep Downloads)"), QMessageBox::AcceptRole);
        deleteBtn = box.addButton(QStringLiteral("Remove && Delete Downloads"), QMessageBox::DestructiveRole);
    } else {
        box.addButton(QStringLiteral("Remove"), QMessageBox::DestructiveRole);
    }
    box.setDefaultButton(cancelBtn);
    box.exec();

    QAbstractButton *clicked = box.clickedButton();
    if (!clicked || clicked == cancelBtn)
        return false;
    return removeLnNovelWithOption(novel, clicked == deleteBtn);
}

void ReadDeckWindow::refreshDownloadsUi() {
    // Sync Parallel Speed mode toggle pills
    const DownloadConcurrencyMode cMode = parseDownloadConcurrency(m_cfg.downloadConcurrency);
    if (m_dlSpeedSafeBtn) m_dlSpeedSafeBtn->setChecked(cMode == DownloadConcurrencyMode::Safe);
    if (m_dlSpeedSmartBtn) m_dlSpeedSmartBtn->setChecked(cMode == DownloadConcurrencyMode::Smart);
    if (m_dlSpeedFastBtn) m_dlSpeedFastBtn->setChecked(cMode == DownloadConcurrencyMode::Fast);

    QVector<int> activeIdx;
    int waitingCount = 0;
    int pausedCount = 0;
    for (int i = 0; i < m_downloadQueue.size(); ++i) {
        const QString st = m_downloadQueue.at(i).status;
        if (st == QLatin1String("Downloading"))
            activeIdx.append(i);
        else if (st == QLatin1String("Paused"))
            ++pausedCount;
        else
            ++waitingCount;
    }
    const bool hasActive = !activeIdx.isEmpty();
    const bool hasPaused = !hasActive && pausedCount > 0;
    const int totalInQueue = m_downloadQueue.size();

    bool hasRetryable = false;
    for (const auto &h : m_downloadHistory) {
        if (!h.failedChapters.isEmpty() || h.status == QLatin1String("Failed") || h.status == QLatin1String("Partial")) {
            hasRetryable = true;
            break;
        }
    }

    QString badgeLabel = QStringLiteral("⬇ Queue");
    if (hasActive) {
        int sumDone = 0;
        int sumTotal = 0;
        for (int idx : activeIdx) {
            sumDone += m_downloadQueue.at(idx).doneCount;
            sumTotal += m_downloadQueue.at(idx).totalCount;
        }
        const int pct = (sumTotal > 0) ? std::clamp((sumDone * 100) / sumTotal, 0, 100) : 0;
        if (activeIdx.size() > 1)
            badgeLabel = QStringLiteral("⬇ %1 Active (%2%)").arg(activeIdx.size()).arg(pct);
        else if (waitingCount > 0)
            badgeLabel = QStringLiteral("⬇ %1% (+%2)").arg(pct).arg(waitingCount);
        else
            badgeLabel = QStringLiteral("⬇ %1%").arg(pct);
    } else if (waitingCount > 0) {
        badgeLabel = QStringLiteral("⏳ Queued (%1)").arg(waitingCount);
    } else if (hasPaused) {
        badgeLabel = QStringLiteral("⏸ Paused (%1)").arg(pausedCount);
    } else if (hasRetryable) {
        badgeLabel = QStringLiteral("⚠ Queue (Retry)");
    } else if (!m_downloadHistory.isEmpty()) {
        badgeLabel = QStringLiteral("⬇ Queue (%1)").arg(m_downloadHistory.size());
    }
    if (m_lnDownloadsBtn) {
        m_lnDownloadsBtn->setText(badgeLabel);
        m_lnDownloadsBtn->setProperty("activeDownload", hasActive);
    }
    if (m_lnDetailDownloadsBtn) {
        m_lnDetailDownloadsBtn->setText(badgeLabel);
    }

    if (m_dlRetryFailedBtn)
        m_dlRetryFailedBtn->setEnabled(hasRetryable);

    if (m_dlActiveTitleLabel) {
        if (hasActive) {
            if (activeIdx.size() == 1) {
                const auto &cur = m_downloadQueue.at(activeIdx.first());
                const int pct = (cur.totalCount > 0) ? std::clamp((cur.doneCount * 100) / cur.totalCount, 0, 100) : 0;
                const QString wTag = cur.throttled
                                         ? QStringLiteral("1× auto-throttled")
                                         : QStringLiteral("%1× parallel").arg(std::max(1, cur.activeWorkers));
                m_dlActiveTitleLabel->setText(QStringLiteral("⬇ Downloading: %1").arg(cur.title));
                QString meta = QStringLiteral("Ch %1 / %2 (%3%)  ·  %4").arg(cur.doneCount).arg(cur.totalCount).arg(pct).arg(wTag);
                if (cur.startedAtMs > 0 && cur.doneCount > 0) {
                    const qint64 elapsedMs = std::max<qint64>(1000, QDateTime::currentMSecsSinceEpoch() - cur.startedAtMs);
                    const double chPerSec = static_cast<double>(cur.doneCount) / (static_cast<double>(elapsedMs) / 1000.0);
                    const int remaining = std::max(0, cur.totalCount - cur.doneCount);
                    if (chPerSec > 0.05 && remaining > 0) {
                        const int etaSec = qRound(static_cast<double>(remaining) / chPerSec);
                        meta += QStringLiteral("  ·  %1 ch/s · ~%2s left")
                                    .arg(QString::number(chPerSec, 'f', 1))
                                    .arg(etaSec);
                    }
                }
                if (cur.retriesUsed > 0) meta += QStringLiteral("  ·  %1 retries").arg(cur.retriesUsed);
                if (cur.failedCount > 0) meta += QStringLiteral("  ·  %1 failed").arg(cur.failedCount);
                if (waitingCount > 0) meta += QStringLiteral("  ·  +%1 queued").arg(waitingCount);
                if (!cur.lastNote.isEmpty()) meta += QStringLiteral("\n") + cur.lastNote;
                if (m_dlActiveMetaLabel) m_dlActiveMetaLabel->setText(meta);
                if (m_dlActiveBar) {
                    m_dlActiveBar->setRange(0, std::max(1, cur.totalCount));
                    m_dlActiveBar->setValue(cur.doneCount);
                    m_dlActiveBar->setFormat(QStringLiteral("%1 / %2 ch (%p%)").arg(cur.doneCount).arg(cur.totalCount));
                }
            } else {
                int sumDone = 0, sumTotal = 0, sumFailed = 0, sumWorkers = 0;
                for (int idx : activeIdx) {
                    const auto &j = m_downloadQueue.at(idx);
                    sumDone += j.doneCount;
                    sumTotal += j.totalCount;
                    sumFailed += j.failedCount;
                    sumWorkers += std::max(1, j.activeWorkers);
                }
                m_dlActiveTitleLabel->setText(
                    QStringLiteral("⚡ %1 Novels Downloading in Parallel (%2 workers)").arg(activeIdx.size()).arg(sumWorkers));
                QString meta = QStringLiteral("Combined: %1 / %2 chapters").arg(sumDone).arg(sumTotal);
                if (waitingCount > 0) meta += QStringLiteral("  ·  +%1 queued").arg(waitingCount);
                if (sumFailed > 0) meta += QStringLiteral("  ·  %1 failed").arg(sumFailed);
                if (m_dlActiveMetaLabel) m_dlActiveMetaLabel->setText(meta);
                if (m_dlActiveBar) {
                    m_dlActiveBar->setRange(0, std::max(1, sumTotal));
                    m_dlActiveBar->setValue(sumDone);
                    m_dlActiveBar->setFormat(QStringLiteral("%1 / %2 ch (%p%)").arg(sumDone).arg(sumTotal));
                }
            }
            if (m_dlPauseResumeBtn) {
                m_dlPauseResumeBtn->setEnabled(true);
                m_dlPauseResumeBtn->setText(activeIdx.size() > 1 ? QStringLiteral("⏸ Pause All") : QStringLiteral("⏸ Pause"));
            }
            if (m_dlCancelActiveBtn) m_dlCancelActiveBtn->setEnabled(true);
        } else if (hasPaused || waitingCount > 0) {
            const auto &cur = m_downloadQueue.first();
            m_dlActiveTitleLabel->setText(
                cur.status == QLatin1String("Fetching")
                    ? QStringLiteral("⏳ Fetching chapters: %1").arg(cur.title)
                    : QStringLiteral("⏸ Paused: %1").arg(cur.title));
            QString meta = QStringLiteral("%1 · %2 / %3 chapters").arg(cur.status).arg(cur.doneCount).arg(cur.totalCount);
            if (totalInQueue > 1) meta += QStringLiteral("  ·  %1 total in queue").arg(totalInQueue);
            if (!cur.lastNote.isEmpty()) meta += QStringLiteral("\n") + cur.lastNote;
            if (m_dlActiveMetaLabel) m_dlActiveMetaLabel->setText(meta);
            if (m_dlActiveBar) {
                m_dlActiveBar->setRange(0, std::max(1, cur.totalCount));
                m_dlActiveBar->setValue(cur.doneCount);
                m_dlActiveBar->setFormat(QStringLiteral("%1 · %2 / %3 ch").arg(cur.status).arg(cur.doneCount).arg(cur.totalCount));
            }
            if (m_dlPauseResumeBtn) {
                m_dlPauseResumeBtn->setEnabled(hasPaused);
                m_dlPauseResumeBtn->setText(QStringLiteral("▶ Resume"));
            }
            if (m_dlCancelActiveBtn) m_dlCancelActiveBtn->setEnabled(true);
        } else {
            m_dlActiveTitleLabel->setText(QStringLiteral("No active downloads"));
            if (m_dlActiveMetaLabel) {
                m_dlActiveMetaLabel->setText(
                    QStringLiteral("Smart Parallel runs diff sources concurrently & 2× staggered chapters — auto-throttling to 1× on 429/503."));
            }
            if (m_dlActiveBar) {
                m_dlActiveBar->setRange(0, 100);
                m_dlActiveBar->setValue(0);
                m_dlActiveBar->setFormat(QStringLiteral("Idle"));
            }
            if (m_dlPauseResumeBtn) {
                m_dlPauseResumeBtn->setEnabled(false);
                m_dlPauseResumeBtn->setText(QStringLiteral("⏸ Pause"));
            }
            if (m_dlCancelActiveBtn) m_dlCancelActiveBtn->setEnabled(false);
        }
    }

    if (m_dlQueueList) {
        m_dlQueueList->clear();
        for (int i = 0; i < m_downloadQueue.size(); ++i) {
            const auto &j = m_downloadQueue.at(i);
            const bool isDl = (j.status == QLatin1String("Downloading"));
            const QString icon = isDl ? QStringLiteral("⬇")
                                      : (j.status == QLatin1String("Paused") ? QStringLiteral("⏸") : QStringLiteral("⏳"));
            QString sub = (j.status == QLatin1String("Fetching"))
                              ? QStringLiteral("Fetching chapter list…")
                              : QStringLiteral("%1 · %2 / %3 ch").arg(j.status).arg(j.doneCount).arg(j.totalCount);
            if (isDl) {
                sub += j.throttled ? QStringLiteral(" · 1× throttled")
                                   : QStringLiteral(" · %1×").arg(std::max(1, j.activeWorkers));
            }
            if (!j.lastNote.isEmpty())
                sub += QStringLiteral(" · ") + elideClean(j.lastNote, 56);
            auto *it = new QListWidgetItem(QStringLiteral("%1  %2\n%3").arg(icon, j.title, sub), m_dlQueueList);
            it->setSizeHint(QSize(0, 72));
            if (isDl)
                it->setForeground(QColor(52, 211, 153));
        }
        for (int i = m_downloadHistory.size() - 1; i >= 0; --i) {
            const auto &j = m_downloadHistory.at(i);
            const QString icon = (j.status == QLatin1String("Completed"))
                                     ? QStringLiteral("✓")
                                     : (j.status == QLatin1String("Partial") ? QStringLiteral("⚠") : QStringLiteral("✕"));
            const QString ts = j.updatedAtMs > 0
                                   ? QDateTime::fromMSecsSinceEpoch(j.updatedAtMs).toString(QStringLiteral("HH:mm"))
                                   : QString();
            QString sub = QStringLiteral("%1 · %2 / %3 ch").arg(j.status).arg(j.doneCount).arg(j.totalCount);
            if (j.retriesUsed > 0) sub += QStringLiteral(" · %1 retries").arg(j.retriesUsed);
            if (j.failedCount > 0) sub += QStringLiteral(" · %1 failed").arg(j.failedCount);
            if (!ts.isEmpty()) sub += QStringLiteral(" · ") + ts;
            auto *it = new QListWidgetItem(QStringLiteral("%1  %2\n%3").arg(icon, j.title, sub), m_dlQueueList);
            it->setSizeHint(QSize(0, 72));
        }
        if (m_dlQueueList->count() == 0) {
            auto *empty = new QListWidgetItem(
                QStringLiteral("Queue is empty\nTap Download All on any novel card — you can queue multiple novels anytime!"),
                m_dlQueueList);
            empty->setSizeHint(QSize(0, 72));
        }
    }

    if (m_dlClearDoneBtn)
        m_dlClearDoneBtn->setEnabled(!m_downloadHistory.isEmpty());

    // Keep selected novel preview card & detail progress bars live for ANY queued/active novel!
    if (m_lnSavedList && m_lnSavedList->currentRow() >= 0 && m_lnSavedList->currentRow() < m_lnSavedNovels.size()) {
        const auto &sel = m_lnSavedNovels.at(m_lnSavedList->currentRow());
        const int qIdx = findDownloadJobIndex(sel.uniqueKey());
        if (m_lnSavedPreviewDlBar) {
            if (qIdx >= 0) {
                const auto &job = m_downloadQueue.at(qIdx);
                m_lnSavedPreviewDlBar->setRange(0, std::max(1, job.totalCount));
                m_lnSavedPreviewDlBar->setValue(job.doneCount);
                if (job.status == QLatin1String("Downloading")) {
                    m_lnSavedPreviewDlBar->setFormat(
                        QStringLiteral("⬇ %1 / %2 ch (%p%) · %3")
                            .arg(job.doneCount).arg(job.totalCount)
                            .arg(job.throttled ? QStringLiteral("1× polite")
                                               : QStringLiteral("%1×").arg(std::max(1, job.activeWorkers))));
                } else if (job.status == QLatin1String("Paused")) {
                    m_lnSavedPreviewDlBar->setFormat(QStringLiteral("⏸ Paused: %1 / %2 ch").arg(job.doneCount).arg(job.totalCount));
                } else if (job.status == QLatin1String("Fetching")) {
                    m_lnSavedPreviewDlBar->setFormat(QStringLiteral("⏳ Fetching chapter list…"));
                } else {
                    m_lnSavedPreviewDlBar->setFormat(QStringLiteral("⏳ Queued (#%1 in queue)").arg(qIdx + 1));
                }
                m_lnSavedPreviewDlBar->show();
            } else {
                m_lnSavedPreviewDlBar->hide();
            }
        }
        if (m_lnSavedDownloadBtn && qIdx >= 0) {
            const auto &job = m_downloadQueue.at(qIdx);
            if (job.status == QLatin1String("Downloading")) {
                const int pct = (job.totalCount > 0) ? std::clamp((job.doneCount * 100) / job.totalCount, 0, 100) : 0;
                m_lnSavedDownloadBtn->setText(QStringLiteral("⬇  Downloading %1% (View Queue)").arg(pct));
            } else if (job.status == QLatin1String("Fetching")) {
                m_lnSavedDownloadBtn->setText(QStringLiteral("⏳  Fetching Chapters… (Queue)"));
            } else if (job.status == QLatin1String("Queued")) {
                m_lnSavedDownloadBtn->setText(QStringLiteral("⏳  Queued (#%1) — View Queue").arg(qIdx + 1));
            } else if (job.status == QLatin1String("Paused")) {
                m_lnSavedDownloadBtn->setText(QStringLiteral("▶  Resume Download"));
            }
        }
    }
    if (m_lnDetailDlBar && !m_lnActiveNovel.path.isEmpty()) {
        const int qIdx = findDownloadJobIndex(m_lnActiveNovel.uniqueKey());
        if (qIdx >= 0) {
            const auto &job = m_downloadQueue.at(qIdx);
            m_lnDetailDlBar->setRange(0, std::max(1, job.totalCount));
            m_lnDetailDlBar->setValue(job.doneCount);
            if (job.status == QLatin1String("Downloading"))
                m_lnDetailDlBar->setFormat(QStringLiteral("⬇ %1 / %2 ch (%p%)").arg(job.doneCount).arg(job.totalCount));
            else if (job.status == QLatin1String("Paused"))
                m_lnDetailDlBar->setFormat(QStringLiteral("⏸ Paused: %1 / %2 ch").arg(job.doneCount).arg(job.totalCount));
            else
                m_lnDetailDlBar->setFormat(QStringLiteral("⏳ Queued (#%1 in queue)").arg(qIdx + 1));
            m_lnDetailDlBar->show();
        } else {
            m_lnDetailDlBar->hide();
        }
    }

    if (m_lnSubStack && m_lnSubStack->currentIndex() == 2 && m_lastDualScreen)
        syncStageLibraryBrowser();
}

bool ReadDeckWindow::exportLnNovelToLocalEpub(const LnNovel &novel, QString *outPath, QString *errOut) {
    const QString dest = CalibreConfigStore::suggestedExportEpubPath(novel);
    const QString nKey = novel.uniqueKey();
    QByteArray coverBytes = CalibreConfigStore::loadNovelArchivedCover(nKey);
    if (coverBytes.isEmpty() && m_coverPixmaps.contains(nKey)) {
        QBuffer buf(&coverBytes);
        if (buf.open(QIODevice::WriteOnly))
            m_coverPixmaps.value(nKey).save(&buf, "JPEG", 88);
        if (!coverBytes.isEmpty())
            CalibreConfigStore::saveNovelArchivedCover(nKey, coverBytes);
    }

    int exportedCh = 0;
    QString err;
    const bool ok = EpubExporter::exportLnNovel(novel, dest, coverBytes, &err, &exportedCh);
    if (!ok) {
        if (errOut) *errOut = err;
        if (m_lnSavedStatusLabel)
            m_lnSavedStatusLabel->setText(QStringLiteral("EPUB export failed: ") + err);
        return false;
    }

    // Record exported EPUB path on the saved novel and register as an offline book
    LnNovel updated = novel;
    updated.exportedEpubPath = dest;
    if (updated.downloadedAtEpochMs <= 0)
        updated.downloadedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
    if (updated.inLibrary)
        CalibreConfigStore::saveLnNovel(updated);
    if (m_lnActiveNovel.uniqueKey() == nKey)
        m_lnActiveNovel.exportedEpubPath = dest;
    if (m_lnReadingNovel.uniqueKey() == nKey)
        m_lnReadingNovel.exportedEpubPath = dest;

    CalibreBook offlineEntry = updated.toReaderBook();
    offlineEntry.isLnNovel = false;
    offlineEntry.id = QStringLiteral("epub_") + nKey;
    offlineEntry.offlineEpubPath = dest;
    offlineEntry.isDownloadedOffline = true;
    CalibreConfigStore::saveOfflineBook(offlineEntry);
    if (m_client)
        m_client->refreshOfflineIndex();

    refreshLnSavedNovels();
    if (m_lnSavedStatusLabel) {
        m_lnSavedStatusLabel->setText(
            QStringLiteral("📦 Exported %1 chapters to %2")
                .arg(exportedCh)
                .arg(QFileInfo(dest).fileName()));
    }
    if (outPath) *outPath = dest;
    return true;
}

QVector<LibraryProfile> ReadDeckWindow::calibreLibraries() const {
    QVector<LibraryProfile> out;
    for (const auto &lib : m_cfg.libraries) {
        if (lib.type == LibraryType::CalibreOpds && !lib.serverUrl.trimmed().isEmpty())
            out.append(lib);
    }
    return out;
}

void ReadDeckWindow::refreshUploadCalibreCombo() {
    if (!m_uploadCalibreCombo)
        return;
    const auto libs = calibreLibraries();
    QSignalBlocker block(m_uploadCalibreCombo);
    m_uploadCalibreCombo->clear();
    if (libs.isEmpty()) {
        m_uploadCalibreCombo->addItem(QStringLiteral("(No Calibre-Web library configured)"), QString());
        m_uploadCalibreCombo->setEnabled(false);
        return;
    }
    m_uploadCalibreCombo->setEnabled(true);
    int selIdx = 0;
    for (int i = 0; i < libs.size(); ++i) {
        const auto &l = libs.at(i);
        m_uploadCalibreCombo->addItem(QStringLiteral("%1 (%2)").arg(l.name, l.serverUrl), l.id);
        if (!m_cfg.uploadCalibreLibraryId.isEmpty() && l.id == m_cfg.uploadCalibreLibraryId)
            selIdx = i;
    }
    m_uploadCalibreCombo->setCurrentIndex(selIdx);
    if (m_cfg.uploadCalibreLibraryId.isEmpty() && !libs.isEmpty())
        m_cfg.uploadCalibreLibraryId = libs.first().id;
}

void ReadDeckWindow::uploadLnNovelToCalibre(const LnNovel &novel, const QString &targetLibraryId) {
    if (!m_client)
        return;
    const auto calLibs = calibreLibraries();
    const LibraryProfile *target = nullptr;
    for (const auto &l : calLibs) {
        if (l.id == targetLibraryId) {
            target = &l;
            break;
        }
    }
    if (!target && !calLibs.isEmpty())
        target = &calLibs.first();
    if (!target) {
        if (m_lnSavedStatusLabel)
            m_lnSavedStatusLabel->setText(QStringLiteral("No Calibre-Web library configured. Add one in Settings → Libraries."));
        return;
    }

    // Ensure a fresh local EPUB with full metadata exists before pushing!
    QString epubPath = novel.exportedEpubPath;
    if (epubPath.isEmpty() || !QFileInfo::exists(epubPath)) {
        QString err;
        if (!exportLnNovelToLocalEpub(novel, &epubPath, &err))
            return;
    }
    const bool markRead = (!novel.chapters.isEmpty() && novel.unreadCount() == 0);
    setLoading(true);
    if (m_lnSavedStatusLabel)
        m_lnSavedStatusLabel->setText(QStringLiteral("⬆ Uploading \"%1\" EPUB to %2…").arg(novel.displayTitle(), target->name));
    if (m_lnDetailMetaLabel && m_lnActiveNovel.uniqueKey() == novel.uniqueKey())
        m_lnDetailMetaLabel->setText(QStringLiteral("⬆ Uploading EPUB to %1…").arg(target->name));
    m_client->uploadEpubToLibrary(*target, epubPath, novel.uniqueKey(), markRead);
}

void ReadDeckWindow::uploadLocalEpubToCalibre(const CalibreBook &book, const QString &targetLibraryId) {
    if (!m_client || book.offlineEpubPath.isEmpty() || !QFileInfo::exists(book.offlineEpubPath))
        return;
    const auto calLibs = calibreLibraries();
    const LibraryProfile *target = nullptr;
    for (const auto &l : calLibs) {
        if (l.id == targetLibraryId) {
            target = &l;
            break;
        }
    }
    if (!target && !calLibs.isEmpty())
        target = &calLibs.first();
    if (!target)
        return;
    setLoading(true);
    if (m_localPreviewMeta)
        m_localPreviewMeta->setText(QStringLiteral("⬆ Uploading \"%1\" to %2…").arg(book.displayTitle(), target->name));
    m_client->uploadEpubToLibrary(*target, book.offlineEpubPath, book.uniqueKey(), book.isRead);
}

void ReadDeckWindow::onEpubUploadFinished(const QString &itemKey,
                                          const QString &targetLibraryId,
                                          const QString &targetLibraryName,
                                          const QString &uploadedBookId,
                                          bool ok,
                                          const QString &message) {
    Q_UNUSED(targetLibraryName);
    setLoading(false);
    if (ok) {
        const QString libId = currentLnLibraryId();
        if (!libId.isEmpty()) {
            QVector<LnNovel> saved = CalibreConfigStore::loadLnNovels(libId);
            for (auto &n : saved) {
                if (n.uniqueKey() == itemKey) {
                    n.uploadedCalibreLibraryId = targetLibraryId;
                    n.uploadedCalibreBookId = uploadedBookId;
                    n.uploadedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
                    CalibreConfigStore::saveLnNovel(n);
                    if (m_lnActiveNovel.uniqueKey() == itemKey) {
                        m_lnActiveNovel = n;
                        populateLnNovelDetailUi();
                    }
                    refreshLnSavedNovels();
                    break;
                }
            }
        }
    }
    const QString status = ok ? (QStringLiteral("✓ ") + message) : (QStringLiteral("Calibre upload failed: ") + message);
    if (m_lnSavedStatusLabel)
        m_lnSavedStatusLabel->setText(status);
    if (m_lnDetailMetaLabel && m_lnActiveNovel.uniqueKey() == itemKey)
        m_lnDetailMetaLabel->setText(status);
    if (m_localPreviewMeta && m_libraryModeStack && m_libraryModeStack->currentIndex() == 2)
        m_localPreviewMeta->setText(status);
}

void ReadDeckWindow::deleteCachedChaptersForNovel(const QString &novelKey) {
    if (novelKey.isEmpty())
        return;
    const int removed = CalibreConfigStore::removeCachedChaptersForNovel(novelKey);
    for (auto &n : m_lnAllSavedNovels) {
        if (n.uniqueKey() == novelKey) {
            for (auto &ch : n.chapters)
                ch.downloaded = false;
            n.downloadedAtEpochMs = 0;
            CalibreConfigStore::saveLnNovel(n);
            if (m_lnActiveNovel.uniqueKey() == novelKey) {
                m_lnActiveNovel = n;
                populateLnNovelDetailUi();
            }
            break;
        }
    }
    refreshLnSavedNovels();
    if (m_lnSavedStatusLabel) {
        m_lnSavedStatusLabel->setText(
            QStringLiteral("Deleted %1 cached chapters (novel kept in library).").arg(removed));
    }
}

void ReadDeckWindow::onLnNovelDownloadProgress(const QString &novelKey,
                                               int doneCount,
                                               int totalCount,
                                               int skippedCached,
                                               int failedCount,
                                               int retriesUsed,
                                               int activeWorkers,
                                               bool throttled,
                                               const QString &statusNote) {
    Q_UNUSED(skippedCached);
    QString title = QStringLiteral("novel");
    const int idx = findDownloadJobIndex(novelKey);
    if (idx >= 0) {
        DownloadJob &j = m_downloadQueue[idx];
        j.doneCount = doneCount;
        j.totalCount = totalCount;
        j.failedCount = failedCount;
        j.retriesUsed = retriesUsed;
        j.activeWorkers = activeWorkers;
        j.throttled = throttled;
        j.lastNote = statusNote;
        j.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
        title = j.title;
    }
    QString msg = !statusNote.isEmpty()
                      ? QStringLiteral("%1 (%2/%3)").arg(statusNote).arg(doneCount).arg(totalCount)
                      : QStringLiteral("Downloading \"%1\": %2 / %3 chapters offline…").arg(title).arg(doneCount).arg(totalCount);
    if (failedCount > 0 && statusNote.isEmpty())
        msg += QStringLiteral(" (%1 failed)").arg(failedCount);
    if (m_lnSavedStatusLabel)
        m_lnSavedStatusLabel->setText(msg);
    if (m_lnDetailMetaLabel && m_lnActiveNovel.uniqueKey() == novelKey)
        m_lnDetailMetaLabel->setText(msg);
    refreshDownloadsUi();
}

void ReadDeckWindow::onLnNovelDownloadFinished(const QString &novelKey,
                                               int okCount,
                                               int totalCount,
                                               int failedCount,
                                               bool cancelled,
                                               bool paused,
                                               const QString &pauseReason,
                                               const QVector<duoread::LnChapterItem> &failedChapters) {
    QString title = m_activeBatchDownloadTitle;
    const int idx = findDownloadJobIndex(novelKey);
    if (idx >= 0) {
        title = m_downloadQueue.at(idx).title;
        if (paused) {
            // Keep paused job in queue (persisted to disk) so user can tap ▶ Resume anytime!
            DownloadJob &cur = m_downloadQueue[idx];
            cur.doneCount = okCount;
            cur.totalCount = totalCount;
            cur.failedCount = failedCount;
            cur.failedChapters = failedChapters;
            cur.activeWorkers = 0;
            cur.status = QStringLiteral("Paused");
            cur.lastNote = pauseReason.isEmpty()
                               ? QStringLiteral("Paused — tap ▶ Resume when ready")
                               : pauseReason;
            cur.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
        } else {
            DownloadJob doneJob = m_downloadQueue.takeAt(idx);
            doneJob.doneCount = okCount;
            doneJob.totalCount = totalCount;
            doneJob.failedCount = failedCount;
            doneJob.failedChapters = failedChapters;
            doneJob.activeWorkers = 0;
            doneJob.lastNote = pauseReason;
            doneJob.status = cancelled
                                 ? QStringLiteral("Cancelled")
                                 : (okCount == 0 && failedCount > 0
                                        ? QStringLiteral("Failed")
                                        : (failedCount > 0 ? QStringLiteral("Partial") : QStringLiteral("Completed")));
            doneJob.updatedAtMs = QDateTime::currentMSecsSinceEpoch();
            m_downloadHistory.append(doneJob);
            if (m_downloadHistory.size() > 30)
                m_downloadHistory.removeFirst();
        }
    }
    persistDownloadQueue();

    // Sync legacy active-key mirror to any remaining active download (or clear if none)
    m_activeBatchDownloadKey.clear();
    m_activeBatchDownloadTitle.clear();
    for (const auto &j : m_downloadQueue) {
        if (j.status == QLatin1String("Downloading")) {
            m_activeBatchDownloadKey = j.novelKey;
            m_activeBatchDownloadTitle = j.title;
            break;
        }
    }
    if (!hasActiveDownloads()) {
        setLoading(false);
        if (m_lnCancelDownloadBtn)
            m_lnCancelDownloadBtn->hide();
    }
    if (m_lnDownloadChaptersBtn && m_lnActiveNovel.uniqueKey() == novelKey)
        m_lnDownloadChaptersBtn->setText(QStringLiteral("⬇ Download All"));

    const QString libId = currentLnLibraryId();
    LnNovel completedTarget;
    bool foundTarget = false;
    QVector<LnNovel> saved = libId.isEmpty() ? QVector<LnNovel>{} : CalibreConfigStore::loadLnNovels(libId);
    for (auto &n : saved) {
        if (n.uniqueKey() == novelKey) {
            for (auto &ch : n.chapters)
                ch.downloaded = CalibreConfigStore::hasCachedChapterHtml(novelKey, ch.path);
            if (okCount > 0)
                n.downloadedAtEpochMs = QDateTime::currentMSecsSinceEpoch();
            CalibreConfigStore::saveLnNovel(n);
            completedTarget = n;
            foundTarget = true;
            if (m_lnActiveNovel.uniqueKey() == novelKey) {
                m_lnActiveNovel = n;
                populateLnNovelDetailUi();
            }
            break;
        }
    }
    refreshLnSavedNovels();

    // Auto-export standalone local EPUB backup when a Completed novel is 100% downloaded!
    if (!cancelled && !paused && foundTarget && m_cfg.autoExportCompletedEpub &&
        completedTarget.isCompletedStatus() && completedTarget.isFullyDownloaded()) {
        QString epubPath;
        QString epubErr;
        if (exportLnNovelToLocalEpub(completedTarget, &epubPath, &epubErr)) {
            completedTarget.exportedEpubPath = epubPath;
            const QString msg = QStringLiteral("✓ Archived %1/%2 chapters permanently + auto-exported EPUB: %3")
                                    .arg(okCount).arg(totalCount).arg(QFileInfo(epubPath).fileName());
            if (m_lnSavedStatusLabel) m_lnSavedStatusLabel->setText(msg);
            if (m_lnDetailMetaLabel && m_lnActiveNovel.uniqueKey() == novelKey) m_lnDetailMetaLabel->setText(msg);
            if (m_cfg.autoUploadCompletedEpub && !calibreLibraries().isEmpty())
                uploadLnNovelToCalibre(completedTarget, m_cfg.uploadCalibreLibraryId);
            // Defer 1 tick so slotReleased() has freed the pool slot cleanly!
            QTimer::singleShot(0, this, &ReadDeckWindow::startEligibleDownloadJobs);
            return;
        }
    }

    QString summary;
    if (paused) {
        summary = !pauseReason.isEmpty()
                      ? (QStringLiteral("⏸ ") + pauseReason)
                      : QStringLiteral("⏸ Paused (%1 / %2 chapters saved offline — tap ▶ Resume).").arg(okCount).arg(totalCount);
    } else if (cancelled) {
        summary = QStringLiteral("Download cancelled (%1 / %2 chapters saved permanently offline).")
                      .arg(okCount).arg(totalCount);
    } else if (failedCount > 0) {
        summary = QStringLiteral("⚠ Saved %1 / %2 chapters offline (%3 failed — open Queue to Retry Failed).")
                      .arg(okCount).arg(totalCount).arg(failedCount);
    } else {
        summary = QStringLiteral("✓ Saved %1 chapters of \"%2\" permanently offline!")
                      .arg(okCount)
                      .arg(title.isEmpty() ? QStringLiteral("novel") : title);
    }
    if (m_lnSavedStatusLabel)
        m_lnSavedStatusLabel->setText(summary);
    if (m_lnDetailMetaLabel && m_lnActiveNovel.uniqueKey() == novelKey)
        m_lnDetailMetaLabel->setText(summary);

    // Defer 1 tick so slotReleased() frees the worker slot before launching the next queued novel!
    syncDownloadPowerKeepAwake();
    if (!paused)
        QTimer::singleShot(0, this, &ReadDeckWindow::startEligibleDownloadJobs);
    else
        refreshDownloadsUi();
}

// ---------------------------------------------------------------------------
// Theme, Dual-Screen Stage Sync, Calibre-Web OPDS, EPUB & Reader Deck Controls
// ---------------------------------------------------------------------------

void ReadDeckWindow::applyTheme(duoshared::ThemeMode mode) {
    setStyleSheet(duoshared::duoAppStyleSheet(mode, duoshared::AppId::DuoRead));
    if (m_headerBar) m_headerBar->setThemeMode(mode);
    if (m_stage) m_stage->applyAppTheme(mode);
}

void ReadDeckWindow::updateDualScreenListVisibility() {
    // Option 2 Dual-Screen Architecture:
    // Top screen (DSI-1) ALWAYS displays the full-height content lists/chapters/sources,
    // so hiding EVERY duplicate list on DP-1 gives a spacious, zero-overflow control workbench!
    const bool showLocalLists = !m_lastDualScreen;
    for (QListWidget *lw : {m_booksList, m_lnSavedList, m_lnChaptersList, m_localEpubsList, m_discoverList, m_lnPluginsList}) {
        if (lw)
            lw->setVisible(showLocalLists);
    }
    if (m_calibrePreviewCard) m_calibrePreviewCard->setVisible(m_lastDualScreen);
    if (m_lnSavedPreviewCard) m_lnSavedPreviewCard->setVisible(m_lastDualScreen);
    if (m_localPreviewCard) m_localPreviewCard->setVisible(m_lastDualScreen);
    if (m_lnDetailCard) m_lnDetailCard->setVisible(m_lastDualScreen);
}

void ReadDeckWindow::syncStageLibraryBrowser() {
    if (!m_stage || !m_lastDualScreen)
        return;
    if (!m_rootStack || m_rootStack->currentIndex() != 1 || !m_tabStack)
        return;

    const int tab = m_tabStack->currentIndex();
    if (tab == TabReader) {
        m_stage->showActiveReaderIfOpen();
        return;
    }

    const LibraryProfile *lib = m_cfg.activeLibrary();
    const QString libName = lib ? lib->name : QStringLiteral("Library");

    QVector<StageListEntry> entries;
    QString kicker = libName;
    QString title;
    int selRow = -1;
    StageScrollIndexMode idxMode = StageScrollIndexMode::Alpha;
    bool covers = true;

    if (tab == TabDiscover) {
        QString srcName = QStringLiteral("All Sources");
        if (!m_discoverSourceId.isEmpty()) {
            for (const auto &p : m_lnInstalledPlugins) {
                if (p.id == m_discoverSourceId) { srcName = p.name; break; }
            }
        }
        kicker = QStringLiteral("DISCOVER  ·  %1").arg(srcName);
        if (!m_discoverQuery.isEmpty()) {
            title = QStringLiteral("Search \"%1\" (%2 results)").arg(m_discoverQuery).arg(m_discoverNovels.size());
        } else {
            title = QStringLiteral("%1 · Page %2 (%3 novels)")
                        .arg(m_discoverLatest ? QStringLiteral("Latest") : QStringLiteral("Popular"))
                        .arg(m_discoverPage)
                        .arg(m_discoverNovels.size());
        }
        idxMode = StageScrollIndexMode::Off;
        selRow = m_discoverList ? m_discoverList->currentRow() : 0;
        entries.reserve(m_discoverNovels.size());
        const bool showSrcTag = m_discoverSourceId.isEmpty();
        for (const auto &n : m_discoverNovels) {
            const QString line = formatLnNovelLine(n, showSrcTag);
            const int nl = line.indexOf(QLatin1Char('\n'));
            const QString key = n.uniqueKey();
            const auto h = CalibreConfigStore::lookupNovelHealth(m_novelHealth, n);
            const LnNovel *sv = findSavedLnNovel(n);
            const bool inLib = n.inLibrary || (sv != nullptr);
            const int dlCount = sv ? sv->downloadedCount()
                                   : (n.chapters.isEmpty()
                                          ? CalibreConfigStore::countCachedChaptersForNovel(key)
                                          : n.downloadedCount());
            const int totalCh = sv ? static_cast<int>(sv->chapters.size())
                                   : static_cast<int>(n.chapters.size());
            entries.append(StageListEntry{
                nl >= 0 ? line.left(nl) : line,
                nl >= 0 ? line.mid(nl + 1) : QString(),
                key, n.cover, h.broken, h.reason, dlCount, totalCh, inLib});
        }
    } else if (tab == TabSettings) {
        if (!m_settingsPagesStack || m_settingsPagesStack->currentIndex() != SettingsSources)
            return;
        kicker = QStringLiteral("SOURCES & PLUGINS");
        title = QStringLiteral("%1 shown  ·  %2 installed")
                    .arg(m_lnFilteredRepoPlugins.size())
                    .arg(m_lnInstalledPlugins.size());
        idxMode = m_lnSortAlpha ? StageScrollIndexMode::Alpha : StageScrollIndexMode::Off;
        covers = false;
        selRow = m_lnPluginsList ? m_lnPluginsList->currentRow() : 0;
        entries.reserve(m_lnFilteredRepoPlugins.size());
        for (const auto &p : m_lnFilteredRepoPlugins) {
            const QString line = formatLnPluginLine(p);
            const int nl = line.indexOf(QLatin1Char('\n'));
            entries.append(StageListEntry{
                nl >= 0 ? line.left(nl) : line,
                nl >= 0 ? line.mid(nl + 1) : QString(),
                QString(), QString(), false, QString(), 0, 0});
        }
    } else if (tab == TabLibrary) {
        const int mode = m_libraryModeStack ? m_libraryModeStack->currentIndex() : 0;
        if (mode == 0) {
            kicker = QStringLiteral("CALIBRE-WEB  ·  %1").arg(libName);
            title = QStringLiteral("Catalog (%1 items)").arg(m_books.size());
            idxMode = (m_activeCatalogMode != QLatin1String("new")) ? StageScrollIndexMode::Alpha : StageScrollIndexMode::Off;
            selRow = m_booksList ? m_booksList->currentRow() : 0;
            entries.reserve(m_books.size());
            for (const auto &b : m_books) {
                const QString line = formatBookListLine(b);
                const int nl = line.indexOf(QLatin1Char('\n'));
                entries.append(StageListEntry{
                    nl >= 0 ? line.left(nl) : line,
                    nl >= 0 ? line.mid(nl + 1) : QString(),
                    b.uniqueKey(), b.coverUrl, false, QString(), b.isDownloadedOffline ? 1 : 0, 0});
            }
        } else if (mode == 1) {
            const int sub = m_lnSubStack ? m_lnSubStack->currentIndex() : 0;
            kicker = QStringLiteral("LIBRARY  ·  %1").arg(libName);
            if (sub == 0) {
                title = QStringLiteral("My Novels (%1)").arg(m_lnSavedNovels.size());
                idxMode = (!m_lnSavedSortRecent && m_lnSavedFilterMode != 3)
                              ? StageScrollIndexMode::Alpha
                              : StageScrollIndexMode::Off;
                selRow = m_lnSavedList ? m_lnSavedList->currentRow() : 0;
                entries.reserve(m_lnSavedNovels.size());
                for (const auto &n : m_lnSavedNovels) {
                    const QString line = formatLnNovelLine(n, true);
                    const int nl = line.indexOf(QLatin1Char('\n'));
                    const QString key = n.uniqueKey();
                    const auto h = CalibreConfigStore::lookupNovelHealth(m_novelHealth, n);
                    const int dlCount = n.downloadedCount();
                    entries.append(StageListEntry{
                        nl >= 0 ? line.left(nl) : line,
                        nl >= 0 ? line.mid(nl + 1) : QString(),
                        key, n.cover, h.broken, h.reason, dlCount, static_cast<int>(n.chapters.size()), false});
                }
            } else if (sub == 2) {
                kicker = QStringLiteral("DOWNLOADS  ·  OFFLINE ARCHIVE");
                title = m_downloadQueue.isEmpty()
                            ? QStringLiteral("Offline Archive (%1 recent)").arg(m_downloadHistory.size())
                            : QStringLiteral("%1 Active / Queued Downloads").arg(m_downloadQueue.size());
                idxMode = StageScrollIndexMode::Off;
                covers = false;
                for (int i = 0; i < m_downloadQueue.size(); ++i) {
                    const auto &j = m_downloadQueue.at(i);
                    entries.append(StageListEntry{
                        QStringLiteral("%1  %2").arg(i == 0 ? QStringLiteral("⬇") : QStringLiteral("⏳"), j.title),
                        QStringLiteral("%1 · %2 / %3 chapters").arg(j.status).arg(j.doneCount).arg(j.totalCount),
                        QString(), QString(), false, QString(), i == 0 ? 1 : 0, 1});
                }
                for (int i = m_downloadHistory.size() - 1; i >= 0; --i) {
                    const auto &j = m_downloadHistory.at(i);
                    entries.append(StageListEntry{
                        QStringLiteral("%1  %2").arg(j.status == QLatin1String("Completed") ? QStringLiteral("✓") : QStringLiteral("✕"), j.title),
                        QStringLiteral("%1 · %2 / %3 chapters").arg(j.status).arg(j.doneCount).arg(j.totalCount),
                        QString(), QString(), j.status == QLatin1String("Failed"), QString(),
                        j.status == QLatin1String("Completed") ? 1 : 0, 1});
                }
            } else {
                const int dlCount = m_lnActiveNovel.downloadedCount();
                title = dlCount > 0
                            ? QStringLiteral("%1 (%2 ch · ☑ %3 offline)")
                                  .arg(m_lnActiveNovel.displayTitle())
                                  .arg(m_lnVisibleChapterIndices.size())
                                  .arg(dlCount)
                            : QStringLiteral("%1 (%2 chapters)")
                                  .arg(m_lnActiveNovel.displayTitle())
                                  .arg(m_lnVisibleChapterIndices.size());
                idxMode = StageScrollIndexMode::FuzzyChapter;
                covers = false;
                selRow = m_lnChaptersList ? m_lnChaptersList->currentRow() : 0;
                entries.reserve(m_lnVisibleChapterIndices.size());
                for (int r = 0; r < m_lnVisibleChapterIndices.size(); ++r) {
                    const int chIdx = m_lnVisibleChapterIndices.at(r);
                    const auto &ch = m_lnActiveNovel.chapters.at(chIdx);
                    const QString box = ch.downloaded ? QStringLiteral("☑  ") : QStringLiteral("☐  ");
                    QStringList tags;
                    tags.append(ch.downloaded ? QStringLiteral("Offline copy") : QStringLiteral("Online"));
                    if (ch.read) tags.append(QStringLiteral("✓ Read"));
                    if (!ch.releaseTime.isEmpty()) tags.append(ch.releaseTime);
                    entries.append(StageListEntry{
                        box + (ch.name.isEmpty() ? QStringLiteral("Chapter %1").arg(chIdx + 1) : ch.name),
                        tags.join(QStringLiteral(" · ")),
                        QString(), QString(), false, QString(), ch.downloaded ? 1 : 0, 1});
                }
            }
        } else {
            kicker = QStringLiteral("LOCAL EPUBS  ·  %1").arg(libName);
            title = QStringLiteral("Local EPUBs (%1)").arg(m_localEpubBooks.size());
            covers = false;
            selRow = m_localEpubsList ? m_localEpubsList->currentRow() : 0;
            entries.reserve(m_localEpubBooks.size());
            for (const auto &b : m_localEpubBooks) {
                const QString line = formatBookListLine(b);
                const int nl = line.indexOf(QLatin1Char('\n'));
                entries.append(StageListEntry{
                    nl >= 0 ? line.left(nl) : line,
                    nl >= 0 ? line.mid(nl + 1) : QString(),
                    QString(), QString(), false, QString(), 1, 0});
            }
        }
    }

    m_stage->showLibraryBrowser(kicker, title, entries, selRow, idxMode, covers, tab != TabDiscover);
}

void ReadDeckWindow::onStageBrowserRowSelected(int row) {
    if (row < 0 || !m_tabStack)
        return;
    const int tab = m_tabStack->currentIndex();
    if (tab == TabDiscover) {
        if (m_discoverList && row < m_discoverList->count())
            m_discoverList->setCurrentRow(row);
    } else if (tab == TabSettings) {
        if (m_settingsPagesStack && m_settingsPagesStack->currentIndex() == SettingsSources &&
            m_lnPluginsList && row < m_lnPluginsList->count()) {
            m_lnPluginsList->setCurrentRow(row);
        }
    } else if (tab == TabLibrary && m_libraryModeStack) {
        const int mode = m_libraryModeStack->currentIndex();
        if (mode == 0 && m_booksList && row < m_booksList->count()) {
            m_booksList->setCurrentRow(row);
        } else if (mode == 1 && m_lnSubStack) {
            const int sub = m_lnSubStack->currentIndex();
            if (sub == 0 && m_lnSavedList && row < m_lnSavedList->count())
                m_lnSavedList->setCurrentRow(row);
            else if (sub == 1 && m_lnChaptersList && row < m_lnChaptersList->count())
                m_lnChaptersList->setCurrentRow(row);
        } else if (mode == 2 && m_localEpubsList && row < m_localEpubsList->count()) {
            m_localEpubsList->setCurrentRow(row);
        }
    }
}

void ReadDeckWindow::onStageBrowserRowActivated(int row) {
    onStageBrowserRowSelected(row);
    if (!m_tabStack)
        return;
    const int tab = m_tabStack->currentIndex();
    if (tab == TabDiscover) {
        if (m_discoverOpenBtn && m_discoverOpenBtn->isEnabled())
            m_discoverOpenBtn->click();
    } else if (tab == TabSettings) {
        if (m_settingsPagesStack && m_settingsPagesStack->currentIndex() == SettingsSources)
            activateLnPluginRow(row);
    } else if (tab == TabLibrary && m_libraryModeStack) {
        const int mode = m_libraryModeStack->currentIndex();
        if (mode == 0 && m_openSelectedBtn && m_openSelectedBtn->isEnabled()) {
            m_openSelectedBtn->click();
        } else if (mode == 1 && m_lnSubStack) {
            const int sub = m_lnSubStack->currentIndex();
            if (sub == 0 && m_lnOpenChaptersBtn && m_lnOpenChaptersBtn->isEnabled())
                m_lnOpenChaptersBtn->click();
            else if (sub == 1 && m_lnReadChapterBtn && m_lnReadChapterBtn->isEnabled())
                m_lnReadChapterBtn->click();
        } else if (mode == 2 && m_localOpenBtn && m_localOpenBtn->isEnabled()) {
            m_localOpenBtn->click();
        }
    }
}

void ReadDeckWindow::onStageBrowserContextMenu(int row, const QPoint &globalPos) {
    onStageBrowserRowSelected(row);
    if (!m_tabStack)
        return;
    QWidget *menuParent = m_stage ? static_cast<QWidget *>(m_stage) : static_cast<QWidget *>(this);
    const int tab = m_tabStack->currentIndex();
    if (tab == TabDiscover) {
        if (row >= 0 && row < m_discoverNovels.size())
            showDiscoverNovelContextMenu(m_discoverNovels.at(row), globalPos, menuParent);
        return;
    }
    if (tab != TabLibrary || !m_libraryModeStack)
        return;
    const int mode = m_libraryModeStack->currentIndex();
    if (mode == 0) {
        showCalibreBookContextMenu(row, globalPos, menuParent);
    } else if (mode == 1 && m_lnSubStack) {
        if (m_lnSubStack->currentIndex() == 0 && row >= 0 && row < m_lnSavedNovels.size())
            showLnNovelContextMenu(m_lnSavedNovels.at(row), globalPos, menuParent);
        else if (m_lnSubStack->currentIndex() == 1 && row >= 0 && row < m_lnVisibleChapterIndices.size())
            showLnChapterContextMenu(row, globalPos, menuParent);
    } else if (mode == 2) {
        showLocalEpubContextMenu(row, globalPos, menuParent);
    }
}

namespace {

QMenu *createTouchContextMenu(QWidget *parent) {
    auto *menu = new QMenu(parent);
    menu->setStyleSheet(QStringLiteral(
        "QMenu {"
        "  background-color: #11161C;"
        "  color: #F3F4F6;"
        "  border: 2px solid #10B981;"
        "  border-radius: 12px;"
        "  padding: 6px;"
        "  font-size: 16px;"
        "}"
        "QMenu::item {"
        "  padding: 12px 20px;"
        "  border-radius: 8px;"
        "  min-width: 260px;"
        "}"
        "QMenu::item:selected {"
        "  background-color: #065F46;"
        "  color: #FFFFFF;"
        "}"
        "QMenu::separator {"
        "  height: 1px;"
        "  background: #2A323D;"
        "  margin: 5px 10px;"
        "}"));
    return menu;
}

} // namespace

void ReadDeckWindow::showLnNovelContextMenu(const LnNovel &novel, const QPoint &globalPos, QWidget *menuParent) {
    QMenu *menu = createTouchContextMenu(menuParent);
    const QString nKey = novel.uniqueKey();
    const int totalCh = novel.chapters.size();
    const int dlCh = novel.downloadedCount();
    const bool allRead = !novel.chapters.isEmpty() && novel.unreadCount() == 0;
    const bool downloadingThis = isNovelDownloading(nKey);

    QAction *actRead = menu->addAction(
        (!novel.chapters.isEmpty() && novel.lastChapter > 0)
            ? QStringLiteral("▶  Resume Ch %1").arg(novel.lastChapter + 1)
            : QStringLiteral("▶  Start Reading"));
    QAction *actChapters = menu->addAction(QStringLiteral("📑  View Chapters (%1)").arg(totalCh));
    menu->addSeparator();
    QAction *actFav = menu->addAction(
        novel.favorite ? QStringLiteral("☆  Remove from Favorites") : QStringLiteral("★  Add to Favorites"));

    QHash<QAction *, QString> tagActions;
    if (!m_cfg.customTags.isEmpty()) {
        QMenu *tagSub = menu->addMenu(QStringLiteral("🏷  Tags…"));
        tagSub->setStyleSheet(menu->styleSheet());
        for (const QString &t : m_cfg.customTags) {
            const bool active = novel.hasTag(t) ||
                                (t.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0 && novel.favorite);
            QString lbl = active ? (QStringLiteral("✓  ") + t) : (QStringLiteral("○  ") + t);
            const qint64 ts = novel.tagTimestamps.value(t, 0);
            if (active && ts > 0)
                lbl += QStringLiteral(" (%1)").arg(QDateTime::fromMSecsSinceEpoch(ts).toString(QStringLiteral("MMM d")));
            QAction *ta = tagSub->addAction(lbl);
            tagActions.insert(ta, t);
        }
    }

    QAction *actMarkRead = menu->addAction(
        allRead ? QStringLiteral("○  Mark All Chapters Unread") : QStringLiteral("✓  Mark All Chapters Read"));
    menu->addSeparator();
    QAction *actDownload = menu->addAction(
        downloadingThis
            ? QStringLiteral("⏹  Cancel Download")
            : QStringLiteral("⬇  Download All Chapters (%1/%2 offline)").arg(dlCh).arg(totalCh));
    QAction *actExport = menu->addAction(
        (!novel.exportedEpubPath.isEmpty() && QFileInfo::exists(novel.exportedEpubPath))
            ? QStringLiteral("📦  Update Local EPUB Backup")
            : QStringLiteral("📦  Export Local EPUB"));
    actExport->setEnabled(dlCh > 0);

    // One-way push EPUB (with full metadata + cover + read state) to any configured Calibre library!
    const auto calLibs = calibreLibraries();
    QHash<QAction *, QString> uploadActions;
    if (calLibs.isEmpty()) {
        QAction *noCal = menu->addAction(QStringLiteral("⬆  Upload to Calibre (add Calibre library in Settings)"));
        noCal->setEnabled(false);
    } else if (calLibs.size() == 1) {
        const auto &cl = calLibs.first();
        const QString lbl = (!novel.uploadedCalibreBookId.isEmpty() && novel.uploadedCalibreLibraryId == cl.id)
                                ? QStringLiteral("⬆  Re-upload EPUB to %1").arg(cl.name)
                                : QStringLiteral("⬆  Upload EPUB to %1").arg(cl.name);
        QAction *upAct = menu->addAction(lbl);
        upAct->setEnabled(dlCh > 0);
        uploadActions.insert(upAct, cl.id);
    } else {
        QMenu *sub = menu->addMenu(QStringLiteral("⬆  Upload EPUB to Calibre…"));
        sub->setStyleSheet(menu->styleSheet());
        sub->setEnabled(dlCh > 0);
        for (const auto &cl : calLibs) {
            QAction *upAct = sub->addAction(QStringLiteral("📚  %1").arg(cl.name));
            uploadActions.insert(upAct, cl.id);
        }
    }

    menu->addSeparator();
    QAction *actMigrate = menu->addAction(QStringLiteral("⇄  Migrate Source… (Keep Progress & Chapters)"));
    QAction *actCheckReadable = menu->addAction(QStringLiteral("🔍  Check Readability (Verify Chapters)"));
    QAction *actDeleteCache = menu->addAction(QStringLiteral("🗑  Delete Cached Chapters (%1)").arg(dlCh));
    actDeleteCache->setEnabled(dlCh > 0);
    QAction *actRemove = menu->addAction(QStringLiteral("✕  Remove from Library"));

    QAction *chosen = menu->exec(globalPos);
    menu->deleteLater();
    if (!chosen)
        return;

    if (chosen == actRead) {
        if (!novel.chapters.isEmpty())
            startReadingLnNovel(novel, novel.lastChapter, novel.lastScrollRatio);
        else
            openLnNovelDetail(novel, TabLibrary);
    } else if (chosen == actChapters) {
        openLnNovelDetail(novel, TabLibrary);
    } else if (chosen == actFav) {
        toggleLnNovelFavorite(nKey);
    } else if (tagActions.contains(chosen)) {
        toggleLnNovelTag(novel, tagActions.value(chosen));
    } else if (chosen == actMarkRead) {
        markLnNovelAllRead(nKey, !allRead);
    } else if (chosen == actDownload) {
        if (downloadingThis) {
            if (m_lnEngine) m_lnEngine->cancelDownload(nKey);
        } else {
            startBatchDownloadNovel(novel);
        }
    } else if (chosen == actExport) {
        exportLnNovelToLocalEpub(novel);
    } else if (uploadActions.contains(chosen)) {
        uploadLnNovelToCalibre(novel, uploadActions.value(chosen));
    } else if (chosen == actMigrate) {
        startSourceMigration(novel, true);
    } else if (chosen == actCheckReadable) {
        startDiscoverReadabilityCheck({novel}, true);
    } else if (chosen == actDeleteCache) {
        deleteCachedChaptersForNovel(nKey);
    } else if (chosen == actRemove) {
        confirmAndRemoveLnNovel(novel, this);
    }
}

void ReadDeckWindow::showLnChapterContextMenu(int visRow, const QPoint &globalPos, QWidget *menuParent) {
    if (visRow < 0 || visRow >= m_lnVisibleChapterIndices.size())
        return;
    const int chIdx = m_lnVisibleChapterIndices.at(visRow);
    if (chIdx < 0 || chIdx >= m_lnActiveNovel.chapters.size())
        return;
    const auto &ch = m_lnActiveNovel.chapters.at(chIdx);
    const QString nKey = m_lnActiveNovel.uniqueKey();

    QMenu *menu = createTouchContextMenu(menuParent);
    QAction *actRead = menu->addAction(QStringLiteral("▶  Read This Chapter"));
    QAction *actDlOne = menu->addAction(
        ch.downloaded ? QStringLiteral("✓  Offline Copy Saved (Re-download)")
                      : QStringLiteral("⬇  Download This Chapter Offline"));
    QAction *actDlNext10 = menu->addAction(QStringLiteral("⬇  Download Next 10 Chapters"));
    QAction *actDelOne = menu->addAction(QStringLiteral("🗑  Delete Offline Copy of This Chapter"));
    actDelOne->setEnabled(ch.downloaded);

    QAction *chosen = menu->exec(globalPos);
    menu->deleteLater();
    if (!chosen)
        return;

    if (chosen == actRead) {
        startReadingLnNovel(m_lnActiveNovel, chIdx, 0.0);
    } else if (chosen == actDlOne) {
        if (ch.downloaded)
            CalibreConfigStore::removeCachedChapterHtml(nKey, ch.path);
        startBatchDownloadNovel(m_lnActiveNovel, {ch});
    } else if (chosen == actDlNext10) {
        QVector<LnChapterItem> batch;
        const int endIdx = std::min(static_cast<int>(m_lnActiveNovel.chapters.size()), chIdx + 10);
        for (int i = chIdx; i < endIdx; ++i)
            batch.append(m_lnActiveNovel.chapters.at(i));
        startBatchDownloadNovel(m_lnActiveNovel, batch);
    } else if (chosen == actDelOne) {
        if (CalibreConfigStore::removeCachedChapterHtml(nKey, ch.path)) {
            m_lnActiveNovel.chapters[chIdx].downloaded = false;
            if (m_lnActiveNovel.inLibrary)
                CalibreConfigStore::saveLnNovel(m_lnActiveNovel);
            populateLnNovelDetailUi();
            refreshLnSavedNovels();
        }
    }
}

void ReadDeckWindow::showDiscoverNovelContextMenu(const LnNovel &novel, const QPoint &globalPos, QWidget *menuParent) {
    // Hydrate saved state so checkmarks accurately reflect Library & Tags
    LnNovel cur = novel;
    if (const LnNovel *sv = findSavedLnNovel(novel))
        cur = *sv;
    if (cur.libraryId.isEmpty())
        cur.libraryId = currentLnLibraryId();

    QMenu *menu = createTouchContextMenu(menuParent);
    QAction *actDetails = menu->addAction(QStringLiteral("📑  Open Novel Details"));
    QAction *actSaveLib = menu->addAction(
        cur.inLibrary ? QStringLiteral("✕  Remove from Library") : QStringLiteral("+  Save to Library"));
    QAction *actFav = menu->addAction(
        cur.favorite ? QStringLiteral("☆  Remove from Favorites") : QStringLiteral("★  Add to Favorites"));

    QHash<QAction *, QString> tagActions;
    if (!m_cfg.customTags.isEmpty()) {
        menu->addSeparator();
        QMenu *tagSub = menu->addMenu(QStringLiteral("🏷  Tag Novel…"));
        tagSub->setStyleSheet(menu->styleSheet());
        for (const QString &t : m_cfg.customTags) {
            const bool active = cur.hasTag(t) ||
                                (t.compare(QLatin1String("Favorite"), Qt::CaseInsensitive) == 0 && cur.favorite);
            QString lbl = active ? (QStringLiteral("✓  ") + t) : (QStringLiteral("○  ") + t);
            const qint64 ts = cur.tagTimestamps.value(t, 0);
            if (active && ts > 0)
                lbl += QStringLiteral(" (%1)").arg(QDateTime::fromMSecsSinceEpoch(ts).toString(QStringLiteral("MMM d")));
            QAction *ta = tagSub->addAction(lbl);
            tagActions.insert(ta, t);
        }
    }

    menu->addSeparator();
    QAction *actCheckReadable = menu->addAction(QStringLiteral("🔍  Check if Readable (Auto-Verify Chapters)"));

    QAction *chosen = menu->exec(globalPos);
    menu->deleteLater();
    if (!chosen)
        return;

    if (chosen == actDetails) {
        openLnNovelDetail(cur, TabDiscover);
    } else if (chosen == actCheckReadable) {
        startDiscoverReadabilityCheck({cur}, true);
    } else if (chosen == actSaveLib) {
        if (cur.inLibrary) {
            if (confirmAndRemoveLnNovel(cur, this)) {
                if (m_discoverList) updateDiscoverPreviewCard(m_discoverList->currentRow());
                if (m_discoverStatusLabel)
                    m_discoverStatusLabel->setText(QStringLiteral("Removed \"%1\" from Library.").arg(cur.displayTitle()));
            }
        } else {
            cur.inLibrary = true;
            CalibreConfigStore::saveLnNovel(cur);
            m_lnAllSavedNovels = CalibreConfigStore::loadLnNovels(cur.libraryId);
            refreshTagsUi();
            syncDiscoverLibraryBadges();
            if (m_discoverStatusLabel)
                m_discoverStatusLabel->setText(QStringLiteral("★ Saved \"%1\" to Library.").arg(cur.displayTitle()));
        }
    } else if (chosen == actFav) {
        toggleLnNovelTag(cur, QStringLiteral("Favorite"));
    } else if (tagActions.contains(chosen)) {
        toggleLnNovelTag(cur, tagActions.value(chosen));
    }
}

void ReadDeckWindow::showCalibreBookContextMenu(int row, const QPoint &globalPos, QWidget *menuParent) {
    if (row < 0 || row >= m_books.size())
        return;
    const CalibreBook b = m_books.at(row);
    if (b.isSubsection)
        return;
    QMenu *menu = createTouchContextMenu(menuParent);
    QAction *actOpen = menu->addAction(QStringLiteral("▶  Open Book"));
    QAction *actMarkRead = menu->addAction(
        b.isRead ? QStringLiteral("○  Mark as Unread") : QStringLiteral("✓  Mark as Read"));
    QAction *actOffline = menu->addAction(
        b.isDownloadedOffline ? QStringLiteral("🗑  Delete Offline Copy") : QStringLiteral("⬇  Save Offline EPUB"));
    actOffline->setEnabled(b.isDownloadedOffline || !b.downloadUrl.isEmpty());

    QAction *chosen = menu->exec(globalPos);
    menu->deleteLater();
    if (!chosen)
        return;

    if (chosen == actOpen) {
        openBookInReader(b);
    } else if (chosen == actMarkRead) {
        CalibreBook updated = b;
        updated.isRead = !b.isRead;
        CalibreConfigStore::saveReadingProgress(updated.uniqueKey(), updated.lastChapter, updated.lastScrollRatio, updated.isRead);
        if (m_client)
            m_client->toggleReadStatus(updated, updated.isRead);
        syncLocalBookEntry(updated);
    } else if (chosen == actOffline) {
        m_booksList->setCurrentRow(row);
        if (m_downloadSelectedBtn && m_downloadSelectedBtn->isEnabled())
            m_downloadSelectedBtn->click();
    }
}

void ReadDeckWindow::showLocalEpubContextMenu(int row, const QPoint &globalPos, QWidget *menuParent) {
    if (row < 0 || row >= m_localEpubBooks.size())
        return;
    const CalibreBook b = m_localEpubBooks.at(row);
    QMenu *menu = createTouchContextMenu(menuParent);
    QAction *actOpen = menu->addAction(QStringLiteral("▶  Open EPUB"));
    QAction *actMarkRead = menu->addAction(
        b.isRead ? QStringLiteral("○  Mark as Unread") : QStringLiteral("✓  Mark as Read"));
    const auto calLibs = calibreLibraries();
    QHash<QAction *, QString> uploadActions;
    if (calLibs.size() == 1) {
        QAction *upAct = menu->addAction(QStringLiteral("⬆  Upload EPUB to %1").arg(calLibs.first().name));
        uploadActions.insert(upAct, calLibs.first().id);
    } else if (calLibs.size() > 1) {
        QMenu *sub = menu->addMenu(QStringLiteral("⬆  Upload EPUB to Calibre…"));
        sub->setStyleSheet(menu->styleSheet());
        for (const auto &cl : calLibs) {
            QAction *upAct = sub->addAction(QStringLiteral("📚  %1").arg(cl.name));
            uploadActions.insert(upAct, cl.id);
        }
    }
    menu->addSeparator();
    QAction *actDelete = menu->addAction(QStringLiteral("🗑  Delete Local EPUB File"));

    QAction *chosen = menu->exec(globalPos);
    menu->deleteLater();
    if (!chosen)
        return;

    if (chosen == actOpen) {
        openLocalEpubPath(b.offlineEpubPath, b.title, false);
    } else if (chosen == actMarkRead) {
        CalibreConfigStore::saveReadingProgress(b.uniqueKey(), b.lastChapter, b.lastScrollRatio, !b.isRead);
        refreshLocalEpubsList();
    } else if (uploadActions.contains(chosen)) {
        uploadLocalEpubToCalibre(b, uploadActions.value(chosen));
    } else if (chosen == actDelete) {
        if (!b.offlineEpubPath.isEmpty())
            QFile::remove(b.offlineEpubPath);
        refreshLocalEpubsList();
    }
}

void ReadDeckWindow::updateReaderTabVisibility() {
    const bool hasDoc = (m_stage && m_stage->hasOpenDocument());
    if (m_headerBar)
        m_headerBar->setTabVisible(TabReader, hasDoc);
}

void ReadDeckWindow::switchTab(int tabIdx) {
    if (tabIdx == TabReader && (!m_stage || !m_stage->hasOpenDocument()))
        tabIdx = TabLibrary;
    if (tabIdx != TabReader) {
        deactivateDarkTrackpad(true);
        if (m_readerIdleTimer)
            m_readerIdleTimer->stop();
        m_keyScrollY = 0;
        if (m_stage)
            m_stage->stopScrollMotion();
        if (m_readerViewStack)
            m_readerViewStack->setCurrentIndex(0);
    }
    updateReaderTabVisibility();
    m_tabStack->setCurrentIndex(tabIdx);
    m_headerBar->setActiveTab(tabIdx);
    updateDualScreenListVisibility();
    if (tabIdx == TabReader) {
        if (m_stage)
            m_stage->showActiveReaderIfOpen();
        resetReaderIdleTimer();
        if (m_topBrightnessSlider) {
            const int pct = duoshared::DuoStageGestureFilter::readTopScreenBrightnessPercent();
            QSignalBlocker b(m_topBrightnessSlider);
            m_topBrightnessSlider->setValue(pct);
            if (m_topBrightnessLabel)
                m_topBrightnessLabel->setText(QStringLiteral("%1%").arg(pct));
        }
        syncReaderControlsUi();
    } else if (tabIdx == TabDiscover) {
        ensureDiscoverSourcesLoaded();
        if (m_lnSavedNovelsDirty || m_lnAllSavedNovels.isEmpty()) {
            const QString libId = currentLnLibraryId();
            if (!libId.isEmpty()) {
                m_lnAllSavedNovels = CalibreConfigStore::loadLnNovels(libId);
                m_lnSavedNovelsDirty = false;
            }
        }
        if (m_discoverNovels.isEmpty() && !m_lnInstalledPlugins.isEmpty()) {
            syncStageLibraryBrowser();
            QTimer::singleShot(0, this, [this]() {
                if (m_tabStack && m_tabStack->currentIndex() == TabDiscover && m_discoverNovels.isEmpty())
                    loadDiscoverFeed(1);
            });
        } else {
            syncDiscoverLibraryBadges();
            syncStageLibraryBrowser();
        }
    } else if (tabIdx == TabLibrary) {
        const LibraryProfile *lib = m_cfg.activeLibrary();
        const int expectedMode = expectedLibraryModeIndex();
        const bool modeMismatch = (!m_libraryModeStack || m_libraryModeStack->currentIndex() != expectedMode);
        const bool notYetActivated = (lib && m_activatedLibraryId != lib->id);
        if (modeMismatch || notYetActivated) {
            activateCurrentLibraryView();
        } else if (expectedMode == 1 && m_lnSubStack && m_lnSubStack->currentIndex() == 0) {
            if (m_lnSavedNovelsDirty)
                refreshLnSavedNovels();
            else
                applyLnSavedFilterAndSort();
        } else if (expectedMode == 2) {
            refreshLocalEpubsList();
        } else {
            syncStageLibraryBrowser();
        }
    } else if (tabIdx == TabSettings) {
        if (m_settingsPagesStack && m_settingsPagesStack->currentIndex() == SettingsSources)
            syncStageLibraryBrowser();
        else if (m_settingsPagesStack && m_settingsPagesStack->currentIndex() == SettingsLibraries)
            refreshLibraryManagerList();
        else if (m_settingsPagesStack && m_settingsPagesStack->currentIndex() == SettingsTags)
            refreshTagsUi();
    }
}

void ReadDeckWindow::onScreensChanged(const duoshared::ScreenAssignment &assignment) {
    m_lastDualScreen = assignment.dualScreen;
    m_headerBar->setUserText(duoshared::readDeviceTelemetry(
        {assignment.dualScreen ? QStringLiteral("Dual") : QStringLiteral("Single")}));
    updateDualScreenListVisibility();
    syncStageLibraryBrowser();
}

void ReadDeckWindow::setLoading(bool loading) {
    if (m_loadingBar)
        m_loadingBar->setVisible(loading);
}

void ReadDeckWindow::updateOpenSelectedButtonLabel() {
    if (!m_openSelectedBtn)
        return;
    if (m_selectedBook.isSubsection)
        m_openSelectedBtn->setText(QStringLiteral("Open Shelf"));
    else if (!m_selectedBook.isRead && m_selectedBook.lastChapter > 0)
        m_openSelectedBtn->setText(QStringLiteral("Resume Ch %1").arg(m_selectedBook.lastChapter + 1));
    else
        m_openSelectedBtn->setText(QStringLiteral("Open Book"));
}

void ReadDeckWindow::syncLocalBookEntry(const CalibreBook &book) {
    const QString key = book.uniqueKey();
    if (key.isEmpty())
        return;
    for (int i = 0; i < m_books.size(); ++i) {
        if (m_books.at(i).uniqueKey() == key) {
            m_books[i].lastChapter = book.lastChapter;
            m_books[i].lastScrollRatio = book.lastScrollRatio;
            m_books[i].isRead = book.isRead;
            m_books[i].isDownloadedOffline = book.isDownloadedOffline;
            if (!book.offlineEpubPath.isEmpty())
                m_books[i].offlineEpubPath = book.offlineEpubPath;
            if (i < m_booksList->count())
                m_booksList->item(i)->setText(formatBookListLine(m_books[i]));
        }
    }
    if (m_selectedBook.uniqueKey() == key) {
        m_selectedBook.lastChapter = book.lastChapter;
        m_selectedBook.lastScrollRatio = book.lastScrollRatio;
        m_selectedBook.isRead = book.isRead;
        m_selectedBook.isDownloadedOffline = book.isDownloadedOffline;
        if (!book.offlineEpubPath.isEmpty())
            m_selectedBook.offlineEpubPath = book.offlineEpubPath;
        updateOpenSelectedButtonLabel();
    }
}

void ReadDeckWindow::navigateOpds(const QString &pathOrUrl, bool pushHistory) {
    if (pushHistory && !m_currentOpdsPath.isEmpty() && m_currentOpdsPath != pathOrUrl)
        m_opdsHistory.append(m_currentOpdsPath);
    m_currentOpdsPath = pathOrUrl;
    m_books.clear();
    m_booksList->clear();
    m_openSelectedBtn->setEnabled(false);
    m_downloadSelectedBtn->setEnabled(false);
    setLoading(true);
    m_client->fetchOpdsFeed(pathOrUrl);
}

void ReadDeckWindow::autoConnectSavedSession() {
    m_rootStack->setCurrentIndex(1);
    if (m_tabStack)
        m_tabStack->setCurrentIndex(TabLibrary);
    if (m_headerBar)
        m_headerBar->setActiveTab(TabLibrary);
    rebuildLibrarySwitcherBar();
    updateLibraryHeaderLabel();
    activateCurrentLibraryView();
    updateReaderTabVisibility();
}

void ReadDeckWindow::onProbeClicked() {
    m_loginErrorLabel->hide();
    m_probeStatusLabel->setText(QStringLiteral("Probing HTTP & HTTPS..."));
    m_probeBtn->setEnabled(false);
    m_client->probeServer(m_serverEdit->text());
}

void ReadDeckWindow::onServerProbed(bool ok, const QString &resolvedUrl, const QString &message) {
    if (m_probeBtn)
        m_probeBtn->setEnabled(true);
    if (m_testLibServerBtn)
        m_testLibServerBtn->setEnabled(true);

    // If probing from Settings -> Libraries, update Settings status cleanly without jumping to legacy login page!
    if (m_rootStack && m_rootStack->currentIndex() == 1) {
        if (ok) {
            if (m_newLibUrlEdit && !resolvedUrl.isEmpty())
                m_newLibUrlEdit->setText(resolvedUrl);
            if (m_libManagerStatusLabel)
                m_libManagerStatusLabel->setText(QStringLiteral("✓ Server reachable: %1 (%2) — tap + Create Library.").arg(resolvedUrl, message));
        } else if (m_libManagerStatusLabel) {
            m_libManagerStatusLabel->setText(QStringLiteral("✗ Calibre probe failed: %1").arg(message));
        }
        return;
    }

    if (!ok) {
        m_probeStatusLabel->clear();
        m_loginErrorLabel->setText(message);
        m_loginErrorLabel->show();
        syncOskUiState();
        return;
    }
    m_cfg.serverUrl = resolvedUrl;
    m_serverEdit->setText(resolvedUrl);
    m_step1ServerLabel->setText(QStringLiteral("Server: %1 (%2)").arg(resolvedUrl, message));
    m_probeStatusLabel->setText(message);
    m_loginStepStack->setCurrentIndex(1);
    syncOskUiState();
}

void ReadDeckWindow::onSignInClicked() {
    m_loginErrorLabel->hide();
    m_signInBtn->setEnabled(false);
    m_client->verifyAuth(m_serverEdit->text(), m_userEdit->text(), m_passEdit->text());
}

void ReadDeckWindow::onAuthenticated(bool ok, const QString &username, const QString &message) {
    m_signInBtn->setEnabled(true);
    if (!ok) {
        m_loginErrorLabel->setText(message);
        m_loginErrorLabel->show();
        syncOskUiState();
        return;
    }
    const CalibreConfig clientCfg = m_client->config();
    m_cfg.serverUrl = clientCfg.serverUrl;
    m_cfg.username = clientCfg.username;
    m_cfg.password = clientCfg.password;
    m_cfg.allowSelfSignedSsl = clientCfg.allowSelfSignedSsl;

    // Ensure a Calibre-Web library profile exists & stays updated
    bool foundCal = false;
    for (auto &lib : m_cfg.libraries) {
        if (lib.type == LibraryType::CalibreOpds && lib.serverUrl == m_cfg.serverUrl) {
            lib.username = m_cfg.username;
            lib.password = m_cfg.password;
            lib.allowSelfSignedSsl = m_cfg.allowSelfSignedSsl;
            m_cfg.activeLibraryId = lib.id;
            foundCal = true;
            break;
        }
    }
    if (!foundCal) {
        LibraryProfile cal;
        cal.id = makeLibraryId(QStringLiteral("Calibre-Web"));
        cal.name = QStringLiteral("Calibre-Web");
        cal.type = LibraryType::CalibreOpds;
        cal.serverUrl = m_cfg.serverUrl;
        cal.username = m_cfg.username;
        cal.password = m_cfg.password;
        cal.allowSelfSignedSsl = m_cfg.allowSelfSignedSsl;
        m_cfg.libraries.prepend(cal);
        m_cfg.activeLibraryId = cal.id;
    }
    CalibreConfigStore::saveConfig(m_cfg);
    rebuildLibrarySwitcherBar();

    m_headerBar->setUserText(duoshared::readDeviceTelemetry({username}));
    duoshared::DuoOskWatcher::hideOsk();
    m_rootStack->setCurrentIndex(1);
    switchTab(TabLibrary);
    m_libraryModeStack->setCurrentIndex(0);
    m_opdsHistory.clear();
    navigateOpds(QStringLiteral("/opds"), false);
    syncOskUiState();
}

void ReadDeckWindow::onFeedLoaded(const QString &feedTitle,
                                  bool ok,
                                  const QVector<CalibreBook> &books,
                                  const QString &nextPageUrl,
                                  const QString &error) {
    setLoading(false);
    const LibraryProfile *activeLib = m_cfg.activeLibrary();
    if (activeLib && activeLib->type != LibraryType::CalibreOpds)
        return;
    if (!ok) {
        m_bookSummaryLabel->setText(QStringLiteral("OPDS error: %1").arg(error));
        m_nextPageBtn->hide();
        return;
    }
    if (m_activeCatalogMode != QLatin1String("offline")) {
        m_nextOpdsUrl = nextPageUrl;
        m_opdsBackBtn->setVisible(!m_opdsHistory.isEmpty());
        m_nextPageBtn->setVisible(!m_nextOpdsUrl.isEmpty());
        populateBooksList(books);
        if (!feedTitle.isEmpty())
            m_bookSummaryLabel->setText(QStringLiteral("%1 (%2 items)").arg(feedTitle).arg(books.size()));
    }
}

void ReadDeckWindow::populateBooksList(const QVector<CalibreBook> &books) {
    m_books = books;
    m_booksList->clear();
    for (const auto &b : m_books) {
        auto *item = new QListWidgetItem(duoshared::placeholderCoverIcon(kListCoverW, 6), formatBookListLine(b), m_booksList);
        item->setSizeHint(QSize(0, 74));
        if (!b.coverUrl.isEmpty())
            m_client->requestCover(b.uniqueKey(), b.coverUrl);
    }
    if (!m_books.isEmpty()) {
        m_booksList->setCurrentRow(0);
    } else {
        m_openSelectedBtn->setEnabled(false);
        m_downloadSelectedBtn->setEnabled(false);
    }
    syncStageLibraryBrowser();
}

void ReadDeckWindow::onCoverReady(const QString &cacheKey, const QPixmap &pixmap) {
    if (pixmap.isNull())
        return;
    if (m_coverPixmaps.size() >= 120)
        m_coverPixmaps.clear();
    m_coverPixmaps.insert(cacheKey, pixmap);

    if (!m_lastDualScreen) {
        const QIcon icon(duoshared::roundedCoverPixmap(pixmap, QSize(kListCoverW, kListCoverH), 6));
        for (int i = 0; i < m_books.size() && i < m_booksList->count(); ++i) {
            if (m_books.at(i).uniqueKey() == cacheKey)
                m_booksList->item(i)->setIcon(icon);
        }
        for (int i = 0; i < m_lnSavedNovels.size() && i < m_lnSavedList->count(); ++i) {
            if (m_lnSavedNovels.at(i).uniqueKey() == cacheKey)
                m_lnSavedList->item(i)->setIcon(icon);
        }
        const QPixmap baseListPx = duoshared::roundedCoverPixmap(pixmap, QSize(kListCoverW, kListCoverH), 6);
        for (int i = 0; i < m_discoverNovels.size() && i < m_discoverList->count(); ++i) {
            const auto &dn = m_discoverNovels.at(i);
            if (dn.uniqueKey() == cacheKey) {
                const auto h = CalibreConfigStore::lookupNovelHealth(m_novelHealth, dn);
                const LnNovel *sv = findSavedLnNovel(dn);
                const bool inLib = dn.inLibrary || (sv != nullptr);
                const int dlCount = sv ? sv->downloadedCount() : dn.downloadedCount();
                const int totalCh = sv ? static_cast<int>(sv->chapters.size()) : static_cast<int>(dn.chapters.size());
                m_discoverList->item(i)->setIcon(QIcon(applyCoverBadges(baseListPx, h.broken, dlCount, totalCh, inLib)));
            }
        }
    }
    // Archive cover permanently alongside downloaded chapters for saved novels
    for (const auto &sn : m_lnAllSavedNovels) {
        if (sn.uniqueKey() == cacheKey) {
            if (CalibreConfigStore::loadNovelArchivedCover(cacheKey).isEmpty()) {
                QByteArray jpgBytes;
                QBuffer buf(&jpgBytes);
                if (buf.open(QIODevice::WriteOnly) && pixmap.save(&buf, "JPEG", 88))
                    CalibreConfigStore::saveNovelArchivedCover(cacheKey, jpgBytes);
            }
            break;
        }
    }

    // Refresh any currently visible bottom-deck preview card showing this cover
    if (m_booksList && m_booksList->currentRow() >= 0 && m_booksList->currentRow() < m_books.size() &&
        m_books.at(m_booksList->currentRow()).uniqueKey() == cacheKey) {
        updateCalibrePreviewCard(m_booksList->currentRow());
    }
    if (m_lnSavedList && m_lnSavedList->currentRow() >= 0 && m_lnSavedList->currentRow() < m_lnSavedNovels.size() &&
        m_lnSavedNovels.at(m_lnSavedList->currentRow()).uniqueKey() == cacheKey) {
        updateLnSavedPreviewCard(m_lnSavedList->currentRow());
    }
    if (m_discoverList && m_discoverList->currentRow() >= 0 && m_discoverList->currentRow() < m_discoverNovels.size() &&
        m_discoverNovels.at(m_discoverList->currentRow()).uniqueKey() == cacheKey) {
        updateDiscoverPreviewCard(m_discoverList->currentRow());
    }
    if (m_lnDetailCoverLabel && m_lnActiveNovel.uniqueKey() == cacheKey) {
        m_lnDetailCoverLabel->setPixmap(duoshared::roundedCoverPixmap(pixmap, QSize(64, 94), 6));
    }
    if (!m_activeArtRemoteKey.isEmpty() && cacheKey == m_activeArtRemoteKey) {
        renderCurrentIllustration();
    }
}

void ReadDeckWindow::openBookInReader(const CalibreBook &book) {
    m_currentBook = book;
    if (book.isDownloadedOffline && QFileInfo::exists(book.offlineEpubPath)) {
        openLocalEpubPath(book.offlineEpubPath, book.displayTitle(), false);
        return;
    }
    m_bookSummaryLabel->setText(QStringLiteral("Downloading EPUB for reading..."));
    setLoading(true);
    m_client->downloadBook(book, true);
}

void ReadDeckWindow::openLocalEpubPath(const QString &path, const QString &title, bool standalone) {
    m_rootStack->setCurrentIndex(1);
    const EpubDocument doc = EpubReader::loadFromFile(path);
    if (!doc.valid) {
        const QString errMsg = QStringLiteral("EPUB error: %1").arg(doc.error);
        m_bookSummaryLabel->setText(errMsg);
        m_readerChapterMeta->setText(errMsg);
        switchTab(TabLibrary);
        return;
    }
    if (standalone || m_currentBook.offlineEpubPath != path) {
        m_currentBook = CalibreBook{};
        m_currentBook.title = title.isEmpty() ? doc.title : title;
        m_currentBook.author = doc.author;
        m_currentBook.offlineEpubPath = path;
        m_currentBook.isDownloadedOffline = true;
    }
    int ch = 0;
    double ratio = 0.0;
    bool isRead = m_currentBook.isRead;
    CalibreConfigStore::loadReadingProgress(m_currentBook.uniqueKey(), &ch, &ratio, &isRead);
    m_currentBook.lastChapter = ch;
    m_currentBook.lastScrollRatio = ratio;
    m_currentBook.isRead = isRead;

    m_cfg.lastBookKey = m_currentBook.uniqueKey();
    scheduleConfigSave(false);

    if (m_stage) {
        m_stage->prepareReaderSettings(buildCurrentReaderStyle(), m_cfg.continuousScroll, isPageModeActive());
        m_stage->openDocument(m_currentBook, doc, ch, ratio);
    }
    updateReaderTabVisibility();
    startOrResetReadingSession();
    openReaderSubsection(ReaderViewHome);
    switchTab(TabReader);
    if (m_retryChapterBtn)
        m_retryChapterBtn->hide();
    if (m_migrateChapterBtn)
        m_migrateChapterBtn->hide();
    refreshBookmarksList();
    refreshManualNotesUi();
    refreshChapterIllustrations();
    if (m_lastEntitiesBookKey != m_currentBook.uniqueKey()) {
        m_entities.clear();
        m_filteredEntities.clear();
        m_lastEntitiesBookKey.clear();
        if (m_memEntitiesTabBtn)
            m_memEntitiesTabBtn->setText(QStringLiteral("🧠 Entities"));
    }
    updateReaderDeckLabels();
}

void ReadDeckWindow::onBookDownloadFinished(const CalibreBook &book, bool openAfterDownload, bool ok, const QString &error) {
    setLoading(false);
    if (!ok) {
        m_bookSummaryLabel->setText(QStringLiteral("Download failed: %1").arg(error));
        return;
    }
    for (int i = 0; i < m_books.size(); ++i) {
        if (m_books.at(i).uniqueKey() == book.uniqueKey()) {
            m_books[i] = book;
            if (i < m_booksList->count())
                m_booksList->item(i)->setText(formatBookListLine(book));
        }
    }
    if (m_selectedBook.uniqueKey() == book.uniqueKey()) {
        m_selectedBook = book;
        m_downloadSelectedBtn->setText(book.isDownloadedOffline ? QStringLiteral("Delete Offline")
                                                                : QStringLiteral("Save Offline"));
    }
    if (m_currentBook.uniqueKey() == book.uniqueKey())
        m_currentBook = book;
    if (openAfterDownload)
        openBookInReader(book);
    else
        updateReaderDeckLabels();
}

void ReadDeckWindow::onReadStatusSynced(const QString &bookKey, bool isRead, bool, const QString &message) {
    if (m_currentBook.uniqueKey() == bookKey) {
        m_currentBook.isRead = isRead;
        syncLocalBookEntry(m_currentBook);
        updateReaderDeckLabels();
        m_readerChapterMeta->setText(m_readerChapterMeta->text() + QStringLiteral("  ·  ") + message);
    }
}

void ReadDeckWindow::onStagePositionChanged(const QString &bookKey, int chapterIdx, double scrollRatio) {
    if (m_currentBook.uniqueKey() != bookKey)
        return;
    const int prevCh = m_currentBook.lastChapter;
    m_currentBook.lastChapter = chapterIdx;
    m_currentBook.lastScrollRatio = scrollRatio;

    if (m_currentBook.isLnNovel && m_lnReadingNovel.uniqueKey() == bookKey) {
        // Automatically mark previous chapter read when continuously scrolling forward into the next chapter!
        if (chapterIdx > prevCh && prevCh >= 0 && prevCh < m_lnReadingNovel.chapters.size())
            m_lnReadingNovel.chapters[prevCh].read = true;
        if (chapterIdx >= 0 && chapterIdx < m_lnReadingNovel.chapters.size() && scrollRatio >= 0.85)
            m_lnReadingNovel.chapters[chapterIdx].read = true;
        m_lnReadingNovel.lastChapter = chapterIdx;
        m_lnReadingNovel.lastScrollRatio = scrollRatio;
        m_lnReadingNovel.lastReadEpochMs = QDateTime::currentMSecsSinceEpoch();
        if (m_lnReadingNovel.inLibrary) {
            // Preserve live metadata updated by downloads, tags, or EPUB export so progress flushes never clobber them
            for (const auto &sv : m_lnAllSavedNovels) {
                if (sv.uniqueKey() == bookKey) {
                    m_lnReadingNovel.favorite = sv.favorite;
                    m_lnReadingNovel.tags = sv.tags;
                    m_lnReadingNovel.tagTimestamps = sv.tagTimestamps;
                    if (!sv.exportedEpubPath.isEmpty())
                        m_lnReadingNovel.exportedEpubPath = sv.exportedEpubPath;
                    if (sv.downloadedAtEpochMs > m_lnReadingNovel.downloadedAtEpochMs)
                        m_lnReadingNovel.downloadedAtEpochMs = sv.downloadedAtEpochMs;
                    if (!sv.uploadedCalibreBookId.isEmpty()) {
                        m_lnReadingNovel.uploadedCalibreLibraryId = sv.uploadedCalibreLibraryId;
                        m_lnReadingNovel.uploadedCalibreBookId = sv.uploadedCalibreBookId;
                        m_lnReadingNovel.uploadedAtEpochMs = sv.uploadedAtEpochMs;
                    }
                    break;
                }
            }
            scheduleLnNovelSave(m_lnReadingNovel, false);
            m_lnSavedNovelsDirty = true;
        }
        CalibreConfigStore::saveReadingProgressAsync(bookKey, chapterIdx, scrollRatio, m_currentBook.isRead);
    } else {
        const bool reachedEnd = (m_stage && chapterIdx >= std::max(0, m_stage->chapterCount() - 1) && scrollRatio >= 0.85);
        if (reachedEnd && m_cfg.autoSyncReadState && !m_currentBook.isRead) {
            m_currentBook.isRead = true;
            m_client->toggleReadStatus(m_currentBook, true);
        } else {
            CalibreConfigStore::saveReadingProgressAsync(bookKey, chapterIdx, scrollRatio, m_currentBook.isRead);
        }
    }
    syncLocalBookEntry(m_currentBook);
    if (chapterIdx != prevCh &&
        m_readerViewStack && m_readerViewStack->currentIndex() == ReaderViewTools &&
        m_readerToolsStack && m_readerToolsStack->currentIndex() == ReaderToolMemory) {
        refreshChapterIllustrations();
    }
    updateReaderDeckLabels();
}

void ReadDeckWindow::refreshBookmarksList() {
    m_bookmarks = CalibreConfigStore::loadBookmarks(m_currentBook.uniqueKey());
    if (m_bookmarksList) {
        m_bookmarksList->clear();
        for (const auto &bm : m_bookmarks) {
            m_bookmarksList->addItem(QStringLiteral("Ch %1 (%2%) — %3")
                                         .arg(bm.chapterIndex + 1)
                                         .arg(qRound(bm.scrollRatio * 100.0))
                                         .arg(bm.chapterTitle.isEmpty() ? bm.note : bm.chapterTitle));
        }
    }
    if (m_bookmarksToggleBtn) {
        m_bookmarksToggleBtn->setText(
            m_bookmarks.isEmpty()
                ? QStringLiteral("★ Mark")
                : QStringLiteral("★ Mark (%1)").arg(m_bookmarks.size()));
    }
    if (m_bookmarksTitleLabel) {
        const QString title = m_currentBook.displayTitle();
        m_bookmarksTitleLabel->setText(
            title.isEmpty() ? QStringLiteral("Bookmarks")
                            : QStringLiteral("Bookmarks — %1").arg(title));
    }
}

void ReadDeckWindow::scanEntitiesForCurrentBook(bool force) {
    if (!m_stage || !m_stage->hasOpenDocument()) {
        m_entities.clear();
        m_filteredEntities.clear();
        populateEntitiesListUi();
        return;
    }
    const QString bKey = m_currentBook.uniqueKey();
    if (!force && bKey == m_lastEntitiesBookKey && !m_entities.isEmpty())
        return;

    // Scan a focused, spoiler-free window of up to 24 chapters around the user's current position
    // so Entity Memory stays < 45 ms even on 3,500+ chapter novels!
    constexpr int kMaxScanChapters = 24;
    const int total = m_stage->chapterCount();
    const int cur = std::clamp(m_stage->currentChapterIndex(), 0, std::max(0, total - 1));
    int winStart = std::max(0, cur - 19);
    int winEnd = std::min(total - 1, winStart + kMaxScanChapters - 1);
    winStart = std::max(0, winEnd - kMaxScanChapters + 1);

    QVector<QPair<int, QString>> chapters;
    chapters.reserve(std::max(0, winEnd - winStart + 1));
    const bool isLn = (m_currentBook.isLnNovel && m_lnReadingNovel.uniqueKey() == bKey);
    for (int i = winStart; i <= winEnd; ++i) {
        QString html = m_stage->chapterHtmlAt(i);
        if (html.trimmed().isEmpty() && isLn && i < m_lnReadingNovel.chapters.size()) {
            const QString &chPath = m_lnReadingNovel.chapters.at(i).path;
            if (!chPath.isEmpty())
                html = CalibreConfigStore::loadCachedChapterHtml(bKey, chPath);
        }
        if (!html.trimmed().isEmpty())
            chapters.append({i, html});
    }
    if (chapters.isEmpty()) {
        const QString curHtml = m_stage->currentChapterHtml();
        if (!curHtml.isEmpty())
            chapters.append({cur, curHtml});
    }
    m_entities = EntityMemoryEngine::extractFromChapters(chapters, true, 64);
    m_lastEntitiesBookKey = bKey;
    populateEntitiesListUi();
}

void ReadDeckWindow::populateEntitiesListUi() {
    m_filteredEntities.clear();
    const QString needle = m_memFilterEdit ? m_memFilterEdit->text().trimmed().toLower() : QString();
    for (const auto &e : m_entities) {
        if (needle.isEmpty() ||
            e.name.toLower().contains(needle) ||
            e.category.toLower().contains(needle)) {
            m_filteredEntities.append(e);
        }
    }
    if (m_memEntitiesTabBtn) {
        m_memEntitiesTabBtn->setText(QStringLiteral("🧠 Entities (%1)").arg(m_entities.size()));
    }
    if (!m_memEntitiesList)
        return;
    m_memEntitiesList->clear();
    if (m_filteredEntities.isEmpty()) {
        m_memEntitiesList->addItem(QStringLiteral("No recurring names/terms yet — tap ↻ Scan after loading chapters."));
        return;
    }
    for (const auto &e : m_filteredEntities) {
        const QString chSpan = (e.firstChapter == e.lastChapter)
                                   ? QStringLiteral("Ch %1").arg(e.firstChapter + 1)
                                   : QStringLiteral("Ch %1–%2").arg(e.firstChapter + 1).arg(e.lastChapter + 1);
        QString line = QStringLiteral("[%1] %2  ·  %3× (%4)")
                           .arg(e.category, e.name)
                           .arg(e.mentions)
                           .arg(chSpan);
        if (!e.snippets.isEmpty())
            line += QLatin1Char('\n') + e.snippets.first();
        m_memEntitiesList->addItem(line);
    }
    if (m_memEntitiesList->count() > 0)
        m_memEntitiesList->setCurrentRow(0);
}

void ReadDeckWindow::refreshManualNotesUi() {
    m_manualNotes = EntityMemoryEngine::loadManualNotes(m_currentBook.uniqueKey());
    if (m_memNotesTabBtn)
        m_memNotesTabBtn->setText(QStringLiteral("📌 Notes (%1)").arg(m_manualNotes.size()));
    if (!m_quickNotesList)
        return;
    m_quickNotesList->clear();
    for (const auto &n : m_manualNotes) {
        m_quickNotesList->addItem(QStringLiteral("📌 %1 (Ch %2)\n%3")
                                      .arg(n.label)
                                      .arg(n.chapterIndex + 1)
                                      .arg(n.note));
    }
    if (m_quickNotesList->count() > 0)
        m_quickNotesList->setCurrentRow(0);
}

void ReadDeckWindow::pinQuickNote(const QString &label, const QString &noteText) {
    if (!m_stage || !m_stage->hasOpenDocument())
        return;
    const QString bKey = m_currentBook.uniqueKey();
    if (bKey.isEmpty())
        return;
    ManualQuickNote n;
    n.id = QStringLiteral("note_%1_%2").arg(QDateTime::currentMSecsSinceEpoch()).arg(m_manualNotes.size());
    n.label = label.trimmed().isEmpty() ? QStringLiteral("Note") : label.trimmed();
    n.note = noteText.trimmed();
    n.chapterIndex = m_stage->currentChapterIndex();
    n.createdEpochMs = QDateTime::currentMSecsSinceEpoch();
    EntityMemoryEngine::addManualNote(bKey, n);
    refreshManualNotesUi();
}

void ReadDeckWindow::refreshChapterIllustrations() {
    m_chapterIllustrations.clear();
    m_currentArtIndex = 0;
    m_activeArtRemoteKey.clear();
    if (m_stage && m_stage->hasOpenDocument()) {
        m_chapterIllustrations = EntityMemoryEngine::extractIllustrations(
            m_stage->currentChapterHtml(), m_stage->currentChapterIndex());
    }
    if (m_memArtTabBtn)
        m_memArtTabBtn->setText(QStringLiteral("🖼 Art (%1)").arg(m_chapterIllustrations.size()));
    renderCurrentIllustration();
}

void ReadDeckWindow::renderCurrentIllustration() {
    if (!m_artImageLabel || !m_artMetaLabel)
        return;
    const int total = m_chapterIllustrations.size();
    if (m_artPrevBtn) m_artPrevBtn->setEnabled(total > 1);
    if (m_artNextBtn) m_artNextBtn->setEnabled(total > 1);
    if (total <= 0) {
        m_activeArtRemoteKey.clear();
        m_artMetaLabel->setText(QStringLiteral("No illustrations in current chapter"));
        m_artImageLabel->setPixmap(QPixmap());
        m_artImageLabel->setText(QStringLiteral("Chapter illustrations pin full-width here while you read on DSI-1."));
        return;
    }
    m_currentArtIndex = std::clamp(m_currentArtIndex, 0, total - 1);
    const ChapterIllustration &ill = m_chapterIllustrations.at(m_currentArtIndex);
    const QString altTag = ill.alt.isEmpty() ? QString() : (QStringLiteral(" · ") + ill.alt.left(36));
    m_artMetaLabel->setText(QStringLiteral("Art %1 / %2  ·  Ch %3%4")
                                .arg(m_currentArtIndex + 1)
                                .arg(total)
                                .arg(ill.chapterIndex + 1)
                                .arg(altTag));

    auto showScaledPixmap = [this](const QPixmap &px) {
        if (px.isNull())
            return;
        const int targetW = (m_artScrollArea && m_artScrollArea->viewport()->width() > 80)
                                ? (m_artScrollArea->viewport()->width() - 12)
                                : 740;
        const QPixmap scaled = px.scaledToWidth(std::max(120, targetW), Qt::SmoothTransformation);
        m_artImageLabel->setText(QString());
        m_artImageLabel->setPixmap(scaled);
    };

    if (ill.src.startsWith(QLatin1String("data:image/"), Qt::CaseInsensitive)) {
        m_activeArtRemoteKey.clear();
        const int comma = ill.src.indexOf(QLatin1Char(','));
        if (comma > 0) {
            const QByteArray raw = QByteArray::fromBase64(ill.src.mid(comma + 1).toLatin1());
            QPixmap px;
            if (px.loadFromData(raw) && !px.isNull()) {
                showScaledPixmap(px);
                return;
            }
        }
        m_artImageLabel->setPixmap(QPixmap());
        m_artImageLabel->setText(QStringLiteral("Could not decode inline illustration."));
        return;
    }

    // Remote HTTP/HTTPS illustration via shared cover cache client
    const QString artKey = QStringLiteral("art_") +
                           QString::fromLatin1(QCryptographicHash::hash(ill.src.toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
    m_activeArtRemoteKey = artKey;
    if (m_coverPixmaps.contains(artKey)) {
        showScaledPixmap(m_coverPixmaps.value(artKey));
        return;
    }
    m_artImageLabel->setPixmap(QPixmap());
    m_artImageLabel->setText(QStringLiteral("Loading illustration…"));
    if (m_client)
        m_client->requestCover(artKey, ill.src);
}

void ReadDeckWindow::startSourceMigration(const LnNovel &novel, bool autoPromptDialog) {
    if (!m_lnEngine || novel.path.isEmpty() || novel.pluginId.isEmpty())
        return;
    LnNovel src = novel;
    if (src.libraryId.isEmpty())
        src.libraryId = currentLnLibraryId();
    // Hydrate full chapters/tags/progress from saved library if available
    const QString key = src.uniqueKey();
    for (const auto &sv : m_lnAllSavedNovels) {
        if (sv.uniqueKey() == key) {
            if (src.chapters.isEmpty())
                src.chapters = sv.chapters;
            if (src.tags.isEmpty())
                src.tags = sv.tags;
            if (src.tagTimestamps.isEmpty())
                src.tagTimestamps = sv.tagTimestamps;
            src.favorite = src.favorite || sv.favorite;
            if (src.lastChapter == 0 && sv.lastChapter > 0) {
                src.lastChapter = sv.lastChapter;
                src.lastScrollRatio = sv.lastScrollRatio;
            }
            break;
        }
    }
    m_migrationSourceNovel = src;
    m_migrationInProgress = true;
    m_migrationAutoPrompt = autoPromptDialog;
    m_awaitingMigrationDetails = false;
    m_lastMigrationCandidates.clear();

    const QString msg = QStringLiteral("⇄ Searching other installed sources for \"%1\"…").arg(src.displayTitle());
    if (m_lnSavedStatusLabel) m_lnSavedStatusLabel->setText(msg);
    if (m_lnDetailMetaLabel) m_lnDetailMetaLabel->setText(msg);
    if (m_readerChapterMeta && m_currentBook.uniqueKey() == key)
        m_readerChapterMeta->setText(msg);

    setLoading(true);
    m_lnEngine->searchMigrationCandidates(src.libraryId, src.pluginId, src.displayTitle());
}

void ReadDeckWindow::onLnMigrationCandidatesLoaded(const QString &libraryId,
                                                   const QString &titleQuery,
                                                   const QVector<LnNovel> &candidates) {
    Q_UNUSED(libraryId);
    Q_UNUSED(titleQuery);
    setLoading(false);
    m_lastMigrationCandidates = candidates;
    if (!m_migrationInProgress)
        return;

    if (candidates.isEmpty()) {
        m_migrationInProgress = false;
        const QString msg = QStringLiteral("No matching source found for \"%1\" — install another plugin in Settings → Sources.")
                                .arg(m_migrationSourceNovel.displayTitle());
        if (m_lnSavedStatusLabel) m_lnSavedStatusLabel->setText(msg);
        if (m_lnDetailMetaLabel) m_lnDetailMetaLabel->setText(msg);
        if (m_readerChapterMeta) m_readerChapterMeta->setText(msg);
        return;
    }

    if (!m_migrationAutoPrompt) {
        m_migrationInProgress = false;
        return;
    }

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Migrate Source — %1").arg(m_migrationSourceNovel.displayTitle()));
    dlg.resize(std::min(740, std::max(540, width() - 40)), std::min(430, std::max(320, height() - 60)));
    auto *lay = new QVBoxLayout(&dlg);
    lay->setContentsMargins(14, 12, 14, 12);
    lay->setSpacing(8);

    auto *hdr = new QLabel(
        QStringLiteral("Select replacement source for \"%1\" (currently %2 · Ch %3).\n"
                       "Reading progress, bookmarks, tags & matching downloaded chapters transfer automatically.")
            .arg(m_migrationSourceNovel.displayTitle(),
                 m_migrationSourceNovel.pluginName.isEmpty() ? m_migrationSourceNovel.pluginId : m_migrationSourceNovel.pluginName)
            .arg(m_migrationSourceNovel.lastChapter + 1),
        &dlg);
    hdr->setWordWrap(true);
    lay->addWidget(hdr);

    auto *list = new QListWidget(&dlg);
    constrainListWidget(list);
    for (const auto &c : candidates) {
        list->addItem(QStringLiteral("%1\nSource: %2  ·  %3")
                          .arg(c.displayTitle(),
                               c.pluginName.isEmpty() ? c.pluginId : c.pluginName,
                               c.path));
    }
    list->setCurrentRow(0);
    lay->addWidget(list, 1);

    auto *btns = new QHBoxLayout();
    auto *cancelBtn = new QPushButton(QStringLiteral("Cancel"), &dlg);
    cancelBtn->setMinimumHeight(40);
    auto *confirmBtn = new QPushButton(QStringLiteral("⇄  Migrate to Selected"), &dlg);
    confirmBtn->setObjectName(QStringLiteral("PrimaryButton"));
    confirmBtn->setMinimumHeight(40);
    connect(cancelBtn, &QPushButton::clicked, &dlg, &QDialog::reject);
    connect(confirmBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
    connect(list, &QListWidget::itemDoubleClicked, &dlg, &QDialog::accept);
    btns->addWidget(cancelBtn);
    btns->addWidget(confirmBtn, 1);
    lay->addLayout(btns);

    if (dlg.exec() != QDialog::Accepted) {
        m_migrationInProgress = false;
        return;
    }

    const int row = list->currentRow();
    if (row < 0 || row >= candidates.size()) {
        m_migrationInProgress = false;
        return;
    }
    m_migrationTargetCandidate = candidates.at(row);
    m_awaitingMigrationDetails = true;
    setLoading(true);
    m_lnEngine->fetchNovelDetails(m_migrationTargetCandidate.libraryId,
                                  m_migrationTargetCandidate.pluginId,
                                  m_migrationTargetCandidate.path);
}

bool ReadDeckWindow::migrateLnNovelToTarget(const LnNovel &sourceNovel,
                                            const LnNovel &targetDetails,
                                            LnNovel *migratedOut) {
    if (sourceNovel.path.isEmpty() || targetDetails.path.isEmpty() || targetDetails.chapters.isEmpty())
        return false;

    const QString oldKey = sourceNovel.uniqueKey();
    LnNovel dst = targetDetails;
    if (dst.libraryId.isEmpty())
        dst.libraryId = sourceNovel.libraryId.isEmpty() ? currentLnLibraryId() : sourceNovel.libraryId;
    const QString newKey = dst.uniqueKey();

    // Build fuzzy chapter index map (old chapter index -> new chapter index)
    QHash<int, int> chMap;
    int copiedChapters = 0;
    for (int oldIdx = 0; oldIdx < sourceNovel.chapters.size(); ++oldIdx) {
        const auto &srcCh = sourceNovel.chapters.at(oldIdx);
        const int newIdx = LnReaderEngine::fuzzyMatchChapterIndex(dst.chapters, srcCh, oldIdx);
        chMap.insert(oldIdx, newIdx);
        if (newIdx >= 0 && newIdx < dst.chapters.size()) {
            if (srcCh.read)
                dst.chapters[newIdx].read = true;
            if (CalibreConfigStore::hasCachedChapterHtml(oldKey, srcCh.path)) {
                const QString html = CalibreConfigStore::loadCachedChapterHtml(oldKey, srcCh.path);
                if (!html.isEmpty() &&
                    CalibreConfigStore::saveCachedChapterHtml(newKey, dst.chapters.at(newIdx).path, html)) {
                    dst.chapters[newIdx].downloaded = true;
                    ++copiedChapters;
                }
            }
        }
    }

    // Fuzzy-match current reading position
    int newLastChapter = 0;
    if (sourceNovel.lastChapter >= 0 && sourceNovel.lastChapter < sourceNovel.chapters.size()) {
        newLastChapter = LnReaderEngine::fuzzyMatchChapterIndex(
            dst.chapters, sourceNovel.chapters.at(sourceNovel.lastChapter), sourceNovel.lastChapter);
    } else {
        newLastChapter = std::clamp(sourceNovel.lastChapter, 0, static_cast<int>(dst.chapters.size()) - 1);
    }

    dst.inLibrary = true;
    dst.favorite = sourceNovel.favorite;
    dst.tags = sourceNovel.tags;
    dst.tagTimestamps = sourceNovel.tagTimestamps;
    dst.lastChapter = newLastChapter;
    dst.lastScrollRatio = sourceNovel.lastScrollRatio;
    dst.lastReadEpochMs = std::max(sourceNovel.lastReadEpochMs, QDateTime::currentMSecsSinceEpoch());
    dst.downloadedAtEpochMs = (copiedChapters > 0) ? QDateTime::currentMSecsSinceEpoch() : sourceNovel.downloadedAtEpochMs;
    if (dst.summary.isEmpty()) dst.summary = sourceNovel.summary;
    if (dst.author.isEmpty()) dst.author = sourceNovel.author;

    // Transfer bookmarks, manual entity notes & reading progress
    const int movedBookmarks = CalibreConfigStore::migrateBookBookmarks(oldKey, newKey, chMap);
    EntityMemoryEngine::migrateManualNotes(oldKey, newKey);
    CalibreConfigStore::saveReadingProgress(newKey, dst.lastChapter, dst.lastScrollRatio, dst.unreadCount() == 0);

    // Save new migrated novel & remove old broken entry (when keys differ)
    CalibreConfigStore::saveLnNovel(dst);
    if (oldKey != newKey) {
        CalibreConfigStore::removeLnNovel(dst.libraryId, oldKey);
    }

    refreshLnSavedNovels();
    setNovelHealth(newKey, false, QStringLiteral("Migrated ✓"));

    const QString summary = QStringLiteral("✓ Migrated \"%1\" → %2 (Ch %3 → Ch %4 · %5 offline ch, %6 bookmarks, %7 tags)")
                                .arg(dst.displayTitle(),
                                     dst.pluginName.isEmpty() ? dst.pluginId : dst.pluginName)
                                .arg(sourceNovel.lastChapter + 1)
                                .arg(dst.lastChapter + 1)
                                .arg(copiedChapters)
                                .arg(movedBookmarks)
                                .arg(dst.tags.size());
    if (m_lnSavedStatusLabel) m_lnSavedStatusLabel->setText(summary);
    if (m_lnDetailMetaLabel) m_lnDetailMetaLabel->setText(summary);
    if (m_readerChapterMeta) m_readerChapterMeta->setText(summary);

    if (migratedOut)
        *migratedOut = dst;
    return true;
}

void ReadDeckWindow::activateDarkTrackpad() {
    if (!m_darkTrackpad)
        return;
    if (m_readerIdleTimer)
        m_readerIdleTimer->stop();
    if (m_dimOverlay && m_dimOverlay->isVisible())
        m_dimOverlay->hide();
    m_darkTrackpad->activate();
}

void ReadDeckWindow::deactivateDarkTrackpad(bool restoreBacklight) {
    if (m_darkTrackpad && m_darkTrackpad->isActive())
        m_darkTrackpad->deactivate(restoreBacklight);
}

void ReadDeckWindow::resetReaderIdleTimer() {
    if (!m_readerIdleTimer)
        return;
    if (!m_cfg.autoDimDeck) {
        m_readerIdleTimer->stop();
        return;
    }
    const bool readingActive = (m_rootStack && m_rootStack->currentIndex() == 1 &&
                                m_tabStack && m_tabStack->currentIndex() == TabReader &&
                                m_stage && m_stage->hasOpenDocument());
    if (readingActive && (!m_darkTrackpad || !m_darkTrackpad->isActive()))
        m_readerIdleTimer->start();
    else
        m_readerIdleTimer->stop();
}

void ReadDeckWindow::ensureCurrentBookIndexedForFts() {
    if (!m_stage || !m_stage->hasOpenDocument())
        return;
    const QString bKey = m_currentBook.uniqueKey();
    if (bKey.isEmpty())
        return;

    if (m_currentBook.isLnNovel && m_lnReadingNovel.uniqueKey() == bKey) {
        CalibreConfigStore::ensureNovelIndexedForSearch(m_lnReadingNovel);
        return;
    }

    // Also index open EPUB / local book chapters seamlessly into SQLite FTS5!
    auto &store = CalibreConfigStore::chapterFtsStore();
    if (!store.isOpen())
        return;
    const auto avail = m_stage->allAvailableChaptersHtml();
    QVector<int> missing;
    for (const auto &pair : avail) {
        const QString chKey = QStringLiteral("ch_%1").arg(pair.first);
        if (!store.hasChapter(bKey, chKey))
            missing.append(pair.first);
    }
    if (missing.isEmpty())
        return;

    store.beginTransaction();
    for (const auto &pair : avail) {
        const QString chKey = QStringLiteral("ch_%1").arg(pair.first);
        if (!store.hasChapter(bKey, chKey)) {
            const QString plain = EntityMemoryEngine::htmlToPlainText(pair.second);
            if (!plain.isEmpty())
                store.indexChapterText(bKey, chKey, m_stage->chapterTitleAt(pair.first), plain);
        }
    }
    store.commit();
}

void ReadDeckWindow::ensureCurrentBookIndexedForFtsAsync() {
    if (!m_stage || !m_stage->hasOpenDocument() || !m_ftsWorker)
        return;
    const QString bKey = m_currentBook.uniqueKey();
    if (bKey.isEmpty())
        return;

    if (m_currentBook.isLnNovel && m_lnReadingNovel.uniqueKey() == bKey) {
        const int chCount = static_cast<int>(m_lnReadingNovel.chapters.size());
        if (m_verifiedLnFtsKey == bKey && m_verifiedLnFtsCount == chCount) {
            if (m_ftsIndexingBookKey == bKey)
                m_ftsIndexingInProgress = false;
            return;
        }
        if (m_ftsIndexingInProgress && m_ftsIndexingBookKey == bKey)
            return;
        // Zero disk/SQLite I/O on main thread: delegate both O(1) kv verification and any missing indexing to worker!
        m_ftsIndexingInProgress = true;
        m_ftsIndexingBookKey = bKey;
        m_ftsWorker->enqueueIndexLnNovel(m_lnReadingNovel);
        return;
    }

    const int chCount = m_stage->chapterCount();
    if (m_verifiedEpubFtsKey == bKey && m_verifiedEpubFtsCount == chCount) {
        if (m_ftsIndexingBookKey == bKey)
            m_ftsIndexingInProgress = false;
        return;
    }
    if (m_ftsIndexingInProgress && m_ftsIndexingBookKey == bKey)
        return;

    const auto avail = m_stage->allAvailableChaptersHtml();
    QVector<FtsSearchWorker::EpubChapterJob> jobs;
    jobs.reserve(avail.size());
    for (const auto &pair : avail)
        jobs.append(FtsSearchWorker::EpubChapterJob{pair.first, m_stage->chapterTitleAt(pair.first), pair.second});
    if (jobs.isEmpty()) {
        m_verifiedEpubFtsKey = bKey;
        m_verifiedEpubFtsCount = chCount;
        if (m_ftsIndexingBookKey == bKey)
            m_ftsIndexingInProgress = false;
        return;
    }
    m_ftsIndexingInProgress = true;
    m_ftsIndexingBookKey = bKey;
    m_ftsWorker->enqueueIndexEpub(bKey, std::move(jobs));
}

void ReadDeckWindow::rebuildFtsPathToIdxCache(const QString &bookKey) {
    if (m_currentBook.isLnNovel && m_lnReadingNovel.uniqueKey() == bookKey) {
        const int sz = static_cast<int>(m_lnReadingNovel.chapters.size());
        if (m_ftsPathToIdxBookKey == bookKey && m_ftsPathToIdxCount == sz)
            return;
        m_ftsPathToIdxCache.clear();
        m_ftsPathToIdxCache.reserve(sz);
        for (int i = 0; i < sz; ++i)
            m_ftsPathToIdxCache.insert(m_lnReadingNovel.chapters.at(i).path, i);
        m_ftsPathToIdxBookKey = bookKey;
        m_ftsPathToIdxCount = sz;
    } else if (m_ftsPathToIdxBookKey != bookKey) {
        m_ftsPathToIdxCache.clear();
        m_ftsPathToIdxBookKey = bookKey;
        m_ftsPathToIdxCount = 0;
    }
}

void ReadDeckWindow::onFtsIndexCompleted(quint64 gen, const QString &bookKey, int indexedNow) {
    Q_UNUSED(indexedNow);
    if (!m_ftsWorker || m_ftsWorker->currentIndexGen() != gen)
        return;
    if (m_ftsIndexingBookKey == bookKey)
        m_ftsIndexingInProgress = false;
    if (!m_stage || !m_stage->hasOpenDocument() || m_currentBook.uniqueKey() != bookKey)
        return;
    if (m_currentBook.isLnNovel && m_lnReadingNovel.uniqueKey() == bookKey) {
        m_verifiedLnFtsKey = bookKey;
        m_verifiedLnFtsCount = static_cast<int>(m_lnReadingNovel.chapters.size());
    } else {
        m_verifiedEpubFtsKey = bookKey;
        m_verifiedEpubFtsCount = m_stage->chapterCount();
    }
    if (!m_pendingFtsQuery.isEmpty()) {
        const QString queued = m_pendingFtsQuery;
        m_pendingFtsQuery.clear();
        runNovelFtsSearch(queued);
    }
}

void ReadDeckWindow::onFtsSearchCompleted(quint64 gen,
                                          const QString &bookKey,
                                          const QVector<duoshared::FtsSearchHit> &hits,
                                          int indexedTotal,
                                          double elapsedMs) {
    if (!m_ftsWorker || m_ftsWorker->currentSearchGen() != gen)
        return;
    m_ftsSearchPending = false;
    if (m_novelSearchBusyTimer)
        m_novelSearchBusyTimer->stop();
    if (!m_novelSearchResultsList || !m_novelSearchStatsLabel)
        return;
    if (!m_stage || !m_stage->hasOpenDocument() || m_currentBook.uniqueKey() != bookKey)
        return;

    rebuildFtsPathToIdxCache(bookKey);

    m_novelSearchResultsList->setUpdatesEnabled(false);
    m_novelSearchResultsList->clear();
    m_novelSearchChapterIndices.clear();
    m_novelSearchChapterIndices.reserve(hits.size());

    for (const auto &h : hits) {
        int chIdx = -1;
        const auto pit = m_ftsPathToIdxCache.constFind(h.chapterKey);
        if (pit != m_ftsPathToIdxCache.cend()) {
            chIdx = pit.value();
        } else if (h.chapterKey.startsWith(QLatin1String("ch_"))) {
            bool ok = false;
            const int parsed = h.chapterKey.mid(3).toInt(&ok);
            if (ok && parsed >= 0 && parsed < m_stage->chapterCount())
                chIdx = parsed;
        }
        if (chIdx < 0)
            continue;
        m_novelSearchChapterIndices.append(chIdx);
        const QString title = h.chapterTitle.isEmpty()
                                  ? m_stage->chapterTitleAt(chIdx)
                                  : h.chapterTitle;
        auto *item = new QListWidgetItem(
            QStringLiteral("Ch %1 · %2\n%3").arg(chIdx + 1).arg(title, h.snippet),
            m_novelSearchResultsList);
        item->setSizeHint(QSize(0, 60));
    }
    m_novelSearchResultsList->setUpdatesEnabled(true);

    m_novelSearchStatsLabel->setText(
        QStringLiteral("%1 matches across %2 indexed chapters  ·  %3 ms (SQLite FTS5)")
            .arg(m_novelSearchChapterIndices.size())
            .arg(indexedTotal)
            .arg(QString::number(elapsedMs, 'f', 2)));
}

void ReadDeckWindow::openNovelSearchPane() {
    if (!m_stage || !m_stage->hasOpenDocument())
        return;
    openReaderTools(ReaderToolSearch);
    if (m_novelSearchEdit) {
        m_novelSearchEdit->setFocus();
        if (!m_novelSearchEdit->text().trimmed().isEmpty())
            runNovelFtsSearch(m_novelSearchEdit->text());
    }
}

void ReadDeckWindow::runNovelFtsSearch(const QString &query) {
    if (!m_novelSearchResultsList || !m_novelSearchStatsLabel)
        return;
    if (m_novelSearchDebounceTimer)
        m_novelSearchDebounceTimer->stop();
    m_novelSearchPendingImmediate = false;

    const QString q = query.trimmed();
    if (q.isEmpty() || !m_stage || !m_stage->hasOpenDocument()) {
        if (m_ftsWorker)
            m_ftsWorker->cancelPendingSearch();
        m_ftsSearchPending = false;
        if (m_novelSearchBusyTimer)
            m_novelSearchBusyTimer->stop();
        m_pendingFtsQuery.clear();
        m_novelSearchResultsList->clear();
        m_novelSearchChapterIndices.clear();
        m_novelSearchStatsLabel->setText(QStringLiteral("Type any word or phrase to search all cached chapters instantly."));
        return;
    }

    const QString bKey = m_currentBook.uniqueKey();
    if (bKey.isEmpty() || !m_ftsWorker)
        return;

    // Ensure background index check is queued first (runs sequentially ahead of search on FtsSearchWorker
    // in < 0.2 ms when already verified in duo_kv, with ZERO blocking I/O on the main thread!).
    // Defer transient "Searching..." label by 150 ms so sub-30ms queries never waste a Wayland repaint!
    ensureCurrentBookIndexedForFtsAsync();
    m_pendingFtsQuery.clear();
    m_ftsSearchPending = true;
    if (m_novelSearchBusyTimer)
        m_novelSearchBusyTimer->start();
    m_ftsWorker->enqueueSearch(bKey, q, 40);
}

void ReadDeckWindow::syncDownloadPowerKeepAwake() {
    const bool active = hasActiveDownloads();
    duoshared::syncDownloadKeepAwakePid(active);
}

ReaderStyleOptions ReadDeckWindow::buildCurrentReaderStyle() const {
    ReaderStyleOptions opt;
    opt.theme = parseReaderTheme(m_cfg.readerTheme);
    opt.fontSizePx = m_cfg.fontSizePx;
    opt.lineHeightPct = m_cfg.lineHeightPct;
    opt.fontFamily = m_cfg.readerFontFamily;
    opt.marginPx = m_cfg.readerMarginPx;
    opt.textAlign = m_cfg.readerTextAlign;
    opt.paragraphSpacing = m_cfg.readerParagraphSpacing;
    return opt;
}

void ReadDeckWindow::applyReaderStyleToStage() {
    if (!m_stage)
        return;
    m_stage->setReaderStyle(buildCurrentReaderStyle());
}

void ReadDeckWindow::scheduleTypographyApply(bool immediate) {
    if (immediate) {
        if (m_typographyApplyTimer)
            m_typographyApplyTimer->stop();
        applyReaderStyleToStage();
    } else if (m_typographyApplyTimer) {
        m_typographyApplyTimer->start();
    } else {
        applyReaderStyleToStage();
    }
}

void ReadDeckWindow::scheduleConfigSave(bool immediate) {
    if (immediate) {
        if (m_configSaveTimer)
            m_configSaveTimer->stop();
        CalibreConfigStore::saveConfig(m_cfg);
    } else if (m_configSaveTimer) {
        m_configSaveTimer->start();
    } else {
        CalibreConfigStore::saveConfig(m_cfg);
    }
}

void ReadDeckWindow::scheduleLnNovelSave(const LnNovel &novel, bool immediate) {
    if (novel.libraryId.isEmpty() || novel.pluginId.isEmpty() || novel.path.isEmpty())
        return;
    if (immediate) {
        if (m_lnNovelSaveTimer)
            m_lnNovelSaveTimer->stop();
        m_hasPendingLnNovelSave = false;
        CalibreConfigStore::saveLnNovel(novel);
        return;
    }
    m_pendingLnNovelSave = novel;
    m_hasPendingLnNovelSave = true;
    if (m_lnNovelSaveTimer)
        m_lnNovelSaveTimer->start();
    else
        flushPendingLnNovelSave();
}

void ReadDeckWindow::flushPendingLnNovelSave() {
    if (m_lnNovelSaveTimer && m_lnNovelSaveTimer->isActive())
        m_lnNovelSaveTimer->stop();
    if (!m_hasPendingLnNovelSave)
        return;
    const LnNovel toSave = m_pendingLnNovelSave;
    m_hasPendingLnNovelSave = false;
    CalibreConfigStore::saveLnNovel(toSave);
}

void ReadDeckWindow::updateTypographyValueLabels() {
    const QString fsText = QStringLiteral("%1 px").arg(m_cfg.fontSizePx);
    const QString lhText = QStringLiteral("%1%").arg(m_cfg.lineHeightPct);
    if (m_readerFontLabel)
        m_readerFontLabel->setText(fsText);
    if (m_fontSizeLabel)
        m_fontSizeLabel->setText(fsText);
    if (m_readerLineLabel)
        m_readerLineLabel->setText(lhText);
    if (m_lineHeightLabel)
        m_lineHeightLabel->setText(lhText);
}

void ReadDeckWindow::updateScrollSliderValueLabels() {
    const QString autoText = QStringLiteral("%1 / 10").arg(m_cfg.autoScrollSpeed);
    const QString spdText = QStringLiteral("%1 / 10").arg(m_cfg.scrollSpeed);
    const QString accText = QStringLiteral("%1%").arg(m_cfg.stickAcceleration);
    const QString tpAccText = QStringLiteral("%1%").arg(m_cfg.trackpadAccel);
    if (m_autoScrollSpeedLabel)
        m_autoScrollSpeedLabel->setText(autoText);
    if (m_readerScrollSpeedLabel)
        m_readerScrollSpeedLabel->setText(spdText);
    if (m_scrollSpeedLabel)
        m_scrollSpeedLabel->setText(spdText);
    if (m_readerAccelLabel)
        m_readerAccelLabel->setText(accText);
    if (m_stickAccelLabel)
        m_stickAccelLabel->setText(accText);
    if (m_readerTrackpadAccelLabel)
        m_readerTrackpadAccelLabel->setText(tpAccText);
    if (m_settingsTrackpadAccelLabel)
        m_settingsTrackpadAccelLabel->setText(tpAccText);
}

bool ReadDeckWindow::isPageModeActive() const {
    return parseReadingViewMode(m_cfg.readingViewMode) == ReadingViewMode::Page;
}

void ReadDeckWindow::setReadingViewMode(ReadingViewMode mode) {
    const QString key = readingViewModeKey(mode);
    const bool changed = (m_cfg.readingViewMode != key);
    m_cfg.readingViewMode = key;
    if (changed)
        CalibreConfigStore::saveConfig(m_cfg);
    if (m_stage) {
        m_stage->stopScrollMotion();
        m_stage->setPaginatedMode(mode == ReadingViewMode::Page);
    }
    syncSmoothScrollInputsToStage();
    syncReaderControlsUi();
    updateReaderDeckLabels();
}

void ReadDeckWindow::handlePageModeDpadPress(int dx, int dy) {
    if (!m_stage || !m_stage->hasOpenDocument() || !isPageModeActive())
        return;
    const PageDpadMode pm = parsePageDpadMode(m_cfg.pageDpadMode);
    if (pm == PageDpadMode::Off)
        return;

    if (dx != 0) {
        if (pm == PageDpadMode::LeftRightOnly || pm == PageDpadMode::LeftRightUpDownChapters) {
            m_stage->stepPage(dx > 0 ? +1 : -1);
            updateReaderDeckLabels();
        } else if (pm == PageDpadMode::UpDownLeftRightChapters) {
            m_stage->stepChapter(dx > 0 ? +1 : -1);
            updateReaderDeckLabels();
        }
        // UpDownOnly -> Left/Right intentionally disabled!
    }
    if (dy != 0) {
        if (pm == PageDpadMode::UpDownOnly || pm == PageDpadMode::UpDownLeftRightChapters) {
            m_stage->stepPage(dy > 0 ? +1 : -1);
            updateReaderDeckLabels();
        } else if (pm == PageDpadMode::LeftRightUpDownChapters) {
            m_stage->stepChapter(dy > 0 ? +1 : -1);
            updateReaderDeckLabels();
        }
        // LeftRightOnly (default!) -> Up/Down intentionally disabled!
    }
}

void ReadDeckWindow::syncReaderControlsUi() {
    // Sync Reading View Mode (Continuous Scroll vs Page-by-Page)
    const bool pageMode = isPageModeActive();
    if (m_viewModeScrollBtn) m_viewModeScrollBtn->setChecked(!pageMode);
    if (m_viewModePageBtn) m_viewModePageBtn->setChecked(pageMode);
    if (m_displayModeScrollBtn) m_displayModeScrollBtn->setChecked(!pageMode);
    if (m_displayModePageBtn) m_displayModePageBtn->setChecked(pageMode);
    if (m_pageControlsGroup) m_pageControlsGroup->setVisible(pageMode);
    if (m_scrollControlsGroup) m_scrollControlsGroup->setVisible(!pageMode);
    if (m_readerPageDpadCombo) {
        QSignalBlocker b(m_readerPageDpadCombo);
        const int idx = m_readerPageDpadCombo->findData(pageDpadModeKey(parsePageDpadMode(m_cfg.pageDpadMode)));
        if (idx >= 0) m_readerPageDpadCombo->setCurrentIndex(idx);
    }
    if (m_readingViewCombo) {
        QSignalBlocker b(m_readingViewCombo);
        const int idx = m_readingViewCombo->findData(readingViewModeKey(parseReadingViewMode(m_cfg.readingViewMode)));
        if (idx >= 0) m_readingViewCombo->setCurrentIndex(idx);
    }
    if (m_pageDpadModeCombo) {
        QSignalBlocker b(m_pageDpadModeCombo);
        const int idx = m_pageDpadModeCombo->findData(pageDpadModeKey(parsePageDpadMode(m_cfg.pageDpadMode)));
        if (idx >= 0) m_pageDpadModeCombo->setCurrentIndex(idx);
    }

    // Sync Kindle Reader Sub-Tab 0 (Aa Display)
    const QString theme = m_cfg.readerTheme.trimmed().toLower();
    const ReaderTheme parsedTheme = parseReaderTheme(theme);
    if (m_themeAntiGhostBtn) m_themeAntiGhostBtn->setChecked(parsedTheme == ReaderTheme::AntiGhost);
    if (m_themeAmoledBtn) m_themeAmoledBtn->setChecked(parsedTheme == ReaderTheme::Amoled);
    if (m_themeMidnightBtn) m_themeMidnightBtn->setChecked(parsedTheme == ReaderTheme::Midnight);
    if (m_themeSepiaBtn) m_themeSepiaBtn->setChecked(parsedTheme == ReaderTheme::Sepia);
    if (m_themePaperBtn) m_themePaperBtn->setChecked(parsedTheme == ReaderTheme::Paper);

    const QString fam = m_cfg.readerFontFamily.trimmed().toLower();
    if (m_fontSerifBtn) m_fontSerifBtn->setChecked(fam != QLatin1String("sans") && fam != QLatin1String("mono"));
    if (m_fontSansBtn) m_fontSansBtn->setChecked(fam == QLatin1String("sans"));
    if (m_fontMonoBtn) m_fontMonoBtn->setChecked(fam == QLatin1String("mono"));

    if (m_marginNarrowBtn) m_marginNarrowBtn->setChecked(m_cfg.readerMarginPx <= 36);
    if (m_marginMedBtn) m_marginMedBtn->setChecked(m_cfg.readerMarginPx > 36 && m_cfg.readerMarginPx <= 76);
    if (m_marginWideBtn) m_marginWideBtn->setChecked(m_cfg.readerMarginPx > 76);

    const bool justified = (m_cfg.readerTextAlign == QLatin1String("justify"));
    if (m_alignToggleBtn) {
        m_alignToggleBtn->setChecked(justified);
        m_alignToggleBtn->setText(justified ? QStringLiteral("Justify") : QStringLiteral("Left"));
    }

    if (m_readerFontSlider) {
        QSignalBlocker b(m_readerFontSlider);
        m_readerFontSlider->setValue(m_cfg.fontSizePx);
    }
    if (m_readerFontLabel)
        m_readerFontLabel->setText(QStringLiteral("%1 px").arg(m_cfg.fontSizePx));
    if (m_readerLineSlider) {
        QSignalBlocker b(m_readerLineSlider);
        m_readerLineSlider->setValue(m_cfg.lineHeightPct);
    }
    if (m_readerLineLabel)
        m_readerLineLabel->setText(QStringLiteral("%1%").arg(m_cfg.lineHeightPct));

    // Sync Kindle Reader Sub-Tab 1 (Scroll & Auto-Read)
    if (m_autoScrollToggleBtn) {
        const bool running = (m_stage && m_stage->isAutoScrollEnabled());
        QSignalBlocker b(m_autoScrollToggleBtn);
        m_autoScrollToggleBtn->setChecked(running);
        m_autoScrollToggleBtn->setText(running ? QStringLiteral("⏸  Pause Auto-Scroll")
                                               : QStringLiteral("▶  Start Auto-Scroll"));
    }
    if (m_autoScrollSpeedSlider) {
        QSignalBlocker b(m_autoScrollSpeedSlider);
        m_autoScrollSpeedSlider->setValue(m_cfg.autoScrollSpeed);
    }
    if (m_autoScrollSpeedLabel)
        m_autoScrollSpeedLabel->setText(QStringLiteral("%1 / 10").arg(m_cfg.autoScrollSpeed));

    if (m_readerScrollSpeedSlider) {
        QSignalBlocker b(m_readerScrollSpeedSlider);
        m_readerScrollSpeedSlider->setValue(m_cfg.scrollSpeed);
    }
    if (m_readerScrollSpeedLabel)
        m_readerScrollSpeedLabel->setText(QStringLiteral("%1 / 10").arg(m_cfg.scrollSpeed));
    if (m_readerAccelSlider) {
        QSignalBlocker b(m_readerAccelSlider);
        m_readerAccelSlider->setValue(m_cfg.stickAcceleration);
    }
    if (m_readerAccelLabel)
        m_readerAccelLabel->setText(QStringLiteral("%1%").arg(m_cfg.stickAcceleration));
    if (m_readerTrackpadAccelSlider) {
        QSignalBlocker b(m_readerTrackpadAccelSlider);
        m_readerTrackpadAccelSlider->setValue(m_cfg.trackpadAccel);
    }
    if (m_readerTrackpadAccelLabel)
        m_readerTrackpadAccelLabel->setText(QStringLiteral("%1%").arg(m_cfg.trackpadAccel));
    applyTrackpadAcceleration();

    if (m_stage) {
        m_stage->setScrollConfig(m_cfg.scrollSpeed, m_cfg.stickAcceleration);
        m_stage->setAutoScrollSpeed(m_cfg.autoScrollSpeed);
    }

    const auto dpad = parseDpadScrollMode(m_cfg.dpadScrollMode);
    const auto stick = parseScrollStick(m_cfg.scrollStick);

    // Keep Settings -> Reading & Controls widgets bidirectionally synced!
    if (m_fontSizeSlider) {
        QSignalBlocker b(m_fontSizeSlider);
        m_fontSizeSlider->setValue(m_cfg.fontSizePx);
    }
    if (m_lineHeightSlider) {
        QSignalBlocker b(m_lineHeightSlider);
        m_lineHeightSlider->setValue(m_cfg.lineHeightPct);
    }
    if (m_readerThemeCombo) {
        QSignalBlocker b(m_readerThemeCombo);
        const int idx = m_readerThemeCombo->findData(readerThemeKey(parsedTheme));
        if (idx >= 0) m_readerThemeCombo->setCurrentIndex(idx);
    }
    if (m_continuousScrollCheck) {
        QSignalBlocker b(m_continuousScrollCheck);
        m_continuousScrollCheck->setChecked(m_cfg.continuousScroll);
    }
    if (m_autoDimDeckCheck) {
        QSignalBlocker b(m_autoDimDeckCheck);
        m_autoDimDeckCheck->setChecked(m_cfg.autoDimDeck);
    }
    if (m_scrollSpeedSlider) {
        QSignalBlocker b(m_scrollSpeedSlider);
        m_scrollSpeedSlider->setValue(m_cfg.scrollSpeed);
    }
    if (m_stickAccelSlider) {
        QSignalBlocker b(m_stickAccelSlider);
        m_stickAccelSlider->setValue(m_cfg.stickAcceleration);
    }
    if (m_settingsTrackpadAccelSlider) {
        QSignalBlocker b(m_settingsTrackpadAccelSlider);
        m_settingsTrackpadAccelSlider->setValue(m_cfg.trackpadAccel);
    }
    if (m_stickCombo) {
        QSignalBlocker b(m_stickCombo);
        const int idx = m_stickCombo->findData(scrollStickKey(stick));
        if (idx >= 0) m_stickCombo->setCurrentIndex(idx);
    }
    if (m_dpadModeCombo) {
        QSignalBlocker b(m_dpadModeCombo);
        const int idx = m_dpadModeCombo->findData(dpadScrollModeKey(dpad));
        if (idx >= 0) m_dpadModeCombo->setCurrentIndex(idx);
    }
    updateSettingsLabels();
}

void ReadDeckWindow::setNovelHealth(const QString &novelKey, bool broken, const QString &reason) {
    if (novelKey.isEmpty())
        return;
    // Resolve (pluginId, path) so health is ALWAYS persisted under canonical readabilityKey(pluginId, path)!
    QString pluginId;
    QString novelPath;
    if (m_probeKeyToIdentity.contains(novelKey)) {
        const auto pair = m_probeKeyToIdentity.value(novelKey);
        pluginId = pair.first;
        novelPath = pair.second;
    } else if (m_lnActiveNovel.uniqueKey() == novelKey) {
        pluginId = m_lnActiveNovel.pluginId;
        novelPath = m_lnActiveNovel.path;
    } else if (m_lnReadingNovel.uniqueKey() == novelKey) {
        pluginId = m_lnReadingNovel.pluginId;
        novelPath = m_lnReadingNovel.path;
    } else {
        for (const auto &n : m_discoverNovels) {
            if (n.uniqueKey() == novelKey) {
                pluginId = n.pluginId;
                novelPath = n.path;
                break;
            }
        }
        if (pluginId.isEmpty()) {
            for (const auto &n : m_lnAllSavedNovels) {
                if (n.uniqueKey() == novelKey) {
                    pluginId = n.pluginId;
                    novelPath = n.path;
                    break;
                }
            }
        }
    }
    setNovelHealth(pluginId, novelPath, novelKey, broken, reason);
}

void ReadDeckWindow::setNovelHealth(const QString &pluginId,
                                    const QString &novelPath,
                                    const QString &legacyNovelKey,
                                    bool broken,
                                    const QString &reason) {
    const QString canonicalKey = CalibreConfigStore::readabilityKey(pluginId, novelPath);
    const QString storeKey = !canonicalKey.isEmpty() ? canonicalKey : legacyNovelKey;
    if (storeKey.isEmpty())
        return;

    const auto prev = CalibreConfigStore::lookupNovelHealth(m_novelHealth, pluginId, novelPath, legacyNovelKey);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    NovelHealthRecord rec;
    rec.broken = broken;
    rec.reason = broken ? reason : QString();
    rec.checkedAtEpochMs = now;
    m_novelHealth.insert(storeKey, rec);
    if (!legacyNovelKey.isEmpty() && legacyNovelKey != storeKey)
        m_novelHealth.remove(legacyNovelKey);

    if (prev.broken != rec.broken || prev.reason != rec.reason || prev.checkedAtEpochMs == 0 ||
        (!canonicalKey.isEmpty() && !legacyNovelKey.isEmpty() && legacyNovelKey != canonicalKey)) {
        CalibreConfigStore::saveNovelHealthMapAsync(m_novelHealth);
    }

    auto matchesNovel = [&](const LnNovel &n) -> bool {
        if (!canonicalKey.isEmpty() && CalibreConfigStore::readabilityKey(n.pluginId, n.path) == canonicalKey)
            return true;
        return !legacyNovelKey.isEmpty() && n.uniqueKey() == legacyNovelKey;
    };

    // Update live Discover / Library stage items immediately!
    const int tab = m_tabStack ? m_tabStack->currentIndex() : -1;
    if (tab == TabDiscover) {
        for (int i = 0; i < m_discoverNovels.size(); ++i) {
            if (matchesNovel(m_discoverNovels.at(i))) {
                if (m_stage && m_lastDualScreen)
                    m_stage->updateBrowserItemBroken(i, broken, rec.reason);
                if (m_discoverList && m_discoverList->currentRow() == i)
                    updateDiscoverPreviewCard(i);
            }
        }
    } else if (tab == TabLibrary && m_libraryModeStack && m_libraryModeStack->currentIndex() == 1 &&
               m_lnSubStack && m_lnSubStack->currentIndex() == 0) {
        for (int i = 0; i < m_lnSavedNovels.size(); ++i) {
            if (matchesNovel(m_lnSavedNovels.at(i))) {
                if (m_stage && m_lastDualScreen)
                    m_stage->updateBrowserItemBroken(i, broken, rec.reason);
            }
        }
    }
}

void ReadDeckWindow::scheduleDiscoverHealthProbes(const QVector<LnNovel> &novels) {
    if (!m_lnEngine || novels.isEmpty())
        return;
    const QString libId = currentLnLibraryId();
    if (libId.isEmpty())
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    constexpr qint64 kFreshnessMs = 3LL * 24LL * 3600LL * 1000LL; // 3 days
    QVector<LnNovel> toProbe;
    toProbe.reserve(24);
    for (const auto &n : novels) {
        const auto rec = CalibreConfigStore::lookupNovelHealth(m_novelHealth, n);
        if (rec.checkedAtEpochMs > 0 && (now - rec.checkedAtEpochMs) < kFreshnessMs)
            continue;
        m_probeKeyToIdentity.insert(n.uniqueKey(), qMakePair(n.pluginId, n.path));
        toProbe.append(n);
        if (toProbe.size() >= 24)
            break;
    }
    if (!toProbe.isEmpty())
        m_lnEngine->probeDiscoverNovels(libId, toProbe);
}

void ReadDeckWindow::onLnNovelHealthProbed(const QString &novelKey, bool broken, const QString &reason) {
    setNovelHealth(novelKey, broken, reason);
    if (!m_singleProbeNovelKey.isEmpty() && m_singleProbeNovelKey == novelKey) {
        const QString title = m_singleProbeNovelTitle.isEmpty() ? QStringLiteral("Novel") : m_singleProbeNovelTitle;
        const QString msg = broken
                                ? QStringLiteral("✕ \"%1\" is unreadable (%2) — marked with ✕").arg(title, reason.isEmpty() ? QStringLiteral("404 / empty") : reason)
                                : QStringLiteral("✓ \"%1\" is readable (%2)").arg(title, reason.isEmpty() ? QStringLiteral("chapters verified") : reason);
        if (m_discoverStatusLabel) m_discoverStatusLabel->setText(msg);
        if (m_lnSavedStatusLabel) m_lnSavedStatusLabel->setText(msg);
    }
}

void ReadDeckWindow::onLnNovelHealthProbeProgress(int doneCount, int totalCount, int brokenCount) {
    if (!m_discoverProbing)
        return;
    if (m_singleProbeNovelKey.isEmpty()) {
        if (m_discoverCheckReadableBtn)
            m_discoverCheckReadableBtn->setText(QStringLiteral("⏹ Stop (%1/%2)").arg(doneCount).arg(totalCount));
        if (m_discoverStatusLabel) {
            m_discoverStatusLabel->setText(
                QStringLiteral("🔍 Checking readability: %1 / %2 novels (%3 marked ✕)…")
                    .arg(doneCount).arg(totalCount).arg(brokenCount));
        }
    }
}

void ReadDeckWindow::onLnNovelHealthProbeFinished(int checkedCount, int brokenCount, bool cancelled) {
    const bool wasSingle = !m_singleProbeNovelKey.isEmpty();
    const int skipped = m_probeSkippedCount;
    m_discoverProbing = false;
    m_singleProbeNovelKey.clear();
    m_singleProbeNovelTitle.clear();
    m_probeSkippedCount = 0;
    m_probeSkippedBrokenCount = 0;
    setLoading(false);
    if (m_discoverCheckReadableBtn)
        m_discoverCheckReadableBtn->setText(QStringLiteral("🔍 Check Readable"));
    if (!wasSingle && m_discoverStatusLabel) {
        const QString skipSuffix = (skipped > 0)
                                       ? QStringLiteral(" · %1 already verified (skipped)").arg(skipped)
                                       : QString();
        if (cancelled) {
            m_discoverStatusLabel->setText(
                QStringLiteral("Readability check stopped (%1 checked · %2 marked ✕%3).")
                    .arg(checkedCount).arg(brokenCount).arg(skipSuffix));
        } else {
            m_discoverStatusLabel->setText(
                QStringLiteral("✓ Checked %1 novels: %2 readable · %3 marked ✕%4.")
                    .arg(checkedCount)
                    .arg(std::max(0, checkedCount - brokenCount))
                    .arg(brokenCount)
                    .arg(skipSuffix));
        }
    }
}

void ReadDeckWindow::applyTrackpadHandedness() {
    if (!m_readDeckBodyLayout || !m_metricsCard || !m_trackpadCard)
        return;
    while (m_readDeckBodyLayout->count() > 0)
        m_readDeckBodyLayout->takeAt(0);
    if (m_cfg.trackpadOnLeft) {
        m_readDeckBodyLayout->addWidget(m_trackpadCard, 54);
        m_readDeckBodyLayout->addWidget(m_metricsCard, 46);
    } else {
        m_readDeckBodyLayout->addWidget(m_metricsCard, 46);
        m_readDeckBodyLayout->addWidget(m_trackpadCard, 54);
    }
    if (m_trackpadSwapBtn) {
        m_trackpadSwapBtn->setToolTip(m_cfg.trackpadOnLeft
                                          ? QStringLiteral("Move Trackpad to Right side")
                                          : QStringLiteral("Move Trackpad to Left side"));
    }
}

void ReadDeckWindow::applyTrackpadAcceleration() {
    if (m_inlineTrackpad)
        m_inlineTrackpad->setScrollAcceleration(m_cfg.trackpadAccel);
    if (m_darkTrackpad)
        m_darkTrackpad->setScrollAcceleration(m_cfg.trackpadAccel);
}

void ReadDeckWindow::setTrackpadAccelValue(int val, bool saveNow) {
    const int clamped = std::clamp(val, 0, 100);
    const bool changed = (m_cfg.trackpadAccel != clamped);
    m_cfg.trackpadAccel = clamped;
    updateScrollSliderValueLabels();
    if (m_readerTrackpadAccelSlider && !m_readerTrackpadAccelSlider->isSliderDown() &&
        m_readerTrackpadAccelSlider->value() != clamped) {
        QSignalBlocker b(m_readerTrackpadAccelSlider);
        m_readerTrackpadAccelSlider->setValue(clamped);
    }
    if (m_settingsTrackpadAccelSlider && !m_settingsTrackpadAccelSlider->isSliderDown() &&
        m_settingsTrackpadAccelSlider->value() != clamped) {
        QSignalBlocker b(m_settingsTrackpadAccelSlider);
        m_settingsTrackpadAccelSlider->setValue(clamped);
    }
    applyTrackpadAcceleration();
    if (saveNow && changed)
        scheduleConfigSave(true);
}

void ReadDeckWindow::openReaderSubsection(int pageIdx) {
    if (!m_readerViewStack)
        return;
    const int clamped = std::clamp(pageIdx, 0, std::max(0, m_readerViewStack->count() - 1));
    if (clamped == ReaderViewTools) {
        openReaderTools(-1);
        return;
    }
    m_readerViewStack->setCurrentIndex(clamped);
    if (clamped == ReaderViewBookmarks) {
        refreshBookmarksList();
    }
}

void ReadDeckWindow::openReaderTools(int toolTab) {
    if (!m_readerViewStack || !m_readerToolsStack)
        return;
    int target = (toolTab >= 0)
                     ? std::clamp(toolTab, 0, std::max(0, m_readerToolsStack->count() - 1))
                     : std::clamp(m_readerToolsStack->currentIndex(), 0, std::max(0, m_readerToolsStack->count() - 1));
    // Switch inner tool tab BEFORE revealing m_readerViewStack so Qt never wastes a layout/polish pass
    // on ReaderToolDisplay when opening ReaderToolSearch directly!
    m_readerToolsStack->setCurrentIndex(target);
    m_readerViewStack->setCurrentIndex(ReaderViewTools);
    if (m_readerSubDisplayBtn) m_readerSubDisplayBtn->setChecked(target == ReaderToolDisplay);
    if (m_readerSubScrollBtn) m_readerSubScrollBtn->setChecked(target == ReaderToolScroll);
    if (m_readerSubMemoryBtn) m_readerSubMemoryBtn->setChecked(target == ReaderToolMemory);
    if (m_readerSearchBtn) m_readerSearchBtn->setChecked(target == ReaderToolSearch);
    if (target == ReaderToolMemory) {
        scanEntitiesForCurrentBook(false);
        refreshManualNotesUi();
        refreshChapterIllustrations();
    } else if (target == ReaderToolSearch) {
        ensureCurrentBookIndexedForFtsAsync();
    }
}

void ReadDeckWindow::startOrResetReadingSession() {
    if (!m_readingSessionTimer.isValid())
        m_readingSessionTimer.start();
    m_cachedWordsKey.clear();
    m_cachedChapterWords = 0;
}

int ReadDeckWindow::currentChapterWordCount() {
    if (!m_stage || !m_stage->hasOpenDocument())
        return 0;
    const int ch = m_stage->currentChapterIndex();
    const QString html = m_stage->currentChapterHtml();
    const QString key = QStringLiteral("%1|%2|%3").arg(m_currentBook.uniqueKey()).arg(ch).arg(html.size());
    if (key == m_cachedWordsKey)
        return m_cachedChapterWords;

    const QString plain = EntityMemoryEngine::htmlToPlainText(html);
    int words = 0;
    bool inWord = false;
    for (const QChar c : plain) {
        if (c.isSpace()) {
            inWord = false;
        } else {
            // Treat CJK ideographs individually as words when unspaced
            const ushort u = c.unicode();
            if ((u >= 0x4E00 && u <= 0x9FFF) || (u >= 0x3040 && u <= 0x30FF) || (u >= 0xAC00 && u <= 0xD7AF)) {
                ++words;
                inWord = false;
            } else if (!inWord) {
                ++words;
                inWord = true;
            }
        }
    }
    m_cachedWordsKey = key;
    m_cachedChapterWords = words;
    return words;
}

void ReadDeckWindow::updateReaderDeckLabels() {
    auto formatWithCommas = [](int value) -> QString {
        QString s = QString::number(std::max(0, value));
        for (int i = s.size() - 3; i > 0; i -= 3)
            s.insert(i, QLatin1Char(','));
        return s;
    };

    if (!m_stage || !m_stage->hasOpenDocument()) {
        m_readerBookTitle->setText(QStringLiteral("No Book Opened"));
        m_readerChapterMeta->setText(QStringLiteral("Open a book or light novel from Library."));
        if (m_metricsPosLabel) m_metricsPosLabel->setText(QStringLiteral("Ch 0 / 0 · 0% of Book"));
        if (m_metricsProgressBar) m_metricsProgressBar->setValue(0);
        if (m_metricsProgressSubLabel) m_metricsProgressSubLabel->setText(QStringLiteral("0% of Chapter"));
        if (m_metricsReadTimeLabel) m_metricsReadTimeLabel->setText(QStringLiteral("—"));
        if (m_metricsSessionLabel) m_metricsSessionLabel->setText(QStringLiteral("Session 0m"));
        if (m_offlineBtn) m_offlineBtn->setEnabled(false);
        return;
    }

    const int ch = m_stage->currentChapterIndex();
    const int total = std::max(1, m_stage->chapterCount());
    const double ratio = std::clamp(m_stage->currentScrollRatio(), 0.0, 1.0);
    const int pct = std::clamp(static_cast<int>(std::lround(ratio * 100.0)), 0, 100);
    const int pgIdx = m_stage->currentPageIndex();
    const int pgTotal = std::max(1, m_stage->pageCount());
    const double chFrac = isPageModeActive()
                              ? std::clamp(static_cast<double>(pgIdx + 1) / static_cast<double>(pgTotal), 0.0, 1.0)
                              : ratio;
    const int bookPct = std::clamp(static_cast<int>(std::lround(((static_cast<double>(ch) + chFrac) / static_cast<double>(total)) * 100.0)), 0, 100);

    m_readerBookTitle->setText(m_currentBook.displayTitle());
    const QString chTitle = m_stage->currentChapterTitle().trimmed();
    m_readerChapterMeta->setText(chTitle.isEmpty() ? QStringLiteral("Chapter %1").arg(ch + 1) : chTitle);

    if (m_metricsPosLabel)
        m_metricsPosLabel->setText(QStringLiteral("Ch %1 / %2 · %3% of Book").arg(ch + 1).arg(total).arg(bookPct));
    if (m_metricsProgressBar)
        m_metricsProgressBar->setValue(std::clamp(static_cast<int>(std::lround(chFrac * 1000.0)), 0, 1000));
    if (m_metricsProgressSubLabel) {
        if (isPageModeActive()) {
            m_metricsProgressSubLabel->setText(
                QStringLiteral("Page %1 / %2 · %3% of Chapter")
                    .arg(pgIdx + 1)
                    .arg(pgTotal)
                    .arg(std::clamp(static_cast<int>(std::lround(chFrac * 100.0)), 0, 100)));
        } else {
            m_metricsProgressSubLabel->setText(QStringLiteral("%1% of Chapter").arg(pct));
        }
    }

    const int words = currentChapterWordCount();
    if (m_metricsReadTimeLabel) {
        if (words > 0) {
            const double remainingFrac = std::clamp(1.0 - chFrac, 0.0, 1.0);
            const int remWords = std::max(1, static_cast<int>(std::lround(static_cast<double>(words) * remainingFrac)));
            const int minsLeft = std::max(1, static_cast<int>(std::ceil(static_cast<double>(remWords) / 250.0)));
            m_metricsReadTimeLabel->setText(
                QStringLiteral("~%1 min left · %2 words").arg(minsLeft).arg(formatWithCommas(words)));
        } else {
            m_metricsReadTimeLabel->setText(QStringLiteral("Loading chapter…"));
        }
    }

    if (m_metricsSessionLabel) {
        const qint64 elapsedMin = m_readingSessionTimer.isValid() ? (m_readingSessionTimer.elapsed() / 60000) : 0;
        const QString sessStr = (elapsedMin >= 60)
                                    ? QStringLiteral("Session %1h %2m").arg(elapsedMin / 60).arg(elapsedMin % 60)
                                    : QStringLiteral("Session %1m").arg(elapsedMin);
        const QString srcTag = m_currentBook.isLnNovel
                                   ? (m_currentBook.pluginName.isEmpty() ? QStringLiteral("LNReader") : m_currentBook.pluginName)
                                   : (m_currentBook.isDownloadedOffline ? QStringLiteral("Offline EPUB") : QStringLiteral("Streamed"));
        m_metricsSessionLabel->setText(QStringLiteral("%1 · %2").arg(sessStr, srcTag));
    }

    if (m_prevChapterBtn)
        m_prevChapterBtn->setEnabled(ch > 0);
    if (m_nextChapterBtn)
        m_nextChapterBtn->setEnabled(ch + 1 < total);
    if (m_pageCounterLabel)
        m_pageCounterLabel->setText(QStringLiteral("Page %1 / %2").arg(pgIdx + 1).arg(pgTotal));
    m_markReadBtn->setChecked(m_currentBook.isRead);
    m_markReadBtn->setText(m_currentBook.isRead ? QStringLiteral("Read ✓") : QStringLiteral("Mark Read"));
    if (m_offlineBtn) {
        m_offlineBtn->setEnabled(true);
        m_offlineBtn->setText(m_currentBook.isLnNovel
                                  ? QStringLiteral("Cache +10 Chapters Offline (Active Novel)")
                                  : (m_currentBook.isDownloadedOffline ? QStringLiteral("Delete Offline Copy (Active Book)")
                                                                       : QStringLiteral("Save Offline Copy (Active Book)")));
    }

    if (m_dimOverlay && m_dimOverlay->isVisible())
        updateDimDetails();
}

void ReadDeckWindow::updateSettingsLabels() {
    m_scrollSpeedLabel->setText(QStringLiteral("%1 / 10").arg(m_cfg.scrollSpeed));
    if (m_stickAccelLabel)
        m_stickAccelLabel->setText(QStringLiteral("%1%").arg(m_cfg.stickAcceleration));
    if (m_settingsTrackpadAccelLabel)
        m_settingsTrackpadAccelLabel->setText(QStringLiteral("%1%").arg(m_cfg.trackpadAccel));
    m_fontSizeLabel->setText(QStringLiteral("%1 px").arg(m_cfg.fontSizePx));
    if (m_lineHeightLabel)
        m_lineHeightLabel->setText(QStringLiteral("%1%").arg(m_cfg.lineHeightPct));
    const ScrollStick stick = parseScrollStick(m_cfg.scrollStick);
    const DpadScrollMode dpad = parseDpadScrollMode(m_cfg.dpadScrollMode);
    const QString stickStr = (stick == ScrollStick::Left) ? QStringLiteral("Left")
                                                          : ((stick == ScrollStick::Off) ? QStringLiteral("Off") : QStringLiteral("Right"));
    const QString dpadStr = (dpad == DpadScrollMode::Smooth) ? QStringLiteral("Smooth")
                                                             : ((dpad == DpadScrollMode::PageStep) ? QStringLiteral("Page") : QStringLiteral("Off"));
    m_settingsStatusLabel->setText(
        QStringLiteral("Stick: %1 · D-Pad: %2 · Continuous: %3 · %4 libraries")
            .arg(stickStr, dpadStr, m_cfg.continuousScroll ? QStringLiteral("ON") : QStringLiteral("OFF"))
            .arg(m_cfg.libraries.size()));
}

void ReadDeckWindow::updateDimDetails() {
    if (!m_dimOverlay || !m_stage)
        return;
    const int chIdx = m_stage->currentChapterIndex();
    const int chCnt = std::max(1, m_stage->chapterCount());
    const double ratio = m_stage->currentScrollRatio();
    const double bookFrac = (static_cast<double>(chIdx) + ratio) / static_cast<double>(chCnt);
    const int scrollPct = std::clamp(static_cast<int>(std::lround(ratio * 100.0)), 0, 100);
    const QString primary = m_currentBook.displayTitle();
    const QString secondary = m_currentBook.author;
    const QString tertiary = m_stage->currentChapterTitle();
    m_dimOverlay->setMediaDetails(primary, secondary, tertiary, true);
    m_dimOverlay->updateCustomProgress(
        bookFrac,
        QStringLiteral("Chapter %1 / %2  ·  %3%").arg(chIdx + 1).arg(chCnt).arg(scrollPct));
}

void ReadDeckWindow::syncOskUiState() {
    if (!m_stage || !m_rootStack || !m_outerLayout)
        return;
    const bool open = m_cfg.mirrorOskToTop && m_oskWatcher && m_oskWatcher->isKeyboardOpen();
    if (open) {
        deactivateDarkTrackpad(true);
        if (m_readerIdleTimer)
            m_readerIdleTimer->stop();
        if (!m_stage->isDeckDocked()) {
            m_stage->dockInteractiveDeck(m_rootStack);
            if (m_oskPlaceholder)
                m_oskPlaceholder->show();
        }
    } else if (m_stage->isDeckDocked()) {
        if (m_oskPlaceholder)
            m_oskPlaceholder->hide();
        m_stage->undockInteractiveDeck(m_outerLayout, this);
        resetReaderIdleTimer();
    }
}

bool ReadDeckWindow::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() == QEvent::ApplicationDeactivate || event->type() == QEvent::WindowDeactivate) {
        if (watched == this || watched == m_stage || watched == qApp) {
            m_keyScrollY = 0;
            syncSmoothScrollInputsToStage();
        }
        return QWidget::eventFilter(watched, event);
    }

    // Reset auto-trackpad idle timer on user touch/click/key interaction when DP-1 controls are awake
    if (m_cfg.autoDimDeck && m_readerIdleTimer && m_readerIdleTimer->isActive() &&
        (!m_darkTrackpad || !m_darkTrackpad->isActive())) {
        const auto et = event->type();
        if (et == QEvent::MouseButtonPress || et == QEvent::KeyPress || et == QEvent::Wheel) {
            if (auto *w = qobject_cast<QWidget *>(watched)) {
                if (w == this || isAncestorOf(w))
                    m_readerIdleTimer->start();
            }
        }
    }

    const bool readingActive = (m_rootStack && m_rootStack->currentIndex() == 1 &&
                                m_tabStack && m_tabStack->currentIndex() == TabReader &&
                                m_stage && m_stage->hasOpenDocument());

    // Forward Right-Stick / mouse-wheel events from the bottom deck straight into the top-screen
    // 60 fps SmoothReaderCanvas (only in Continuous Scroll mode — ignored in Page-by-Page mode!)
    if (readingActive && !isPageModeActive() && event->type() == QEvent::Wheel) {
        if (auto *w = qobject_cast<QWidget *>(watched)) {
            const bool insideSubList =
                (m_readerViewStack && m_readerViewStack->currentIndex() == ReaderViewBookmarks &&
                 m_bookmarksList && (w == m_bookmarksList || m_bookmarksList->isAncestorOf(w))) ||
                (m_readerViewStack && m_readerViewStack->currentIndex() == ReaderViewTools &&
                 m_readerToolsStack && m_readerToolsStack->currentIndex() == ReaderToolSearch &&
                 m_novelSearchResultsList && (w == m_novelSearchResultsList || m_novelSearchResultsList->isAncestorOf(w))) ||
                (m_readerViewStack && m_readerViewStack->currentIndex() == ReaderViewTools &&
                 m_readerToolsStack && m_readerToolsStack->currentIndex() == ReaderToolMemory &&
                 ((m_memEntitiesList && (w == m_memEntitiesList || m_memEntitiesList->isAncestorOf(w))) ||
                  (m_artScrollArea && (w == m_artScrollArea || m_artScrollArea->isAncestorOf(w))) ||
                  (m_quickNotesList && (w == m_quickNotesList || m_quickNotesList->isAncestorOf(w)))));
            if (!insideSubList && (w == this || isAncestorOf(w))) {
                m_stage->forwardWheelEvent(static_cast<QWheelEvent *>(event));
                event->accept();
                return true;
            }
        }
    }

    if (readingActive && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease)) {
        // Never hijack arrow keys when the user is typing in a text field
        if (qobject_cast<QLineEdit *>(QApplication::focusWidget()))
            return QWidget::eventFilter(watched, event);

        auto *ke = static_cast<QKeyEvent *>(event);
        const int key = ke->key();

        // Page-by-Page Mode: route D-Pad & PageUp/PageDown cleanly per user's Page Mode D-Pad setting!
        if (isPageModeActive()) {
            if (key == Qt::Key_PageUp || key == Qt::Key_PageDown) {
                if (event->type() == QEvent::KeyPress && !ke->isAutoRepeat()) {
                    m_stage->stepPage(key == Qt::Key_PageUp ? -1 : +1);
                    updateReaderDeckLabels();
                }
                ke->accept();
                return true;
            }
            if (key == Qt::Key_Left || key == Qt::Key_Right ||
                key == Qt::Key_Up || key == Qt::Key_Down) {
                if (event->type() == QEvent::KeyPress && !ke->isAutoRepeat()) {
                    const int dx = (key == Qt::Key_Left) ? -1 : (key == Qt::Key_Right ? +1 : 0);
                    const int dy = (key == Qt::Key_Up) ? -1 : (key == Qt::Key_Down ? +1 : 0);
                    handlePageModeDpadPress(dx, dy);
                }
                // Always consume arrow keys in Page Mode so disabled Up/Down never scrolls or steals focus!
                ke->accept();
                return true;
            }
            return QWidget::eventFilter(watched, event);
        }

        // Continuous Scroll Mode: D-Pad Left / Right -> Previous / Next Chapter!
        if (key == Qt::Key_Left || key == Qt::Key_Right) {
            if (event->type() == QEvent::KeyPress && !ke->isAutoRepeat()) {
                m_stage->stepChapter(key == Qt::Key_Left ? -1 : +1);
                updateReaderDeckLabels();
            }
            ke->accept();
            return true;
        }

        // Continuous Scroll Mode: D-Pad Up / Down -> Silky 60 fps GPU smooth glide (or Page Step if configured)
        if (key == Qt::Key_Up || key == Qt::Key_Down) {
            const auto dpadMode = parseDpadScrollMode(m_cfg.dpadScrollMode);
            if (dpadMode == DpadScrollMode::Off)
                return QWidget::eventFilter(watched, event);

            if (event->type() == QEvent::KeyPress) {
                if (dpadMode == DpadScrollMode::Smooth) {
                    if (!ke->isAutoRepeat()) {
                        m_keyScrollY = (key == Qt::Key_Up) ? -1 : 1;
                        syncSmoothScrollInputsToStage();
                    }
                    ke->accept();
                    return true;
                } else if (dpadMode == DpadScrollMode::PageStep) {
                    if (!ke->isAutoRepeat())
                        m_stage->scrollVertical(key == Qt::Key_Up ? -180 : +180);
                    ke->accept();
                    return true;
                }
            } else { // KeyRelease
                if (!ke->isAutoRepeat()) {
                    if ((key == Qt::Key_Up && m_keyScrollY < 0) ||
                        (key == Qt::Key_Down && m_keyScrollY > 0)) {
                        m_keyScrollY = 0;
                        syncSmoothScrollInputsToStage();
                    }
                }
                if (dpadMode == DpadScrollMode::Smooth) {
                    ke->accept();
                    return true;
                }
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void ReadDeckWindow::resizeEvent(QResizeEvent *event) {
    if (m_dimOverlay && m_dimOverlay->isVisible())
        m_dimOverlay->setGeometry(rect());
    QWidget::resizeEvent(event);
}

void ReadDeckWindow::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        if (m_darkTrackpad && m_darkTrackpad->isActive()) {
            deactivateDarkTrackpad(true);
            resetReaderIdleTimer();
            event->accept();
            return;
        }
        if (m_dimOverlay && m_dimOverlay->isVisible()) {
            m_dimOverlay->hide();
            event->accept();
            return;
        }
    }
    QWidget::keyPressEvent(event);
}

void ReadDeckWindow::keyReleaseEvent(QKeyEvent *event) {
    if (!event->isAutoRepeat()) {
        if ((event->key() == Qt::Key_Up && m_keyScrollY < 0) ||
            (event->key() == Qt::Key_Down && m_keyScrollY > 0)) {
            m_keyScrollY = 0;
            syncSmoothScrollInputsToStage();
        }
    }
    QWidget::keyReleaseEvent(event);
}

ReadDeckWindow::~ReadDeckWindow() {
    // Disconnect gamepad before ~QWidget deletes child layouts/stacks so DuoGamepad::closeDevice()
    // cannot invoke syncSmoothScrollInputsToStage() on a torn-down widget tree!
    if (m_gamepad)
        m_gamepad->disconnect(this);
    if (m_ftsWorker)
        m_ftsWorker->stop();
}

void ReadDeckWindow::closeEvent(QCloseEvent *event) {
    if (m_ftsWorker)
        m_ftsWorker->stop();
    if (m_typographyApplyTimer && m_typographyApplyTimer->isActive())
        m_typographyApplyTimer->stop();
    if (m_configSaveTimer && m_configSaveTimer->isActive()) {
        m_configSaveTimer->stop();
        CalibreConfigStore::saveConfig(m_cfg);
    }
    flushPendingLnNovelSave();
    CalibreConfigStore::flushAsyncSaves();
    if (m_readerIdleTimer)
        m_readerIdleTimer->stop();
    if (m_stage && m_stage->isDeckDocked())
        m_stage->undockInteractiveDeck(m_outerLayout, this);
    if (m_darkTrackpad)
        m_darkTrackpad->deactivate(true);
    if (m_dimOverlay)
        m_dimOverlay->restoreBacklightIfDimmed();
    duoshared::syncDownloadKeepAwakePid(false);
    QWidget::closeEvent(event);
}

// ---------------------------------------------------------------------------
// Unified 60fps GPU Smooth Scroll Input Routing (Stick + D-Pad + Arrow Keys)
// ---------------------------------------------------------------------------

void ReadDeckWindow::syncSmoothScrollInputsToStage() {
    if (!m_stage)
        return;
    const bool readingActive = (m_stage->hasOpenDocument() &&
                                m_rootStack && m_rootStack->currentIndex() == 1 &&
                                m_tabStack && m_tabStack->currentIndex() == TabReader);
    if (!readingActive || isPageModeActive()) {
        m_stage->setDpadScrollDirection(0);
        m_stage->setStickScrollAxisY(0.0);
        return;
    }

    const auto dpadMode = parseDpadScrollMode(m_cfg.dpadScrollMode);
    const int dpadDir = (dpadMode == DpadScrollMode::Smooth)
                            ? ((m_dpadY != 0) ? m_dpadY : m_keyScrollY)
                            : 0;
    m_stage->setDpadScrollDirection(dpadDir);

    const auto stickMode = parseScrollStick(m_cfg.scrollStick);
    double axisY = 0.0;
    if (stickMode == ScrollStick::Left)
        axisY = static_cast<double>(m_ly);
    else if (stickMode == ScrollStick::Right)
        axisY = static_cast<double>(m_ry);
    m_stage->setStickScrollAxisY(axisY);
}

void ReadDeckWindow::handleStickSample(float lx, float ly, float rx, float ry) {
    m_lx = lx;
    m_ly = ly;
    m_rx = rx;
    m_ry = ry;
    if (!m_stage || !m_stage->hasOpenDocument() || isPageModeActive())
        return;
    if (m_rootStack && m_rootStack->currentIndex() != 1)
        return;
    if (m_tabStack && m_tabStack->currentIndex() != TabReader)
        return;
    const ScrollStick active = parseScrollStick(m_cfg.scrollStick);
    if (active == ScrollStick::Off)
        return;
    const float yAxis = (active == ScrollStick::Left) ? ly : ry;
    constexpr float kDeadzone = 0.16f;
    if (std::fabs(yAxis) < kDeadzone) {
        m_stage->setStickScrollAxisY(0.0);
        return;
    }
    m_stage->setStickScrollAxisY(static_cast<double>(yAxis));
    const double scaled = (yAxis > 0.0f ? (yAxis - kDeadzone) : (yAxis + kDeadzone)) / (1.0 - kDeadzone);
    const int px = static_cast<int>(std::lround(scaled * (3.5 + m_cfg.scrollSpeed * 4.2)));
    if (px != 0)
        m_stage->scrollVertical(px);
}

void ReadDeckWindow::handleDpadState(int dx, int dy) {
    m_dpadX = dx;
    m_dpadY = dy;
    syncSmoothScrollInputsToStage();
}

void ReadDeckWindow::onGamepadButton(int button) {
    using B = duoshared::DuoGamepad::Button;
    const auto b = static_cast<B>(button);
    if (m_rootStack->currentIndex() != 1)
        return;

    if (m_tabStack->currentIndex() == TabDiscover) {
        if (b == B::DpadUp && m_discoverList && m_discoverList->count() > 0)
            m_discoverList->setCurrentRow(std::max(0, m_discoverList->currentRow() - 1));
        else if (b == B::DpadDown && m_discoverList && m_discoverList->count() > 0)
            m_discoverList->setCurrentRow(std::min(m_discoverList->count() - 1, m_discoverList->currentRow() + 1));
        else if (b == B::South && m_discoverOpenBtn && m_discoverOpenBtn->isEnabled())
            m_discoverOpenBtn->click();
        return;
    }

    if (m_tabStack->currentIndex() == TabLibrary) {
        const int mode = m_libraryModeStack->currentIndex();
        if (mode == 0) {
            if (b == B::DpadUp && m_booksList && m_booksList->count() > 0) {
                m_booksList->setCurrentRow(std::max(0, m_booksList->currentRow() - 1));
            } else if (b == B::DpadDown && m_booksList && m_booksList->count() > 0) {
                m_booksList->setCurrentRow(std::min(m_booksList->count() - 1, m_booksList->currentRow() + 1));
            } else if (b == B::South && m_openSelectedBtn && m_openSelectedBtn->isEnabled()) {
                m_openSelectedBtn->click();
            } else if (b == B::East && m_opdsBackBtn && m_opdsBackBtn->isVisible()) {
                m_opdsBackBtn->click();
            }
        } else if (mode == 1 && m_lnSubStack) {
            if (m_lnSubStack->currentIndex() == 0) {
                if (b == B::DpadUp && m_lnSavedList && m_lnSavedList->count() > 0)
                    m_lnSavedList->setCurrentRow(std::max(0, m_lnSavedList->currentRow() - 1));
                else if (b == B::DpadDown && m_lnSavedList && m_lnSavedList->count() > 0)
                    m_lnSavedList->setCurrentRow(std::min(m_lnSavedList->count() - 1, m_lnSavedList->currentRow() + 1));
                else if (b == B::South && m_lnOpenChaptersBtn && m_lnOpenChaptersBtn->isEnabled())
                    m_lnOpenChaptersBtn->click();
            } else {
                if (b == B::DpadUp && m_lnChaptersList && m_lnChaptersList->count() > 0)
                    m_lnChaptersList->setCurrentRow(std::max(0, m_lnChaptersList->currentRow() - 1));
                else if (b == B::DpadDown && m_lnChaptersList && m_lnChaptersList->count() > 0)
                    m_lnChaptersList->setCurrentRow(std::min(m_lnChaptersList->count() - 1, m_lnChaptersList->currentRow() + 1));
                else if (b == B::South && m_lnReadChapterBtn && m_lnReadChapterBtn->isEnabled())
                    m_lnReadChapterBtn->click();
                else if (b == B::East && m_lnDetailBackBtn)
                    m_lnDetailBackBtn->click();
            }
        }
        return;
    }

    if (m_tabStack->currentIndex() != TabReader)
        return;

    if (isPageModeActive()) {
        if (b == B::L1 || b == B::L2) {
            if (m_stage) m_stage->stepPage(-1);
            updateReaderDeckLabels();
        } else if (b == B::R1 || b == B::R2) {
            if (m_stage) m_stage->stepPage(+1);
            updateReaderDeckLabels();
        } else if (b == B::DpadLeft) {
            handlePageModeDpadPress(-1, 0);
        } else if (b == B::DpadRight) {
            handlePageModeDpadPress(+1, 0);
        } else if (b == B::DpadUp) {
            handlePageModeDpadPress(0, -1);
        } else if (b == B::DpadDown) {
            handlePageModeDpadPress(0, +1);
        }
        return;
    }

    if (b == B::L1 || b == B::L2 || b == B::DpadLeft) {
        if (m_stage) m_stage->stepChapter(-1);
        updateReaderDeckLabels();
    } else if (b == B::R1 || b == B::R2 || b == B::DpadRight) {
        if (m_stage) m_stage->stepChapter(+1);
        updateReaderDeckLabels();
    } else if (parseDpadScrollMode(m_cfg.dpadScrollMode) == DpadScrollMode::PageStep &&
               m_stage && m_stage->hasOpenDocument()) {
        if (b == B::DpadUp)
            m_stage->scrollVertical(-140);
        else if (b == B::DpadDown)
            m_stage->scrollVertical(+140);
    }
}

} // namespace duoread
