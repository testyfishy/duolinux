#include "theme.h"
#include "duo_theme.h"

#include <QApplication>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace duofin {

namespace {

struct ThemePalette {
    QString canvas;
    QString cardBg;
    QString inputBg;
    QString buttonBg;
    QString buttonHover;
    QString buttonPressed;
    QString disabledBg;
    QString border;
    QString borderSoft;
    QString text;
    QString secondaryText;
    QString mutedText;
    QString accent;
    QString accentText;
    QString primaryBg;
    QString primaryHover;
    QString primaryText;
    QString checkedBg;
    QString dangerBg;
    QString dangerBorder;
    QString dangerText;
    QString grooveBg;
    QString handleBg;
    QString listBg;
    QString listItemHover;
    QString tabBg;
    QString tabSelectedBg;
    QString scrollTrack;
    QString scrollTrackBorder;
    QString scrollHandle;
    QString scrollHandleBorder;
    QString scrollHandleHover;
    QString scrollHandlePressed;
    QString stageWelcomeEnd;
    QString stagePosterBg;
};

ThemePalette paletteFor(ThemeMode mode) {
    if (mode == ThemeMode::SoftDark) {
        return {
            /* canvas */ QStringLiteral("#161922"),
            /* cardBg */ QStringLiteral("#232836"),
            /* inputBg */ QStringLiteral("#1E222E"),
            /* buttonBg */ QStringLiteral("#262C3B"),
            /* buttonHover */ QStringLiteral("#30374A"),
            /* buttonPressed */ QStringLiteral("#3B4359"),
            /* disabledBg */ QStringLiteral("#1C202B"),
            /* border */ QStringLiteral("#3B4254"),
            /* borderSoft */ QStringLiteral("#2F3546"),
            /* text */ QStringLiteral("#E7EBF2"),
            /* secondaryText */ QStringLiteral("#A1ABB9"),
            /* mutedText */ QStringLiteral("#717B8C"),
            /* accent */ QStringLiteral("#38BDF8"),
            /* accentText */ QStringLiteral("#7DD3FC"),
            /* primaryBg */ QStringLiteral("#0284C7"),
            /* primaryHover */ QStringLiteral("#0369A1"),
            /* primaryText */ QStringLiteral("#FFFFFF"),
            /* checkedBg */ QStringLiteral("#1E3A54"),
            /* dangerBg */ QStringLiteral("#7F1D1D"),
            /* dangerBorder */ QStringLiteral("#EF4444"),
            /* dangerText */ QStringLiteral("#FEE2E2"),
            /* grooveBg */ QStringLiteral("#2D3344"),
            /* handleBg */ QStringLiteral("#F8FAFC"),
            /* listBg */ QStringLiteral("#1B1F2A"),
            /* listItemHover */ QStringLiteral("#262C3B"),
            /* tabBg */ QStringLiteral("#1E222E"),
            /* tabSelectedBg */ QStringLiteral("#263448"),
            /* scrollTrack */ QStringLiteral("#202533"),
            /* scrollTrackBorder */ QStringLiteral("#3B4254"),
            /* scrollHandle */ QStringLiteral("#38BDF8"),
            /* scrollHandleBorder */ QStringLiteral("#BAE6FD"),
            /* scrollHandleHover */ QStringLiteral("#7DD3FC"),
            /* scrollHandlePressed */ QStringLiteral("#E0F2FE"),
            /* stageWelcomeEnd */ QStringLiteral("#1D2230"),
            /* stagePosterBg */ QStringLiteral("#232836"),
        };
    }

    return {
        /* canvas */ QStringLiteral("#0F172A"),
        /* cardBg */ QStringLiteral("#1E293B"),
        /* inputBg */ QStringLiteral("#162032"),
        /* buttonBg */ QStringLiteral("#1E293B"),
        /* buttonHover */ QStringLiteral("#273449"),
        /* buttonPressed */ QStringLiteral("#334155"),
        /* disabledBg */ QStringLiteral("#141C2B"),
        /* border */ QStringLiteral("#334155"),
        /* borderSoft */ QStringLiteral("#263348"),
        /* text */ QStringLiteral("#F1F5F9"),
        /* secondaryText */ QStringLiteral("#94A3B8"),
        /* mutedText */ QStringLiteral("#64748B"),
        /* accent */ QStringLiteral("#38BDF8"),
        /* accentText */ QStringLiteral("#7DD3FC"),
        /* primaryBg */ QStringLiteral("#0284C7"),
        /* primaryHover */ QStringLiteral("#0369A1"),
        /* primaryText */ QStringLiteral("#FFFFFF"),
        /* checkedBg */ QStringLiteral("#1B3B5A"),
        /* dangerBg */ QStringLiteral("#7F1D1D"),
        /* dangerBorder */ QStringLiteral("#EF4444"),
        /* dangerText */ QStringLiteral("#FEE2E2"),
        /* grooveBg */ QStringLiteral("#243247"),
        /* handleBg */ QStringLiteral("#F8FAFC"),
        /* listBg */ QStringLiteral("#131B2E"),
        /* listItemHover */ QStringLiteral("#1E293B"),
        /* tabBg */ QStringLiteral("#162032"),
        /* tabSelectedBg */ QStringLiteral("#1C2E45"),
        /* scrollTrack */ QStringLiteral("#182234"),
        /* scrollTrackBorder */ QStringLiteral("#334155"),
        /* scrollHandle */ QStringLiteral("#38BDF8"),
        /* scrollHandleBorder */ QStringLiteral("#BAE6FD"),
        /* scrollHandleHover */ QStringLiteral("#7DD3FC"),
        /* scrollHandlePressed */ QStringLiteral("#E0F2FE"),
        /* stageWelcomeEnd */ QStringLiteral("#162238"),
        /* stagePosterBg */ QStringLiteral("#1E293B"),
    };
}

} // namespace

