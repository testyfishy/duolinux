#include "duo_theme.h"
#include "duo_haptics.h"
#include "duo_power.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QEasingCurve>
#include <QElapsedTimer>
#include <QEvent>
#include <QFile>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QListWidget>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QProgressBar>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QShowEvent>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleOption>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace duoshared {

namespace {

struct Palette {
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
};

Palette makePalette(ThemeMode mode,
                    const QString &accentHex,
                    const QString &primaryBgHex,
                    const QString &primaryHoverHex) {
    auto blendHex = [](const QColor &base, const QColor &accent, qreal ratio) -> QString {
        if (!accent.isValid())
            return base.name(QColor::HexRgb);
        const int r = qRound(base.red() * (1.0 - ratio) + accent.red() * ratio);
        const int g = qRound(base.green() * (1.0 - ratio) + accent.green() * ratio);
        const int b = qRound(base.blue() * (1.0 - ratio) + accent.blue() * ratio);
        return QColor(r, g, b).name(QColor::HexRgb);
    };

    const QColor accentCol(accentHex);
    const QColor whiteCol(255, 255, 255);
    const QString sbBorder = blendHex(accentCol, whiteCol, 0.52);
    const QString sbHover = blendHex(accentCol, whiteCol, 0.24);
    const QString sbPressed = blendHex(accentCol, whiteCol, 0.44);

    if (mode == ThemeMode::SoftDark) {
        // Warm low-glare IPS charcoal palette (zero #000000)
        const QColor canvasCol(QStringLiteral("#161922"));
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
            /* accent */ accentHex,
            /* accentText */ QStringLiteral("#E2E8F0"),
            /* primaryBg */ primaryBgHex,
            /* primaryHover */ primaryHoverHex,
            /* primaryText */ QStringLiteral("#FFFFFF"),
            /* checkedBg */ blendHex(canvasCol, accentCol, 0.22),
            /* dangerBg */ QStringLiteral("#7F1D1D"),
            /* dangerBorder */ QStringLiteral("#EF4444"),
            /* dangerText */ QStringLiteral("#FEE2E2"),
            /* grooveBg */ QStringLiteral("#2D3344"),
            /* handleBg */ QStringLiteral("#F8FAFC"),
            /* listBg */ QStringLiteral("#1B1F2A"),
            /* listItemHover */ QStringLiteral("#262C3B"),
            /* tabBg */ QStringLiteral("#1E222E"),
            /* tabSelectedBg */ blendHex(canvasCol, accentCol, 0.20),
            /* scrollTrack */ QStringLiteral("#202533"),
            /* scrollTrackBorder */ QStringLiteral("#3B4254"),
            /* scrollHandle */ accentHex,
            /* scrollHandleBorder */ sbBorder,
            /* scrollHandleHover */ sbHover,
            /* scrollHandlePressed */ sbPressed,
        };
    }

    // Midnight Slate: crisp, rich dark IPS default (zero #000000)
    const QColor canvasCol(QStringLiteral("#0F172A"));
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
        /* accent */ accentHex,
        /* accentText */ QStringLiteral("#E2E8F0"),
        /* primaryBg */ primaryBgHex,
        /* primaryHover */ primaryHoverHex,
        /* primaryText */ QStringLiteral("#FFFFFF"),
        /* checkedBg */ blendHex(canvasCol, accentCol, 0.22),
        /* dangerBg */ QStringLiteral("#7F1D1D"),
        /* dangerBorder */ QStringLiteral("#EF4444"),
        /* dangerText */ QStringLiteral("#FEE2E2"),
        /* grooveBg */ QStringLiteral("#243247"),
        /* handleBg */ QStringLiteral("#F8FAFC"),
        /* listBg */ QStringLiteral("#131B2E"),
        /* listItemHover */ QStringLiteral("#1E293B"),
        /* tabBg */ QStringLiteral("#162032"),
        /* tabSelectedBg */ blendHex(canvasCol, accentCol, 0.20),
        /* scrollTrack */ QStringLiteral("#182234"),
        /* scrollTrackBorder */ QStringLiteral("#334155"),
        /* scrollHandle */ accentHex,
        /* scrollHandleBorder */ sbBorder,
        /* scrollHandleHover */ sbHover,
        /* scrollHandlePressed */ sbPressed,
    };
}

} // namespace

AppBrand appBrand(AppId id) {
    switch (id) {
    case AppId::DuoFin:
        return {AppId::DuoFin, QStringLiteral("duofin"), QStringLiteral("DuoFin"),
                QStringLiteral("#38BDF8"), QStringLiteral("#075985"), QStringLiteral("#0369A1"),
                QColor(56, 189, 248), QColor(3, 105, 161), QStringLiteral("video")};
    case AppId::DuoBooks:
        return {AppId::DuoBooks, QStringLiteral("duobooks"), QStringLiteral("DuoBooks"),
                QStringLiteral("#F59E0B"), QStringLiteral("#B45309"), QStringLiteral("#92400E"),
                QColor(245, 158, 11), QColor(180, 83, 9), QStringLiteral("audiobooks")};
    case AppId::DuoManga:
        return {AppId::DuoManga, QStringLiteral("duomanga"), QStringLiteral("DuoManga"),
                QStringLiteral("#A855F7"), QStringLiteral("#7E22CE"), QStringLiteral("#6B21A8"),
                QColor(168, 85, 247), QColor(126, 34, 206), QStringLiteral("manga")};
    case AppId::DuoRead:
        return {AppId::DuoRead, QStringLiteral("duoread"), QStringLiteral("DuoRead"),
                QStringLiteral("#10B981"), QStringLiteral("#047857"), QStringLiteral("#065F46"),
                QColor(16, 185, 129), QColor(4, 120, 87), QStringLiteral("ebook")};
    case AppId::DuoTube:
        return {AppId::DuoTube, QStringLiteral("duotube"), QStringLiteral("DuoTube"),
                QStringLiteral("#F43F5E"), QStringLiteral("#BE123C"), QStringLiteral("#9F1239"),
                QColor(244, 63, 94), QColor(190, 18, 60), QStringLiteral("music")};
    case AppId::DuoSpot:
        return {AppId::DuoSpot, QStringLiteral("duospot"), QStringLiteral("DuoSpot"),
                QStringLiteral("#22C55E"), QStringLiteral("#15803D"), QStringLiteral("#166534"),
                QColor(34, 197, 94), QColor(21, 128, 61), QStringLiteral("music")};
    case AppId::DuoGuac:
        return {AppId::DuoGuac, QStringLiteral("duoguac"), QStringLiteral("DuoGuac"),
                QStringLiteral("#14B8A6"), QStringLiteral("#0F766E"), QStringLiteral("#115E59"),
                QColor(20, 184, 166), QColor(15, 118, 110), QStringLiteral("remote")};
    case AppId::DuoSetup:
        return {AppId::DuoSetup, QStringLiteral("duosetup"), QStringLiteral("Duo Suite Setup"),
                QStringLiteral("#38BDF8"), QStringLiteral("#0284C7"), QStringLiteral("#0369A1"),
                QColor(56, 189, 248), QColor(2, 132, 199), QStringLiteral("video")};
    case AppId::DuoRetroid:
        return {AppId::DuoRetroid, QStringLiteral("duoretroid"), QStringLiteral("DuoRetroid"),
                QStringLiteral("#22D3EE"), QStringLiteral("#0E7490"), QStringLiteral("#0891B2"),
                QColor(34, 211, 238), QColor(14, 116, 144), QStringLiteral("gamepad")};
    case AppId::DuoSteam:
        return {AppId::DuoSteam, QStringLiteral("duosteam"), QStringLiteral("DuoSteam"),
                QStringLiteral("#66C0F4"), QStringLiteral("#1B4F72"), QStringLiteral("#2471A3"),
                QColor(27, 40, 56), QColor(102, 192, 244), QStringLiteral("gamepad")};
    }
    return appBrand(AppId::DuoFin);
}

