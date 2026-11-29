#include "duo_theme.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QDateTime>
#include <QEvent>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QProgressBar>
#include <QScrollArea>
#include <QScroller>
#include <QShowEvent>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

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
    QString scrollHandle;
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

    if (mode == ThemeMode::Amoled) {
        const QColor canvasCol(QStringLiteral("#000000"));
        return {
            /* canvas */ QStringLiteral("#000000"),
            /* cardBg */ QStringLiteral("#08080C"),
            /* inputBg */ QStringLiteral("#0B0B10"),
            /* buttonBg */ QStringLiteral("#111118"),
            /* buttonHover */ QStringLiteral("#1B1B26"),
            /* buttonPressed */ QStringLiteral("#252534"),
            /* disabledBg */ QStringLiteral("#09090D"),
            /* border */ QStringLiteral("#232332"),
            /* borderSoft */ QStringLiteral("#1A1A26"),
            /* text */ QStringLiteral("#DCE3EE"),
            /* secondaryText */ QStringLiteral("#8B95A7"),
            /* mutedText */ QStringLiteral("#566073"),
            /* accent */ accentHex,
            /* accentText */ QStringLiteral("#E2E8F0"),
            /* primaryBg */ primaryBgHex,
            /* primaryHover */ primaryHoverHex,
            /* primaryText */ QStringLiteral("#FFFFFF"),
            /* checkedBg */ blendHex(canvasCol, accentCol, 0.14),
            /* dangerBg */ QStringLiteral("#450A0A"),
            /* dangerBorder */ QStringLiteral("#DC2626"),
            /* dangerText */ QStringLiteral("#FECACA"),
            /* grooveBg */ QStringLiteral("#16161F"),
            /* handleBg */ QStringLiteral("#DCE3EE"),
            /* listBg */ QStringLiteral("#000000"),
            /* listItemHover */ QStringLiteral("#101018"),
            /* tabBg */ QStringLiteral("#0A0A0F"),
            /* tabSelectedBg */ blendHex(canvasCol, accentCol, 0.12),
            /* scrollHandle */ QStringLiteral("#2B2B3D"),
        };
    }

    const QColor canvasCol(QStringLiteral("#0D1117"));
    return {
        /* canvas */ QStringLiteral("#0D1117"),
        /* cardBg */ QStringLiteral("#121823"),
        /* inputBg */ QStringLiteral("#151C28"),
        /* buttonBg */ QStringLiteral("#1A2332"),
        /* buttonHover */ QStringLiteral("#222E42"),
        /* buttonPressed */ QStringLiteral("#2A3952"),
        /* disabledBg */ QStringLiteral("#121822"),
        /* border */ QStringLiteral("#2A364B"),
        /* borderSoft */ QStringLiteral("#222C3D"),
        /* text */ QStringLiteral("#F1F5F9"),
        /* secondaryText */ QStringLiteral("#94A3B8"),
        /* mutedText */ QStringLiteral("#64748B"),
        /* accent */ accentHex,
        /* accentText */ QStringLiteral("#E2E8F0"),
        /* primaryBg */ primaryBgHex,
        /* primaryHover */ primaryHoverHex,
        /* primaryText */ QStringLiteral("#FFFFFF"),
        /* checkedBg */ blendHex(canvasCol, accentCol, 0.20),
        /* dangerBg */ QStringLiteral("#7F1D1D"),
        /* dangerBorder */ QStringLiteral("#EF4444"),
        /* dangerText */ QStringLiteral("#FEE2E2"),
        /* grooveBg */ QStringLiteral("#1E293B"),
        /* handleBg */ QStringLiteral("#F8FAFC"),
        /* listBg */ QStringLiteral("#11161F"),
        /* listItemHover */ QStringLiteral("#182130"),
        /* tabBg */ QStringLiteral("#151C28"),
        /* tabSelectedBg */ blendHex(canvasCol, accentCol, 0.18),
        /* scrollHandle */ QStringLiteral("#334155"),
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
    }
    return appBrand(AppId::DuoFin);
}

ThemeMode parseThemeMode(const QString &value) {
    if (value.trimmed().compare(QLatin1String("midnight"), Qt::CaseInsensitive) == 0)
        return ThemeMode::Midnight;
    return ThemeMode::Amoled;
}

QString themeModeKey(ThemeMode mode) {
    return (mode == ThemeMode::Midnight) ? QStringLiteral("midnight") : QStringLiteral("amoled");
}

QString themeModeDisplayName(ThemeMode mode) {
    return (mode == ThemeMode::Midnight) ? QStringLiteral("Midnight Slate") : QStringLiteral("AMOLED Black");
}