ThemeMode parseThemeMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("soft_dark") || v == QLatin1String("softdark") ||
        v == QLatin1String("soft") || v == QLatin1String("charcoal") ||
        v == QLatin1String("antighost")) {
        return ThemeMode::SoftDark;
    }
    return ThemeMode::Midnight;
}

ThemeMode toggleThemeMode(ThemeMode mode) {
    return (mode == ThemeMode::SoftDark) ? ThemeMode::Midnight : ThemeMode::SoftDark;
}

QString themeModeKey(ThemeMode mode) {
    return (mode == ThemeMode::SoftDark) ? QStringLiteral("soft_dark") : QStringLiteral("midnight");
}

QString themeModeDisplayName(ThemeMode mode) {
    return (mode == ThemeMode::SoftDark) ? QStringLiteral("Soft Dark") : QStringLiteral("Midnight Slate");
}

void installCheckBoxStyle(QApplication *app) {
    duoshared::installDuoCheckBoxStyle(app, duoshared::AppId::DuoFin);
}

QString deckStyleSheet(ThemeMode mode) {
    const ThemePalette p = paletteFor(mode);

    QString qss = QStringLiteral(
        "QWidget { color: %1; font-size: 15px; }\n"
        "QWidget#DeckRoot, QWidget#PageContainer, QWidget#ScrollContent, QStackedWidget, QDialog { background-color: %2; }\n"
        "QLabel { background-color: transparent; }\n"
        "QLabel#PageTitle { font-size: 20px; font-weight: 800; color: %1; }\n"
        "QLabel#PlayTitle { font-size: 15px; font-weight: 800; color: %1; }\n"
        "QLabel#PlayStats { font-size: 12px; color: %13; font-weight: 600; }\n"
        "QLabel#DeviceStatus { font-size: 13px; color: %10; padding: 0 6px; }\n"
        "QLabel#SecondaryText { color: %10; font-size: 13px; }\n"
        "QLabel#AccentText { color: %13; font-size: 13px; }\n"
        "QLabel#SectionHeading { font-size: 14px; font-weight: 700; color: %10; }\n"
        "QLabel#ErrorText { color: #F87171; font-size: 13px; font-weight: 600; }\n"
        "QLabel#ActionSummary { color: %1; font-size: 13px; font-weight: 600; }\n"
        "QLabel#MusicAlbumTitle { font-size: 16px; font-weight: 800; color: %1; }\n"
        "QLabel#MusicAlbumMeta { color: %10; font-size: 12px; }\n"
        "QLabel#MusicNowTitle { font-size: 14px; font-weight: 800; color: %1; }\n"
        "QLabel#MusicNowSub { color: %10; font-size: 12px; }\n"
        "QLabel#MusicStatePill { background-color: %4; color: %13; border: 1px solid %9; border-radius: 12px; padding: 4px 12px; font-size: 12px; font-weight: 700; }\n"
        "QLabel#UserPill { background-color: %4; color: %13; border: 1px solid %9; border-radius: 14px; padding: 6px 12px; font-size: 13px; font-weight: 600; }\n"
        "QLabel#QuickConnectCode { font-size: 36px; font-weight: 800; letter-spacing: 6px; color: %12; background-color: %2; border: 1px solid %9; border-radius: 12px; padding: 14px; }\n"
        "QGroupBox { background-color: %3; border: 1px solid %9; border-radius: 12px; margin-top: 14px; padding: 14px 10px 10px 10px; font-size: 14px; font-weight: 700; color: %10; }\n"
        "QGroupBox::title { subcontrol-origin: margin; left: 14px; padding: 0 8px; background-color: %2; }\n"
        "QFrame#ActionBar { background-color: %3; border: 1px solid %9; border-radius: 12px; }\n"
        "QLineEdit, QComboBox { background-color: %4; border: 1px solid %9; border-radius: 10px; padding: 6px 12px; min-height: 36px; font-size: 15px; color: %1; combobox-popup: 0; }\n"
        "QLineEdit:focus, QComboBox:focus { border: 2px solid %12; }\n"
        "QComboBox::drop-down { subcontrol-origin: padding; subcontrol-position: top right; width: 42px; border: none; }\n"
        "QComboBox QAbstractItemView { background-color: %4; border: 1px solid %12; border-radius: 10px; color: %1; selection-background-color: %17; selection-color: %13; padding: 4px; outline: none; }\n"
        "QComboBox QAbstractItemView::item { min-height: 44px; padding: 8px 14px; border-radius: 8px; font-size: 15px; }\n"
        "QPushButton { background-color: %5; border: 1px solid %9; border-radius: 10px; padding: 5px 12px; min-height: 36px; font-size: 15px; font-weight: 600; color: %1; }\n"
        "QPushButton:hover { background-color: %6; }\n"
        "QPushButton:pressed { background-color: %7; }\n"
        "QPushButton:checked { background-color: %17; border: 2px solid %12; color: %13; font-weight: 700; }\n"
        "QPushButton:focus { border: 2px solid %12; }\n"
        "QPushButton:disabled { background-color: %8; border-color: %11; color: %21; }\n"
        "QPushButton#PrimaryButton { background-color: %14; border: 1px solid %12; color: %16; min-height: 38px; padding: 5px 14px; font-size: 15px; font-weight: 700; }\n"
        "QPushButton#PrimaryButton:hover { background-color: %15; }\n"
        "QPushButton#PrimaryButton:disabled { background-color: %8; border-color: %11; color: %21; }\n"
        "QPushButton#MusicPrimaryBtn { background-color: %14; border: 1px solid %12; color: %16; min-height: 36px; padding: 4px 10px; border-radius: 10px; font-size: 13px; font-weight: 700; }\n"
        "QPushButton#MusicPrimaryBtn:hover { background-color: %15; }\n"
        "QPushButton#MusicActionBtn { background-color: %5; border: 1px solid %9; color: %1; min-height: 36px; padding: 4px 10px; border-radius: 10px; font-size: 13px; font-weight: 600; }\n"
        "QPushButton#MusicActionBtn:hover { background-color: %6; }\n"
        "QPushButton#MusicActionBtn:checked { background-color: %17; border: 2px solid %12; color: %13; font-weight: 700; }\n"
        "QPushButton#TransportButton { min-height: 42px; padding: 5px 10px; border-radius: 10px; font-size: 15px; font-weight: 700; }\n"
        "QPushButton#TransportPlayButton { background-color: %14; border: 1px solid %12; color: %16; min-height: 44px; padding: 5px 16px; border-radius: 12px; font-size: 17px; font-weight: 800; }\n"
        "QPushButton#TransportPlayButton:hover { background-color: %15; }\n"
        "QPushButton#DangerButton { background-color: %18; border: 1px solid %19; color: %20; min-height: 36px; padding: 5px 12px; font-weight: 700; }\n")
        .arg(p.text, p.canvas, p.cardBg, p.inputBg, p.buttonBg, p.buttonHover, p.buttonPressed,
             p.disabledBg, p.border, p.secondaryText, p.borderSoft, p.accent, p.accentText,
             p.primaryBg, p.primaryHover, p.primaryText, p.checkedBg, p.dangerBg, p.dangerBorder,
             p.dangerText, p.mutedText);

    qss += QStringLiteral(
        "QListWidget { background-color: %1; border: 1px solid %2; border-radius: 10px; padding: 4px; outline: none; }\n"
        "QListWidget::item { padding: 6px 10px; min-height: 40px; border-radius: 8px; margin: 1px 0; font-size: 13px; }\n"
        "QListWidget[viewDensity=\"compact\"]::item { padding: 5px 10px; min-height: 42px; border-radius: 7px; margin: 1px 0; font-size: 13px; }\n"
        "QListWidget[viewDensity=\"list\"]::item { padding: 7px 10px; min-height: 60px; border-radius: 8px; margin: 2px 0; font-size: 13px; }\n"
        "QListWidget[viewDensity=\"cards\"]::item { padding: 4px 4px; border-radius: 9px; margin: 2px; font-size: 12px; }\n"
        "QListWidget#MusicTrackList::item { padding: 6px 10px; min-height: 38px; border-radius: 8px; margin: 2px 0; font-size: 13px; }\n"
        "QListWidget#MusicLyricsList::item { padding: 7px 14px; min-height: 34px; border-radius: 8px; margin: 2px 0; font-size: 15px; color: %11; }\n"
        "QListWidget#MusicLyricsList::item:selected { background-color: %4; color: %6; font-weight: 800; border: 1px solid %6; }\n"
        "QListWidget::item:hover { background-color: %3; }\n"
        "QListWidget::item:selected { background-color: %4; color: %5; border: 1px solid %6; }\n"
        "QListWidget#SettingsCategoryList { background-color: %10; border: 1px solid %2; border-radius: 12px; padding: 6px; outline: none; }\n"
        "QListWidget#SettingsCategoryList::item { padding: 10px 12px; min-height: 46px; border-radius: 9px; margin: 2px 0; font-size: 14px; font-weight: 700; color: %11; }\n"
        "QListWidget#SettingsCategoryList::item:selected { background-color: %4; color: %6; border: 1px solid %6; }\n"
        "QFrame#SettingsCard { background-color: %10; border: 1px solid %2; border-radius: 12px; }\n"
        "QLabel#SettingsCategoryTitle { font-size: 19px; font-weight: 800; color: %5; }\n"
        "QLabel#SettingsCategorySubtitle { font-size: 13px; color: %11; }\n"
        "QProgressBar#LibraryLoadingBar { background-color: transparent; border: none; max-height: 4px; min-height: 4px; }\n"
        "QProgressBar#LibraryLoadingBar::chunk { background-color: %6; border-radius: 2px; }\n"
        "QPushButton#SkipSegmentPill { background-color: %4; border: 2px solid %6; color: %6; min-height: 38px; padding: 4px 14px; border-radius: 10px; font-size: 14px; font-weight: 800; }\n"
        "QPushButton#CompactPill { min-height: 32px; padding: 3px 10px; border-radius: 8px; font-size: 13px; font-weight: 700; }\n"
        "QPushButton#SubTabPill { min-height: 32px; padding: 3px 12px; border-radius: 8px; font-size: 13px; font-weight: 700; }\n"
        "QFrame#StickyMiniBar { background-color: %10; border: 1px solid %2; border-radius: 9px; }\n"
        "QSlider { min-height: 40px; background: transparent; }\n"
        "QSlider::groove:horizontal { height: 14px; background: %7; border-radius: 7px; }\n"
        "QSlider::sub-page:horizontal { background: %6; border-radius: 7px; }\n"
        "QSlider::handle:horizontal { background: %8; border: 2px solid %6; width: 30px; height: 30px; margin: -8px 0; border-radius: 15px; }\n"
        "QTabWidget::pane { border: 1px solid %2; border-radius: 10px; background-color: %9; }\n"
        "QTabBar::tab { background-color: %10; border: 1px solid %2; min-width: 170px; min-height: 28px; padding: 6px 10px; border-top-left-radius: 8px; border-top-right-radius: 8px; margin-right: 4px; color: %11; font-size: 14px; font-weight: 700; }\n"
        "QTabBar::tab:selected { background-color: %12; color: %6; border-bottom: 2px solid %6; }\n"
        "QScrollArea { background-color: %9; border: none; }\n")
        .arg(p.listBg, p.borderSoft, p.listItemHover, p.checkedBg, p.text, p.accent,
             p.grooveBg, p.handleBg, p.canvas, p.tabBg, p.secondaryText, p.tabSelectedBg);

    qss += QStringLiteral(
        "QScrollBar:vertical { background: %1; border: 1px solid %2; width: 28px; margin: 3px; border-radius: 11px; }\n"
        "QScrollBar::handle:vertical { background: %3; min-height: 64px; border-radius: 9px; border: 2px solid %4; }\n"
        "QScrollBar::handle:vertical:hover { background: %5; border: 2px solid #E0F2FE; }\n"
        "QScrollBar::handle:vertical:pressed { background: %6; border: 2px solid #FFFFFF; }\n"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }\n"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }\n"
        "QScrollBar:horizontal { height: 0px; width: 0px; }\n")
        .arg(p.scrollTrack, p.scrollTrackBorder, p.scrollHandle, p.scrollHandleBorder,
             p.scrollHandleHover, p.scrollHandlePressed);

    return qss;
}