ThemeMode parseThemeMode(const QString &value) {
    const QString v = value.trimmed().toLower();
    if (v == QLatin1String("soft_dark") || v == QLatin1String("softdark") ||
        v == QLatin1String("soft") || v == QLatin1String("charcoal") ||
        v == QLatin1String("antighost")) {
        return ThemeMode::SoftDark;
    }
    // Legacy "amoled" / "pure_black" / "amoled_black" / "black" migrate cleanly to Midnight Slate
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

QString duoAppStyleSheet(ThemeMode mode,
                         const QString &accentHex,
                         const QString &primaryBgHex,
                         const QString &primaryHoverHex) {
    const Palette p = makePalette(mode, accentHex, primaryBgHex, primaryHoverHex);

    QString qss = QStringLiteral(
        "QWidget { color: %1; font-size: 15px; }\n"
        "QWidget#DuoRoot, QWidget#PageContainer, QWidget#ScrollContent, QStackedWidget, QDialog { background-color: %2; }\n"
        "QLabel { background-color: transparent; }\n"
        "QLabel#PageTitle { font-size: 22px; font-weight: 800; color: %1; }\n"
        "QLabel#PlayTitle { font-size: 18px; font-weight: 800; color: %1; }\n"
        "QLabel#PlayStats { font-size: 13px; color: %12; font-weight: 600; }\n"
        "QLabel#DeviceStatus { font-size: 13px; color: %10; padding: 0 6px; }\n"
        "QLabel#SecondaryText { color: %10; font-size: 14px; }\n"
        "QLabel#AccentText { color: %12; font-size: 14px; font-weight: 600; }\n"
        "QLabel#SectionHeading { font-size: 15px; font-weight: 700; color: %10; }\n"
        "QLabel#ErrorText { color: #F87171; font-size: 14px; font-weight: 600; }\n"
        "QLabel#ActionSummary { color: %1; font-size: 15px; font-weight: 600; }\n"
        "QLabel#UserPill { background-color: %4; color: %12; border: 1px solid %9; border-radius: 14px; padding: 8px 14px; font-size: 14px; font-weight: 600; }\n"
        "QGroupBox { background-color: %3; border: 1px solid %9; border-radius: 12px; margin-top: 14px; padding: 14px 10px 10px 10px; font-size: 14px; font-weight: 700; color: %10; }\n"
        "QGroupBox::title { subcontrol-origin: margin; left: 14px; padding: 0 8px; background-color: %2; }\n"
        "QFrame#ActionBar, QFrame#CardFrame { background-color: %3; border: 1px solid %9; border-radius: 12px; }\n"
        "QLineEdit, QComboBox { background-color: %4; border: 1px solid %9; border-radius: 10px; padding: 6px 12px; min-height: 36px; font-size: 15px; color: %1; combobox-popup: 0; }\n"
        "QLineEdit:focus, QComboBox:focus { border: 2px solid %12; }\n"
        "QComboBox::drop-down { subcontrol-origin: padding; subcontrol-position: top right; width: 42px; border: none; }\n"
        "QComboBox QAbstractItemView { background-color: %4; border: 1px solid %12; border-radius: 10px; color: %1; selection-background-color: %17; selection-color: %13; padding: 4px; outline: none; }\n"
        "QComboBox QAbstractItemView::item { min-height: 44px; padding: 8px 14px; border-radius: 8px; font-size: 15px; }\n"
        "QPushButton { background-color: %5; border: 1px solid %9; border-radius: 10px; padding: 5px 12px; min-height: 36px; font-size: 15px; font-weight: 600; color: %1; }\n"
        "QPushButton:hover { background-color: %6; }\n"
        "QPushButton:pressed { background-color: %7; }\n"
        "QPushButton:checked { background-color: %17; border: 2px solid %12; color: %12; font-weight: 700; }\n"
        "QPushButton:focus { border: 2px solid %12; }\n"
        "QPushButton:disabled { background-color: %8; border-color: %11; color: %21; }\n"
        "QPushButton#PrimaryButton { background-color: %14; border: 1px solid %12; color: %16; min-height: 38px; padding: 5px 14px; font-size: 15px; font-weight: 700; }\n"
        "QPushButton#PrimaryButton:hover { background-color: %15; }\n"
        "QPushButton#PrimaryButton:disabled { background-color: %8; border-color: %11; color: %21; }\n"
        "QPushButton#TransportButton { min-height: 42px; padding: 5px 10px; border-radius: 10px; font-size: 15px; font-weight: 700; }\n"
        "QPushButton#TransportPlayButton { background-color: %14; border: 1px solid %12; color: %16; min-height: 44px; padding: 5px 16px; border-radius: 12px; font-size: 17px; font-weight: 800; }\n"
        "QPushButton#TransportPlayButton:hover { background-color: %15; }\n"
        "QPushButton#DangerButton { background-color: %18; border: 1px solid %19; color: %20; min-height: 36px; padding: 5px 12px; font-weight: 700; }\n")
        .arg(p.text, p.canvas, p.cardBg, p.inputBg, p.buttonBg, p.buttonHover, p.buttonPressed,
             p.disabledBg, p.border, p.secondaryText, p.borderSoft, p.accent, p.accentText,
             p.primaryBg, p.primaryHover, p.primaryText, p.checkedBg, p.dangerBg, p.dangerBorder,
             p.dangerText, p.mutedText);

    qss += QStringLiteral(
        "QListWidget { background-color: %1; border: 1px solid %2; border-radius: 10px; padding: 6px; outline: none; }\n"
        "QListWidget::item { padding: 8px 12px; min-height: 44px; border-radius: 8px; margin: 2px 0; font-size: 15px; }\n"
        "QListWidget::item:hover { background-color: %3; }\n"
        "QListWidget::item:selected { background-color: %4; color: %5; border: 1px solid %6; }\n"
        "QProgressBar { background-color: %7; border-radius: 4px; border: none; }\n"
        "QProgressBar::chunk { background-color: %6; border-radius: 4px; }\n"
        "QProgressBar#DuoLoadingBar { background-color: transparent; border: none; max-height: 4px; min-height: 4px; }\n"
        "QProgressBar#DuoLoadingBar::chunk { background-color: %6; border-radius: 2px; }\n"
        "QSlider { min-height: 40px; background: transparent; }\n"
        "QSlider::groove:horizontal { height: 14px; background: %7; border-radius: 7px; }\n"
        "QSlider::sub-page:horizontal { background: %6; border-radius: 7px; }\n"
        "QSlider::handle:horizontal { background: %8; border: 2px solid %6; width: 30px; height: 30px; margin: -8px 0; border-radius: 15px; }\n"
        "QTabWidget::pane { border: 1px solid %2; border-radius: 10px; background-color: %9; }\n"
        "QTabBar::tab { background-color: %10; border: 1px solid %2; min-width: 168px; min-height: 28px; padding: 6px 12px; border-top-left-radius: 8px; border-top-right-radius: 8px; margin-right: 4px; color: %11; font-size: 15px; font-weight: 700; }\n"
        "QTabBar::tab:selected { background-color: %12; color: %6; border-bottom: 2px solid %6; }\n"
        "QScrollArea { background-color: %9; border: none; }\n")
        .arg(p.listBg, p.borderSoft, p.listItemHover, p.checkedBg, p.text, p.accent,
             p.grooveBg, p.handleBg, p.canvas, p.tabBg, p.secondaryText, p.tabSelectedBg);

    qss += QStringLiteral(
        "QScrollBar:vertical { background: %1; border: 1px solid %2; width: 28px; margin: 3px; border-radius: 11px; }\n"
        "QScrollBar::handle:vertical { background: %3; min-height: 64px; border-radius: 9px; border: 2px solid %4; }\n"
        "QScrollBar::handle:vertical:hover { background: %5; border: 2px solid #F8FAFC; }\n"
        "QScrollBar::handle:vertical:pressed { background: %6; border: 2px solid #FFFFFF; }\n"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }\n"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }\n"
        "QScrollBar:horizontal { background: transparent; height: 0px; width: 0px; }\n"
        "QScrollBar::handle:horizontal { height: 0px; width: 0px; }\n"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0px; }\n"
        "QCheckBox { spacing: 10px; font-size: 15px; min-height: 36px; }\n"
        "QRadioButton { spacing: 10px; font-size: 15px; min-height: 36px; }\n"
        "QRadioButton::indicator { width: 20px; height: 20px; border-radius: 10px; border: 2px solid %7; background-color: %8; }\n"
        "QRadioButton::indicator:checked { background-color: %3; border: 2px solid %3; }\n")
        .arg(p.scrollTrack, p.scrollTrackBorder, p.scrollHandle, p.scrollHandleBorder,
             p.scrollHandleHover, p.scrollHandlePressed, p.borderSoft, p.tabBg);

    return qss;
}

QString duoAppStyleSheet(ThemeMode mode, AppId id) {
    const AppBrand b = appBrand(id);
    return duoAppStyleSheet(mode, b.accentHex, b.primaryBgHex, b.primaryHoverHex);
}

DuoCheckBoxStyle::DuoCheckBoxStyle(const QColor &accent, QStyle *baseStyle)
    : QProxyStyle(baseStyle), m_accent(accent.isValid() ? accent : QColor(56, 189, 248)) {}

DuoCheckBoxStyle::DuoCheckBoxStyle(AppId id, QStyle *baseStyle)
    : QProxyStyle(baseStyle) {
    const AppBrand b = appBrand(id);
    const QColor col(b.accentHex);
    m_accent = col.isValid() ? col : QColor(56, 189, 248);
}