QString duoAppStyleSheet(ThemeMode mode,
                         const QString &accentHex,
                         const QString &primaryBgHex,
                         const QString &primaryHoverHex) {
    const Palette p = makePalette(mode, accentHex, primaryBgHex, primaryHoverHex);

    QString qss = QStringLiteral(
        "QWidget { color: %1; font-size: 15px; }\n"
        "QWidget#DuoRoot, QWidget#PageContainer, QWidget#ScrollContent, QStackedWidget { background-color: %2; }\n"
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
        "QSlider { min-height: 40px; background: transparent; }\n"
        "QSlider::groove:horizontal { height: 14px; background: %7; border-radius: 7px; }\n"
        "QSlider::sub-page:horizontal { background: %6; border-radius: 7px; }\n"
        "QSlider::handle:horizontal { background: %8; border: 2px solid %6; width: 30px; height: 30px; margin: -8px 0; border-radius: 15px; }\n"
        "QTabWidget::pane { border: 1px solid %2; border-radius: 10px; background-color: %9; }\n"
        "QTabBar::tab { background-color: %10; border: 1px solid %2; min-width: 168px; min-height: 28px; padding: 6px 12px; border-top-left-radius: 8px; border-top-right-radius: 8px; margin-right: 4px; color: %11; font-size: 15px; font-weight: 700; }\n"
        "QTabBar::tab:selected { background-color: %12; color: %6; border-bottom: 2px solid %6; }\n"
        "QScrollArea { background-color: %9; border: none; }\n"
        "QScrollBar:vertical { background: %9; width: 10px; margin: 2px; border-radius: 5px; }\n"
        "QScrollBar::handle:vertical { background: %13; min-height: 36px; border-radius: 5px; }\n"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }\n"
        "QScrollBar:horizontal { background: %9; height: 8px; margin: 2px; border-radius: 4px; }\n"
        "QScrollBar::handle:horizontal { background: %13; min-width: 36px; border-radius: 4px; }\n"
        "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0px; }\n")
        .arg(p.listBg, p.borderSoft, p.listItemHover, p.checkedBg, p.text, p.accent,
             p.grooveBg, p.handleBg, p.canvas, p.tabBg, p.secondaryText, p.tabSelectedBg, p.scrollHandle);

    return qss;
}

QString duoAppStyleSheet(ThemeMode mode, AppId id) {
    const AppBrand b = appBrand(id);
    return duoAppStyleSheet(mode, b.accentHex, b.primaryBgHex, b.primaryHoverHex);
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

    auto *lay = new QVBoxLayout(this);
    lay->setAlignment(Qt::AlignCenter);
    lay->setSpacing(14);
    lay->setContentsMargins(60, 40, 60, 40);

    m_clockLabel = new QLabel(QStringLiteral("--:--"), this);
    m_clockLabel->setAlignment(Qt::AlignCenter);
    m_clockLabel->setStyleSheet(QStringLiteral("font-size: 52px; font-weight: 700; color: #364152; background: transparent;"));

    m_progressBar = new QProgressBar(this);
    m_progressBar->setRange(0, 1000);
    m_progressBar->setTextVisible(false);
    m_progressBar->setFixedSize(400, 8);
    m_progressBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: #10141C; border-radius: 4px; border: none; }"
        "QProgressBar::chunk { background-color: #1D4E6E; border-radius: 4px; }"));

    m_progressText = new QLabel(QStringLiteral("00:00 / 00:00"), this);
    m_progressText->setAlignment(Qt::AlignCenter);
    m_progressText->setStyleSheet(QStringLiteral("font-size: 16px; color: #364152; background: transparent;"));

    m_subTextLabel = new QLabel(this);
    m_subTextLabel->setAlignment(Qt::AlignCenter);
    m_subTextLabel->setStyleSheet(QStringLiteral("font-size: 14px; color: #2D3748; background: transparent;"));
    m_subTextLabel->hide();

    auto *hint = new QLabel(QStringLiteral("Tap anywhere to wake controls"), this);
    hint->setAlignment(Qt::AlignCenter);
    hint->setStyleSheet(QStringLiteral("font-size: 14px; color: #242C38; margin-top: 16px; background: transparent;"));

    lay->addWidget(m_clockLabel);
    lay->addWidget(m_progressBar, 0, Qt::AlignCenter);
    lay->addWidget(m_progressText);
    lay->addWidget(m_subTextLabel);
    lay->addWidget(hint);
    hide();
}

void CinemaDimOverlay::setAccentColor(const QString &accentHex) {
    if (!m_progressBar || accentHex.trimmed().isEmpty())
        return;
    const QColor dimCol(accentHex);
    const QColor blended(dimCol.red() / 2, dimCol.green() / 2, dimCol.blue() / 2);
    m_progressBar->setStyleSheet(QStringLiteral(
        "QProgressBar { background-color: #10141C; border-radius: 4px; border: none; }"
        "QProgressBar::chunk { background-color: %1; border-radius: 4px; }")
                                     .arg(blended.name(QColor::HexRgb)));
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
    if (m_clockLabel)
        m_clockLabel->setText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm")));
    if (m_clockTimer)
        m_clockTimer->start();
    QWidget::showEvent(event);
}

void CinemaDimOverlay::hideEvent(QHideEvent *event) {
    if (m_clockTimer)
        m_clockTimer->stop();
    QWidget::hideEvent(event);
}

void CinemaDimOverlay::mousePressEvent(QMouseEvent *event) {
    event->accept();
    Q_EMIT wakeRequested();
}

void CinemaDimOverlay::keyPressEvent(QKeyEvent *event) {
    event->accept();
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

void enableTouchScroll(QAbstractItemView *view) {
    if (!view)
        return;
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    QScroller::grabGesture(view->viewport(), QScroller::LeftMouseButtonGesture);
}

void enableTouchScroll(QScrollArea *area) {
    if (!area)
        return;
    QScroller::grabGesture(area->viewport(), QScroller::LeftMouseButtonGesture);
}

void enableHorizontalTouchScroll(QScrollArea *area) {
    if (!area)
        return;
    area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    area->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    QScroller::grabGesture(area->viewport(), QScroller::LeftMouseButtonGesture);
}

void enableTouchCombo(QComboBox *cb) {
    if (!cb || !cb->view())
        return;
    cb->view()->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    QScroller::grabGesture(cb->view()->viewport(), QScroller::LeftMouseButtonGesture);
}

} // namespace duoshared