QString stageStyleSheet(ThemeMode mode) {
    const ThemePalette p = paletteFor(mode);
    return QStringLiteral(
        "StageWindow { background-color: %1; color: %2; }\n"
        "QWidget#WelcomePage { background: qlineargradient(x1:0, y1:0, x2:1, y2:1, stop:0 %1, stop:1 %3); }\n"
        "QLabel { background: transparent; }\n"
        "QLabel#WelcomeBrand { font-size: 56px; font-weight: 800; letter-spacing: 10px; color: %4; }\n"
        "QLabel#WelcomeTag { font-size: 20px; color: %5; }\n"
        "QLabel#WelcomeStatus { font-size: 15px; color: %6; }\n"
        "QLabel#PosterFrame { background-color: %7; border: 1px solid %8; border-radius: 14px; font-size: 16px; color: %6; }\n"
        "QLabel#ShowcaseSubtitle { font-size: 15px; font-weight: 700; color: %4; letter-spacing: 1px; }\n"
        "QLabel#ShowcaseTitle { font-size: 36px; font-weight: 800; color: %2; }\n"
        "QLabel#ShowcaseMeta { font-size: 15px; font-weight: 600; color: %5; }\n"
        "QLabel#ShowcaseGenres { font-size: 14px; color: %6; }\n"
        "QLabel#ShowcaseOverview { font-size: 16px; color: %2; }\n"
        "QProgressBar#ShowcaseResumeBar { background-color: rgba(255,255,255,0.16); border-radius: 4px; border: none; }\n"
        "QProgressBar#ShowcaseResumeBar::chunk { background-color: %4; border-radius: 4px; }\n"
        "QLabel#ShowcaseResumeText { font-size: 13px; color: %4; font-weight: 600; }\n")
        .arg(p.canvas, p.text, p.stageWelcomeEnd, p.accent, p.secondaryText, p.mutedText,
             p.stagePosterBg, p.borderSoft);
}