void DuoCheckBoxStyle::setAccentColor(const QColor &accent) {
    if (accent.isValid())
        m_accent = accent;
}

int DuoCheckBoxStyle::pixelMetric(PixelMetric metric,
                                  const QStyleOption *option,
                                  const QWidget *widget) const {
    if (metric == QStyle::PM_IndicatorWidth || metric == QStyle::PM_IndicatorHeight)
        return 26;
    if (metric == QStyle::PM_CheckBoxLabelSpacing)
        return 10;
    return QProxyStyle::pixelMetric(metric, option, widget);
}

void DuoCheckBoxStyle::drawPrimitive(PrimitiveElement element,
                                     const QStyleOption *option,
                                     QPainter *painter,
                                     const QWidget *widget) const {
    if (element != QStyle::PE_IndicatorCheckBox || !option || !painter) {
        QProxyStyle::drawPrimitive(element, option, painter, widget);
        return;
    }

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const bool checked = (option->state & QStyle::State_On);
    const bool tristate = (option->state & QStyle::State_NoChange);
    const bool enabled = (option->state & QStyle::State_Enabled);
    const bool hovered = (option->state & QStyle::State_MouseOver);
    const bool pressed = (option->state & QStyle::State_Sunken);
    const bool lightTheme = (option->palette.color(QPalette::WindowText).lightness() < 128);

    if (!enabled)
        painter->setOpacity(0.45);

    const int side = std::max(16, std::min(option->rect.width(), option->rect.height()));
    const int bx = option->rect.x() + (option->rect.width() - side) / 2;
    const int by = option->rect.y() + (option->rect.height() - side) / 2;
    const QRectF boxF(bx + 0.75, by + 0.75, side - 1.5, side - 1.5);
    const qreal radius = 6.0;

    if (checked || tristate) {
        const QColor baseFill = (m_accent.lightnessF() > 0.62) ? m_accent.darker(118) : m_accent;
        const QColor fill = pressed ? baseFill.darker(116)
                                    : (hovered ? baseFill.lighter(110) : baseFill);
        const QColor border = m_accent.lighter(122);
        painter->setBrush(fill);
        painter->setPen(QPen(border, 1.5));
        painter->drawRoundedRect(boxF, radius, radius);

        if (checked) {
            QPainterPath checkPath;
            checkPath.moveTo(bx + side * 0.22, by + side * 0.52);
            checkPath.lineTo(bx + side * 0.42, by + side * 0.73);
            checkPath.lineTo(bx + side * 0.78, by + side * 0.29);
            painter->setPen(QPen(QColor(255, 255, 255), std::max(2.6, side * 0.115),
                                 Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(checkPath);
        } else {
            QPainterPath dashPath;
            dashPath.moveTo(bx + side * 0.25, by + side * 0.50);
            dashPath.lineTo(bx + side * 0.75, by + side * 0.50);
            painter->setPen(QPen(QColor(255, 255, 255), std::max(2.6, side * 0.115),
                                 Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(dashPath);
        }
    } else {
        const QColor fill = lightTheme
                                ? (hovered ? QColor(QStringLiteral("#CBD5E1")) : QColor(QStringLiteral("#E2E8F0")))
                                : (hovered ? QColor(QStringLiteral("#26354B")) : QColor(QStringLiteral("#1E293B")));
        const QColor border = lightTheme ? QColor(QStringLiteral("#94A3B8")) : QColor(QStringLiteral("#475569"));
        painter->setBrush(fill);
        painter->setPen(QPen(border, 1.5));
        painter->drawRoundedRect(boxF, radius, radius);

        QPainterPath xPath;
        xPath.moveTo(bx + side * 0.28, by + side * 0.28);
        xPath.lineTo(bx + side * 0.72, by + side * 0.72);
        xPath.moveTo(bx + side * 0.72, by + side * 0.28);
        xPath.lineTo(bx + side * 0.28, by + side * 0.72);
        painter->setPen(QPen(QColor(QStringLiteral("#EF4444")), std::max(2.5, side * 0.11),
                             Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter->setBrush(Qt::NoBrush);
        painter->drawPath(xPath);
    }

    painter->restore();
}

DuoCheckBoxStyle *installDuoCheckBoxStyle(QApplication *app, const QColor &accent) {
    if (!app)
        return nullptr;
    auto *style = new DuoCheckBoxStyle(accent, QStyleFactory::create(QStringLiteral("Fusion")));
    app->setStyle(style);
    return style;
}

DuoCheckBoxStyle *installDuoCheckBoxStyle(QApplication *app, AppId id) {
    const AppBrand b = appBrand(id);
    return installDuoCheckBoxStyle(app, QColor(b.accentHex));
}

TouchSlider::TouchSlider(Qt::Orientation orientation, QWidget *parent)
    : QSlider(orientation, parent) {
    setMinimumHeight(40);
}

int TouchSlider::valueFromPos(const QPointF &pos) const {
    QStyleOptionSlider opt;
    initStyleOption(&opt);
    const QRect handleRect = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);
    const int handleW = std::max(1, handleRect.width());
    const int span = std::max(1, width() - handleW);
    const int px = static_cast<int>(std::lround(pos.x())) - (handleW / 2);
    return QStyle::sliderValueFromPosition(minimum(), maximum(), std::clamp(px, 0, span), span, opt.upsideDown);
}

void TouchSlider::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        setSliderDown(true);
        const int val = valueFromPos(event->position());
        setValue(val);
        Q_EMIT sliderPressed();
        Q_EMIT sliderMoved(val);
        event->accept();
        return;
    }
    QSlider::mousePressEvent(event);
}

void TouchSlider::mouseMoveEvent(QMouseEvent *event) {
    if ((event->buttons() & Qt::LeftButton) && isSliderDown()) {
        const int val = valueFromPos(event->position());
        setValue(val);
        Q_EMIT sliderMoved(val);
        event->accept();
        return;
    }
    QSlider::mouseMoveEvent(event);
}

void TouchSlider::mouseReleaseEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && isSliderDown()) {
        const int val = valueFromPos(event->position());
        setValue(val);
        setSliderDown(false);
        Q_EMIT sliderReleased();
        event->accept();
        return;
    }
    QSlider::mouseReleaseEvent(event);
}

CinemaDimOverlay::CinemaDimOverlay(QWidget *parent) : QWidget(parent) {
    setObjectName(QStringLiteral("CinemaDimOverlay"));
    setAttribute(Qt::WA_StyledBackground, true);
    setAutoFillBackground(true);
    setStyleSheet(QStringLiteral("#CinemaDimOverlay { background-color: #000000; }"));
    setFocusPolicy(Qt::StrongFocus);
    if (parent) {
        parent->installEventFilter(this);
        setGeometry(parent->rect());
    }

    m_clockTimer = new QTimer(this);
    m_clockTimer->setInterval(15000);
    connect(m_clockTimer, &QTimer::timeout, this, [this]() {
        if (m_clockLabel && isVisible())
            m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    });

    m_holdTimer = new QTimer(this);
    m_holdTimer->setInterval(25);
    connect(m_holdTimer, &QTimer::timeout, this, [this]() {
        if (!m_holding) {
            m_holdTimer->stop();
            return;
        }
        const qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_holdStartMs;
        const int pct = std::clamp(static_cast<int>((elapsed * 100) / 2000), 0, 100);
        if (m_unlockBar) {
            m_unlockBar->setValue(pct);
            m_unlockBar->show();
        }
        if (elapsed >= 2000) {
            cancelHold();
            DuoHaptics::instance().playConfirm();
            Q_EMIT wakeRequested();
        }
    });

    auto *lay = new QVBoxLayout(this);
    lay->setAlignment(Qt::AlignCenter);
    lay->setSpacing(10);
    lay->setContentsMargins(52, 32, 52, 32);

    m_clockLabel = new QLabel(QStringLiteral("--:--"), this);
    m_clockLabel->setAlignment(Qt::AlignCenter);
    m_clockLabel->setStyleSheet(QStringLiteral("font-size: 50px; font-weight: 700; color: #364152; background: transparent;"));

    m_detailPrimaryLabel = new QLabel(this);
    m_detailPrimaryLabel->setAlignment(Qt::AlignCenter);
    m_detailPrimaryLabel->setWordWrap(true);
    m_detailPrimaryLabel->setStyleSheet(QStringLiteral("font-size: 16px; font-weight: 700; color: #475569; background: transparent;"));
    m_detailPrimaryLabel->hide();

    m_detailSecondaryLabel = new QLabel(this);
    m_detailSecondaryLabel->setAlignment(Qt::AlignCenter);
    m_detailSecondaryLabel->setWordWrap(true);
    m_detailSecondaryLabel->setStyleSheet(QStringLiteral("font-size: 13px; color: #334155; background: transparent;"));
    m_detailSecondaryLabel->hide();

    m_detailTertiaryLabel = new QLabel(this);
    m_detailTertiaryLabel->setAlignment(Qt::AlignCenter);
    m_detailTertiaryLabel->setWordWrap(true);
    m_detailTertiaryLabel->setStyleSheet(QStringLiteral("font-size: 12px; color: #2A3444; background: transparent;"));
    m_detailTertiaryLabel->hide();

    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 1000);
    m_progressBar->setTextVisible(false);
    m_progressBar->setFixedSize(400, 8);
    m_progressBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: #10141C; border-radius: 4px; border: none; }"
        "QProgressBar::chunk { background-color: #1D4E6E; border-radius: 4px; }"));

    m_progressText = new QLabel(QStringLiteral("00:00 / 00:00"), this);
    m_progressText->setAlignment(Qt::AlignCenter);
    m_progressText->setStyleSheet(QStringLiteral("font-size: 15px; color: #364152; background: transparent;"));

    m_subTextLabel = new QLabel(this);
    m_subTextLabel->setAlignment(Qt::AlignCenter);
    m_subTextLabel->setWordWrap(true);
    m_subTextLabel->setStyleSheet(QStringLiteral("font-size: 13px; color: #2D3748; background: transparent;"));
    m_subTextLabel->hide();

    m_unlockBar = new QProgressBar(this);
    m_unlockBar->setRange(0, 100);
    m_unlockBar->setValue(0);
    m_unlockBar->setTextVisible(false);
    m_unlockBar->setFixedSize(260, 6);
    m_unlockBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: #111827; border-radius: 3px; border: none; }"
        "QProgressBar::chunk { background-color: #38BDF8; border-radius: 3px; }"));
    m_unlockBar->hide();

    m_hintLabel = new QLabel(this);
    m_hintLabel->setAlignment(Qt::AlignCenter);
    m_hintLabel->setStyleSheet(QStringLiteral("font-size: 13px; color: #242C38; margin-top: 10px; background: transparent;"));
    updateHintText();

    lay->addWidget(m_clockLabel);
    lay->addWidget(m_detailPrimaryLabel);
    lay->addWidget(m_detailSecondaryLabel);
    lay->addWidget(m_detailTertiaryLabel);
    lay->addWidget(m_progressBar, 0, Qt::AlignCenter);
    lay->addWidget(m_progressText);
    lay->addWidget(m_subTextLabel);
    lay->addWidget(m_unlockBar, 0, Qt::AlignCenter);
    lay->addWidget(m_hintLabel);
    hide();
}

CinemaDimOverlay::~CinemaDimOverlay() {
    restoreBacklightIfDimmed();
}

void CinemaDimOverlay::setAccentColor(const QString &accentHex) {
    if (accentHex.trimmed().isEmpty())
        return;
    const QColor dimCol(accentHex);
    const QColor blended(dimCol.red() / 2, dimCol.green() / 2, dimCol.blue() / 2);
    if (m_progressBar) {
        m_progressBar->setStyleSheet(QStringLiteral(
            "QProgressBar { background-color: #10141C; border-radius: 4px; border: none; }"
            "QProgressBar::chunk { background-color: %1; border-radius: 4px; }")
                                         .arg(blended.name(QColor::HexRgb)));
    }
    if (m_unlockBar) {
        m_unlockBar->setStyleSheet(QStringLiteral(
            "QProgressBar { background-color: #111827; border-radius: 3px; border: none; }"
            "QProgressBar::chunk { background-color: %1; border-radius: 3px; }")
                                       .arg(accentHex));
    }
}

void CinemaDimOverlay::setHoldToUnlock(bool enabled) {
    m_holdToUnlock = enabled;
    cancelHold();
    updateHintText();
}

void CinemaDimOverlay::setDimBottomBacklight(bool enabled) {
    m_dimBottomBacklight = enabled;
    if (!enabled)
        restoreBacklightIfDimmed();
}

void CinemaDimOverlay::setMediaDetails(const QString &primary,
                                       const QString &secondary,
                                       const QString &tertiary,
                                       bool showDetails) {
    auto apply = [showDetails](QLabel *lbl, const QString &text) {
        if (!lbl)
            return;
        if (showDetails && !text.trimmed().isEmpty()) {
            lbl->setText(text.trimmed());
            lbl->show();
        } else {
            lbl->clear();
            lbl->hide();
        }
    };
    apply(m_detailPrimaryLabel, primary);
    apply(m_detailSecondaryLabel, secondary);
    apply(m_detailTertiaryLabel, tertiary);
}

void CinemaDimOverlay::updateStatus(double posSec, double durSec, const QString &subText) {
    m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    if (durSec > 0.0) {
        const int val = std::clamp(static_cast<int>((posSec / durSec) * 1000.0), 0, 1000);
        m_progressBar->setValue(val);
        m_progressText->setText(QStringLiteral("%1 / %2 · -%3")
                                    .arg(formatDuration(posSec),
                                         formatDuration(durSec),
                                         formatDuration(std::max(0.0, durSec - posSec))));
    } else {
        m_progressBar->setValue(0);
        m_progressText->setText(formatDuration(posSec));
    }
    if (!subText.isEmpty()) {
        m_subTextLabel->setText(subText);
        m_subTextLabel->show();
    } else {
        m_subTextLabel->hide();
    }
}

void CinemaDimOverlay::updateCustomProgress(double fraction,
                                            const QString &progressText,
                                            const QString &subText) {
    m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    const double clamped = std::clamp(fraction, 0.0, 1.0);
    m_progressBar->setValue(static_cast<int>(std::lround(clamped * 1000.0)));
    m_progressText->setText(progressText);
    if (!subText.isEmpty()) {
        m_subTextLabel->setText(subText);
        m_subTextLabel->show();
    } else {
        m_subTextLabel->hide();
    }
}

void CinemaDimOverlay::restoreBacklightIfDimmed() {
    if (!m_backlightDimmed)
        return;
    m_backlightDimmed = false;
    releaseBottomBacklightDim(m_savedBottomBacklight > 30 ? m_savedBottomBacklight : 255);
    m_savedBottomBacklight = -1;
}

void CinemaDimOverlay::updateHintText() {
    if (!m_hintLabel)
        return;
    m_hintLabel->setText(m_holdToUnlock
                             ? QStringLiteral("Hold to wake")
                             : QStringLiteral("Tap to wake"));
}

void CinemaDimOverlay::cancelHold() {
    m_holding = false;
    if (m_holdTimer)
        m_holdTimer->stop();
    if (m_unlockBar) {
        m_unlockBar->setValue(0);
        m_unlockBar->hide();
    }
}

bool CinemaDimOverlay::eventFilter(QObject *watched, QEvent *event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize)
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(watched, event);
}

void CinemaDimOverlay::paintEvent(QPaintEvent *event) {
    Q_UNUSED(event);
    QPainter p(this);
    p.fillRect(rect(), Qt::black);
}

void CinemaDimOverlay::showEvent(QShowEvent *event) {
    if (parentWidget())
        setGeometry(parentWidget()->rect());
    raise();
    cancelHold();
    if (m_clockLabel)
        m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    if (m_clockTimer)
        m_clockTimer->start();
    if (m_dimBottomBacklight && !m_backlightDimmed) {
        const int cur = readBottomBacklight();
        if (cur > 0) {
            if (cur > 30)
                m_savedBottomBacklight = cur;
            else if (m_savedBottomBacklight <= 30)
                m_savedBottomBacklight = 255;
            m_backlightDimmed = true;
            acquireBottomBacklightDim(1);
        }
    }
    QWidget::showEvent(event);
}

void CinemaDimOverlay::hideEvent(QHideEvent *event) {
    cancelHold();
    if (m_clockTimer)
        m_clockTimer->stop();
    restoreBacklightIfDimmed();
    QWidget::hideEvent(event);
}

void CinemaDimOverlay::mousePressEvent(QMouseEvent *event) {
    event->accept();
    if (!m_holdToUnlock) {
        Q_EMIT wakeRequested();
        return;
    }
    m_holding = true;
    m_holdStartMs = QDateTime::currentMSecsSinceEpoch();
    if (m_unlockBar) {
        m_unlockBar->setValue(0);
        m_unlockBar->show();
    }
    if (m_holdTimer)
        m_holdTimer->start();
}

void CinemaDimOverlay::mouseReleaseEvent(QMouseEvent *event) {
    event->accept();
    if (m_holding)
        cancelHold();
}