QPixmap renderAppIconPixmap(int size) {
    const int s = std::max(16, size);
    QPixmap pm(s, s);
    pm.fill(Qt::transparent);

    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.scale(static_cast<qreal>(s) / 128.0, static_cast<qreal>(s) / 128.0);

    // Obsidian rounded squircle base
    QLinearGradient bgGrad(4, 4, 124, 124);
    bgGrad.setColorAt(0.0, QColor(10, 14, 23));
    bgGrad.setColorAt(1.0, QColor(17, 24, 39));
    p.setBrush(bgGrad);
    p.setPen(QPen(QColor(36, 50, 72), 2.5));
    p.drawRoundedRect(QRectF(4, 4, 120, 120), 28, 28);

    // Upper 16:9 Stage screen
    QLinearGradient stageGrad(18, 20, 110, 70);
    stageGrad.setColorAt(0.0, QColor(14, 165, 233));
    stageGrad.setColorAt(0.52, QColor(99, 102, 241));
    stageGrad.setColorAt(1.0, QColor(168, 85, 247));
    p.setBrush(stageGrad);
    p.setPen(QPen(QColor(224, 242, 254, 56), 1.5));
    p.drawRoundedRect(QRectF(18, 20, 92, 50), 9, 9);

    // Centered rounded play triangle
    QPainterPath playTri;
    playTri.moveTo(56.0, 33.5);
    playTri.lineTo(76.0, 45.0);
    playTri.lineTo(56.0, 56.5);
    playTri.closeSubpath();
    p.setBrush(QColor(255, 255, 255, 245));
    p.setPen(QPen(QColor(255, 255, 255, 245), 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(playTri);

    // Dual-screen hinge glow
    QLinearGradient hingeGrad(46, 0, 82, 0);
    hingeGrad.setColorAt(0.0, QColor(30, 41, 59, 215));
    hingeGrad.setColorAt(0.5, QColor(56, 189, 248, 225));
    hingeGrad.setColorAt(1.0, QColor(30, 41, 59, 215));
    p.setBrush(hingeGrad);
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(QRectF(46, 73, 36, 3), 1.5, 1.5);

    // Lower 4:3 Deck control screen
    p.setBrush(QColor(11, 17, 30));
    p.setPen(QPen(QColor(56, 189, 248, 128), 2.0));
    p.drawRoundedRect(QRectF(30, 79, 68, 31), 7, 7);

    // Mini seekbar + scrubber knob
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(30, 41, 59));
    p.drawRoundedRect(QRectF(38, 87, 52, 4.5), 2.25, 2.25);
    p.setBrush(QColor(56, 189, 248));
    p.drawRoundedRect(QRectF(38, 87, 30, 4.5), 2.25, 2.25);
    p.setBrush(QColor(248, 250, 252));
    p.setPen(QPen(QColor(56, 189, 248), 1.2));
    p.drawEllipse(QPointF(68, 89.25), 4.0, 4.0);

    // Three mini transport pills
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(51, 65, 85));
    p.drawRoundedRect(QRectF(40, 97.5, 12, 5.5), 2.75, 2.75);
    p.setBrush(QColor(14, 165, 233));
    p.drawRoundedRect(QRectF(55, 97.0, 18, 6.5), 3.25, 3.25);
    p.setBrush(QColor(51, 65, 85));
    p.drawRoundedRect(QRectF(76, 97.5, 12, 5.5), 2.75, 2.75);

    return pm;
}

QIcon createAppIcon() {
    QIcon icon;
    for (const int sz : {32, 64, 128, 256})
        icon.addPixmap(renderAppIconPixmap(sz));
    return icon;
}

} // namespace duofin