void CinemaDimOverlay::keyPressEvent(QKeyEvent *event) {
    event->accept();
    cancelHold();
    Q_EMIT wakeRequested();
}

QString formatDuration(double seconds) {
    if (seconds < 0.0)
        seconds = 0.0;
    const qint64 total = static_cast<qint64>(seconds + 0.5);
    const qint64 h = total / 3600;
    const qint64 m = (total % 3600) / 60;
    const qint64 s = total % 60;
    if (h > 0) {
        return QStringLiteral("%1:%2:%3")
            .arg(h)
            .arg(m, 2, 10, QLatin1Char('0'))
            .arg(s, 2, 10, QLatin1Char('0'));
    }
    return QStringLiteral("%1:%2")
        .arg(m, 2, 10, QLatin1Char('0'))
        .arg(s, 2, 10, QLatin1Char('0'));
}

namespace {

void configureTunedTouchScroller(QWidget *viewport) {
    if (!viewport)
        return;
    QScroller::grabGesture(viewport, QScroller::LeftMouseButtonGesture);
    QScroller *scroller = QScroller::scroller(viewport);
    if (!scroller)
        return;
    QScrollerProperties props = scroller->scrollerProperties();
    props.setScrollMetric(QScrollerProperties::DragStartDistance, 0.002);
    props.setScrollMetric(QScrollerProperties::MousePressEventDelay, 0.15);
    props.setScrollMetric(QScrollerProperties::AxisLockThreshold, 0.85);
    props.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy,
                          QVariant::fromValue(QScrollerProperties::OvershootAlwaysOff));
    props.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy,
                          QVariant::fromValue(QScrollerProperties::OvershootAlwaysOff));
    props.setScrollMetric(QScrollerProperties::OvershootDragDistanceFactor, 0.0);
    props.setScrollMetric(QScrollerProperties::OvershootScrollDistanceFactor, 0.0);
    props.setScrollMetric(QScrollerProperties::DecelerationFactor, 0.22);
    props.setScrollMetric(QScrollerProperties::MaximumVelocity, 0.85);
    props.setScrollMetric(QScrollerProperties::FrameRate,
                          QVariant::fromValue(QScrollerProperties::Fps60));
    scroller->setScrollerProperties(props);
}

class SharedTouchScrollBarFilter final : public QObject {
public:
    explicit SharedTouchScrollBarFilter(QScrollBar *bar, QWidget *viewport = nullptr)
        : QObject(bar), m_bar(bar), m_viewport(viewport) {}

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched != m_bar || !m_bar || m_bar->maximum() <= m_bar->minimum())
            return QObject::eventFilter(watched, event);

        auto valueFromY = [this](double y) -> int {
            const int h = std::max(1, m_bar->height());
            const int pad = 18;
            const double span = std::max(1.0, static_cast<double>(h - pad * 2));
            const double ratio = std::clamp((y - pad) / span, 0.0, 1.0);
            return m_bar->minimum() +
                   static_cast<int>(std::lround(ratio * (m_bar->maximum() - m_bar->minimum())));
        };

        auto beginScrub = [this, &valueFromY](double y) {
            if (m_viewport) {
                if (QScroller *sc = QScroller::scroller(m_viewport))
                    sc->stop();
            }
            const int val = valueFromY(y);
            m_scrubbing = true;
            m_bar->setSliderDown(true);
            Q_EMIT m_bar->sliderPressed();
            m_bar->setValue(val);
            Q_EMIT m_bar->sliderMoved(val);
        };

        auto moveScrub = [this, &valueFromY](double y) {
            const int val = valueFromY(y);
            m_bar->setValue(val);
            Q_EMIT m_bar->sliderMoved(val);
        };

        auto endScrub = [this, &valueFromY](double y, bool updateVal) {
            if (updateVal)
                m_bar->setValue(valueFromY(y));
            m_scrubbing = false;
            m_bar->setSliderDown(false);
            Q_EMIT m_bar->sliderReleased();
        };

        // Rely on Qt Wayland's synthesized mouse events (matching TouchSlider and
        // QScroller::LeftMouseButtonGesture) instead of WA_AcceptTouchEvents, which
        // interferes with sibling viewport touch scrolling on Qt6 Wayland.
        switch (event->type()) {
        case QEvent::MouseButtonPress: {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton) {
                beginScrub(me->position().y());
                return true;
            }
            break;
        }
        case QEvent::MouseMove: {
            auto *me = static_cast<QMouseEvent *>(event);
            if (m_scrubbing && (me->buttons() & Qt::LeftButton)) {
                moveScrub(me->position().y());
                return true;
            }
            break;
        }
        case QEvent::MouseButtonRelease: {
            auto *me = static_cast<QMouseEvent *>(event);
            if (m_scrubbing && me->button() == Qt::LeftButton) {
                endScrub(me->position().y(), true);
                return true;
            }
            break;
        }
        default:
            break;
        }
        return QObject::eventFilter(watched, event);
    }

private:
    QScrollBar *m_bar = nullptr;
    QWidget *m_viewport = nullptr;
    bool m_scrubbing = false;
};

} // namespace

DuoAlphabetOverlay::DuoAlphabetOverlay(QWidget *parent, const QColor &accentColor)
    : QWidget(parent), m_accent(accentColor) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setFixedSize(96, 98);
    hide();

    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    m_hideTimer->setInterval(1000);

    m_fadeAnim = new QPropertyAnimation(this, "overlayOpacity", this);
    m_fadeAnim->setDuration(220);
    m_fadeAnim->setEasingCurve(QEasingCurve::OutCubic);
    connect(m_fadeAnim, &QPropertyAnimation::finished, this, [this]() {
        if (m_opacity <= 0.01)
            hide();
    });
    connect(m_hideTimer, &QTimer::timeout, this, [this]() {
        m_fadeAnim->stop();
        m_fadeAnim->setStartValue(m_opacity);
        m_fadeAnim->setEndValue(0.0);
        m_fadeAnim->start();
    });
}

void DuoAlphabetOverlay::setAccentColor(const QColor &accentColor) {
    m_accent = accentColor;
    update();
}

void DuoAlphabetOverlay::setOverlayOpacity(qreal opacity) {
    m_opacity = std::clamp(opacity, 0.0, 1.0);
    update();
}

void DuoAlphabetOverlay::showLetter(const QString &letter,
                                    const QString &posText,
                                    double scrollRatio,
                                    bool hapticOnChange,
                                    bool keepVisible) {
    if (letter.isEmpty() || !parentWidget())
        return;
    const bool changed = (letter != m_letter);
    m_letter = letter;
    m_posText = posText;

    const int targetW = (m_letter.size() <= 2)
                            ? 96
                            : std::clamp(static_cast<int>(m_letter.size()) * 16 + 44, 132, 200);
    if (width() != targetW || height() != 98)
        setFixedSize(targetW, 98);

    const QWidget *pw = parentWidget();
    int sbW = 0;
    if (auto *area = qobject_cast<const QAbstractScrollArea *>(pw)) {
        if (const QScrollBar *vsb = area->verticalScrollBar(); vsb && vsb->isVisible())
            sbW = vsb->width() + 6;
    }
    const int marginX = 36;
    const int marginY = 12;
    const int x = std::max(14, pw->width() - sbW - width() - marginX);
    const int usableH = std::max(0, pw->height() - height() - marginY * 2);
    const int y = marginY + static_cast<int>(std::lround(std::clamp(scrollRatio, 0.0, 1.0) * usableH));
    move(x, y);

    m_fadeAnim->stop();
    m_opacity = 1.0;
    if (!isVisible())
        show();
    raise();
    update();
    if (changed && hapticOnChange)
        DuoHaptics::instance().playTick();
    if (keepVisible)
        m_hideTimer->stop();
    else
        m_hideTimer->start();
}

void DuoAlphabetOverlay::scheduleHide() {
    if (isVisible() && m_hideTimer)
        m_hideTimer->start();
}

void DuoAlphabetOverlay::hideImmediate() {
    if (m_hideTimer)
        m_hideTimer->stop();
    if (m_fadeAnim)
        m_fadeAnim->stop();
    m_opacity = 0.0;
    m_letter.clear();
    hide();
}

void DuoAlphabetOverlay::paintEvent(QPaintEvent *) {
    if (m_opacity <= 0.01 || m_letter.isEmpty())
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setOpacity(m_opacity);

    const QRectF card(2.0, 2.0, width() - 4.0, height() - 4.0);
    QPainterPath path;
    path.addRoundedRect(card, 18.0, 18.0);

    p.fillPath(path, QColor(8, 12, 22, 240));
    QColor ring = m_accent;
    ring.setAlpha(240);
    p.setPen(QPen(ring, 2.5));
    p.drawPath(path);

    QFont lf = font();
    const int nChars = m_letter.size();
    lf.setPixelSize(nChars <= 2 ? 42 : (nChars <= 6 ? 28 : (nChars <= 9 ? 23 : 19)));
    lf.setBold(true);
    p.setFont(lf);
    p.setPen(QColor(248, 250, 252));
    p.drawText(QRectF(8.0, 8.0, width() - 16.0, 58.0), Qt::AlignCenter, m_letter);

    if (!m_posText.isEmpty()) {
        QFont pf = font();
        pf.setPixelSize(12);
        pf.setBold(true);
        p.setFont(pf);
        p.setPen(QColor(148, 163, 184));
        p.drawText(QRectF(8.0, 66.0, width() - 16.0, 22.0), Qt::AlignCenter, m_posText);
    }
}

DuoScrubOverlay::DuoScrubOverlay(QWidget *parent, const QColor &accentColor)
    : QWidget(parent), m_accent(accentColor) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    setFixedSize(410, 82);
    if (parent)
        parent->installEventFilter(this);
    hide();
}

void DuoScrubOverlay::setAccentColor(const QColor &accentColor) {
    m_accent = accentColor;
    update();
}

void DuoScrubOverlay::showTime(double targetSec, double curSec, double durSec) {
    const double t = std::max(0.0, targetSec);
    const double c = std::max(0.0, curSec);
    const double d = std::max(0.0, durSec);
    const double delta = t - c;
    m_deltaPositive = (delta >= 0.0);
    m_mainText = formatDuration(t);
    m_deltaText = QStringLiteral("(%1%2)").arg(m_deltaPositive ? QStringLiteral("+") : QStringLiteral("-"),
                                               formatDuration(std::abs(delta)));
    m_subText = (d > 0.0) ? QStringLiteral("/ %1").arg(formatDuration(d)) : QString();
    m_ratio = (d > 0.0) ? std::clamp(t / d, 0.0, 1.0) : 0.0;
    setProperty("scrubText", QStringLiteral("%1 %2 %3").arg(m_mainText, m_deltaText, m_subText).trimmed());
    show();
    reposition();
    update();
}

void DuoScrubOverlay::showLabel(const QString &mainText, const QString &subText, double ratio01) {
    m_mainText = mainText;
    m_deltaText.clear();
    m_subText = subText;
    m_ratio = std::clamp(ratio01, 0.0, 1.0);
    setProperty("scrubText", QStringLiteral("%1 %2").arg(m_mainText, m_subText).trimmed());
    show();
    reposition();
    update();
}

void DuoScrubOverlay::hideOverlay() {
    hide();
}

void DuoScrubOverlay::reposition() {
    if (!parentWidget() || !isVisible())
        return;
    const int pw = std::max(1, parentWidget()->width());
    const int ph = std::max(1, parentWidget()->height());
    const int x = std::max(16, (pw - width()) / 2);
    const int y = std::max(24, ph - height() - 68);
    move(x, y);
    raise();
}

bool DuoScrubOverlay::eventFilter(QObject *watched, QEvent *event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible())
        reposition();
    return QWidget::eventFilter(watched, event);
}

void DuoScrubOverlay::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF pill = QRectF(rect()).adjusted(2.0, 2.0, -2.0, -2.0);
    p.setBrush(QColor(8, 12, 22, 226));
    QColor rim = m_accent;
    rim.setAlpha(205);
    p.setPen(QPen(rim, 1.8));
    p.drawRoundedRect(pill, 18.0, 18.0);

    QFont mainFont = font();
    mainFont.setPixelSize(22);
    mainFont.setWeight(QFont::Bold);
    QFontMetrics mainFm(mainFont);

    QFont subFont = font();
    subFont.setPixelSize(15);
    subFont.setWeight(QFont::DemiBold);
    QFontMetrics subFm(subFont);

    if (!m_deltaText.isEmpty()) {
        const int gap = 10;
        const int wMain = mainFm.horizontalAdvance(m_mainText);
        const int wDelta = subFm.horizontalAdvance(m_deltaText);
        const int wSub = m_subText.isEmpty() ? 0 : subFm.horizontalAdvance(m_subText);
        const int totalW = wMain + gap + wDelta + (wSub > 0 ? (gap + wSub) : 0);
        int x = std::max(16, (width() - totalW) / 2);

        p.setFont(mainFont);
        p.setPen(QColor(248, 250, 252));
        p.drawText(QRectF(x, 12.0, wMain + 4, 32.0), Qt::AlignLeft | Qt::AlignVCenter, m_mainText);
        x += wMain + gap;

        p.setFont(subFont);
        p.setPen(m_deltaPositive ? m_accent : QColor(251, 191, 36));
        p.drawText(QRectF(x, 15.0, wDelta + 4, 28.0), Qt::AlignLeft | Qt::AlignVCenter, m_deltaText);
        x += wDelta + gap;

        if (!m_subText.isEmpty()) {
            p.setPen(QColor(148, 163, 184));
            p.drawText(QRectF(x, 15.0, wSub + 4, 28.0), Qt::AlignLeft | Qt::AlignVCenter, m_subText);
        }
    } else {
        const QString elidedMain = mainFm.elidedText(m_mainText, Qt::ElideRight, width() - 40);
        p.setFont(mainFont);
        p.setPen(QColor(248, 250, 252));
        p.drawText(QRectF(18.0, 9.0, width() - 36.0, 28.0), Qt::AlignCenter, elidedMain);

        if (!m_subText.isEmpty()) {
            const QString elidedSub = subFm.elidedText(m_subText, Qt::ElideRight, width() - 40);
            p.setFont(subFont);
            p.setPen(QColor(148, 163, 184));
            p.drawText(QRectF(18.0, 35.0, width() - 36.0, 20.0), Qt::AlignCenter, elidedSub);
        }
    }

    const QRectF track(22.0, 60.0, width() - 44.0, 7.0);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(255, 255, 255, 36));
    p.drawRoundedRect(track, 3.5, 3.5);

    if (m_ratio > 0.0) {
        const qreal fillW = std::max(7.0, track.width() * m_ratio);
        const QRectF fill(track.left(), track.top(), fillW, track.height());
        QLinearGradient grad(fill.left(), 0, fill.right(), 0);
        grad.setColorAt(0.0, m_accent.darker(115));
        grad.setColorAt(1.0, m_accent.lighter(125));
        p.setBrush(grad);
        p.drawRoundedRect(fill, 3.5, 3.5);
    }
}

DuoToastPill::DuoToastPill(QWidget *parent, const QColor &accentColor)
    : QWidget(parent), m_accent(accentColor) {
    setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setAttribute(Qt::WA_NoSystemBackground, true);
    m_hideTimer = new QTimer(this);
    m_hideTimer->setSingleShot(true);
    connect(m_hideTimer, &QTimer::timeout, this, &QWidget::hide);
    if (parent)
        parent->installEventFilter(this);
    hide();
}

void DuoToastPill::setAccentColor(const QColor &accentColor) {
    m_accent = accentColor;
    update();
}

void DuoToastPill::showToast(const QString &text, int durationMs) {
    if (text.isEmpty() || !parentWidget())
        return;
    m_text = text;
    QFont f = font();
    f.setPixelSize(15);
    f.setWeight(QFont::Bold);
    QFontMetrics fm(f);
    const int w = std::clamp(fm.horizontalAdvance(m_text) + 42, 180, std::max(260, parentWidget()->width() - 68));
    setFixedSize(w, 46);
    setProperty("toastText", m_text);
    show();
    reposition();
    update();
    if (m_hideTimer)
        m_hideTimer->start(std::max(800, durationMs));
}

void DuoToastPill::hideImmediate() {
    if (m_hideTimer)
        m_hideTimer->stop();
    hide();
}

void DuoToastPill::reposition() {
    if (!parentWidget() || !isVisible())
        return;
    const int pw = std::max(1, parentWidget()->width());
    const int ph = std::max(1, parentWidget()->height());
    move(std::max(16, pw - width() - 32), std::max(20, ph - height() - 32));
    raise();
}

bool DuoToastPill::eventFilter(QObject *watched, QEvent *event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible())
        reposition();
    return QWidget::eventFilter(watched, event);
}

void DuoToastPill::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF pill = QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5);
    p.setBrush(QColor(8, 12, 22, 232));
    QColor rim = m_accent;
    rim.setAlpha(215);
    p.setPen(QPen(rim, 1.8));
    p.drawRoundedRect(pill, 14.0, 14.0);

    QFont f = font();
    f.setPixelSize(15);
    f.setWeight(QFont::Bold);
    p.setFont(f);
    p.setPen(QColor(248, 250, 252));
    p.drawText(rect().adjusted(16, 0, -16, 0), Qt::AlignCenter, m_text);
}

DuoNextUpCard::DuoNextUpCard(QWidget *parent, const QColor &accentColor)
    : QFrame(parent), m_accent(accentColor) {
    setObjectName(QStringLiteral("DuoNextUpCard"));
    setFixedWidth(430);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(18, 14, 18, 14);
    lay->setSpacing(8);

    m_countdownLabel = new QLabel(QStringLiteral("NEXT UP · 5s"), this);
    m_titleLabel = new QLabel(QStringLiteral("Up Next"), this);
    m_titleLabel->setWordWrap(true);
    m_titleLabel->setStyleSheet(QStringLiteral(
        "font-size: 17px; font-weight: 800; color: #F8FAFC; background: transparent;"));

    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 50);
    m_progressBar->setValue(50);
    m_progressBar->setTextVisible(false);
    m_progressBar->setFixedHeight(6);

    auto *btns = new QHBoxLayout();
    btns->setSpacing(10);
    m_playNowBtn = new QPushButton(QStringLiteral(" Play Now"), this);
    m_playNowBtn->setIcon(transportIcon(QStringLiteral("play"), 16, QColor(248, 250, 252)));
    m_playNowBtn->setIconSize(QSize(16, 16));
    m_playNowBtn->setMinimumHeight(44);
    connect(m_playNowBtn, &QPushButton::clicked, this, &DuoNextUpCard::playNowRequested);

    m_cancelBtn = new QPushButton(QStringLiteral("✕ Cancel"), this);
    m_cancelBtn->setMinimumHeight(44);
    m_cancelBtn->setStyleSheet(QStringLiteral(
        "QPushButton { background-color: #161C2A; border: 1px solid #334155; border-radius: 10px;"
        "  color: #E2E8F0; font-size: 15px; font-weight: 700; padding: 6px 14px; }"
        "QPushButton:hover { background-color: #232D42; }"));
    connect(m_cancelBtn, &QPushButton::clicked, this, &DuoNextUpCard::cancelRequested);

    btns->addWidget(m_playNowBtn, 1);
    btns->addWidget(m_cancelBtn);
    lay->addWidget(m_countdownLabel);
    lay->addWidget(m_titleLabel);
    lay->addWidget(m_progressBar);
    lay->addLayout(btns);

    setAccentColor(accentColor);
    if (parent)
        parent->installEventFilter(this);
    hide();
}

void DuoNextUpCard::setAccentColor(const QColor &accentColor) {
    m_accent = accentColor;
    const QString hex = m_accent.name();
    const QString darkHex = m_accent.darker(145).name();
    setStyleSheet(QStringLiteral(
        "QFrame#DuoNextUpCard {"
        "  background-color: rgba(8, 12, 22, 238);"
        "  border: 2px solid %1;"
        "  border-radius: 16px;"
        "}").arg(hex));
    if (m_countdownLabel) {
        m_countdownLabel->setStyleSheet(QStringLiteral(
            "font-size: 13px; font-weight: 800; letter-spacing: 1px; color: %1; background: transparent;").arg(hex));
    }
    if (m_progressBar) {
        m_progressBar->setStyleSheet(QStringLiteral(
            "QProgressBar { background-color: rgba(255,255,255,34); border: none; border-radius: 3px; }"
            "QProgressBar::chunk { background-color: %1; border-radius: 3px; }").arg(hex));
    }
    if (m_playNowBtn) {
        m_playNowBtn->setStyleSheet(QStringLiteral(
            "QPushButton { background-color: %1; border: 1px solid %2; border-radius: 10px;"
            "  color: #FFFFFF; font-size: 15px; font-weight: 800; padding: 6px 16px; }"
            "QPushButton:hover { background-color: %2; }").arg(darkHex, hex));
    }
}

void DuoNextUpCard::showCountdown(const QString &title, int secondsRemaining, int totalSeconds) {
    const int rem = std::max(0, secondsRemaining);
    const int tot = std::max(1, totalSeconds);
    if (m_countdownLabel)
        m_countdownLabel->setText(QStringLiteral("NEXT UP · %1s").arg(rem));
    if (m_titleLabel)
        m_titleLabel->setText(title.isEmpty() ? QStringLiteral("Up Next") : title);
    if (m_progressBar) {
        m_progressBar->setRange(0, tot * 10);
        m_progressBar->setValue(std::clamp(rem * 10, 0, tot * 10));
    }
    show();
    reposition();
}

void DuoNextUpCard::hideCard() {
    hide();
}

void DuoNextUpCard::reposition() {
    if (!parentWidget() || !isVisible())
        return;
    adjustSize();
    const int pw = std::max(1, parentWidget()->width());
    const int ph = std::max(1, parentWidget()->height());
    move(std::max(16, pw - width() - 34), std::max(24, ph - height() - 34));
    raise();
}

bool DuoNextUpCard::eventFilter(QObject *watched, QEvent *event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize && isVisible())
        reposition();
    return QFrame::eventFilter(watched, event);
}

QProgressBar *createLoadingBar(QWidget *parent) {
    auto *bar = new QProgressBar(parent);
    bar->setObjectName(QStringLiteral("DuoLoadingBar"));
    bar->setRange(0, 0);
    bar->setTextVisible(false);
    bar->setFixedHeight(4);
    bar->hide();
    return bar;
}

QIcon transportIcon(const QString &kind, int sizePx, const QColor &color) {
    const int px = std::max(16, sizePx * 2);
    QPixmap pm(px, px);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(color);

    const qreal s = static_cast<qreal>(px);
    if (kind == QLatin1String("play")) {
        const qreal cx = s * 0.54;
        const qreal cy = s * 0.50;
        const qreal halfH = s * 0.34;
        const qreal halfW = s * 0.30;
        QPainterPath tri;
        tri.moveTo(cx - halfW, cy - halfH);
        tri.lineTo(cx + halfW, cy);
        tri.lineTo(cx - halfW, cy + halfH);
        tri.closeSubpath();
        p.drawPath(tri);
    } else if (kind == QLatin1String("pause")) {
        const qreal barW = s * 0.19;
        const qreal barH = s * 0.64;
        const qreal gap = s * 0.16;
        const qreal top = (s - barH) * 0.5;
        const qreal left1 = (s - (barW * 2.0 + gap)) * 0.5;
        const qreal left2 = left1 + barW + gap;
        p.drawRoundedRect(QRectF(left1, top, barW, barH), barW * 0.32, barW * 0.32);
        p.drawRoundedRect(QRectF(left2, top, barW, barH), barW * 0.32, barW * 0.32);
    } else if (kind == QLatin1String("stop")) {
        const qreal box = s * 0.56;
        const qreal off = (s - box) * 0.5;
        p.drawRoundedRect(QRectF(off, off, box, box), box * 0.18, box * 0.18);
    }
    p.end();
    pm.setDevicePixelRatio(2.0);
    return QIcon(pm);
}

QString sortLetterForTitle(const QString &title) {
    QString s = title.section(QLatin1Char('\n'), 0, 0).trimmed();
    if (s.isEmpty())
        return QStringLiteral("#");
    static const QStringList kArticles = {QStringLiteral("the "), QStringLiteral("an "), QStringLiteral("a ")};
    const QString lower = s.toLower();
    for (const QString &art : kArticles) {
        if (lower.startsWith(art) && s.size() > art.size()) {
            s = s.mid(art.size()).trimmed();
            break;
        }
    }
    for (const QChar &ch : s) {
        if (ch.isLetter())
            return QString(ch.toUpper());
        if (ch.isDigit())
            return QStringLiteral("#");
    }
    return QStringLiteral("#");
}

QString fuzzyChapterJumpLabel(const QString &title, int rowIndex) {
    const QString line = title.section(QLatin1Char('\n'), 0, 0).trimmed();
    if (line.isEmpty())
        return QStringLiteral("#%1").arg(rowIndex + 1);

    // 1. Book/Volume + Chapter/Part/Episode (e.g. "Book 12 - Chapter 4", "Vol. 3 Ch 18")
    static const QRegularExpression reBookCh(
        QStringLiteral(R"(\b(book|bk|vol|volume)\s*\.?\s*(\d+)\b.*?\b(?:chapter|chap|ch|episode|ep|part|pt)\s*\.?\s*#?\s*(\d+(?:\.\d+)?))"),
        QRegularExpression::CaseInsensitiveOption);
    if (const auto m = reBookCh.match(line); m.hasMatch()) {
        const QString kind = m.captured(1).toLower();
        const QString prefix = kind.startsWith(QLatin1Char('v')) ? QStringLiteral("V") : QStringLiteral("B");
        return QStringLiteral("%1%2 · C%3").arg(prefix, m.captured(2), m.captured(3));
    }

    // 2. Standalone Chapter / Episode / Act / Part number (e.g. "Chapter 420: Title", "Ch. 12.5")
    static const QRegularExpression reCh(
        QStringLiteral(R"(\b(chapter|chap|ch|episode|ep|act|part|pt)\s*\.?\s*#?\s*(\d+(?:\.\d+)?))"),
        QRegularExpression::CaseInsensitiveOption);
    if (const auto m = reCh.match(line); m.hasMatch()) {
        const QString kind = m.captured(1).toLower();
        const QString tag = (kind == QLatin1String("part") || kind == QLatin1String("pt"))
                                ? QStringLiteral("Pt")
                                : (kind == QLatin1String("act") ? QStringLiteral("Act") : QStringLiteral("Ch"));
        return QStringLiteral("%1 %2").arg(tag, m.captured(2));
    }

    // 3. CJK chapter markers (e.g. "第123章", "第45話")
    static const QRegularExpression reCjk(QStringLiteral(R"(第\s*(\d+)\s*[章話回節])"));
    if (const auto m = reCjk.match(line); m.hasMatch())
        return QStringLiteral("Ch %1").arg(m.captured(1));

    // 4. Special named sections (Prologue, Epilogue, Interlude, Extra, Side Story, Bonus)
    static const QRegularExpression reExtra(
        QStringLiteral(R"(\b(extra|side\s*story|bonus|omake|special)\s*#?\s*(\d+(?:\.\d+)?)?)"),
        QRegularExpression::CaseInsensitiveOption);
    if (const auto m = reExtra.match(line); m.hasMatch()) {
        const QString num = m.captured(2);
        return num.isEmpty() ? QStringLiteral("Extra") : QStringLiteral("Ext %1").arg(num);
    }
    const QString lower = line.toLower();
    if (lower.contains(QLatin1String("prologue")))
        return QStringLiteral("Prol");
    if (lower.contains(QLatin1String("epilogue")))
        return QStringLiteral("Epil");
    if (lower.contains(QLatin1String("interlude")))
        return QStringLiteral("Intr");
    if (lower.contains(QLatin1String("afterword")))
        return QStringLiteral("Aftw");

    // 5. Leading number (e.g. "104 - Awakening", "042: Title", "#42")
    static const QRegularExpression reLead(QStringLiteral(R"(^\s*#?0*(\d+(?:\.\d+)?)\b)"));
    if (const auto m = reLead.match(line); m.hasMatch())
        return QStringLiteral("Ch %1").arg(m.captured(1));

    // 6. Fallback: 1-based list index
    return QStringLiteral("#%1").arg(rowIndex + 1);
}

DuoAlphabetOverlay *attachAlphabetFastScroll(
    QListWidget *list,
    const QColor &accentColor,
    int minItems,
    std::function<bool()> enabledPred,
    std::function<QString(const QString &, int, int)> labelFormatter) {
    if (!list)
        return nullptr;
    // Parent directly to list (NOT viewport()) so viewport()->scroll() never shifts or clips the badge
    auto *overlay = new DuoAlphabetOverlay(list, accentColor);
    if (QScrollBar *sb = list->verticalScrollBar()) {
        auto updateBadge = [list, sb, overlay, minItems,
                            pred = std::move(enabledPred),
                            fmt = std::move(labelFormatter)]() {
            if (pred && !pred()) {
                overlay->hideImmediate();
                return;
            }
            const int cnt = list->count();
            if (sb->maximum() <= 0 || cnt < std::min(minItems, 4)) {
                overlay->hideImmediate();
                return;
            }
            // Only show the jump badge while actively scrubbing the side scrollbar
            // (never during manual center-screen touch scrolling).
            if (!sb->isSliderDown())
                return;
            int row = -1;
            if (QListWidgetItem *topIt = list->itemAt(QPoint(24, 24))) {
                row = list->row(topIt);
            } else {
                const double r = static_cast<double>(sb->value()) / static_cast<double>(sb->maximum());
                row = std::clamp(static_cast<int>(std::lround(r * (cnt - 1))), 0, cnt - 1);
            }
            if (row < 0 || row >= cnt)
                return;
            QListWidgetItem *it = list->item(row);
            if (!it)
                return;
            const double ratio = static_cast<double>(sb->value()) / static_cast<double>(sb->maximum());
            const QString badge = fmt ? fmt(it->text(), row, cnt) : sortLetterForTitle(it->text());
            const int pct = std::clamp(static_cast<int>(std::lround(ratio * 100.0)), 0, 100);
            const QString posText = (badge.size() > 2)
                                        ? QStringLiteral("%1 / %2 · %3%").arg(row + 1).arg(cnt).arg(pct)
                                        : QStringLiteral("%1 / %2").arg(row + 1).arg(cnt);
            overlay->showLetter(badge,
                                posText,
                                ratio,
                                true,
                                sb->isSliderDown());
        };
        QObject::connect(sb, &QScrollBar::sliderPressed, overlay, updateBadge);
        QObject::connect(sb, &QScrollBar::sliderMoved, overlay, updateBadge);
        QObject::connect(sb, &QScrollBar::sliderReleased, overlay, [overlay]() {
            overlay->scheduleHide();
        });
    }
    return overlay;
}

void enableTouchScroll(QAbstractItemView *view) {
    if (!view)
        return;
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setAutoScroll(false);
    view->setDragEnabled(false);
    view->setTextElideMode(Qt::ElideRight);
    if (QScrollBar *vsb = view->verticalScrollBar()) {
        vsb->setSingleStep(28);
        vsb->installEventFilter(new SharedTouchScrollBarFilter(vsb, view->viewport()));
    }
    configureTunedTouchScroller(view->viewport());
}

void enableTouchScroll(QScrollArea *area) {
    if (!area)
        return;
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if (QScrollBar *vsb = area->verticalScrollBar()) {
        vsb->setSingleStep(28);
        vsb->installEventFilter(new SharedTouchScrollBarFilter(vsb, area->viewport()));
    }
    configureTunedTouchScroller(area->viewport());
}

void enableHorizontalTouchScroll(QScrollArea *area) {
    if (!area)
        return;
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    configureTunedTouchScroller(area->viewport());
}

void enableTouchCombo(QComboBox *cb) {
    if (!cb || !cb->view())
        return;
    cb->view()->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    cb->view()->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    cb->view()->setAutoScroll(false);
    cb->view()->setDragEnabled(false);
    cb->view()->setTextElideMode(Qt::ElideRight);
    if (QScrollBar *vsb = cb->view()->verticalScrollBar())
        vsb->setSingleStep(28);
    configureTunedTouchScroller(cb->view()->viewport());
}

ScopedFastQtPlatformTheme::ScopedFastQtPlatformTheme() {
    hadDesktop = qEnvironmentVariableIsSet("XDG_CURRENT_DESKTOP");
    hadKde = qEnvironmentVariableIsSet("KDE_FULL_SESSION");
    if (hadDesktop)
        savedDesktop = qgetenv("XDG_CURRENT_DESKTOP");
    if (hadKde)
        savedKde = qgetenv("KDE_FULL_SESSION");
    qputenv("QT_QPA_PLATFORMTHEME", "generic");
    qunsetenv("XDG_CURRENT_DESKTOP");
    qunsetenv("KDE_FULL_SESSION");
}

ScopedFastQtPlatformTheme::~ScopedFastQtPlatformTheme() {
    restoreAfterQAppInit();
}

void ScopedFastQtPlatformTheme::restoreAfterQAppInit() {
    if (restored)
        return;
    restored = true;
    if (hadDesktop)
        qputenv("XDG_CURRENT_DESKTOP", savedDesktop);
    if (hadKde)
        qputenv("KDE_FULL_SESSION", savedKde);
}

QString readVmRssKb() {
    QFile f(QStringLiteral("/proc/self/status"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return QStringLiteral("unknown");
    const QString text = QString::fromUtf8(f.readAll());
    for (const QString &line : text.split(u'\n')) {
        if (line.startsWith(QLatin1String("VmRSS:")))
            return line.mid(6).trimmed();
    }
    return QStringLiteral("unknown");
}

void scheduleBenchStartupExit(QApplication &app, const QElapsedTimer &timer) {
    const qint64 elapsedRef = timer.elapsed();
    QTimer::singleShot(0, &app, [&app, startTimer = timer, elapsedRef]() {
        Q_UNUSED(elapsedRef);
        const qint64 ms = startTimer.elapsed();
        const QString rss = readVmRssKb();
        std::printf("BENCH_STARTUP_MS=%lld\nBENCH_VMRSS=%s\n",
                    static_cast<long long>(ms), rss.toUtf8().constData());
        std::fflush(stdout);
        app.quit();
    });
}

} // namespace duoshared
