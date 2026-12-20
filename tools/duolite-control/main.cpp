// DuoLite Control — native C++20 / Qt6 settings hub for Retroid Pocket Duo Lite.

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusReply>
#include <QDBusVariant>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QLockFile>
#include <QMainWindow>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPair>
#include <QPointer>
#include <QProcess>
#include <QProxyStyle>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScrollArea>
#include <QScrollBar>
#include <QScroller>
#include <QScrollerProperties>
#include <QSet>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleOption>
#include <QStyleOptionSlider>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <functional>
#include <linux/input.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/utsname.h>
#include <thread>
#include <unistd.h>

namespace {

const QString kConfigJson = QStringLiteral("/etc/duo/controller.json");
const QString kScrollFile = QStringLiteral("/etc/duo/scroll-direction");
const QString kFanFile = QStringLiteral("/etc/duo/fan-profile");
const QString kMouseFile = QStringLiteral("/etc/duo/mouse-mode");
const QString kGamepadLayoutFile = QStringLiteral("/etc/duo/gamepad-layout");
const QString kGamemodeCtl = QStringLiteral("/usr/local/sbin/duo-gamemode-ctl");
const QString kMouseProfileRight = QStringLiteral("/etc/inputplumber/profiles/mouse-right.yaml");
const QString kChargeFile = QStringLiteral("/etc/duo/charge-limit");
const QString kBatDir = QStringLiteral("/sys/class/power_supply/battery");
const QString kSysSet = QStringLiteral("/usr/local/bin/duo-sys-set");
const QString kBottomBar = QStringLiteral("/usr/local/bin/duo-bottom-bar");

QString duoUserConfigDir() {
    return QDir::homePath() + QStringLiteral("/.config/duo");
}

QString duoStackConfigRoot() {
    const QString env = qEnvironmentVariable("XDG_CONFIG_HOME").trimmed();
    const QString base = env.isEmpty() ? (QDir::homePath() + QStringLiteral("/.config")) : env;
    const QString root = base + QStringLiteral("/duostack");
    QDir().mkpath(root);
    return root;
}

QJsonObject readJsonObjFile(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool writeJsonObjFile(const QString &path, const QJsonObject &obj, bool secret = false) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    const QByteArray data = QJsonDocument(obj).toJson(QJsonDocument::Indented);
    if (f.write(data) != data.size() || !f.commit())
        return false;
    if (secret)
        QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    return true;
}

QString duoLibraryRoot() {
    const QString env = qEnvironmentVariable("DUO_LIBRARY_DIR").trimmed();
    if (!env.isEmpty())
        return env;
    const QString custom = readJsonObjFile(duoStackConfigRoot() + QStringLiteral("/global.json"))
                               .value(QStringLiteral("libraryRoot")).toString().trimmed();
    return custom.isEmpty() ? (QDir::homePath() + QStringLiteral("/DuoLibrary")) : custom;
}

QString formatBytesHuman(qint64 bytes) {
    if (bytes < 1024)
        return QStringLiteral("%1 B").arg(bytes);
    const double kb = static_cast<double>(bytes) / 1024.0;
    if (kb < 1024.0)
        return QStringLiteral("%1 KB").arg(kb, 0, 'f', 1);
    const double mb = kb / 1024.0;
    if (mb < 1024.0)
        return QStringLiteral("%1 MB").arg(mb, 0, 'f', 1);
    return QStringLiteral("%1 GB").arg(mb / 1024.0, 0, 'f', 2);
}

QString readTrimmed(const QString &path, const QString &fallback = {}) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return fallback;
    return QString::fromUtf8(f.readAll()).trimmed();
}

bool writeTextFile(const QString &path, const QString &content) {
    QFileInfo fi(path);
    QDir().mkpath(fi.absolutePath());
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    f.write(content.toUtf8());
    return f.commit();
}

QString stripAnsi(const QString &text) {
    static const QRegularExpression re(QStringLiteral(R"(\x1b\[[0-9;?]*[a-zA-Z])"));
    QString out = text;
    out.remove(re);
    return out;
}

QString readMouseSpeed() {
    const QString text = readTrimmed(kMouseProfileRight);
    static const QRegularExpression re(QStringLiteral(R"(speed_pps:\s*(\d+))"));
    const auto m = re.match(text);
    return m.hasMatch() ? m.captured(1) : QStringLiteral("900");
}

QString readVmRssKb() {
    const QString status = readTrimmed(QStringLiteral("/proc/self/status"));
    for (const QString &line : status.split(u'\n')) {
        if (line.startsWith(QStringLiteral("VmRSS:")))
            return line.mid(6).trimmed();
    }
    return QStringLiteral("?");
}

struct ActionEntry {
    QString id;
    QString label;
};

const QVector<ActionEntry> kActions = {
    {QStringLiteral("none"), QStringLiteral("None")},
    {QStringLiteral("esc"), QStringLiteral("Escape — Back")},
    {QStringLiteral("enter"), QStringLiteral("Enter — Confirm")},
    {QStringLiteral("space"), QStringLiteral("Space — Press")},
    {QStringLiteral("tab"), QStringLiteral("Tab — Next")},
    {QStringLiteral("menu"), QStringLiteral("Menu")},
    {QStringLiteral("up"), QStringLiteral("Arrow up")},
    {QStringLiteral("down"), QStringLiteral("Arrow down")},
    {QStringLiteral("left"), QStringLiteral("Arrow left")},
    {QStringLiteral("right"), QStringLiteral("Arrow right")},
    {QStringLiteral("click"), QStringLiteral("Left click")},
    {QStringLiteral("right_click"), QStringLiteral("Right click")},
    {QStringLiteral("scroll_up"), QStringLiteral("Scroll up")},
    {QStringLiteral("scroll_down"), QStringLiteral("Scroll down")},
    {QStringLiteral("window_next"), QStringLiteral("Move window / toggle bottom screen")},
    {QStringLiteral("window_prev"), QStringLiteral("Move window back / toggle bottom screen")},
    {QStringLiteral("window_close"), QStringLiteral("Minimize / hold to close")},
};

const QVector<ActionEntry> kHomeActions = {
    {QStringLiteral("launcher"), QStringLiteral("Open app launcher")},
    {QStringLiteral("keyboard"), QStringLiteral("Toggle keyboard")},
    {QStringLiteral("none"), QStringLiteral("None")},
};

const QVector<ActionEntry> kButtons = {
    {QStringLiteral("dpad_up"), QStringLiteral("D-pad up")},
    {QStringLiteral("dpad_down"), QStringLiteral("D-pad down")},
    {QStringLiteral("dpad_left"), QStringLiteral("D-pad left")},
    {QStringLiteral("dpad_right"), QStringLiteral("D-pad right")},
    {QStringLiteral("a"), QStringLiteral("A (east)")},
    {QStringLiteral("b"), QStringLiteral("B (south)")},
    {QStringLiteral("x"), QStringLiteral("X (north)")},
    {QStringLiteral("y"), QStringLiteral("Y (west)")},
    {QStringLiteral("l1"), QStringLiteral("L1")},
    {QStringLiteral("r1"), QStringLiteral("R1")},
    {QStringLiteral("l2"), QStringLiteral("L2 (analog)")},
    {QStringLiteral("r2"), QStringLiteral("R2 (analog)")},
    {QStringLiteral("l3"), QStringLiteral("L3 (left stick click)")},
    {QStringLiteral("r3"), QStringLiteral("R3 (right stick click)")},
    {QStringLiteral("select"), QStringLiteral("Select")},
    {QStringLiteral("start"), QStringLiteral("Start")},
    {QStringLiteral("home"), QStringLiteral("Home button")},
};

const QMap<QString, QString> kDefaults = {
    {QStringLiteral("dpad_up"), QStringLiteral("up")},
    {QStringLiteral("dpad_down"), QStringLiteral("down")},
    {QStringLiteral("dpad_left"), QStringLiteral("left")},
    {QStringLiteral("dpad_right"), QStringLiteral("right")},
    {QStringLiteral("a"), QStringLiteral("enter")},
    {QStringLiteral("b"), QStringLiteral("esc")},
    {QStringLiteral("x"), QStringLiteral("space")},
    {QStringLiteral("y"), QStringLiteral("menu")},
    {QStringLiteral("l1"), QStringLiteral("click")},
    {QStringLiteral("r1"), QStringLiteral("right_click")},
    {QStringLiteral("l2"), QStringLiteral("scroll_up")},
    {QStringLiteral("r2"), QStringLiteral("scroll_down")},
    {QStringLiteral("l3"), QStringLiteral("none")},
    {QStringLiteral("r3"), QStringLiteral("none")},
    {QStringLiteral("select"), QStringLiteral("none")},
    {QStringLiteral("start"), QStringLiteral("none")},
    {QStringLiteral("home"), QStringLiteral("launcher")},
};

const QVector<ActionEntry> kWidgetCatalog = {
    {QStringLiteral("org.kde.plasma.kickoff"), QStringLiteral("App Launcher")},
    {QStringLiteral("org.kde.plasma.volume"), QStringLiteral("Audio Volume")},
    {QStringLiteral("org.kde.plasma.brightness"), QStringLiteral("Brightness")},
    {QStringLiteral("org.kde.plasma.networkmanagement"), QStringLiteral("Wi-Fi / Networks")},
    {QStringLiteral("org.kde.plasma.battery"), QStringLiteral("Battery & Power")},
    {QStringLiteral("org.kde.plasma.mediacontroller"), QStringLiteral("Media Player")},
    {QStringLiteral("org.kde.plasma.notifications"), QStringLiteral("Notifications")},
    {QStringLiteral("org.kde.plasma.clipboard"), QStringLiteral("Clipboard")},
    {QStringLiteral("org.kde.plasma.devicenotifier"), QStringLiteral("Disks & Devices")},
    {QStringLiteral("org.kde.plasma.digitalclock"), QStringLiteral("Clock")},
    {QStringLiteral("org.kde.plasma.lock_logout"), QStringLiteral("Lock / Logout")},
};

const QStringList kDefaultBarWidgets = {
    QStringLiteral("org.kde.plasma.kickoff"),
    QStringLiteral("org.kde.plasma.volume"),
    QStringLiteral("org.kde.plasma.brightness"),
    QStringLiteral("org.kde.plasma.networkmanagement"),
    QStringLiteral("org.kde.plasma.battery"),
    QStringLiteral("org.kde.plasma.mediacontroller"),
    QStringLiteral("org.kde.plasma.notifications"),
};

QString lookupActionLabel(const QString &button, const QString &action) {
    if (button != QStringLiteral("home") && action == QStringLiteral("window_close")) {
        const bool holdClose = readTrimmed(duoUserConfigDir() + QStringLiteral("/select-hold-close"), QStringLiteral("on"))
                                   .compare(QStringLiteral("off"), Qt::CaseInsensitive) != 0;
        return holdClose
                   ? QStringLiteral("Minimize / hold to close")
                   : QStringLiteral("Close window");
    }
    const auto &list = (button == QStringLiteral("home")) ? kHomeActions : kActions;
    for (const auto &entry : list) {
        if (entry.id == action)
            return entry.label;
    }
    return QStringLiteral("?");
}

QString padDevicePath() {
    QFile f(QStringLiteral("/proc/bus/input/devices"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    QString currentName;
    const QString text = QString::fromUtf8(f.readAll());
    for (const QString &rawLine : text.split(u'\n')) {
        const QString line = rawLine.trimmed();
        if (line.startsWith(QStringLiteral("N: Name="))) {
            currentName = line.section(u'=', 1).trimmed();
            if (currentName.startsWith(u'"') && currentName.endsWith(u'"') && currentName.size() >= 2)
                currentName = currentName.mid(1, currentName.size() - 2);
        } else if (line.startsWith(QStringLiteral("H: Handlers=")) &&
                   currentName == QStringLiteral("Retroid Pocket Duo Lite Gamepad")) {
            const QStringList handlers = line.section(u'=', 1).split(u' ', Qt::SkipEmptyParts);
            for (const QString &h : handlers) {
                if (h.startsWith(QStringLiteral("event")))
                    return QStringLiteral("/dev/input/") + h;
            }
        }
    }
    return {};
}

QString captureOneButton(int timeoutMs = 5000) {
    static const QMap<int, QString> kCaptureCodes = {
        {304, QStringLiteral("b")},
        {305, QStringLiteral("a")},
        {307, QStringLiteral("x")},
        {308, QStringLiteral("y")},
        {310, QStringLiteral("l1")},
        {311, QStringLiteral("r1")},
        {312, QStringLiteral("l2")},
        {313, QStringLiteral("r2")},
        {314, QStringLiteral("select")},
        {315, QStringLiteral("start")},
        {317, QStringLiteral("l3")},
        {318, QStringLiteral("r3")},
    };
    const QString dev = padDevicePath();
    if (dev.isEmpty())
        return {};
    const int fd = ::open(dev.toUtf8().constData(), O_RDONLY | O_NONBLOCK);
    if (fd < 0)
        return {};

    QElapsedTimer timer;
    timer.start();
    QString hit;
    while (timer.elapsed() < timeoutMs && hit.isEmpty()) {
        struct pollfd pfd{fd, POLLIN, 0};
        const int pr = ::poll(&pfd, 1, 200);
        if (pr <= 0)
            continue;
        struct input_event evs[32];
        const ssize_t n = ::read(fd, evs, sizeof(evs));
        if (n <= 0)
            break;
        const size_t count = static_cast<size_t>(n) / sizeof(struct input_event);
        for (size_t i = 0; i < count; ++i) {
            if (evs[i].type == EV_KEY && evs[i].value == 1 && kCaptureCodes.contains(evs[i].code)) {
                hit = kCaptureCodes.value(evs[i].code);
                break;
            }
        }
    }
    ::close(fd);
    return hit;
}

// ------------------------------------------------------------------
// Native QtDBus helpers (zero CLI forks)
// ------------------------------------------------------------------
QString dbusGetPowerProfile() {
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.UPower.PowerProfiles"),
        QStringLiteral("/org/freedesktop/UPower/PowerProfiles"),
        QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("Get"));
    msg << QStringLiteral("org.freedesktop.UPower.PowerProfiles")
        << QStringLiteral("ActiveProfile");
    const QDBusMessage reply = QDBusConnection::systemBus().call(msg, QDBus::Block, 500);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return QStringLiteral("?");
    const QDBusVariant dv = reply.arguments().at(0).value<QDBusVariant>();
    return dv.variant().toString();
}

bool dbusSetPowerProfile(const QString &profile, QString *errOut = nullptr) {
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.UPower.PowerProfiles"),
        QStringLiteral("/org/freedesktop/UPower/PowerProfiles"),
        QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("Set"));
    msg << QStringLiteral("org.freedesktop.UPower.PowerProfiles")
        << QStringLiteral("ActiveProfile")
        << QVariant::fromValue(QDBusVariant(profile));
    const QDBusMessage reply = QDBusConnection::systemBus().call(msg, QDBus::Block, 1000);
    if (reply.type() == QDBusMessage::ErrorMessage) {
        if (errOut)
            *errOut = reply.errorMessage();
        return false;
    }
    return true;
}

QString dbusServiceActiveState(const QString &unit) {
    QDBusMessage getUnit = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.systemd1"),
        QStringLiteral("/org/freedesktop/systemd1"),
        QStringLiteral("org.freedesktop.systemd1.Manager"),
        QStringLiteral("GetUnit"));
    getUnit << unit;
    const QDBusMessage unitReply = QDBusConnection::systemBus().call(getUnit, QDBus::Block, 500);
    if (unitReply.type() != QDBusMessage::ReplyMessage || unitReply.arguments().isEmpty())
        return QStringLiteral("inactive");
    const QDBusObjectPath path = unitReply.arguments().at(0).value<QDBusObjectPath>();
    if (path.path().isEmpty())
        return QStringLiteral("inactive");

    QDBusMessage prop = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.systemd1"),
        path.path(),
        QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("Get"));
    prop << QStringLiteral("org.freedesktop.systemd1.Unit") << QStringLiteral("ActiveState");
    const QDBusMessage propReply = QDBusConnection::systemBus().call(prop, QDBus::Block, 500);
    if (propReply.type() != QDBusMessage::ReplyMessage || propReply.arguments().isEmpty())
        return QStringLiteral("inactive");
    return propReply.arguments().at(0).value<QDBusVariant>().variant().toString();
}

int dbusFailedUnitsCount() {
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.freedesktop.systemd1"),
        QStringLiteral("/org/freedesktop/systemd1"),
        QStringLiteral("org.freedesktop.systemd1.Manager"),
        QStringLiteral("ListUnitsFiltered"));
    msg << QStringList{QStringLiteral("failed")};
    const QDBusMessage reply = QDBusConnection::systemBus().call(msg, QDBus::Block, 500);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return -1;
    const QDBusArgument arg = reply.arguments().at(0).value<QDBusArgument>();
    int count = 0;
    arg.beginArray();
    while (!arg.atEnd()) {
        QString s1, s2, s3, s4, s5, s6, s8;
        QDBusObjectPath op1, op2;
        uint u = 0;
        arg.beginStructure();
        arg >> s1 >> s2 >> s3 >> s4 >> s5 >> s6 >> op1 >> u >> s8 >> op2;
        arg.endStructure();
        ++count;
    }
    arg.endArray();
    return count;
}

struct DisplayBrightInfo {
    QString id;
    QString label;
    int brightness = 0;
    int maxBrightness = 10000;
    bool isInternal = false;
};

QVector<DisplayBrightInfo> dbusDisplays() {
    QVector<DisplayBrightInfo> result;
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.Solid.PowerManagement"),
        QStringLiteral("/org/kde/ScreenBrightness"),
        QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("Get"));
    msg << QStringLiteral("org.kde.ScreenBrightness")
        << QStringLiteral("DisplaysDBusNames");
    const QDBusMessage reply = QDBusConnection::sessionBus().call(msg, QDBus::Block, 500);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return result;

    const QStringList names = reply.arguments().at(0).value<QDBusVariant>().variant().toStringList();
    for (const QString &dname : names) {
        QDBusMessage getAll = QDBusMessage::createMethodCall(
            QStringLiteral("org.kde.Solid.PowerManagement"),
            QStringLiteral("/org/kde/ScreenBrightness/") + dname,
            QStringLiteral("org.freedesktop.DBus.Properties"),
            QStringLiteral("GetAll"));
        getAll << QStringLiteral("org.kde.ScreenBrightness.Display");
        const QDBusMessage propReply = QDBusConnection::sessionBus().call(getAll, QDBus::Block, 500);
        if (propReply.type() != QDBusMessage::ReplyMessage || propReply.arguments().isEmpty())
            continue;
        QVariantMap map;
        const QDBusArgument arg = propReply.arguments().at(0).value<QDBusArgument>();
        arg >> map;
        DisplayBrightInfo info;
        info.id = dname;
        info.label = map.value(QStringLiteral("Label"), dname).toString();
        if (info.label == QStringLiteral("Built-in Screen"))
            info.label = QStringLiteral("Top Screen");
        info.isInternal = map.value(QStringLiteral("IsInternal"), false).toBool();
        info.brightness = map.value(QStringLiteral("Brightness"), 0).toInt();
        info.maxBrightness = qMax(1, map.value(QStringLiteral("MaxBrightness"), 10000).toInt());
        result.append(info);
    }
    return result;
}

void dbusSetBrightnessAsync(const QString &did, int val) {
    if (did.isEmpty())
        return;
    QDBusMessage msg = QDBusMessage::createMethodCall(
        QStringLiteral("org.kde.Solid.PowerManagement"),
        QStringLiteral("/org/kde/ScreenBrightness/") + did,
        QStringLiteral("org.kde.ScreenBrightness.Display"),
        QStringLiteral("SetBrightness"));
    msg << val << static_cast<uint>(1);
    QDBusConnection::sessionBus().asyncCall(msg);
}

QLabel *makeSectionLabel(const QString &title) {
    auto *lbl = new QLabel(title);
    QFont f = lbl->font();
    f.setBold(true);
    lbl->setFont(f);
    return lbl;
}

QLabel *makeDescLabel(const QString &text) {
    auto *lbl = new QLabel(text);
    lbl->setWordWrap(true);
    lbl->setProperty("duoDesc", true);
    return lbl;
}

class TouchSlider final : public QSlider {
public:
    explicit TouchSlider(Qt::Orientation orientation, QWidget *parent = nullptr)
        : QSlider(orientation, parent) {
        setMinimumHeight(40);
    }

protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton) {
            setSliderDown(true);
            const int v = valueFromPos(event->position());
            setValue(v);
            emit sliderPressed();
            emit sliderMoved(v);
            event->accept();
            return;
        }
        QSlider::mousePressEvent(event);
    }

    void mouseMoveEvent(QMouseEvent *event) override {
        if ((event->buttons() & Qt::LeftButton) && isSliderDown()) {
            const int v = valueFromPos(event->position());
            setValue(v);
            emit sliderMoved(v);
            event->accept();
            return;
        }
        QSlider::mouseMoveEvent(event);
    }

    void mouseReleaseEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && isSliderDown()) {
            const int v = valueFromPos(event->position());
            setValue(v);
            setSliderDown(false);
            emit sliderReleased();
            event->accept();
            return;
        }
        QSlider::mouseReleaseEvent(event);
    }

private:
    int valueFromPos(const QPointF &pos) const {
        QStyleOptionSlider opt;
        initStyleOption(&opt);
        const QRect hr = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);
        const int hw = std::max(1, hr.width());
        const int span = std::max(1, width() - hw);
        const int px = static_cast<int>(std::lround(pos.x())) - (hw / 2);
        return QStyle::sliderValueFromPosition(minimum(), maximum(), std::clamp(px, 0, span), span, opt.upsideDown);
    }
};

class TouchScrollBarFilter final : public QObject {
public:
    explicit TouchScrollBarFilter(QScrollBar *sb) : QObject(sb), m_sb(sb) {
        if (m_sb)
            m_sb->installEventFilter(this);
    }

protected:
    bool eventFilter(QObject *obj, QEvent *ev) override {
        if (obj != m_sb || !m_sb)
            return QObject::eventFilter(obj, ev);
        const int range = m_sb->maximum() - m_sb->minimum();
        if (range <= 0)
            return QObject::eventFilter(obj, ev);

        if (ev->type() == QEvent::MouseButtonPress) {
            auto *me = static_cast<QMouseEvent *>(ev);
            if (me->button() == Qt::LeftButton) {
                m_dragging = true;
                scrubToY(me->position().y());
                return true;
            }
        } else if (ev->type() == QEvent::MouseMove && m_dragging) {
            auto *me = static_cast<QMouseEvent *>(ev);
            scrubToY(me->position().y());
            return true;
        } else if (ev->type() == QEvent::MouseButtonRelease && m_dragging) {
            auto *me = static_cast<QMouseEvent *>(ev);
            scrubToY(me->position().y());
            m_dragging = false;
            return true;
        }
        return QObject::eventFilter(obj, ev);
    }

private:
    void scrubToY(qreal y) {
        const int h = std::max(1, m_sb->height());
        const double frac = std::clamp(static_cast<double>(y) / static_cast<double>(h), 0.0, 1.0);
        const int val = m_sb->minimum() + static_cast<int>(std::lround(frac * (m_sb->maximum() - m_sb->minimum())));
        m_sb->setValue(val);
    }

    QScrollBar *m_sb = nullptr;
    bool m_dragging = false;
};

void tuneTouchScroller(QWidget *viewport) {
    if (!viewport)
        return;
    QScroller::grabGesture(viewport, QScroller::LeftMouseButtonGesture);
    if (QScroller *sc = QScroller::scroller(viewport)) {
        QScrollerProperties props = sc->scrollerProperties();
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
        sc->setScrollerProperties(props);
    }
}

void tuneTouchView(QAbstractItemView *view) {
    if (!view)
        return;
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    view->setAutoScroll(false);
    view->setDragEnabled(false);
    if (QScrollBar *vsb = view->verticalScrollBar()) {
        vsb->setSingleStep(28);
        new TouchScrollBarFilter(vsb);
    }
    tuneTouchScroller(view->viewport());
}

void tuneTouchCombo(QComboBox *combo) {
    if (!combo)
        return;
    combo->setMaxVisibleItems(10);
    if (QAbstractItemView *view = combo->view())
        tuneTouchView(view);
}

QScrollArea *wrapScroll(QWidget *content) {
    if (content) {
        content->setObjectName(QStringLiteral("ScrollContent"));
        content->setAttribute(Qt::WA_StyledBackground, true);
    }
    auto *sa = new QScrollArea();
    sa->setWidgetResizable(true);
    sa->setFrameShape(QFrame::NoFrame);
    sa->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if (QScrollBar *vsb = sa->verticalScrollBar()) {
        vsb->setSingleStep(28);
        new TouchScrollBarFilter(vsb);
    }
    sa->setWidget(content);
    tuneTouchScroller(sa->viewport());
    return sa;
}

}  // namespace

class DuoCheckBoxStyle final : public QProxyStyle {
public:
    explicit DuoCheckBoxStyle(const QColor &accent = QColor(56, 189, 248), QStyle *baseStyle = nullptr)
        : QProxyStyle(baseStyle), m_accent(accent.isValid() ? accent : QColor(56, 189, 248)) {}

    int pixelMetric(PixelMetric metric,
                    const QStyleOption *option = nullptr,
                    const QWidget *widget = nullptr) const override {
        if (metric == QStyle::PM_IndicatorWidth || metric == QStyle::PM_IndicatorHeight)
            return 26;
        if (metric == QStyle::PM_CheckBoxLabelSpacing)
            return 10;
        return QProxyStyle::pixelMetric(metric, option, widget);
    }

    void drawPrimitive(PrimitiveElement element,
                       const QStyleOption *option,
                       QPainter *painter,
                       const QWidget *widget = nullptr) const override {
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

        if (!enabled)
            painter->setOpacity(0.45);

        const int side = std::max(16, std::min(option->rect.width(), option->rect.height()));
        const int bx = option->rect.x() + (option->rect.width() - side) / 2;
        const int by = option->rect.y() + (option->rect.height() - side) / 2;
        const QRectF boxF(bx + 0.75, by + 0.75, side - 1.5, side - 1.5);

        if (checked || tristate) {
            const QColor baseFill = (m_accent.lightnessF() > 0.62) ? m_accent.darker(118) : m_accent;
            const QColor fill = pressed ? baseFill.darker(116)
                                        : (hovered ? baseFill.lighter(110) : baseFill);
            painter->setBrush(fill);
            painter->setPen(QPen(m_accent.lighter(122), 1.5));
            painter->drawRoundedRect(boxF, 6.0, 6.0);

            QPainterPath path;
            if (checked) {
                path.moveTo(bx + side * 0.22, by + side * 0.52);
                path.lineTo(bx + side * 0.42, by + side * 0.73);
                path.lineTo(bx + side * 0.78, by + side * 0.29);
            } else {
                path.moveTo(bx + side * 0.25, by + side * 0.50);
                path.lineTo(bx + side * 0.75, by + side * 0.50);
            }
            painter->setPen(QPen(QColor(255, 255, 255), std::max(2.6, side * 0.115),
                                 Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter->setBrush(Qt::NoBrush);
            painter->drawPath(path);
        } else {
            const QColor fill = hovered ? QColor(QStringLiteral("#26354B")) : QColor(QStringLiteral("#1E293B"));
            painter->setBrush(fill);
            painter->setPen(QPen(QColor(QStringLiteral("#475569")), 1.5));
            painter->drawRoundedRect(boxF, 6.0, 6.0);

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

private:
    QColor m_accent;
};

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr) : QMainWindow(parent) {
        setWindowTitle(QStringLiteral("DuoLite Control"));
        resize(780, 520);

        const QString savedTheme = readTrimmed(duoUserConfigDir() + QStringLiteral("/theme"), QStringLiteral("midnight")).toLower();
        m_softDarkMode = (savedTheme == QLatin1String("soft_dark") || savedTheme == QLatin1String("softdark"));

        auto *central = new QWidget(this);
        setCentralWidget(central);
        auto *root = new QVBoxLayout(central);
        root->setContentsMargins(10, 8, 10, 8);
        root->setSpacing(8);

        // Top bar with title + Midnight Slate / Soft Dark toggle
        auto *topBar = new QHBoxLayout();
        auto *titleLbl = new QLabel(QStringLiteral("DuoLite Control"));
        QFont tf = titleLbl->font();
        tf.setBold(true);
        tf.setPointSize(tf.pointSize() + 3);
        titleLbl->setFont(tf);
        m_themeBtn = new QPushButton();
        m_themeBtn->setMinimumHeight(42);
        m_themeBtn->setToolTip(QStringLiteral("Switch between Midnight Slate and Soft Dark"));
        connect(m_themeBtn, &QPushButton::clicked, this, &MainWindow::onToggleTheme);
        topBar->addWidget(titleLbl);
        topBar->addStretch(1);
        topBar->addWidget(m_themeBtn);
        root->addLayout(topBar);

        // Sidebar + stacked pages (lazy-built for tabs 1..5)
        auto *split = new QHBoxLayout();
        split->setSpacing(10);
        root->addLayout(split, 1);

        m_sidebar = new QListWidget();
        m_sidebar->setFixedWidth(164);
        tuneTouchView(m_sidebar);
        m_sidebar->addItems({
            QStringLiteral("Controls"),
            QStringLiteral("Bottom Bar"),
            QStringLiteral("Displays"),
            QStringLiteral("Keyboard"),
            QStringLiteral("Power & Cooling"),
            QStringLiteral("Apps & Storage"),
            QStringLiteral("Backup & Sync"),
            QStringLiteral("System"),
        });
        split->addWidget(m_sidebar);

        m_stack = new QStackedWidget();
        split->addWidget(m_stack, 1);

        // Page 0 built synchronously (pure file I/O, <1 ms); pages 1..7 are placeholders until clicked.
        m_stack->addWidget(buildButtonsPage());
        for (int i = 1; i <= 7; ++i)
            m_stack->addWidget(new QWidget());

        connect(m_sidebar, &QListWidget::currentRowChanged, this, &MainWindow::onTabChanged);
        m_sidebar->setCurrentRow(0);

        m_statusLbl = new QLabel(QStringLiteral("Ready."));
        m_statusLbl->setWordWrap(true);
        root->addWidget(m_statusLbl);

        applyTheme();
    }

    void selectPageByName(const QString &name) {
        const QString k = name.trimmed().toLower();
        int idx = 0;
        if (k == QLatin1String("controls") || k == QLatin1String("buttons")) idx = 0;
        else if (k == QLatin1String("bar") || k == QLatin1String("bottom-bar")) idx = 1;
        else if (k == QLatin1String("displays") || k == QLatin1String("display")) idx = 2;
        else if (k == QLatin1String("keyboard") || k == QLatin1String("kbd") || k == QLatin1String("voice")) idx = 3;
        else if (k == QLatin1String("power") || k == QLatin1String("cooling")) idx = 4;
        else if (k == QLatin1String("apps") || k == QLatin1String("duostack") || k == QLatin1String("storage")) idx = 5;
        else if (k == QLatin1String("backup") || k == QLatin1String("sync") || k == QLatin1String("cloud")) idx = 6;
        else if (k == QLatin1String("system") || k == QLatin1String("sys")) idx = 7;
        if (m_sidebar)
            m_sidebar->setCurrentRow(idx);
    }

private slots:
    void onToggleTheme() {
        m_softDarkMode = !m_softDarkMode;
        const QString modeStr = m_softDarkMode ? QStringLiteral("soft_dark") : QStringLiteral("midnight");
        writeTextFile(duoUserConfigDir() + QStringLiteral("/theme"), modeStr + QLatin1Char('\n'));
        QJsonObject g = readJsonObjFile(duoStackConfigRoot() + QStringLiteral("/global.json"));
        g.insert(QStringLiteral("themeMode"), modeStr);
        writeJsonObjFile(duoStackConfigRoot() + QStringLiteral("/global.json"), g);
        applyTheme();
        setStatus(m_softDarkMode ? QStringLiteral("Theme set to Soft Dark.")
                                 : QStringLiteral("Theme set to Midnight Slate."));
    }

    void onTabChanged(int idx) {
        if (idx < 0 || idx > 7)
            return;
        if (!m_builtTabs[idx]) {
            m_builtTabs[idx] = true;
            QWidget *oldW = m_stack->widget(idx);
            QWidget *newW = nullptr;
            if (idx == 1)
                newW = buildBottomBarPage();
            else if (idx == 2)
                newW = buildDisplaysPage();
            else if (idx == 3)
                newW = buildKeyboardPage();
            else if (idx == 4)
                newW = buildPowerPage();
            else if (idx == 5)
                newW = buildDuoStackAppsPage();
            else if (idx == 6)
                newW = buildBackupSyncPage();
            else if (idx == 7)
                newW = buildSystemPage();
            if (newW) {
                m_stack->insertWidget(idx, newW);
                m_stack->removeWidget(oldW);
                delete oldW;
            }
        }
        m_stack->setCurrentIndex(idx);
        if (m_powerTimer) {
            if (idx == 4) {
                refreshPowerInfo();
                if (!m_powerTimer->isActive())
                    m_powerTimer->start();
            } else {
                m_powerTimer->stop();
            }
        }
        if (idx == 5)
            refreshStorageOverview();
        else if (idx == 6)
            refreshBackupStatus();
    }

private:
    void applyTheme() {
        m_themeBtn->setText(m_softDarkMode ? QStringLiteral("Soft Dark") : QStringLiteral("Midnight Slate"));
        const QString canvas = m_softDarkMode ? QStringLiteral("#161922") : QStringLiteral("#0F172A");
        const QString card = m_softDarkMode ? QStringLiteral("#232836") : QStringLiteral("#1E293B");
        const QString btnBg = m_softDarkMode ? QStringLiteral("#262C3B") : QStringLiteral("#1E293B");
        const QString btnHov = m_softDarkMode ? QStringLiteral("#30374A") : QStringLiteral("#273449");
        const QString border = m_softDarkMode ? QStringLiteral("#3B4254") : QStringLiteral("#334155");
        const QString desc = m_softDarkMode ? QStringLiteral("#A1ABB9") : QStringLiteral("#94A3B8");
        const QString groove = m_softDarkMode ? QStringLiteral("#2D3344") : QStringLiteral("#243247");
        const QString sbTrack = m_softDarkMode ? QStringLiteral("#202533") : QStringLiteral("#182234");

        qApp->setStyleSheet(QStringLiteral(
            "QMainWindow, QDialog, QScrollArea, QStackedWidget, QWidget#ScrollContent { background-color: %1; color: #F1F5F9; }\n"
            "QScrollArea > QWidget > QWidget { background-color: %1; }\n"
            "QWidget { color: #F1F5F9; font-size: 14px; }\n"
            "QLabel { background-color: transparent; }\n"
            "QListWidget, QTableWidget { background-color: %2; border: 1px solid %5; border-radius: 10px; outline: none; }\n"
            "QListWidget::item { padding: 8px 10px; min-height: 32px; border-radius: 8px; }\n"
            "QListWidget::item:selected { background-color: #075985; color: #FFFFFF; border: 1px solid #38BDF8; }\n"
            "QTableWidget::item { padding: 8px 10px; }\n"
            "QTableWidget::item:selected { background-color: #075985; color: #FFFFFF; }\n"
            "QHeaderView::section { background-color: %3; color: #F1F5F9; padding: 8px; border: 0; border-bottom: 1px solid %5; font-weight: 700; }\n"
            "QPushButton { background-color: %3; border: 1px solid %5; border-radius: 10px; min-height: 42px; padding: 5px 12px; font-weight: 600; color: #F1F5F9; }\n"
            "QPushButton:hover { background-color: %4; }\n"
            "QPushButton[duoActive=\"true\"] { background-color: #075985; color: #FFFFFF; border: 2px solid #38BDF8; font-weight: 700; }\n"
            "QPushButton[duoActive=\"true\"]:hover { background-color: #0369A1; }\n"
            "QComboBox, QSpinBox, QLineEdit { background-color: %2; border: 1px solid %5; border-radius: 10px; min-height: 40px; padding: 4px 10px; color: #F1F5F9; combobox-popup: 0; }\n"
            "QLineEdit:focus { border: 1px solid #38BDF8; }\n"
            "QComboBox QAbstractItemView { background-color: %2; border: 1px solid #38BDF8; color: #F1F5F9; selection-background-color: #075985; }\n"
            "QComboBox QAbstractItemView::item { min-height: 44px; padding: 8px 12px; }\n"
            "QCheckBox, QRadioButton { spacing: 10px; min-height: 38px; }\n"
            "QRadioButton::indicator { width: 20px; height: 20px; border-radius: 10px; border: 2px solid %5; background-color: %2; }\n"
            "QRadioButton::indicator:checked { background-color: #38BDF8; border: 2px solid #38BDF8; }\n"
            "QSlider { min-height: 40px; background: transparent; }\n"
            "QSlider::groove:horizontal { height: 14px; background: %7; border-radius: 7px; }\n"
            "QSlider::sub-page:horizontal { background: #38BDF8; border-radius: 7px; }\n"
            "QSlider::handle:horizontal { background: #F8FAFC; border: 2px solid #38BDF8; width: 30px; height: 30px; margin: -8px 0; border-radius: 15px; }\n"
            "QScrollBar:vertical { background: %8; border: 1px solid %5; width: 28px; margin: 2px; border-radius: 11px; }\n"
            "QScrollBar::handle:vertical { background: #38BDF8; min-height: 64px; border-radius: 9px; border: 2px solid #BAE6FD; }\n"
            "QScrollBar::handle:vertical:hover { background: #7DD3FC; border: 2px solid #E0F2FE; }\n"
            "QScrollBar::handle:vertical:pressed { background: #E0F2FE; border: 2px solid #FFFFFF; }\n"
            "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0px; }\n"
            "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }\n"
            "QScrollBar:horizontal { background: transparent; height: 0px; width: 0px; }\n"
            "QScrollBar::handle:horizontal { height: 0px; width: 0px; }\n"
            "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0px; }\n"
            "QLabel[duoDesc=\"true\"] { color: %6; font-size: 13px; }\n"
            "QLabel[duoMono=\"true\"] { font-family: monospace; font-size: 13px; color: #94A3B8; }\n"
            "QFrame#TelemetryCard { background-color: %2; border: 1px solid %5; border-radius: 10px; }\n"
            "QLabel[duoTelHead=\"true\"] { font-size: 14px; font-weight: 600; color: #F1F5F9; }\n"
            "QLabel[duoTelPower=\"true\"] { font-family: monospace; font-size: 13px; color: #38BDF8; font-weight: 600; }\n")
            .arg(canvas, card, btnBg, btnHov, border, desc, groove, sbTrack));
    }

    void setStatus(const QString &msg) {
        m_statusLbl->setText(msg);
    }

    static void setActiveGroup(const QMap<QString, QPushButton *> &btns, const QString &activeKey) {
        for (auto it = btns.cbegin(); it != btns.cend(); ++it) {
            QPushButton *b = it.value();
            b->setProperty("duoActive", it.key() == activeKey);
            b->style()->unpolish(b);
            b->style()->polish(b);
        }
    }

    void runAsync(const QString &program,
                  const QStringList &args,
                  const QByteArray &stdinData,
                  std::function<void(int, const QString &)> cb) {
        auto *proc = new QProcess(this);
        connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                this, [proc, cb = std::move(cb)](int exitCode, QProcess::ExitStatus) {
                    const QString out = QString::fromUtf8(proc->readAllStandardOutput()).trimmed();
                    const QString err = QString::fromUtf8(proc->readAllStandardError()).trimmed();
                    const QString msg = out.isEmpty() ? err : out;
                    proc->deleteLater();
                    if (cb)
                        cb(exitCode, msg);
                });
        proc->start(program, args);
        if (!stdinData.isEmpty()) {
            proc->write(stdinData);
        }
        proc->closeWriteChannel();
    }

    // ------------------------------------------------------------------
    // Page 0: Buttons & Mouse
    // ------------------------------------------------------------------
    QMap<QString, QString> loadBindings() const {
        QMap<QString, QString> res = kDefaults;
        const QString raw = readTrimmed(kConfigJson);
        if (!raw.isEmpty()) {
            const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
            if (doc.isObject()) {
                const QJsonObject obj = doc.object();
                for (auto it = obj.begin(); it != obj.end(); ++it) {
                    if (it.value().isString())
                        res[it.key()] = it.value().toString();
                }
            }
        }
        return res;
    }

    void saveBindings() {
        QJsonObject obj;
        for (auto it = m_bindings.cbegin(); it != m_bindings.cend(); ++it)
            obj.insert(it.key(), it.value());
        const QByteArray payload = QJsonDocument(obj).toJson(QJsonDocument::Indented);
        runAsync(QStringLiteral("sudo"), {QStringLiteral("-n"), kSysSet, QStringLiteral("controller-json")}, payload,
                 [this](int rc, const QString &out) {
                     if (rc != 0)
                         setStatus(QStringLiteral("Failed saving bindings: ") + out);
                 });
    }

    QWidget *buildButtonsPage() {
        m_bindings = loadBindings();

        auto *page = new QWidget();
        auto *box = new QVBoxLayout(page);
        box->setContentsMargins(6, 6, 6, 6);
        box->setSpacing(8);

        auto *ctrlRow = new QHBoxLayout();
        ctrlRow->setSpacing(10);
        m_mouseCheck = new QCheckBox(QStringLiteral("Desktop mouse mode"));
        m_mouseCheck->setChecked(readTrimmed(kMouseFile, QStringLiteral("on")).compare(QStringLiteral("off"), Qt::CaseInsensitive) != 0);
        connect(m_mouseCheck, &QCheckBox::toggled, this, [this](bool on) {
            const QString val = on ? QStringLiteral("on") : QStringLiteral("off");
            runAsync(QStringLiteral("sudo"), {QStringLiteral("-n"), kSysSet, QStringLiteral("mouse-mode"), val}, {},
                     [this, val](int rc, const QString &out) {
                         setStatus(rc == 0 ? QStringLiteral("Mouse mode: ") + val : QStringLiteral("Failed setting mouse mode: ") + out);
                     });
        });
        ctrlRow->addWidget(m_mouseCheck);

        ctrlRow->addWidget(new QLabel(QStringLiteral("Pointer stick:")));
        m_stickCombo = new QComboBox();
        m_stickCombo->addItem(QStringLiteral("Right stick"), QStringLiteral("right"));
        m_stickCombo->addItem(QStringLiteral("Left stick"), QStringLiteral("left"));
        tuneTouchCombo(m_stickCombo);
        const QString stickCur = readTrimmed(duoUserConfigDir() + QStringLiteral("/mouse-stick"), QStringLiteral("right")).toLower();
        m_stickCombo->setCurrentIndex(stickCur == QStringLiteral("left") ? 1 : 0);
        connect(m_stickCombo, &QComboBox::currentIndexChanged, this, [this](int) {
            const QString stick = m_stickCombo->currentData().toString();
            writeTextFile(duoUserConfigDir() + QStringLiteral("/mouse-stick"), stick + QStringLiteral("\n"));
            runAsync(QStringLiteral("/usr/local/bin/duo-mouse-apply"), {}, {}, nullptr);
            setStatus(QStringLiteral("Pointer stick set to ") + stick + QStringLiteral("."));
        });
        ctrlRow->addWidget(m_stickCombo);
        ctrlRow->addStretch(1);
        box->addLayout(ctrlRow);

        m_naturalCheck = new QCheckBox(QStringLiteral("Natural scrolling"));
        m_naturalCheck->setChecked(readTrimmed(kScrollFile, QStringLiteral("natural")).compare(QStringLiteral("standard"), Qt::CaseInsensitive) != 0);
        connect(m_naturalCheck, &QCheckBox::toggled, this, [this](bool on) {
            const QString val = on ? QStringLiteral("natural") : QStringLiteral("standard");
            runAsync(QStringLiteral("sudo"), {QStringLiteral("-n"), QStringLiteral("/usr/local/bin/duo-scroll-set"), val}, {},
                     [this, val](int, const QString &) {
                         setStatus(QStringLiteral("Scrolling: ") + val);
                     });
        });
        box->addWidget(m_naturalCheck);

        auto *layoutRow = new QHBoxLayout();
        layoutRow->setSpacing(10);
        layoutRow->addWidget(new QLabel(QStringLiteral("In-game face buttons:")));
        m_faceLayoutCombo = new QComboBox();
        m_faceLayoutCombo->addItem(QStringLiteral("Match Labels (A/B/X/Y)"), QStringLiteral("labels"));
        m_faceLayoutCombo->addItem(QStringLiteral("Xbox Positional (B=Confirm)"), QStringLiteral("xbox"));
        tuneTouchCombo(m_faceLayoutCombo);
        const QString layoutCur = readTrimmed(kGamepadLayoutFile, QStringLiteral("labels")).toLower();
        m_faceLayoutCombo->setCurrentIndex((layoutCur == QStringLiteral("xbox") || layoutCur == QStringLiteral("positional")) ? 1 : 0);
        connect(m_faceLayoutCombo, &QComboBox::currentIndexChanged, this, [this](int) {
            const QString layout = m_faceLayoutCombo->currentData().toString();
            runAsync(QStringLiteral("sudo"), {QStringLiteral("-n"), kGamemodeCtl, QStringLiteral("set-layout"), layout}, {},
                     [this, layout](int rc, const QString &out) {
                         if (rc == 0) {
                             setStatus(layout == QStringLiteral("xbox")
                                           ? QStringLiteral("In-game face buttons: Xbox Positional")
                                           : QStringLiteral("In-game face buttons: Match Retroid Labels (A/B/X/Y)"));
                         } else {
                             setStatus(QStringLiteral("Failed setting face button layout: ") + out);
                         }
                     });
        });
        layoutRow->addWidget(m_faceLayoutCombo);
        layoutRow->addStretch(1);
        box->addLayout(layoutRow);

        box->addWidget(makeSectionLabel(QStringLiteral("Pointer Speed")));
        auto *speedGrid = new QGridLayout();
        speedGrid->setSpacing(8);
        int spIdx = 0;
        for (const auto &[spd, lbl] : QVector<QPair<QString, QString>>{
                 {QStringLiteral("500"), QStringLiteral("Slow")},
                 {QStringLiteral("900"), QStringLiteral("Normal")},
                 {QStringLiteral("1400"), QStringLiteral("Fast")},
                 {QStringLiteral("2000"), QStringLiteral("Very Fast")},
             }) {
            auto *b = new QPushButton(lbl);
            connect(b, &QPushButton::clicked, this, [this, spd]() {
                runAsync(QStringLiteral("sudo"), {QStringLiteral("-n"), kSysSet, QStringLiteral("mouse-speed"), spd}, {},
                         [this, spd](int rc, const QString &out) {
                             if (rc == 0) {
                                 setActiveGroup(m_mouseSpeedBtns, spd);
                                 setStatus(QStringLiteral("Pointer speed updated."));
                             } else {
                                 setStatus(QStringLiteral("Failed setting pointer speed: ") + out);
                             }
                         });
            });
            speedGrid->addWidget(b, spIdx / 2, spIdx % 2);
            ++spIdx;
            m_mouseSpeedBtns.insert(spd, b);
        }
        box->addLayout(speedGrid);
        setActiveGroup(m_mouseSpeedBtns, readMouseSpeed());

        box->addWidget(makeSectionLabel(QStringLiteral("Hold Actions")));

        const bool holdCloseOn = readTrimmed(duoUserConfigDir() + QStringLiteral("/select-hold-close"), QStringLiteral("on"))
                                     .compare(QStringLiteral("off"), Qt::CaseInsensitive) != 0;
        const bool animCloseOn = readTrimmed(duoUserConfigDir() + QStringLiteral("/anim-hold-close"), QStringLiteral("on"))
                                     .compare(QStringLiteral("off"), Qt::CaseInsensitive) != 0;
        const bool animBottomOn = readTrimmed(duoUserConfigDir() + QStringLiteral("/anim-hold-bottom"), QStringLiteral("on"))
                                      .compare(QStringLiteral("off"), Qt::CaseInsensitive) != 0;

        m_selectHoldCloseCheck = new QCheckBox(QStringLiteral("Hold Select to close window"));
        m_selectHoldCloseCheck->setChecked(holdCloseOn);
        m_animHoldCloseCheck = new QCheckBox(QStringLiteral("Show close countdown"));
        m_animHoldCloseCheck->setChecked(animCloseOn);
        m_animHoldCloseCheck->setEnabled(holdCloseOn);
        m_animHoldBottomCheck = new QCheckBox(QStringLiteral("Show screen toggle countdown"));
        m_animHoldBottomCheck->setChecked(animBottomOn);

        connect(m_selectHoldCloseCheck, &QCheckBox::toggled, this, [this](bool on) {
            writeTextFile(duoUserConfigDir() + QStringLiteral("/select-hold-close"),
                          on ? QStringLiteral("on\n") : QStringLiteral("off\n"));
            m_animHoldCloseCheck->setEnabled(on);
            if (m_btnTable) {
                for (int r = 0; r < m_btnTable->rowCount(); ++r) {
                    const QString bid = m_btnTable->item(r, 0)->data(Qt::UserRole).toString();
                    if (m_bindings.value(bid) == QStringLiteral("window_close"))
                        m_btnTable->item(r, 1)->setText(lookupActionLabel(bid, QStringLiteral("window_close")));
                }
            }
            setStatus(on ? QStringLiteral("Hold Select to close enabled.")
                         : QStringLiteral("Single press closes window."));
        });
        connect(m_animHoldCloseCheck, &QCheckBox::toggled, this, [this](bool on) {
            writeTextFile(duoUserConfigDir() + QStringLiteral("/anim-hold-close"),
                          on ? QStringLiteral("on\n") : QStringLiteral("off\n"));
            setStatus(on ? QStringLiteral("Close countdown enabled.")
                         : QStringLiteral("Close countdown disabled."));
        });
        connect(m_animHoldBottomCheck, &QCheckBox::toggled, this, [this](bool on) {
            writeTextFile(duoUserConfigDir() + QStringLiteral("/anim-hold-bottom"),
                          on ? QStringLiteral("on\n") : QStringLiteral("off\n"));
            setStatus(on ? QStringLiteral("Screen toggle countdown enabled.")
                         : QStringLiteral("Screen toggle countdown disabled."));
        });
        box->addWidget(m_selectHoldCloseCheck);
        box->addWidget(m_animHoldCloseCheck);
        box->addWidget(m_animHoldBottomCheck);

        box->addWidget(makeSectionLabel(QStringLiteral("Touch & Haptics")));
        const bool rclickOn = readBoolConfig(duoUserConfigDir() + QStringLiteral("/touch-longpress-rclick"), true);
        const bool uiHapOn = readTrimmed(duoUserConfigDir() + QStringLiteral("/ui-haptics"), QStringLiteral("on"))
                                 .compare(QStringLiteral("off"), Qt::CaseInsensitive) != 0;
        m_touchRclickCheck = new QCheckBox(QStringLiteral("Long-press for right-click"));
        m_touchRclickCheck->setChecked(rclickOn);
        connect(m_touchRclickCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_suppressToggles)
                return;
            writeTextFile(duoUserConfigDir() + QStringLiteral("/touch-longpress-rclick"),
                          on ? QStringLiteral("1\n") : QStringLiteral("0\n"));
            setStatus(QStringLiteral("Long-press right-click ") + (on ? QStringLiteral("enabled.") : QStringLiteral("disabled.")));
        });
        m_uiHapticsCheck = new QCheckBox(QStringLiteral("UI haptics"));
        m_uiHapticsCheck->setChecked(uiHapOn);
        connect(m_uiHapticsCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_suppressToggles)
                return;
            writeTextFile(duoUserConfigDir() + QStringLiteral("/ui-haptics"),
                          on ? QStringLiteral("on\n") : QStringLiteral("off\n"));
            setStatus(QStringLiteral("UI haptics ") + (on ? QStringLiteral("enabled.") : QStringLiteral("disabled.")));
        });
        box->addWidget(m_touchRclickCheck);
        box->addWidget(m_uiHapticsCheck);

        m_btnTable = new QTableWidget(kButtons.size(), 2);
        m_btnTable->setHorizontalHeaderLabels({QStringLiteral("Button"), QStringLiteral("Action")});
        m_btnTable->horizontalHeader()->setStretchLastSection(true);
        m_btnTable->verticalHeader()->setVisible(false);
        m_btnTable->verticalHeader()->setDefaultSectionSize(44);
        m_btnTable->setSelectionBehavior(QAbstractItemView::SelectRows);
        m_btnTable->setSelectionMode(QAbstractItemView::SingleSelection);
        m_btnTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
        m_btnTable->setMinimumHeight(260);
        tuneTouchView(m_btnTable);
        for (int i = 0; i < kButtons.size(); ++i) {
            const auto &b = kButtons[i];
            const QString act = m_bindings.value(b.id, QStringLiteral("none"));
            auto *col0 = new QTableWidgetItem(b.label);
            col0->setData(Qt::UserRole, b.id);
            auto *col1 = new QTableWidgetItem(lookupActionLabel(b.id, act));
            m_btnTable->setItem(i, 0, col0);
            m_btnTable->setItem(i, 1, col1);
        }
        m_btnTable->resizeColumnToContents(0);
        box->addWidget(m_btnTable, 1);

        auto *btnRow = new QGridLayout();
        btnRow->setSpacing(8);
        auto *changeBtn = new QPushButton(QStringLiteral("Change action…"));
        connect(changeBtn, &QPushButton::clicked, this, &MainWindow::onChangeButtonAction);
        auto *learnBtn = new QPushButton(QStringLiteral("Learn button…"));
        connect(learnBtn, &QPushButton::clicked, this, [this, learnBtn]() {
            learnBtn->setEnabled(false);
            setStatus(QStringLiteral("Press the physical button you want to change…"));
            QPointer<MainWindow> safeSelf(this);
            QPointer<QPushButton> safeBtn(learnBtn);
            std::thread([safeSelf, safeBtn]() {
                const QString hit = captureOneButton(5000);
                if (!safeSelf)
                    return;
                QMetaObject::invokeMethod(safeSelf, [safeSelf, safeBtn, hit]() {
                    if (!safeSelf)
                        return;
                    if (safeBtn)
                        safeBtn->setEnabled(true);
                    if (hit.isEmpty()) {
                        safeSelf->setStatus(QStringLiteral("No button pressed (timed out)."));
                        return;
                    }
                    for (int r = 0; r < safeSelf->m_btnTable->rowCount(); ++r) {
                        if (safeSelf->m_btnTable->item(r, 0)->data(Qt::UserRole).toString() == hit) {
                            safeSelf->m_btnTable->selectRow(r);
                            safeSelf->m_btnTable->scrollToItem(safeSelf->m_btnTable->item(r, 0));
                            safeSelf->setStatus(QStringLiteral("Detected: ") + safeSelf->m_btnTable->item(r, 0)->text());
                            safeSelf->onChangeButtonAction();
                            break;
                        }
                    }
                }, Qt::QueuedConnection);
            }).detach();
        });
        auto *resetBtn = new QPushButton(QStringLiteral("Restore defaults"));
        connect(resetBtn, &QPushButton::clicked, this, [this]() {
            m_bindings = kDefaults;
            for (int r = 0; r < m_btnTable->rowCount(); ++r) {
                const QString bid = m_btnTable->item(r, 0)->data(Qt::UserRole).toString();
                m_btnTable->item(r, 1)->setText(lookupActionLabel(bid, m_bindings.value(bid, QStringLiteral("none"))));
            }
            saveBindings();
            setStatus(QStringLiteral("Restored default button bindings."));
        });
        btnRow->addWidget(changeBtn, 0, 0);
        btnRow->addWidget(learnBtn, 0, 1);
        btnRow->addWidget(resetBtn, 1, 0, 1, 2);
        box->addLayout(btnRow);
        return wrapScroll(page);
    }

    void onChangeButtonAction() {
        const int row = m_btnTable->currentRow();
        if (row < 0) {
            setStatus(QStringLiteral("Select a button row first."));
            return;
        }
        const QString bid = m_btnTable->item(row, 0)->data(Qt::UserRole).toString();
        const QString blabel = m_btnTable->item(row, 0)->text();
        const QString current = m_bindings.value(bid, QStringLiteral("none"));

        QDialog dlg(this);
        dlg.setWindowTitle(blabel + QStringLiteral(" sends…"));
        dlg.resize(500, 480);
        auto *vbox = new QVBoxLayout(&dlg);
        auto *content = new QWidget();
        auto *rbox = new QVBoxLayout(content);
        const auto &choices = (bid == QStringLiteral("home")) ? kHomeActions : kActions;
        QMap<QString, QRadioButton *> radios;
        for (const auto &ch : choices) {
            auto *rb = new QRadioButton(ch.label);
            rb->setChecked(ch.id == current);
            rbox->addWidget(rb);
            radios.insert(ch.id, rb);
        }
        rbox->addStretch(1);
        vbox->addWidget(wrapScroll(content), 1);

        auto *bbox = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok);
        connect(bbox, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(bbox, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        vbox->addWidget(bbox);
        if (dlg.exec() != QDialog::Accepted)
            return;

        QString chosen = current;
        for (auto it = radios.cbegin(); it != radios.cend(); ++it) {
            if (it.value()->isChecked()) {
                chosen = it.key();
                break;
            }
        }
        m_bindings[bid] = chosen;
        m_btnTable->item(row, 1)->setText(lookupActionLabel(bid, chosen));
        saveBindings();
        setStatus(QStringLiteral("Saved: %1 -> %2").arg(blabel, lookupActionLabel(bid, chosen)));
    }

    // ------------------------------------------------------------------
    // Page 1: Bottom Bar (lazy)
    // ------------------------------------------------------------------
    void loadBottomBarUi() {
        int height = 64;
        bool floating = true;
        QString spacing = QStringLiteral("even");
        QStringList widgets = kDefaultBarWidgets;

        const QString raw = readTrimmed(duoUserConfigDir() + QStringLiteral("/bottom-bar.json"));
        if (!raw.isEmpty()) {
            const QJsonDocument doc = QJsonDocument::fromJson(raw.toUtf8());
            if (doc.isObject()) {
                const QJsonObject obj = doc.object();
                const int h = obj.value(QStringLiteral("height")).toInt(height);
                if (h >= 48 && h <= 88)
                    height = h;
                if (obj.value(QStringLiteral("floating")).isBool())
                    floating = obj.value(QStringLiteral("floating")).toBool();
                const QString sp = obj.value(QStringLiteral("spacing")).toString();
                if (sp == QStringLiteral("even") || sp == QStringLiteral("fixed") || sp == QStringLiteral("compact"))
                    spacing = sp;
                if (obj.value(QStringLiteral("widgets")).isArray()) {
                    QStringList valid;
                    for (const auto &v : obj.value(QStringLiteral("widgets")).toArray()) {
                        const QString pid = v.toString();
                        for (const auto &cat : kWidgetCatalog) {
                            if (cat.id == pid) {
                                valid.append(pid);
                                break;
                            }
                        }
                    }
                    if (!valid.isEmpty())
                        widgets = valid;
                }
            }
        }

        m_barList->clear();
        QMap<QString, QString> labels;
        for (const auto &cat : kWidgetCatalog)
            labels.insert(cat.id, cat.label);

        QSet<QString> added;
        auto addEntry = [&](const QString &pid, bool checked) {
            auto *item = new QListWidgetItem(labels.value(pid, pid));
            item->setData(Qt::UserRole, pid);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsSelectable | Qt::ItemIsEnabled);
            item->setCheckState(checked ? Qt::Checked : Qt::Unchecked);
            m_barList->addItem(item);
            added.insert(pid);
        };
        for (const QString &pid : widgets) {
            if (labels.contains(pid) && !added.contains(pid))
                addEntry(pid, true);
        }
        for (const auto &cat : kWidgetCatalog) {
            if (!added.contains(cat.id))
                addEntry(cat.id, false);
        }
        m_barHeight->setValue(height);
        const int spIdx = m_barSpacing->findData(spacing);
        if (spIdx >= 0)
            m_barSpacing->setCurrentIndex(spIdx);
        m_barFloating->setChecked(floating);
    }

    QWidget *buildBottomBarPage() {
        auto *page = new QWidget();
        auto *box = new QVBoxLayout(page);
        box->setContentsMargins(6, 6, 6, 6);
        box->setSpacing(10);

        box->addWidget(makeSectionLabel(QStringLiteral("Bottom Bar")));

        m_barList = new QListWidget();
        tuneTouchView(m_barList);
        m_barList->setMinimumHeight(200);
        box->addWidget(m_barList, 1);

        auto *orderRow = new QHBoxLayout();
        auto *upBtn = new QPushButton(QStringLiteral("Move Up"));
        auto *dnBtn = new QPushButton(QStringLiteral("Move Down"));
        auto moveRow = [this](int delta) {
            const int r = m_barList->currentRow();
            const int nr = r + delta;
            if (r < 0 || nr < 0 || nr >= m_barList->count())
                return;
            QListWidgetItem *it = m_barList->takeItem(r);
            m_barList->insertItem(nr, it);
            m_barList->setCurrentRow(nr);
        };
        connect(upBtn, &QPushButton::clicked, this, [moveRow]() { moveRow(-1); });
        connect(dnBtn, &QPushButton::clicked, this, [moveRow]() { moveRow(1); });
        orderRow->addWidget(upBtn);
        orderRow->addWidget(dnBtn);
        orderRow->addStretch(1);
        box->addLayout(orderRow);

        auto *optsRow1 = new QHBoxLayout();
        optsRow1->setSpacing(10);
        optsRow1->addWidget(new QLabel(QStringLiteral("Height:")));
        m_barHeight = new QSpinBox();
        m_barHeight->setRange(48, 88);
        m_barHeight->setSingleStep(2);
        optsRow1->addWidget(m_barHeight);
        m_barFloating = new QCheckBox(QStringLiteral("Floating panel"));
        optsRow1->addWidget(m_barFloating);
        optsRow1->addStretch(1);
        box->addLayout(optsRow1);

        auto *optsRow2 = new QHBoxLayout();
        optsRow2->setSpacing(10);
        optsRow2->addWidget(new QLabel(QStringLiteral("Spacing:")));
        m_barSpacing = new QComboBox();
        m_barSpacing->addItem(QStringLiteral("Evenly Spaced"), QStringLiteral("even"));
        m_barSpacing->addItem(QStringLiteral("Fixed Gap"), QStringLiteral("fixed"));
        m_barSpacing->addItem(QStringLiteral("Compact"), QStringLiteral("compact"));
        tuneTouchCombo(m_barSpacing);
        optsRow2->addWidget(m_barSpacing, 1);
        box->addLayout(optsRow2);

        auto *btnRow = new QHBoxLayout();
        auto *applyBtn = new QPushButton(QStringLiteral("Apply Bottom Bar"));
        connect(applyBtn, &QPushButton::clicked, this, [this]() {
            QJsonArray widgets;
            for (int i = 0; i < m_barList->count(); ++i) {
                QListWidgetItem *it = m_barList->item(i);
                if (it->checkState() == Qt::Checked)
                    widgets.append(it->data(Qt::UserRole).toString());
            }
            if (widgets.isEmpty()) {
                setStatus(QStringLiteral("Select at least one bottom bar widget."));
                return;
            }
            QJsonObject cfg;
            cfg.insert(QStringLiteral("height"), m_barHeight->value());
            cfg.insert(QStringLiteral("floating"), m_barFloating->isChecked());
            const QString sp = m_barSpacing->currentData().toString();
            cfg.insert(QStringLiteral("spacing"), sp);
            cfg.insert(QStringLiteral("widgets"), widgets);
            writeTextFile(duoUserConfigDir() + QStringLiteral("/bottom-bar.json"),
                          QString::fromUtf8(QJsonDocument(cfg).toJson(QJsonDocument::Indented)));
            const int count = widgets.size();
            const int h = m_barHeight->value();
            setStatus(QStringLiteral("Applying bottom bar…"));
            runAsync(kBottomBar, {QStringLiteral("apply")}, {},
                     [this, count, sp, h](int rc, const QString &out) {
                         setStatus(rc == 0
                                       ? QStringLiteral("Applied bottom bar (%1 widgets, %2, %3px).").arg(count).arg(sp).arg(h)
                                       : QStringLiteral("Failed applying bottom bar: ") + out);
                     });
        });
        auto *resetBtn = new QPushButton(QStringLiteral("Restore Default Bar"));
        connect(resetBtn, &QPushButton::clicked, this, [this]() {
            setStatus(QStringLiteral("Restoring default bottom bar…"));
            runAsync(kBottomBar, {QStringLiteral("reset")}, {},
                     [this](int rc, const QString &out) {
                         loadBottomBarUi();
                         setStatus(rc == 0 ? QStringLiteral("Restored default bottom widget bar.")
                                           : QStringLiteral("Failed resetting bottom bar: ") + out);
                     });
        });
        btnRow->addWidget(applyBtn);
        btnRow->addStretch(1);
        btnRow->addWidget(resetBtn);
        box->addLayout(btnRow);

        loadBottomBarUi();
        return wrapScroll(page);
    }

    // ------------------------------------------------------------------
    // Page 2: Displays & Backlight (lazy + native QtDBus)
    // ------------------------------------------------------------------
    void refreshBrightnessSliders() {
        m_suppressBr = true;
        int topPct = -1, botPct = -1;
        for (const auto &d : dbusDisplays()) {
            const int pct = qBound(1, static_cast<int>(std::lround(d.brightness * 100.0 / d.maxBrightness)), 100);
            if (d.isInternal) {
                m_topDispId = d.id;
                m_topDispMax = d.maxBrightness;
                m_topSlider->setValue(pct);
                topPct = pct;
            } else {
                m_botDispId = d.id;
                m_botDispMax = d.maxBrightness;
                m_botSlider->setValue(pct);
                botPct = pct;
            }
        }
        if (topPct >= 0 && botPct >= 0)
            m_bothSlider->setValue(qRound((topPct + botPct) / 2.0));
        else if (topPct >= 0)
            m_bothSlider->setValue(topPct);
        else if (botPct >= 0)
            m_bothSlider->setValue(botPct);
        m_suppressBr = false;
    }

    void applyDisplayPct(bool isTop, int pct) {
        const QString &did = isTop ? m_topDispId : m_botDispId;
        const int mx = isTop ? m_topDispMax : m_botDispMax;
        if (did.isEmpty())
            return;
        const int hwMin = qMax(1, static_cast<int>(std::ceil(static_cast<double>(mx) / 255.0)));
        const int val = (pct <= 1) ? hwMin : qBound(hwMin, static_cast<int>(std::lround(pct * mx / 100.0)), mx);
        dbusSetBrightnessAsync(did, val);
    }

    QWidget *buildDisplaysPage() {
        auto *content = new QWidget();
        auto *box = new QVBoxLayout(content);
        box->setContentsMargins(8, 8, 8, 8);
        box->setSpacing(12);

        box->addWidget(makeSectionLabel(QStringLiteral("Display Brightness")));

        auto *grid = new QGridLayout();
        grid->setHorizontalSpacing(12);
        grid->setVerticalSpacing(10);

        auto makeSlider = []() {
            auto *s = new TouchSlider(Qt::Horizontal);
            s->setRange(1, 100);
            return s;
        };
        m_bothSlider = makeSlider();
        m_topSlider = makeSlider();
        m_botSlider = makeSlider();
        auto *bothVal = new QLabel(QStringLiteral("--%"));
        auto *topVal = new QLabel(QStringLiteral("--%"));
        auto *botVal = new QLabel(QStringLiteral("--%"));

        grid->addWidget(new QLabel(QStringLiteral("Both Screens:")), 0, 0);
        grid->addWidget(m_bothSlider, 0, 1);
        grid->addWidget(bothVal, 0, 2);
        grid->addWidget(new QLabel(QStringLiteral("Top Screen:")), 1, 0);
        grid->addWidget(m_topSlider, 1, 1);
        grid->addWidget(topVal, 1, 2);
        grid->addWidget(new QLabel(QStringLiteral("Bottom Screen:")), 2, 0);
        grid->addWidget(m_botSlider, 2, 1);
        grid->addWidget(botVal, 2, 2);
        box->addLayout(grid);

        connect(m_bothSlider, &QSlider::valueChanged, this, [this, bothVal](int pct) {
            bothVal->setText(QString::number(pct) + QStringLiteral("%"));
            if (m_suppressBr)
                return;
            m_suppressBr = true;
            m_topSlider->setValue(pct);
            m_botSlider->setValue(pct);
            m_suppressBr = false;
            applyDisplayPct(true, pct);
            applyDisplayPct(false, pct);
            setStatus(QStringLiteral("Both screens brightness: %1%").arg(pct));
        });
        connect(m_topSlider, &QSlider::valueChanged, this, [this, topVal](int pct) {
            topVal->setText(QString::number(pct) + QStringLiteral("%"));
            if (m_suppressBr)
                return;
            applyDisplayPct(true, pct);
            m_suppressBr = true;
            m_bothSlider->setValue(qRound((m_topSlider->value() + m_botSlider->value()) / 2.0));
            m_suppressBr = false;
            setStatus(QStringLiteral("Top screen brightness: %1%").arg(pct));
        });
        connect(m_botSlider, &QSlider::valueChanged, this, [this, botVal](int pct) {
            botVal->setText(QString::number(pct) + QStringLiteral("%"));
            if (m_suppressBr)
                return;
            applyDisplayPct(false, pct);
            m_suppressBr = true;
            m_bothSlider->setValue(qRound((m_topSlider->value() + m_botSlider->value()) / 2.0));
            m_suppressBr = false;
            setStatus(QStringLiteral("Bottom screen brightness: %1%").arg(pct));
        });

        refreshBrightnessSliders();

        auto *btnGrid = new QGridLayout();
        btnGrid->setSpacing(8);
        auto *togBtn = new QPushButton(QStringLiteral("Toggle Bottom Screen"));
        connect(togBtn, &QPushButton::clicked, this, [this]() {
            runAsync(QStringLiteral("/usr/local/bin/duo-backkey"), {QStringLiteral("--toggle-bottom")}, {},
                     [this](int rc, const QString &out) {
                         const QString state = out.section(u'\n', -1).trimmed();
                         setStatus(rc == 0 ? QStringLiteral("Bottom screen turned ") + state + QStringLiteral(".")
                                           : QStringLiteral("Toggle failed: ") + out);
                     });
        });
        auto *detBtn = new QPushButton(QStringLiteral("Re-detect Bottom Screen"));
        connect(detBtn, &QPushButton::clicked, this, [this]() {
            runAsync(QStringLiteral("sudo"), {QStringLiteral("-n"), QStringLiteral("/usr/local/bin/duo-bottom-detect")}, {},
                     [this](int rc, const QString &) {
                         setStatus(rc == 0 ? QStringLiteral("Bottom screen detected.") : QStringLiteral("Bottom screen detection failed."));
                     });
        });
        auto *refBtn = new QPushButton(QStringLiteral("Refresh Sliders"));
        connect(refBtn, &QPushButton::clicked, this, &MainWindow::refreshBrightnessSliders);
        btnGrid->addWidget(togBtn, 0, 0);
        btnGrid->addWidget(refBtn, 0, 1);
        btnGrid->addWidget(detBtn, 1, 0, 1, 2);
        box->addLayout(btnGrid);

        box->addStretch(1);
        return wrapScroll(content);
    }

    // ------------------------------------------------------------------
    // Page 3: Keyboard (Duo Keyboard / duo-kbd)
    // ------------------------------------------------------------------
    static bool readBoolConfig(const QString &path, bool defaultVal) {
        const QString v = readTrimmed(path);
        if (v.isEmpty())
            return defaultVal;
        if (v.startsWith(u'0') || v.compare(QLatin1String("off"), Qt::CaseInsensitive) == 0 ||
            v.compare(QLatin1String("false"), Qt::CaseInsensitive) == 0) {
            return false;
        }
        return true;
    }

    static QString findProcessPid(const QString &commName) {
        QDir proc(QStringLiteral("/proc"));
        for (const QString &entry : proc.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            bool ok = false;
            entry.toInt(&ok);
            if (!ok)
                continue;
            if (readTrimmed(QStringLiteral("/proc/") + entry + QStringLiteral("/comm")) == commName)
                return entry;
        }
        return {};
    }

    QString findSherpaLibraryPath() const {
        const QString home = QDir::homePath();
        for (const QString &cand : {
                 QStringLiteral("/usr/local/lib/sherpa-onnx/libsherpa-onnx-c-api.so"),
                 QStringLiteral("/usr/local/lib/libsherpa-onnx-c-api.so"),
                 QStringLiteral("/usr/lib/aarch64-linux-gnu/libsherpa-onnx-c-api.so"),
                 home + QStringLiteral("/.local/lib/sherpa-onnx/libsherpa-onnx-c-api.so"),
                 home + QStringLiteral("/.local/lib/libsherpa-onnx-c-api.so"),
             }) {
            if (QFileInfo::exists(cand))
                return cand;
        }
        return {};
    }

    static bool isValidStreamingModelDir(const QString &dirPath, qint64 *outBytes = nullptr) {
        const QDir dir(dirPath);
        if (!dir.exists())
            return false;
        bool hasEnc = false, hasDec = false, hasJoi = false, hasTok = false;
        qint64 totalBytes = 0;
        for (const QFileInfo &fi : dir.entryInfoList(QDir::Files | QDir::Readable)) {
            const QString name = fi.fileName();
            if (name == QLatin1String("tokens.txt")) {
                hasTok = true;
                totalBytes += fi.size();
            } else if (name.startsWith(QLatin1String("encoder")) && name.endsWith(QLatin1String(".onnx"))) {
                hasEnc = true;
                totalBytes += fi.size();
            } else if (name.startsWith(QLatin1String("decoder")) && name.endsWith(QLatin1String(".onnx"))) {
                hasDec = true;
                totalBytes += fi.size();
            } else if (name.startsWith(QLatin1String("joiner")) && name.endsWith(QLatin1String(".onnx"))) {
                hasJoi = true;
                totalBytes += fi.size();
            }
        }
        if (outBytes)
            *outBytes = totalBytes;
        return hasEnc && hasDec && hasJoi && hasTok;
    }

    static int streamingModelRank(const QString &dirName) {
        if (dirName == QLatin1String("streaming-zipformer-en"))
            return 0;
        if (dirName.contains(QLatin1String("kroko"), Qt::CaseInsensitive))
            return 1;
        if (dirName.contains(QLatin1String("20m"), Qt::CaseInsensitive))
            return 2;
        return 5;
    }

    QStringList discoverStreamingVoiceModels() const {
        const QString home = QDir::homePath();
        const QStringList roots = {
            home + QStringLiteral("/.local/share/duo-kbd/models"),
            QStringLiteral("/home/duo/.local/share/duo-kbd/models"),
            QStringLiteral("/usr/local/share/duo-kbd/models"),
            QStringLiteral("/usr/share/duo-kbd/models"),
        };
        QStringList out;
        for (const QString &rPath : roots) {
            const QDir root(rPath);
            if (!root.exists())
                continue;
            for (const QString &sub : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
                const QString full = QFileInfo(root.absoluteFilePath(sub)).canonicalFilePath();
                if (!full.isEmpty() && !out.contains(full) && isValidStreamingModelDir(full))
                    out.append(full);
            }
        }
        std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
            const QString fa = QFileInfo(a).fileName();
            const QString fb = QFileInfo(b).fileName();
            const int ra = streamingModelRank(fa);
            const int rb = streamingModelRank(fb);
            return (ra != rb) ? (ra < rb) : (fa < fb);
        });
        return out;
    }

    void reloadDuoKbdPrefs() {
        QProcess::startDetached(QStringLiteral("pkill"),
                                {QStringLiteral("-HUP"), QStringLiteral("-x"), QStringLiteral("duo-kbd")});
    }

    void triggerTestHapticPulse() {
        auto testBit = [](const unsigned long *bits, int bit) {
            const int word = bit / static_cast<int>(sizeof(unsigned long) * 8);
            const int off = bit % static_cast<int>(sizeof(unsigned long) * 8);
            return (bits[word] & (1UL << off)) != 0;
        };

        QDir sysIn(QStringLiteral("/sys/class/input"));
        QString devPath;
        for (const QString &entry : sysIn.entryList({QStringLiteral("event*")}, QDir::Dirs)) {
            const QString n = readTrimmed(sysIn.filePath(entry) + QStringLiteral("/device/name"));
            if (n.contains(QLatin1String("aw86927"), Qt::CaseInsensitive) ||
                n.contains(QLatin1String("haptics"), Qt::CaseInsensitive)) {
                devPath = QStringLiteral("/dev/input/") + entry;
                break;
            }
        }
        if (devPath.isEmpty()) {
            setStatus(QStringLiteral("Haptics unavailable."));
            return;
        }

        const int fd = ::open(devPath.toLocal8Bit().constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) {
            setStatus(QStringLiteral("Haptics permission error."));
            return;
        }

        unsigned long evBits[(EV_MAX / (sizeof(unsigned long) * 8)) + 1]{};
        unsigned long ffBits[(FF_MAX / (sizeof(unsigned long) * 8)) + 1]{};
        if (::ioctl(fd, EVIOCGBIT(0, sizeof(evBits)), evBits) < 0 || !testBit(evBits, EV_FF) ||
            ::ioctl(fd, EVIOCGBIT(EV_FF, sizeof(ffBits)), ffBits) < 0 || !testBit(ffBits, FF_RUMBLE)) {
            ::close(fd);
            setStatus(QStringLiteral("Haptics not supported."));
            return;
        }

        struct input_event gain{};
        gain.type = EV_FF;
        gain.code = FF_GAIN;
        gain.value = 0xFFFF;
        (void)::write(fd, &gain, sizeof(gain));

        struct ff_effect eff{};
        eff.type = FF_RUMBLE;
        eff.id = -1;
        eff.u.rumble.strong_magnitude = 0x9000;
        eff.u.rumble.weak_magnitude = 0x9000;
        eff.replay.length = 26;
        if (::ioctl(fd, EVIOCSFF, &eff) < 0) {
            ::close(fd);
            setStatus(QStringLiteral("Haptic test failed."));
            return;
        }

        struct input_event play{};
        play.type = EV_FF;
        play.code = static_cast<uint16_t>(eff.id);
        play.value = 1;
        (void)::write(fd, &play, sizeof(play));

        const int effId = eff.id;
        QTimer::singleShot(45, this, [fd, effId]() {
            ::ioctl(fd, EVIOCRMFF, effId);
            ::close(fd);
        });
        setStatus(QStringLiteral("Haptic test pulse sent."));
    }

    void refreshKeyboardInfo() {
        if (!m_kbdStatusLbl)
            return;
        const QString pid = findProcessPid(QStringLiteral("duo-kbd"));
        const QString xdg = qEnvironmentVariable("XDG_RUNTIME_DIR",
                                               QStringLiteral("/run/user/%1").arg(static_cast<qulonglong>(::getuid())));
        const bool shown = QFileInfo::exists(xdg + QStringLiteral("/duo-osk.on"));

        const QString curH = readTrimmed(duoUserConfigDir() + QStringLiteral("/kbd-height"), QStringLiteral("420"));
        const QString curLp = readTrimmed(duoUserConfigDir() + QStringLiteral("/kbd-longpress-ms"), QStringLiteral("320"));
        const bool hapOn = readBoolConfig(duoUserConfigDir() + QStringLiteral("/kbd-haptics"), true);
        const bool prevOn = readBoolConfig(duoUserConfigDir() + QStringLiteral("/kbd-preview"), true);
        const bool slideOn = readBoolConfig(duoUserConfigDir() + QStringLiteral("/kbd-space-slide"), true);
        const bool rclickOn = readBoolConfig(duoUserConfigDir() + QStringLiteral("/touch-longpress-rclick"), true);

        const QString voiceModelPref = readTrimmed(duoUserConfigDir() + QStringLiteral("/kbd-voice-model-dir"), QStringLiteral("auto"));
        const bool voicePrewarmOn = readBoolConfig(duoUserConfigDir() + QStringLiteral("/kbd-voice-prewarm"), true);
        const bool voiceSpaceOn = readBoolConfig(duoUserConfigDir() + QStringLiteral("/kbd-voice-trailing-space"), false);

        const QString sherpaLib = findSherpaLibraryPath();
        const QStringList voiceModels = discoverStreamingVoiceModels();

        QString activeModelName = QStringLiteral("None");
        if (voiceModelPref != QStringLiteral("auto") && isValidStreamingModelDir(voiceModelPref))
            activeModelName = QFileInfo(voiceModelPref).fileName();
        else if (!voiceModels.isEmpty())
            activeModelName = QFileInfo(voiceModels.first()).fileName();

        m_kbdStatusLbl->setText(
            QStringLiteral("Status: %1  ·  Overlay: %2\n"
                           "Height: %3 px  ·  Haptics: %4  ·  Key Preview: %5")
                .arg(pid.isEmpty() ? QStringLiteral("Stopped") : QStringLiteral("Running"),
                     shown ? QStringLiteral("Visible") : QStringLiteral("Hidden"),
                     curH,
                     hapOn ? QStringLiteral("On") : QStringLiteral("Off"),
                     prevOn ? QStringLiteral("On") : QStringLiteral("Off")));

        if (m_voiceStatusLbl) {
            m_voiceStatusLbl->setText(
                QStringLiteral("Voice Engine: %1  ·  Models: %2\n"
                               "Active: %3  ·  Instant Start: %4")
                    .arg(sherpaLib.isEmpty() ? QStringLiteral("Unavailable") : QStringLiteral("Ready"),
                         QString::number(voiceModels.size()),
                         activeModelName,
                         voicePrewarmOn ? QStringLiteral("On") : QStringLiteral("Off")));
        }

        setActiveGroup(m_kbdHeightBtns, curH);
        setActiveGroup(m_kbdLpBtns, curLp);

        m_suppressToggles = true;
        if (m_kbdVibCheck) m_kbdVibCheck->setChecked(hapOn);
        if (m_uiHapticsCheck) {
            const bool uiHapOn = readTrimmed(duoUserConfigDir() + QStringLiteral("/ui-haptics"), QStringLiteral("on"))
                                     .compare(QStringLiteral("off"), Qt::CaseInsensitive) != 0;
            m_uiHapticsCheck->setChecked(uiHapOn);
        }
        if (m_kbdPreviewCheck) m_kbdPreviewCheck->setChecked(prevOn);
        if (m_kbdSlideCheck) m_kbdSlideCheck->setChecked(slideOn);
        if (m_touchRclickCheck) m_touchRclickCheck->setChecked(rclickOn);

        if (m_voiceModelCombo) {
            m_voiceModelCombo->clear();
            m_voiceModelCombo->addItem(QStringLiteral("Auto (Recommended)"),
                                       QStringLiteral("auto"));
            int selIdx = 0;
            for (const QString &mp : voiceModels) {
                qint64 bytes = 0;
                isValidStreamingModelDir(mp, &bytes);
                const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
                const QString dirName = QFileInfo(mp).fileName();
                QString label;
                if (dirName == QLatin1String("streaming-zipformer-en")) {
                    label = QStringLiteral("High Accuracy (%1 MB)").arg(mb, 0, 'f', 1);
                } else if (dirName.contains(QLatin1String("20m"), Qt::CaseInsensitive)) {
                    label = QStringLiteral("Compact & Fast (%1 MB)").arg(mb, 0, 'f', 1);
                } else {
                    label = QStringLiteral("%1 (%2 MB)").arg(dirName).arg(mb, 0, 'f', 1);
                }
                m_voiceModelCombo->addItem(label, mp);
                if (mp == voiceModelPref || QFileInfo(voiceModelPref).canonicalFilePath() == mp)
                    selIdx = m_voiceModelCombo->count() - 1;
            }
            m_voiceModelCombo->setCurrentIndex(selIdx);
        }
        if (m_voicePrewarmCheck) m_voicePrewarmCheck->setChecked(voicePrewarmOn);
        if (m_voiceSpaceCheck) m_voiceSpaceCheck->setChecked(voiceSpaceOn);
        m_suppressToggles = false;
    }

    QWidget *buildKeyboardPage() {
        auto *content = new QWidget();
        auto *box = new QVBoxLayout(content);
        box->setContentsMargins(8, 8, 8, 8);
        box->setSpacing(10);

        box->addWidget(makeSectionLabel(QStringLiteral("On-Screen Keyboard")));

        m_kbdStatusLbl = new QLabel();
        m_kbdStatusLbl->setWordWrap(true);
        m_kbdStatusLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_kbdStatusLbl->setProperty("duoMono", true);
        box->addWidget(m_kbdStatusLbl);

        auto *actGrid = new QGridLayout();
        actGrid->setSpacing(8);
        auto *togBtn = new QPushButton(QStringLiteral("Show / Hide Keyboard"));
        connect(togBtn, &QPushButton::clicked, this, [this]() {
            runAsync(QStringLiteral("/usr/local/bin/duo-osk"), {QStringLiteral("toggle")}, {},
                     [this](int, const QString &) {
                         QTimer::singleShot(150, this, &MainWindow::refreshKeyboardInfo);
                         setStatus(QStringLiteral("Toggled keyboard."));
                     });
        });
        auto *rstBtn = new QPushButton(QStringLiteral("Restart Keyboard"));
        connect(rstBtn, &QPushButton::clicked, this, [this]() {
            runAsync(QStringLiteral("/usr/local/bin/duo-osk"), {QStringLiteral("restart")}, {},
                     [this](int, const QString &) {
                         QTimer::singleShot(250, this, &MainWindow::refreshKeyboardInfo);
                         setStatus(QStringLiteral("Restarted keyboard."));
                     });
        });
        auto *refBtn = new QPushButton(QStringLiteral("Refresh Status"));
        connect(refBtn, &QPushButton::clicked, this, &MainWindow::refreshKeyboardInfo);
        actGrid->addWidget(togBtn, 0, 0);
        actGrid->addWidget(rstBtn, 0, 1);
        actGrid->addWidget(refBtn, 1, 0, 1, 2);
        box->addLayout(actGrid);

        box->addWidget(makeSectionLabel(QStringLiteral("Keyboard Height")));
        auto *hGrid = new QGridLayout();
        hGrid->setSpacing(8);
        int hIdx = 0;
        for (const auto &[px, lbl] : QVector<QPair<QString, QString>>{
                 {QStringLiteral("340"), QStringLiteral("Compact")},
                 {QStringLiteral("420"), QStringLiteral("Standard")},
                 {QStringLiteral("490"), QStringLiteral("Tall")},
                 {QStringLiteral("560"), QStringLiteral("Full")},
             }) {
            auto *b = new QPushButton(lbl);
            connect(b, &QPushButton::clicked, this, [this, px]() {
                writeTextFile(duoUserConfigDir() + QStringLiteral("/kbd-height"), px + QStringLiteral("\n"));
                setActiveGroup(m_kbdHeightBtns, px);
                runAsync(QStringLiteral("/usr/local/bin/duo-osk"), {QStringLiteral("restart")}, {},
                         [this](int, const QString &) {
                             QTimer::singleShot(250, this, &MainWindow::refreshKeyboardInfo);
                         });
                setStatus(QStringLiteral("Keyboard height updated."));
            });
            hGrid->addWidget(b, hIdx / 2, hIdx % 2);
            ++hIdx;
            m_kbdHeightBtns.insert(px, b);
        }
        box->addLayout(hGrid);

        box->addWidget(makeSectionLabel(QStringLiteral("Haptics")));
        auto *vibRow = new QHBoxLayout();
        m_kbdVibCheck = new QCheckBox(QStringLiteral("Key press haptics"));
        connect(m_kbdVibCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_suppressToggles)
                return;
            writeTextFile(duoUserConfigDir() + QStringLiteral("/kbd-haptics"),
                          on ? QStringLiteral("1\n") : QStringLiteral("0\n"));
            reloadDuoKbdPrefs();
            QTimer::singleShot(80, this, &MainWindow::refreshKeyboardInfo);
            setStatus(QStringLiteral("Keyboard haptics ") + (on ? QStringLiteral("enabled.") : QStringLiteral("disabled.")));
        });
        auto *testVibBtn = new QPushButton(QStringLiteral("Test Haptics"));
        connect(testVibBtn, &QPushButton::clicked, this, &MainWindow::triggerTestHapticPulse);
        vibRow->addWidget(m_kbdVibCheck);
        vibRow->addStretch(1);
        vibRow->addWidget(testVibBtn);
        box->addLayout(vibRow);

        box->addWidget(makeSectionLabel(QStringLiteral("Typing")));
        auto *lpRow = new QHBoxLayout();
        for (const auto &[ms, lbl] : QVector<QPair<QString, QString>>{
                 {QStringLiteral("250"), QStringLiteral("Fast (250 ms)")},
                 {QStringLiteral("320"), QStringLiteral("Default (320 ms)")},
                 {QStringLiteral("450"), QStringLiteral("Slow (450 ms)")},
             }) {
            auto *b = new QPushButton(lbl);
            connect(b, &QPushButton::clicked, this, [this, ms]() {
                writeTextFile(duoUserConfigDir() + QStringLiteral("/kbd-longpress-ms"), ms + QStringLiteral("\n"));
                setActiveGroup(m_kbdLpBtns, ms);
                reloadDuoKbdPrefs();
                QTimer::singleShot(80, this, &MainWindow::refreshKeyboardInfo);
                setStatus(QStringLiteral("Long-press delay set to ") + ms + QStringLiteral(" ms."));
            });
            lpRow->addWidget(b);
            m_kbdLpBtns.insert(ms, b);
        }
        lpRow->addStretch(1);
        box->addLayout(lpRow);

        m_kbdPreviewCheck = new QCheckBox(QStringLiteral("Show key preview"));
        connect(m_kbdPreviewCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_suppressToggles)
                return;
            writeTextFile(duoUserConfigDir() + QStringLiteral("/kbd-preview"),
                          on ? QStringLiteral("1\n") : QStringLiteral("0\n"));
            reloadDuoKbdPrefs();
            QTimer::singleShot(80, this, &MainWindow::refreshKeyboardInfo);
            setStatus(QStringLiteral("Key preview ") + (on ? QStringLiteral("enabled.") : QStringLiteral("disabled.")));
        });
        box->addWidget(m_kbdPreviewCheck);

        m_kbdSlideCheck = new QCheckBox(QStringLiteral("Spacebar cursor control"));
        connect(m_kbdSlideCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_suppressToggles)
                return;
            writeTextFile(duoUserConfigDir() + QStringLiteral("/kbd-space-slide"),
                          on ? QStringLiteral("1\n") : QStringLiteral("0\n"));
            reloadDuoKbdPrefs();
            QTimer::singleShot(80, this, &MainWindow::refreshKeyboardInfo);
            setStatus(QStringLiteral("Spacebar cursor control ") + (on ? QStringLiteral("enabled.") : QStringLiteral("disabled.")));
        });
        box->addWidget(m_kbdSlideCheck);

        auto *clipClearBtn = new QPushButton(QStringLiteral("Clear Clipboard History"));
        connect(clipClearBtn, &QPushButton::clicked, this, [this]() {
            QFile::remove(QDir::homePath() + QStringLiteral("/.cache/duo-kbd/clipboard.tsv"));
            reloadDuoKbdPrefs();
            setStatus(QStringLiteral("Cleared clipboard history."));
        });
        auto *clipRow = new QHBoxLayout();
        clipRow->addWidget(clipClearBtn);
        clipRow->addStretch(1);
        box->addLayout(clipRow);

        box->addWidget(makeSectionLabel(QStringLiteral("Voice Dictation")));

        m_voiceStatusLbl = new QLabel();
        m_voiceStatusLbl->setWordWrap(true);
        m_voiceStatusLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_voiceStatusLbl->setProperty("duoMono", true);
        box->addWidget(m_voiceStatusLbl);

        auto *vmRow = new QHBoxLayout();
        vmRow->addWidget(new QLabel(QStringLiteral("Voice model:")));
        m_voiceModelCombo = new QComboBox();
        tuneTouchCombo(m_voiceModelCombo);
        connect(m_voiceModelCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
            if (m_suppressToggles || idx < 0)
                return;
            const QString val = m_voiceModelCombo->itemData(idx).toString();
            writeTextFile(duoUserConfigDir() + QStringLiteral("/kbd-voice-model-dir"), val + QStringLiteral("\n"));
            reloadDuoKbdPrefs();
            QTimer::singleShot(120, this, &MainWindow::refreshKeyboardInfo);
            setStatus(QStringLiteral("Voice model updated."));
        });
        vmRow->addWidget(m_voiceModelCombo, 1);
        box->addLayout(vmRow);

        m_voicePrewarmCheck = new QCheckBox(QStringLiteral("Keep voice engine ready in memory"));
        connect(m_voicePrewarmCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_suppressToggles)
                return;
            writeTextFile(duoUserConfigDir() + QStringLiteral("/kbd-voice-prewarm"),
                          on ? QStringLiteral("1\n") : QStringLiteral("0\n"));
            reloadDuoKbdPrefs();
            QTimer::singleShot(120, this, &MainWindow::refreshKeyboardInfo);
            setStatus(on ? QStringLiteral("Instant voice start enabled.")
                         : QStringLiteral("Instant voice start disabled."));
        });
        box->addWidget(m_voicePrewarmCheck);

        m_voiceSpaceCheck = new QCheckBox(QStringLiteral("Add space after dictation"));
        connect(m_voiceSpaceCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_suppressToggles)
                return;
            writeTextFile(duoUserConfigDir() + QStringLiteral("/kbd-voice-trailing-space"),
                          on ? QStringLiteral("1\n") : QStringLiteral("0\n"));
            reloadDuoKbdPrefs();
            QTimer::singleShot(80, this, &MainWindow::refreshKeyboardInfo);
            setStatus(QStringLiteral("Voice trailing space ") + (on ? QStringLiteral("enabled.") : QStringLiteral("disabled.")));
        });
        box->addWidget(m_voiceSpaceCheck);

        box->addStretch(1);
        refreshKeyboardInfo();
        return wrapScroll(content);
    }

    // ------------------------------------------------------------------
    // Page 4: Power & Cooling (lazy + live zero-blocking sysfs telemetry + native QtDBus)
    // ------------------------------------------------------------------
    static QString normalizeFanProfileKey(const QString &raw) {
        const QString k = raw.trimmed().toLower();
        if (k == QLatin1String("quiet"))
            return QStringLiteral("quiet");
        if (k == QLatin1String("performance") || k == QLatin1String("max"))
            return QStringLiteral("performance");
        return QStringLiteral("balanced");
    }

    static QString fanProfileLabel(const QString &key) {
        if (key == QLatin1String("quiet"))
            return QStringLiteral("Quiet");
        if (key == QLatin1String("performance"))
            return QStringLiteral("Max Override");
        return QStringLiteral("Balanced");
    }

    static int detectGpuHwMaxMhz() {
        const QString raw = readTrimmed(QStringLiteral("/sys/class/devfreq/5900000.gpu/available_frequencies"));
        qulonglong maxHz = 0;
        for (const QString &tok : raw.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts)) {
            bool ok = false;
            const qulonglong hz = tok.toULongLong(&ok);
            if (ok && hz > maxHz)
                maxHz = hz;
        }
        if (maxHz >= 1000000ULL)
            return static_cast<int>((maxHz + 500000ULL) / 1000000ULL);
        return 950;
    }

    static QString fanProfileSubtitle(const QString &key, int gpuMaxMhz = 950) {
        const int gpuMax = gpuMaxMhz > 0 ? gpuMaxMhz : 950;
        if (key == QLatin1String("quiet"))
            return QStringLiteral("Quiet: Whisper airflow (≤60 PWM) · A73 1.40 GHz / GPU 600 MHz · 0 mA USB drain.");
        if (key == QLatin1String("performance"))
            return QStringLiteral("Max Override: Uncapped clocks (A73 2.02 GHz / GPU %1 MHz) & full fan · may drain on 1.5 A USB.").arg(gpuMax);
        return QStringLiteral("Balanced (Default): Quiet & fast (≤80 PWM) · A73 2.02 GHz / GPU %1 MHz · CPU-first 76 °C thermal shield.").arg(gpuMax);
    }

    void discoverTelemetryPaths() {
        if (m_telemetryDiscovered)
            return;
        m_telemetryDiscovered = true;

        QDir hwDir(QStringLiteral("/sys/class/hwmon"));
        for (const QString &entry : hwDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (readTrimmed(hwDir.filePath(entry) + QStringLiteral("/name")) == QLatin1String("pwmfan")) {
                m_fanHwmonDir = hwDir.filePath(entry);
                break;
            }
        }

        QDir iioDir(QStringLiteral("/sys/bus/iio/devices"));
        for (const QString &entry : iioDir.entryList({QStringLiteral("iio:device*")}, QDir::Dirs)) {
            const QString cand = iioDir.filePath(entry);
            if (QFileInfo::exists(cand + QStringLiteral("/in_voltage_usb_in_i_uv_input"))) {
                m_pmiIioDir = cand;
                break;
            }
        }

        QDir tzDir(QStringLiteral("/sys/class/thermal"));
        for (const QString &entry : tzDir.entryList({QStringLiteral("thermal_zone*")}, QDir::Dirs)) {
            const QString base = tzDir.filePath(entry);
            const QString ztype = readTrimmed(base + QStringLiteral("/type"));
            if (ztype.startsWith(QLatin1String("cpuss")) || ztype.startsWith(QLatin1String("cpu-")))
                m_cpuTempPaths.append(base + QStringLiteral("/temp"));
            else if (ztype.startsWith(QLatin1String("gpu")))
                m_gpuTempPaths.append(base + QStringLiteral("/temp"));
        }
    }

    void refreshPowerTelemetry() {
        if (!m_thermalLbl)
            return;
        discoverTelemetryPaths();

        const QString fanProf = normalizeFanProfileKey(readTrimmed(kFanFile, QStringLiteral("balanced")));
        const QString fanOvRaw = readTrimmed(QStringLiteral("/run/duo-gamemode/fan-override"));
        const QString effProf = fanOvRaw.isEmpty() ? fanProf : normalizeFanProfileKey(fanOvRaw);
        QString fanDisp = fanProfileLabel(effProf);
        if (!fanOvRaw.isEmpty() && effProf != fanProf)
            fanDisp += QStringLiteral(" (Game)");

        QString rpmStr = QStringLiteral("?");
        QString pwmPctStr = QStringLiteral("?");
        if (!m_fanHwmonDir.isEmpty()) {
            bool okRpm = false;
            const int rpmVal = readTrimmed(m_fanHwmonDir + QStringLiteral("/fan1_input")).toInt(&okRpm);
            if (okRpm)
                rpmStr = QLocale::c().toString(rpmVal);
            bool okPwm = false;
            const int pwmVal = readTrimmed(m_fanHwmonDir + QStringLiteral("/pwm1")).toInt(&okPwm);
            if (okPwm)
                pwmPctStr = QString::number(qBound(0, static_cast<int>(std::lround(pwmVal * 100.0 / 255.0)), 100)) + QLatin1Char('%');
        }

        double cpuMaxC = 0.0;
        for (const QString &p : m_cpuTempPaths) {
            bool ok = false;
            const int mc = readTrimmed(p).toInt(&ok);
            if (ok)
                cpuMaxC = qMax(cpuMaxC, mc / 1000.0);
        }
        double gpuMaxC = 0.0;
        for (const QString &p : m_gpuTempPaths) {
            bool ok = false;
            const int mc = readTrimmed(p).toInt(&ok);
            if (ok)
                gpuMaxC = qMax(gpuMaxC, mc / 1000.0);
        }

        // Calibrated PMI632 USB-C input power: in_voltage_usb_in_i_uv_input (0.4 V/A -> 2.5e-6 A/uV) * VBUS (uV * 1e-6)
        QString usbStr = QStringLiteral("Unplugged");
        if (!m_pmiIioDir.isEmpty()) {
            bool okI = false, okV = false;
            const double iUv = readTrimmed(m_pmiIioDir + QStringLiteral("/in_voltage_usb_in_i_uv_input")).toDouble(&okI);
            const double vUv = readTrimmed(m_pmiIioDir + QStringLiteral("/in_voltage_usb_in_v_div_16_input")).toDouble(&okV);
            const double usbV = vUv * 1e-6;
            if (okI && okV && usbV >= 3.5) {
                const double usbW = (iUv * 2.5e-6) * usbV;
                usbStr = QStringLiteral("%1 W").arg(qMax(0.0, usbW), 0, 'f', 1);
            }
        }

        const QString cap = readTrimmed(kBatDir + QStringLiteral("/capacity"), QStringLiteral("?"));
        const QString bstat = readTrimmed(kBatDir + QStringLiteral("/status"), QStringLiteral("?"));
        const QString cStart = readTrimmed(kBatDir + QStringLiteral("/charge_control_start_threshold"), QStringLiteral("?"));
        const QString cEnd = readTrimmed(kBatDir + QStringLiteral("/charge_control_end_threshold"), QStringLiteral("?"));

        QString batNetStr = QStringLiteral("?");
        bool okBI = false, okBV = false;
        const double batIuA = readTrimmed(kBatDir + QStringLiteral("/current_now")).toDouble(&okBI);
        const double batVuV = readTrimmed(kBatDir + QStringLiteral("/voltage_now")).toDouble(&okBV);
        if (okBI && okBV) {
            const double batW = (batIuA * 1e-6) * (batVuV * 1e-6);
            if (std::abs(batW) < 0.05)
                batNetStr = QStringLiteral("0.0 W");
            else
                batNetStr = QStringLiteral("%1%2 W").arg(batW > 0.0 ? QStringLiteral("+") : QStringLiteral("-"))
                                                    .arg(std::abs(batW), 0, 'f', 1);
        }

        m_thermalLbl->setText(
            QStringLiteral("Fan: %1 · %2 RPM (%3)  ·  CPU %4°C  GPU %5°C")
                .arg(fanDisp, rpmStr, pwmPctStr,
                     QString::number(cpuMaxC, 'f', 1),
                     QString::number(gpuMaxC, 'f', 1)));

        if (m_powerTelLbl) {
            m_powerTelLbl->setText(
                QStringLiteral("USB: %1  ·  Bat Net: %2  ·  Bat: %3% (%4)")
                    .arg(usbStr, batNetStr, cap, bstat));
        }
        if (m_powerMetaLbl) {
            m_powerMetaLbl->setText(
                QStringLiteral("Charge Limit: %1–%2%  ·  OS Power Mode: %3")
                    .arg(cStart, cEnd, m_cachedPowerProfile));
        }
        if (m_fanDescLbl)
            m_fanDescLbl->setText(fanProfileSubtitle(fanProf, detectGpuHwMaxMhz()));

        setActiveGroup(m_fanBtns, fanProf);
    }

    void refreshPowerInfo() {
        m_cachedPowerProfile = dbusGetPowerProfile();
        refreshPowerTelemetry();

        const QString cEnd = readTrimmed(kBatDir + QStringLiteral("/charge_control_end_threshold"), QStringLiteral("?"));
        setActiveGroup(m_chgBtns, m_chgBtns.contains(cEnd) ? cEnd : QString());
        setActiveGroup(m_ppBtns, m_ppBtns.contains(m_cachedPowerProfile) ? m_cachedPowerProfile : QString());

        bool okEnd = false;
        const int endInt = cEnd.toInt(&okEnd);
        if (okEnd) {
            m_suppressChg = true;
            m_chgSlider->setValue(qBound(70, endInt, 100));
            m_suppressChg = false;
        }

        const bool lidActive = dbusServiceActiveState(QStringLiteral("duo-lid.service")) == QStringLiteral("active");
        const bool boostActive = dbusServiceActiveState(QStringLiteral("duo-input-boost.service")) == QStringLiteral("active");
        m_suppressToggles = true;
        m_lidCheck->setChecked(lidActive);
        m_boostCheck->setChecked(boostActive);
        m_suppressToggles = false;
    }

    QWidget *buildPowerPage() {
        auto *content = new QWidget();
        auto *box = new QVBoxLayout(content);
        box->setContentsMargins(8, 8, 8, 8);
        box->setSpacing(10);

        // Live zero-blocking hardware telemetry card (USB-C W, Battery Net ±W, Fan RPM/PWM%, CPU/GPU °C)
        auto *telCard = new QFrame();
        telCard->setObjectName(QStringLiteral("TelemetryCard"));
        auto *telLay = new QVBoxLayout(telCard);
        telLay->setContentsMargins(12, 8, 12, 8);
        telLay->setSpacing(3);

        m_thermalLbl = new QLabel();
        m_thermalLbl->setWordWrap(true);
        m_thermalLbl->setProperty("duoTelHead", true);
        telLay->addWidget(m_thermalLbl);

        m_powerTelLbl = new QLabel();
        m_powerTelLbl->setWordWrap(true);
        m_powerTelLbl->setProperty("duoTelPower", true);
        telLay->addWidget(m_powerTelLbl);

        m_powerMetaLbl = new QLabel();
        m_powerMetaLbl->setWordWrap(true);
        m_powerMetaLbl->setProperty("duoDesc", true);
        telLay->addWidget(m_powerMetaLbl);

        box->addWidget(telCard);

        box->addWidget(makeSectionLabel(QStringLiteral("Thermal & Fan Profile")));
        auto *fanRow = new QHBoxLayout();
        fanRow->setSpacing(8);
        for (const auto &[prof, desc] : QVector<QPair<QString, QString>>{
                 {QStringLiteral("quiet"), QStringLiteral("Quiet")},
                 {QStringLiteral("balanced"), QStringLiteral("Balanced")},
                 {QStringLiteral("performance"), QStringLiteral("Max Override")},
             }) {
            auto *b = new QPushButton(desc);
            connect(b, &QPushButton::clicked, this, [this, prof, desc]() {
                runAsync(QStringLiteral("sudo"), {QStringLiteral("-n"), kSysSet, QStringLiteral("fan-profile"), prof}, {},
                         [this, desc](int rc, const QString &out) {
                             refreshPowerInfo();
                             setStatus(rc == 0 ? QStringLiteral("Profile set to ") + desc + QStringLiteral(".")
                                               : QStringLiteral("Failed: ") + out);
                         });
            });
            fanRow->addWidget(b, 1);
            m_fanBtns.insert(prof, b);
        }
        box->addLayout(fanRow);

        m_fanDescLbl = makeDescLabel(QString());
        box->addWidget(m_fanDescLbl);

        box->addWidget(makeSectionLabel(QStringLiteral("Charge Limit")));
        auto *chgGrid = new QGridLayout();
        chgGrid->setSpacing(8);
        auto applyCharge = [this](int start, int end) {
            runAsync(QStringLiteral("sudo"),
                     {QStringLiteral("-n"), kSysSet, QStringLiteral("charge-limit"), QString::number(start), QString::number(end)},
                     {},
                     [this, start, end](int rc, const QString &out) {
                         refreshPowerInfo();
                         setStatus(rc == 0 ? QStringLiteral("Battery charge limit set to %1–%2%.").arg(start).arg(end)
                                           : QStringLiteral("Failed: ") + out);
                     });
        };
        struct ChgPreset { int s; int e; QString lbl; };
        int chgIdx = 0;
        for (const auto &p : QVector<ChgPreset>{
                 {95, 100, QStringLiteral("100% Full")},
                 {90, 95, QStringLiteral("95% High")},
                 {80, 85, QStringLiteral("85% Daily")},
                 {75, 80, QStringLiteral("80% Longevity")},
             }) {
            auto *b = new QPushButton(p.lbl);
            connect(b, &QPushButton::clicked, this, [applyCharge, s = p.s, e = p.e]() { applyCharge(s, e); });
            chgGrid->addWidget(b, chgIdx / 2, chgIdx % 2);
            ++chgIdx;
            m_chgBtns.insert(QString::number(p.e), b);
        }
        box->addLayout(chgGrid);

        m_chgDebounce = new QTimer(this);
        m_chgDebounce->setSingleShot(true);
        m_chgDebounce->setInterval(150);
        m_chgSlider = new TouchSlider(Qt::Horizontal);
        m_chgSlider->setRange(70, 100);
        auto *chgValLbl = new QLabel(QStringLiteral("--%"));
        connect(m_chgSlider, &QSlider::valueChanged, this, [this, chgValLbl](int val) {
            chgValLbl->setText(QString::number(val) + QStringLiteral("%"));
            if (!m_suppressChg)
                m_chgDebounce->start();
        });
        connect(m_chgDebounce, &QTimer::timeout, this, [this, applyCharge]() {
            const int end = m_chgSlider->value();
            applyCharge(qMax(50, end - 5), end);
        });
        auto *sliderRow = new QHBoxLayout();
        sliderRow->addWidget(new QLabel(QStringLiteral("Custom limit:")));
        sliderRow->addWidget(m_chgSlider, 1);
        sliderRow->addWidget(chgValLbl);
        box->addLayout(sliderRow);

        box->addWidget(makeSectionLabel(QStringLiteral("Power Mode")));
        auto *ppRow = new QHBoxLayout();
        for (const auto &[pp, lbl] : QVector<QPair<QString, QString>>{
                 {QStringLiteral("balanced"), QStringLiteral("Balanced")},
                 {QStringLiteral("power-saver"), QStringLiteral("Power Saver")},
             }) {
            auto *b = new QPushButton(lbl);
            connect(b, &QPushButton::clicked, this, [this, pp, lbl]() {
                QString err;
                const bool ok = dbusSetPowerProfile(pp, &err);
                refreshPowerInfo();
                setStatus(ok ? QStringLiteral("Power mode: ") + lbl : QStringLiteral("Failed: ") + err);
            });
            ppRow->addWidget(b);
            m_ppBtns.insert(pp, b);
        }
        ppRow->addStretch(1);
        box->addLayout(ppRow);

        box->addWidget(makeSectionLabel(QStringLiteral("Lid Action")));
        m_lidCheck = new QCheckBox(QStringLiteral("Suspend when lid closes"));
        connect(m_lidCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_suppressToggles)
                return;
            const QString mode = on ? QStringLiteral("on") : QStringLiteral("off");
            runAsync(QStringLiteral("sudo"), {QStringLiteral("-n"), kSysSet, QStringLiteral("lid-suspend"), mode}, {},
                     [this, mode](int rc, const QString &out) {
                         setStatus(rc == 0 ? QStringLiteral("Lid-close suspend: ") + mode : QStringLiteral("Failed: ") + out);
                     });
        });
        box->addWidget(m_lidCheck);

        box->addWidget(makeSectionLabel(QStringLiteral("Touch Responsiveness")));
        m_boostCheck = new QCheckBox(QStringLiteral("Boost responsiveness on touch"));
        connect(m_boostCheck, &QCheckBox::toggled, this, [this](bool on) {
            if (m_suppressToggles)
                return;
            const QString mode = on ? QStringLiteral("on") : QStringLiteral("off");
            runAsync(QStringLiteral("sudo"), {QStringLiteral("-n"), kSysSet, QStringLiteral("input-boost"), mode}, {},
                     [this, mode](int rc, const QString &out) {
                         setStatus(rc == 0 ? QStringLiteral("Touch boost: ") + mode : QStringLiteral("Failed: ") + out);
                     });
        });
        box->addWidget(m_boostCheck);

        auto *refBtn = new QPushButton(QStringLiteral("Refresh Sensors"));
        connect(refBtn, &QPushButton::clicked, this, &MainWindow::refreshPowerInfo);
        auto *refRow = new QHBoxLayout();
        refRow->addWidget(refBtn);
        refRow->addStretch(1);
        box->addLayout(refRow);
        box->addStretch(1);

        m_powerTimer = new QTimer(this);
        m_powerTimer->setInterval(1500);
        connect(m_powerTimer, &QTimer::timeout, this, &MainWindow::refreshPowerTelemetry);

        refreshPowerInfo();
        m_powerTimer->start();
        return wrapScroll(content);
    }

    // ------------------------------------------------------------------
    // Page 4: System (lazy + async kscreen-doctor/wpctl + native QtDBus)
    // ------------------------------------------------------------------
    void updateSystemLabelText() {
        const int failedN = dbusFailedUnitsCount();
        const QString lidSt = dbusServiceActiveState(QStringLiteral("duo-lid.service"));
        const QString boostSt = dbusServiceActiveState(QStringLiteral("duo-input-boost.service"));
        const QString svcText = (failedN < 0)
                                    ? QStringLiteral("Unknown")
                                    : (failedN == 0 ? QStringLiteral("All healthy")
                                                    : QStringLiteral("%1 issue(s)").arg(failedN));

        m_sysLbl->setText(
            QStringLiteral("Audio: %1\n"
                           "Lid Suspend: %2  ·  Touch Boost: %3\n"
                           "System Services: %4")
                .arg(m_cachedSinkDesc,
                     lidSt == QLatin1String("active") ? QStringLiteral("On") : QStringLiteral("Off"),
                     boostSt == QLatin1String("active") ? QStringLiteral("On") : QStringLiteral("Off"),
                     svcText));
    }

    void refreshSystemInfo() {
        updateSystemLabelText();
        runAsync(QStringLiteral("wpctl"), {QStringLiteral("inspect"), QStringLiteral("@DEFAULT_AUDIO_SINK@")}, {},
                 [this](int, const QString &out) {
                     QString sink = QStringLiteral("?");
                     for (const QString &line : out.split(u'\n')) {
                         if (line.contains(QStringLiteral("node.description"))) {
                             sink = line.section(u'=', 1).trimmed();
                             if (sink.startsWith(u'"') && sink.endsWith(u'"') && sink.size() >= 2)
                                 sink = sink.mid(1, sink.size() - 2);
                             break;
                         }
                     }
                     m_cachedSinkDesc = sink;
                     updateSystemLabelText();
                 });
        runAsync(QStringLiteral("kscreen-doctor"), {QStringLiteral("-o")}, {},
                 [this](int, const QString &out) {
                     const QString clean = stripAnsi(out);
                     QStringList outs;
                     for (const QString &rawLine : clean.split(u'\n')) {
                         const QString line = rawLine.trimmed();
                         if (line.startsWith(QStringLiteral("Output:"))) {
                             outs.append(line);
                         } else if (!outs.isEmpty() &&
                                    (line == QStringLiteral("enabled") ||
                                     line == QStringLiteral("disabled") ||
                                     line.startsWith(QStringLiteral("Geometry:")) ||
                                     line.startsWith(QStringLiteral("Scale:")) ||
                                     line.startsWith(QStringLiteral("Brightness control:")))) {
                             outs.append(QStringLiteral("  ") + line);
                         }
                     }
                     m_cachedDisplaySummary = outs.isEmpty() ? QStringLiteral("(querying displays…)") : outs.join(u'\n');
                     updateSystemLabelText();
                 });
    }

    // -----------------------------------------------------------------------
    // Page 5: DuoStack Apps & Unified Storage (~/DuoLibrary + ~/.config/duostack)
    // -----------------------------------------------------------------------
    void refreshStorageOverview() {
        if (!m_storageLbl)
            return;
        m_storageLbl->setText(QStringLiteral("Scanning storage…"));
        runAsync(QStringLiteral("/usr/local/bin/duo-backup"), {QStringLiteral("status"), QStringLiteral("--json")}, {},
                 [this](int rc, const QString &out) {
                     if (!m_storageLbl)
                         return;
                     if (rc != 0) {
                         m_storageLbl->setText(QStringLiteral("duo-backup status unavailable: ") + out.trimmed());
                         return;
                     }
                     const QJsonObject o = QJsonDocument::fromJson(out.trimmed().toUtf8()).object();
                     const auto b = [&](const char *k) { return formatBytesHuman(static_cast<qint64>(o.value(QLatin1String(k)).toDouble(0))); };
                     m_storageLbl->setText(
                         QStringLiteral("Configs : %1 (%2)\n"
                                        "Library : %3\n"
                                        "  Books (EPUBs) : %4   |   Novels : %5\n"
                                        "  Audiobooks    : %6   |   Manga  : %7\n"
                                        "  Snapshots     : %8   |   Cache  : %9")
                             .arg(o.value(QStringLiteral("configRoot")).toString(),
                                  b("bytesConfigs"),
                                  o.value(QStringLiteral("libraryRoot")).toString(),
                                  b("bytesBooks"), b("bytesNovels"),
                                  b("bytesAudiobooks"), b("bytesManga"),
                                  b("bytesBackups"), b("bytesCache")));
                 });
    }

    QWidget *buildDuoStackAppsPage() {
        auto *content = new QWidget();
        auto *box = new QVBoxLayout(content);
        box->setContentsMargins(8, 8, 8, 8);
        box->setSpacing(10);

        box->addWidget(makeSectionLabel(QStringLiteral("App Defaults")));

        const QJsonObject g = readJsonObjFile(duoStackConfigRoot() + QStringLiteral("/global.json"));
        m_globalOskDockCheck = new QCheckBox(QStringLiteral("Show controls on top while typing"));
        m_globalOskDockCheck->setChecked(g.value(QStringLiteral("mirrorOskToTop")).toBool(true));
        connect(m_globalOskDockCheck, &QCheckBox::toggled, this, [this](bool on) {
            QJsonObject cur = readJsonObjFile(duoStackConfigRoot() + QStringLiteral("/global.json"));
            cur.insert(QStringLiteral("mirrorOskToTop"), on);
            writeJsonObjFile(duoStackConfigRoot() + QStringLiteral("/global.json"), cur);
            setStatus(QStringLiteral("Top-screen typing mode ") + (on ? QStringLiteral("enabled.") : QStringLiteral("disabled.")));
        });
        box->addWidget(m_globalOskDockCheck);

        auto *setupRow = new QHBoxLayout();
        setupRow->setSpacing(8);
        auto *launchSetupBtn = new QPushButton(QStringLiteral("Open Duo Setup"));
        connect(launchSetupBtn, &QPushButton::clicked, this, [this]() {
            QProcess::startDetached(QStringLiteral("/usr/local/bin/duosetup"), {});
            setStatus(QStringLiteral("Launched Duo Setup."));
        });
        auto *openLibBtn = new QPushButton(QStringLiteral("Open Library Folder"));
        connect(openLibBtn, &QPushButton::clicked, this, [this]() {
            QDir().mkpath(duoLibraryRoot());
            QProcess::startDetached(QStringLiteral("xdg-open"), {duoLibraryRoot()});
            setStatus(QStringLiteral("Opened library folder."));
        });
        setupRow->addWidget(launchSetupBtn, 1);
        setupRow->addWidget(openLibBtn, 1);
        box->addLayout(setupRow);

        box->addWidget(makeSectionLabel(QStringLiteral("Storage")));

        m_storageLbl = new QLabel(QStringLiteral("Scanning…"));
        m_storageLbl->setWordWrap(true);
        m_storageLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_storageLbl->setProperty("duoMono", true);
        box->addWidget(m_storageLbl);

        auto *actGrid = new QGridLayout();
        actGrid->setSpacing(8);
        auto *refBtn = new QPushButton(QStringLiteral("Refresh Sizes"));
        connect(refBtn, &QPushButton::clicked, this, &MainWindow::refreshStorageOverview);
        auto *migBtn = new QPushButton(QStringLiteral("Migrate Legacy Folders"));
        connect(migBtn, &QPushButton::clicked, this, [this]() {
            setStatus(QStringLiteral("Migrating folders…"));
            runAsync(QStringLiteral("/usr/local/bin/duo-backup"), {QStringLiteral("migrate")}, {},
                     [this](int rc, const QString &out) {
                         setStatus(rc == 0 ? QStringLiteral("Migration complete: ") + out.trimmed()
                                           : QStringLiteral("Migration error: ") + out.trimmed());
                         refreshStorageOverview();
                     });
        });
        auto *clearCacheBtn = new QPushButton(QStringLiteral("Clear Thumbnail Cache"));
        connect(clearCacheBtn, &QPushButton::clicked, this, [this]() {
            runAsync(QStringLiteral("/usr/local/bin/duo-backup"), {QStringLiteral("clear-cache")}, {},
                     [this](int rc, const QString &out) {
                         setStatus(rc == 0 ? QStringLiteral("Cleared disposable caches (offline library untouched): ") + out.trimmed()
                                           : QStringLiteral("Cache clear failed: ") + out.trimmed());
                         refreshStorageOverview();
                     });
        });
        auto *goBackupBtn = new QPushButton(QStringLiteral("Open Cloud Backup && Sync →"));
        goBackupBtn->setProperty("duoActive", true);
        connect(goBackupBtn, &QPushButton::clicked, this, [this]() { selectPageByName(QStringLiteral("backup")); });

        actGrid->addWidget(refBtn, 0, 0);
        actGrid->addWidget(migBtn, 0, 1);
        actGrid->addWidget(clearCacheBtn, 1, 0);
        actGrid->addWidget(goBackupBtn, 1, 1);
        box->addLayout(actGrid);
        box->addStretch(1);

        refreshStorageOverview();
        return wrapScroll(content);
    }

    // -----------------------------------------------------------------------
    // Page 6: Cloud Backup & Sync (Nextcloud WebDAV Primary + Syncthing Optional)
    // -----------------------------------------------------------------------
    void saveBackupConfigFromUi() {
        if (!m_ncUrlEdit)
            return;
        QJsonObject o = readJsonObjFile(duoStackConfigRoot() + QStringLiteral("/backup.json"));
        o.insert(QStringLiteral("provider"), QStringLiteral("nextcloud"));
        o.insert(QStringLiteral("nextcloudUrl"), m_ncUrlEdit->text().trimmed());
        o.insert(QStringLiteral("nextcloudUser"), m_ncUserEdit->text().trimmed());
        o.insert(QStringLiteral("nextcloudAppPassword"), m_ncPassEdit->text());
        const QString folder = m_ncFolderEdit->text().trimmed();
        o.insert(QStringLiteral("nextcloudRemoteFolder"), folder.isEmpty() ? QStringLiteral("DuoLinux") : folder);
        o.insert(QStringLiteral("allowSelfSignedSsl"), m_ncSslCheck->isChecked());
        o.insert(QStringLiteral("syncConfigs"), m_bkConfigsCheck->isChecked());
        o.insert(QStringLiteral("syncBooks"), m_bkBooksCheck->isChecked());
        o.insert(QStringLiteral("syncNovels"), m_bkNovelsCheck->isChecked());
        o.insert(QStringLiteral("syncAudiobooks"), m_bkAudiobooksCheck->isChecked());
        o.insert(QStringLiteral("syncManga"), m_bkMangaCheck->isChecked());
        o.insert(QStringLiteral("schedule"), m_bkScheduleCombo->currentData().toString());
        o.insert(QStringLiteral("onlyOnWifi"), m_bkWifiOnlyCheck->isChecked());
        o.insert(QStringLiteral("onlyWhenCharging"), m_bkChargingOnlyCheck->isChecked());
        writeJsonObjFile(duoStackConfigRoot() + QStringLiteral("/backup.json"), o, true);

        const bool enableTimer = (m_bkScheduleCombo->currentData().toString() == QLatin1String("daily"));
        runAsync(QStringLiteral("systemctl"),
                 {QStringLiteral("--user"), enableTimer ? QStringLiteral("enable") : QStringLiteral("disable"),
                  QStringLiteral("--now"), QStringLiteral("duo-backup.timer")},
                 {}, nullptr);
    }

    void refreshBackupStatus() {
        if (!m_bkStatusLbl)
            return;
        runAsync(QStringLiteral("/usr/local/bin/duo-backup"), {QStringLiteral("status"), QStringLiteral("--json")}, {},
                 [this](int rc, const QString &out) {
                     if (!m_bkStatusLbl)
                         return;
                     if (rc != 0) {
                         m_bkStatusLbl->setText(QStringLiteral("duo-backup not available: ") + out.trimmed());
                         return;
                     }
                     const QJsonObject o = QJsonDocument::fromJson(out.trimmed().toUtf8()).object();
                     const QString lastIso = o.value(QStringLiteral("lastIso")).toString();
                     const QString lastMsg = o.value(QStringLiteral("lastMessage")).toString();
                     const bool ncOk = o.value(QStringLiteral("nextcloudConfigured")).toBool(false);
                     m_bkStatusLbl->setText(
                         QStringLiteral("Nextcloud: %1\nLast run: %2\nStatus: %3")
                             .arg(ncOk ? QStringLiteral("Configured") : QStringLiteral("Not configured"),
                                  lastIso.isEmpty() ? QStringLiteral("Never") : lastIso,
                                  lastMsg.isEmpty() ? QStringLiteral("Ready") : lastMsg));

                     if (m_syncthingStatusLbl) {
                         const bool inst = o.value(QStringLiteral("syncthingInstalled")).toBool(false);
                         const bool act = o.value(QStringLiteral("syncthingActive")).toBool(false);
                         m_syncthingStatusLbl->setText(
                             inst ? (act ? QStringLiteral("Syncthing: Running")
                                         : QStringLiteral("Syncthing: Stopped"))
                                  : QStringLiteral("Syncthing: Not installed"));
                         if (m_syncthingToggleBtn) {
                             m_syncthingToggleBtn->setEnabled(inst);
                             m_syncthingToggleBtn->setText(act ? QStringLiteral("Stop Syncthing") : QStringLiteral("Start Syncthing"));
                         }
                         if (m_syncthingWebBtn)
                             m_syncthingWebBtn->setEnabled(inst && act);
                     }
                 });
    }

    QWidget *buildBackupSyncPage() {
        auto *content = new QWidget();
        auto *box = new QVBoxLayout(content);
        box->setContentsMargins(8, 8, 8, 8);
        box->setSpacing(10);

        const QJsonObject cfg = readJsonObjFile(duoStackConfigRoot() + QStringLiteral("/backup.json"));

        box->addWidget(makeSectionLabel(QStringLiteral("Nextcloud Backup")));

        auto *form = new QGridLayout();
        form->setSpacing(8);
        m_ncUrlEdit = new QLineEdit(cfg.value(QStringLiteral("nextcloudUrl")).toString());
        m_ncUrlEdit->setPlaceholderText(QStringLiteral("https://nextcloud.example.com"));
        m_ncUserEdit = new QLineEdit(cfg.value(QStringLiteral("nextcloudUser")).toString());
        m_ncUserEdit->setPlaceholderText(QStringLiteral("Username"));
        m_ncPassEdit = new QLineEdit(cfg.value(QStringLiteral("nextcloudAppPassword")).toString());
        m_ncPassEdit->setPlaceholderText(QStringLiteral("App password"));
        m_ncPassEdit->setEchoMode(QLineEdit::Password);
        m_ncFolderEdit = new QLineEdit(cfg.value(QStringLiteral("nextcloudRemoteFolder")).toString(QStringLiteral("DuoLinux")));
        m_ncFolderEdit->setPlaceholderText(QStringLiteral("DuoLinux"));

        form->addWidget(new QLabel(QStringLiteral("Server URL")), 0, 0);
        form->addWidget(m_ncUrlEdit, 0, 1);
        form->addWidget(new QLabel(QStringLiteral("Username")), 1, 0);
        form->addWidget(m_ncUserEdit, 1, 1);
        form->addWidget(new QLabel(QStringLiteral("App Password")), 2, 0);
        form->addWidget(m_ncPassEdit, 2, 1);
        form->addWidget(new QLabel(QStringLiteral("Remote Folder")), 3, 0);
        form->addWidget(m_ncFolderEdit, 3, 1);
        box->addLayout(form);

        m_ncSslCheck = new QCheckBox(QStringLiteral("Allow self-signed certificates"));
        m_ncSslCheck->setChecked(cfg.value(QStringLiteral("allowSelfSignedSsl")).toBool(false));
        box->addWidget(m_ncSslCheck);

        box->addWidget(makeSectionLabel(QStringLiteral("Backup Scope & Schedule")));
        auto *scopeGrid = new QGridLayout();
        scopeGrid->setSpacing(6);
        m_bkConfigsCheck = new QCheckBox(QStringLiteral("Settings"));
        m_bkConfigsCheck->setChecked(cfg.value(QStringLiteral("syncConfigs")).toBool(true));
        m_bkBooksCheck = new QCheckBox(QStringLiteral("Books"));
        m_bkBooksCheck->setChecked(cfg.value(QStringLiteral("syncBooks")).toBool(true));
        m_bkNovelsCheck = new QCheckBox(QStringLiteral("Novels"));
        m_bkNovelsCheck->setChecked(cfg.value(QStringLiteral("syncNovels")).toBool(true));
        m_bkAudiobooksCheck = new QCheckBox(QStringLiteral("Audiobooks"));
        m_bkAudiobooksCheck->setChecked(cfg.value(QStringLiteral("syncAudiobooks")).toBool(true));
        m_bkMangaCheck = new QCheckBox(QStringLiteral("Manga"));
        m_bkMangaCheck->setChecked(cfg.value(QStringLiteral("syncManga")).toBool(true));
        scopeGrid->addWidget(m_bkConfigsCheck, 0, 0);
        scopeGrid->addWidget(m_bkBooksCheck, 0, 1);
        scopeGrid->addWidget(m_bkNovelsCheck, 1, 0);
        scopeGrid->addWidget(m_bkAudiobooksCheck, 1, 1);
        scopeGrid->addWidget(m_bkMangaCheck, 2, 0);
        box->addLayout(scopeGrid);

        auto *schedRow = new QHBoxLayout();
        schedRow->setSpacing(8);
        schedRow->addWidget(new QLabel(QStringLiteral("Auto-backup:")));
        m_bkScheduleCombo = new QComboBox();
        m_bkScheduleCombo->addItem(QStringLiteral("Manual"), QStringLiteral("manual"));
        m_bkScheduleCombo->addItem(QStringLiteral("Daily"), QStringLiteral("daily"));
        tuneTouchCombo(m_bkScheduleCombo);
        const QString sched = cfg.value(QStringLiteral("schedule")).toString(QStringLiteral("manual"));
        m_bkScheduleCombo->setCurrentIndex(sched == QLatin1String("daily") ? 1 : 0);
        schedRow->addWidget(m_bkScheduleCombo, 1);
        box->addLayout(schedRow);

        auto *condRow = new QHBoxLayout();
        m_bkWifiOnlyCheck = new QCheckBox(QStringLiteral("Wi-Fi only"));
        m_bkWifiOnlyCheck->setChecked(cfg.value(QStringLiteral("onlyOnWifi")).toBool(true));
        m_bkChargingOnlyCheck = new QCheckBox(QStringLiteral("Only when charging"));
        m_bkChargingOnlyCheck->setChecked(cfg.value(QStringLiteral("onlyWhenCharging")).toBool(false));
        condRow->addWidget(m_bkWifiOnlyCheck);
        condRow->addWidget(m_bkChargingOnlyCheck);
        condRow->addStretch(1);
        box->addLayout(condRow);

        auto *btnGrid = new QGridLayout();
        btnGrid->setSpacing(8);
        auto *saveTestBtn = new QPushButton(QStringLiteral("Save & Test Nextcloud"));
        connect(saveTestBtn, &QPushButton::clicked, this, [this]() {
            saveBackupConfigFromUi();
            setStatus(QStringLiteral("Testing connection…"));
            runAsync(QStringLiteral("/usr/local/bin/duo-backup"), {QStringLiteral("test-nextcloud")}, {},
                     [this](int rc, const QString &out) {
                         setStatus(out.trimmed().isEmpty() ? (rc == 0 ? QStringLiteral("Nextcloud connected!") : QStringLiteral("Connection failed."))
                                                           : out.trimmed());
                         refreshBackupStatus();
                     });
        });
        auto *backupNowBtn = new QPushButton(QStringLiteral("⬆ Backup Now"));
        backupNowBtn->setProperty("duoActive", true);
        connect(backupNowBtn, &QPushButton::clicked, this, [this]() {
            saveBackupConfigFromUi();
            setStatus(QStringLiteral("Backing up…"));
            runAsync(QStringLiteral("/usr/local/bin/duo-backup"), {QStringLiteral("backup")}, {},
                     [this](int rc, const QString &out) {
                         const QString lastLine = out.trimmed().split(u'\n').last();
                         setStatus(rc == 0 ? lastLine : QStringLiteral("Backup error: ") + lastLine);
                         refreshBackupStatus();
                     });
        });
        auto *restoreCfgBtn = new QPushButton(QStringLiteral("⬇ Restore Settings"));
        connect(restoreCfgBtn, &QPushButton::clicked, this, [this]() {
            saveBackupConfigFromUi();
            setStatus(QStringLiteral("Restoring settings…"));
            runAsync(QStringLiteral("/usr/local/bin/duo-backup"), {QStringLiteral("restore")}, {},
                     [this](int rc, const QString &out) {
                         const QString lastLine = out.trimmed().split(u'\n').last();
                         setStatus(rc == 0 ? lastLine : QStringLiteral("Restore error: ") + lastLine);
                         refreshBackupStatus();
                     });
        });
        auto *restoreAllBtn = new QPushButton(QStringLiteral("⬇ Restore All"));
        connect(restoreAllBtn, &QPushButton::clicked, this, [this]() {
            saveBackupConfigFromUi();
            setStatus(QStringLiteral("Restoring all data…"));
            runAsync(QStringLiteral("/usr/local/bin/duo-backup"), {QStringLiteral("restore"), QStringLiteral("--include-library")}, {},
                     [this](int rc, const QString &out) {
                         const QString lastLine = out.trimmed().split(u'\n').last();
                         setStatus(rc == 0 ? lastLine : QStringLiteral("Restore error: ") + lastLine);
                         refreshBackupStatus();
                     });
        });
        btnGrid->addWidget(saveTestBtn, 0, 0);
        btnGrid->addWidget(backupNowBtn, 0, 1);
        btnGrid->addWidget(restoreCfgBtn, 1, 0);
        btnGrid->addWidget(restoreAllBtn, 1, 1);
        box->addLayout(btnGrid);

        m_bkStatusLbl = new QLabel(QStringLiteral("Checking backup status…"));
        m_bkStatusLbl->setWordWrap(true);
        m_bkStatusLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_bkStatusLbl->setProperty("duoMono", true);
        box->addWidget(m_bkStatusLbl);

        box->addWidget(makeSectionLabel(QStringLiteral("Syncthing")));
        m_syncthingStatusLbl = new QLabel(QStringLiteral("Checking Syncthing…"));
        m_syncthingStatusLbl->setWordWrap(true);
        m_syncthingStatusLbl->setProperty("duoMono", true);
        box->addWidget(m_syncthingStatusLbl);

        auto *stRow = new QHBoxLayout();
        stRow->setSpacing(8);
        m_syncthingToggleBtn = new QPushButton(QStringLiteral("Start Syncthing"));
        connect(m_syncthingToggleBtn, &QPushButton::clicked, this, [this]() {
            const bool stopping = m_syncthingToggleBtn->text().startsWith(QLatin1String("Stop"));
            runAsync(QStringLiteral("systemctl"),
                     {QStringLiteral("--user"), stopping ? QStringLiteral("stop") : QStringLiteral("start"),
                      QStringLiteral("syncthing.service")},
                     {},
                     [this, stopping](int rc, const QString &out) {
                         setStatus(rc == 0 ? (stopping ? QStringLiteral("Stopped Syncthing.") : QStringLiteral("Started Syncthing."))
                                           : QStringLiteral("Syncthing error: ") + out.trimmed());
                         refreshBackupStatus();
                     });
        });
        m_syncthingWebBtn = new QPushButton(QStringLiteral("Open Syncthing Web UI"));
        connect(m_syncthingWebBtn, &QPushButton::clicked, this, [this]() {
            QProcess::startDetached(QStringLiteral("xdg-open"), {QStringLiteral("http://127.0.0.1:8384")});
        });
        stRow->addWidget(m_syncthingToggleBtn, 1);
        stRow->addWidget(m_syncthingWebBtn, 1);
        box->addLayout(stRow);

        box->addStretch(1);

        refreshBackupStatus();
        return wrapScroll(content);
    }

    QWidget *buildSystemPage() {
        auto *content = new QWidget();
        auto *box = new QVBoxLayout(content);
        box->setContentsMargins(8, 8, 8, 8);
        box->setSpacing(10);

        box->addWidget(makeSectionLabel(QStringLiteral("System Status")));

        m_sysLbl = new QLabel();
        m_sysLbl->setWordWrap(true);
        m_sysLbl->setTextInteractionFlags(Qt::TextSelectableByMouse);
        m_sysLbl->setProperty("duoMono", true);
        box->addWidget(m_sysLbl);

        auto *refBtn = new QPushButton(QStringLiteral("Refresh Status"));
        connect(refBtn, &QPushButton::clicked, this, &MainWindow::refreshSystemInfo);
        auto *aboutBtn = new QPushButton(QStringLiteral("About DuoLite Control"));
        connect(aboutBtn, &QPushButton::clicked, this, [this]() {
            QDialog dlg(this);
            dlg.setWindowTitle(QStringLiteral("About DuoLite Control"));
            dlg.setModal(true);
            dlg.resize(680, 440);
            auto *dLay = new QVBoxLayout(&dlg);
            dLay->setContentsMargins(18, 16, 18, 14);
            dLay->setSpacing(10);

            auto *hdr = new QLabel(QStringLiteral("DuoLite Control v1.0"), &dlg);
            QFont hf = hdr->font();
            hf.setBold(true);
            hf.setPointSize(hf.pointSize() + 4);
            hdr->setFont(hf);
            dLay->addWidget(hdr);
            dLay->addWidget(makeDescLabel(QStringLiteral("Hardware, display, input, and storage settings hub.")));

            QString kver = QStringLiteral("?");
            struct utsname u{};
            if (::uname(&u) == 0)
                kver = QString::fromLocal8Bit(u.release);
            const QString rng = readTrimmed(QStringLiteral("/sys/class/misc/hw_random/rng_current"), QStringLiteral("none"));
            const int failedN = dbusFailedUnitsCount();

            auto *techWrap = new QWidget();
            auto *cLay = new QVBoxLayout(techWrap);
            cLay->setContentsMargins(10, 8, 10, 8);
            cLay->setSpacing(8);
            cLay->addWidget(makeSectionLabel(QStringLiteral("Technical Details")));
            auto *techBody = new QLabel(
                QStringLiteral(
                    "• Runtime: Native Qt6 / C++20 (Zero-Electron)\n"
                    "• Thermal & Power: sysfs PWM fan profiles, battery charge limits, UPower & PowerDevil D-Bus, duo-lid & duo-input-boost services\n"
                    "• Input & Audio: InputPlumber mouse/gamepad profiles, duo-kbd Wayland layer-shell OSK, aw86927 EV_FF LRA haptics, PipeWire/ALSA (wpctl), offline sherpa-onnx Zipformer dictation\n"
                    "• Storage & Sync: ~/.config/duostack, ~/DuoLibrary, Nextcloud WebDAV (duo-backup), Syncthing\n"
                    "• Kernel: %1  |  HW RNG: %2  |  Failed systemd units: %3\n"
                    "• Displays (KWin / Wayland DSI-1 + DP-1):\n%4")
                    .arg(kver, rng)
                    .arg(failedN)
                    .arg(m_cachedDisplaySummary));
            techBody->setWordWrap(true);
            techBody->setProperty("duoMono", true);
            cLay->addWidget(techBody);
            cLay->addStretch(1);
            dLay->addWidget(wrapScroll(techWrap), 1);

            auto *closeBtn = new QPushButton(QStringLiteral("Close"), &dlg);
            closeBtn->setProperty("duoActive", true);
            closeBtn->setMinimumHeight(44);
            connect(closeBtn, &QPushButton::clicked, &dlg, &QDialog::accept);
            dLay->addWidget(closeBtn);
            dlg.exec();
        });
        auto *refRow = new QHBoxLayout();
        refRow->setSpacing(8);
        refRow->addWidget(refBtn);
        refRow->addWidget(aboutBtn);
        refRow->addStretch(1);
        box->addLayout(refRow);
        box->addStretch(1);

        refreshSystemInfo();
        return wrapScroll(content);
    }

    bool m_softDarkMode = false;
    bool m_builtTabs[8] = {true, false, false, false, false, false, false, false};

    QPushButton *m_themeBtn = nullptr;
    QListWidget *m_sidebar = nullptr;
    QStackedWidget *m_stack = nullptr;
    QLabel *m_statusLbl = nullptr;

    // Page 0
    QMap<QString, QString> m_bindings;
    QCheckBox *m_mouseCheck = nullptr;
    QComboBox *m_stickCombo = nullptr;
    QComboBox *m_faceLayoutCombo = nullptr;
    QCheckBox *m_naturalCheck = nullptr;
    QMap<QString, QPushButton *> m_mouseSpeedBtns;
    QCheckBox *m_selectHoldCloseCheck = nullptr;
    QCheckBox *m_animHoldCloseCheck = nullptr;
    QCheckBox *m_animHoldBottomCheck = nullptr;
    QTableWidget *m_btnTable = nullptr;

    // Page 1
    QListWidget *m_barList = nullptr;
    QSpinBox *m_barHeight = nullptr;
    QComboBox *m_barSpacing = nullptr;
    QCheckBox *m_barFloating = nullptr;

    // Page 2
    bool m_suppressBr = false;
    QString m_topDispId;
    QString m_botDispId;
    int m_topDispMax = 10000;
    int m_botDispMax = 10000;
    QSlider *m_bothSlider = nullptr;
    QSlider *m_topSlider = nullptr;
    QSlider *m_botSlider = nullptr;

    // Page 3 (Keyboard)
    QLabel *m_kbdStatusLbl = nullptr;
    QMap<QString, QPushButton *> m_kbdHeightBtns;
    QMap<QString, QPushButton *> m_kbdLpBtns;
    QCheckBox *m_kbdVibCheck = nullptr;
    QCheckBox *m_uiHapticsCheck = nullptr;
    QCheckBox *m_kbdPreviewCheck = nullptr;
    QCheckBox *m_kbdSlideCheck = nullptr;
    QCheckBox *m_touchRclickCheck = nullptr;
    QLabel *m_voiceStatusLbl = nullptr;
    QComboBox *m_voiceModelCombo = nullptr;
    QCheckBox *m_voicePrewarmCheck = nullptr;
    QCheckBox *m_voiceSpaceCheck = nullptr;

    // Page 4 (Power & Cooling)
    bool m_suppressChg = false;
    bool m_suppressToggles = false;
    bool m_telemetryDiscovered = false;
    QString m_fanHwmonDir;
    QString m_pmiIioDir;
    QStringList m_cpuTempPaths;
    QStringList m_gpuTempPaths;
    QString m_cachedPowerProfile = QStringLiteral("balanced");
    QLabel *m_thermalLbl = nullptr;
    QLabel *m_powerTelLbl = nullptr;
    QLabel *m_powerMetaLbl = nullptr;
    QLabel *m_fanDescLbl = nullptr;
    QTimer *m_powerTimer = nullptr;
    QMap<QString, QPushButton *> m_fanBtns;
    QMap<QString, QPushButton *> m_chgBtns;
    QMap<QString, QPushButton *> m_ppBtns;
    QSlider *m_chgSlider = nullptr;
    QTimer *m_chgDebounce = nullptr;
    QCheckBox *m_lidCheck = nullptr;
    QCheckBox *m_boostCheck = nullptr;

    // Page 5 (DuoStack Apps & Storage)
    QCheckBox *m_globalOskDockCheck = nullptr;
    QLabel *m_storageLbl = nullptr;

    // Page 6 (Cloud Backup & Sync)
    QLineEdit *m_ncUrlEdit = nullptr;
    QLineEdit *m_ncUserEdit = nullptr;
    QLineEdit *m_ncPassEdit = nullptr;
    QLineEdit *m_ncFolderEdit = nullptr;
    QCheckBox *m_ncSslCheck = nullptr;
    QCheckBox *m_bkConfigsCheck = nullptr;
    QCheckBox *m_bkBooksCheck = nullptr;
    QCheckBox *m_bkNovelsCheck = nullptr;
    QCheckBox *m_bkAudiobooksCheck = nullptr;
    QCheckBox *m_bkMangaCheck = nullptr;
    QComboBox *m_bkScheduleCombo = nullptr;
    QCheckBox *m_bkWifiOnlyCheck = nullptr;
    QCheckBox *m_bkChargingOnlyCheck = nullptr;
    QLabel *m_bkStatusLbl = nullptr;
    QLabel *m_syncthingStatusLbl = nullptr;
    QPushButton *m_syncthingToggleBtn = nullptr;
    QPushButton *m_syncthingWebBtn = nullptr;

    // Page 7 (System)
    QLabel *m_sysLbl = nullptr;
    QString m_cachedSinkDesc = QStringLiteral("querying…");
    QString m_cachedDisplaySummary = QStringLiteral("querying displays…");
};

int main(int argc, char *argv[]) {
    if (::geteuid() == 0) {
        std::fprintf(stderr, "Run as the desktop user, not root.\n");
        return 1;
    }

    QElapsedTimer benchTimer;
    benchTimer.start();
    bool benchStartup = false;
    QString initialPage;
    QString screenshotPath;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--bench-startup") == 0)
            benchStartup = true;
        else if (std::strcmp(argv[i], "--page") == 0 && i + 1 < argc)
            initialPage = QString::fromUtf8(argv[++i]);
        else if (std::strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc)
            screenshotPath = QString::fromUtf8(argv[++i]);
    }

    // Bypass unused KDEPlasmaPlatformTheme6 (~128 libKF6 loads, ~600-925 ms & ~38 MB RAM
    // faster startup; DuoLite Control uses explicit Fusion + DuoCheckBoxStyle + IPS QSS).
    // Qt6 checks XDG_CURRENT_DESKTOP/KDE_FULL_SESSION during QApplication ctor, so temporarily
    // unset them and restore right after so child tools inherit the normal Plasma environment.
    const bool hadDesktop = qEnvironmentVariableIsSet("XDG_CURRENT_DESKTOP");
    const bool hadKde = qEnvironmentVariableIsSet("KDE_FULL_SESSION");
    const QByteArray savedDesktop = hadDesktop ? qgetenv("XDG_CURRENT_DESKTOP") : QByteArray{};
    const QByteArray savedKde = hadKde ? qgetenv("KDE_FULL_SESSION") : QByteArray{};
    qputenv("QT_QPA_PLATFORMTHEME", "generic");
    qunsetenv("XDG_CURRENT_DESKTOP");
    qunsetenv("KDE_FULL_SESSION");
    QGuiApplication::setDesktopFileName(QStringLiteral("duo-controller"));
    QApplication app(argc, argv);
    if (hadDesktop)
        qputenv("XDG_CURRENT_DESKTOP", savedDesktop);
    if (hadKde)
        qputenv("KDE_FULL_SESSION", savedKde);
    app.setApplicationName(QStringLiteral("duo-controller"));
    app.setApplicationDisplayName(QStringLiteral("DuoLite Control"));
    app.setStyle(new DuoCheckBoxStyle(QColor(QStringLiteral("#38BDF8")),
                                      QStyleFactory::create(QStringLiteral("Fusion"))));

    QString runtimeDir = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtimeDir.isEmpty())
        runtimeDir = QDir::tempPath();
    QLockFile instanceLock(runtimeDir + QStringLiteral("/duo-controller.lock"));
    instanceLock.setStaleLockTime(0);
    if (!benchStartup && screenshotPath.isEmpty() && !instanceLock.tryLock(50))
        return 0;

    MainWindow win;
    if (!initialPage.isEmpty())
        win.selectPageByName(initialPage);
    win.show();

    if (!screenshotPath.isEmpty()) {
        QTimer::singleShot(450, &app, [&]() {
            win.grab().save(screenshotPath);
            app.quit();
        });
    } else if (benchStartup) {
        QTimer::singleShot(0, &app, [&]() {
            const qint64 ms = benchTimer.elapsed();
            const QString rss = readVmRssKb();
            std::printf("BENCH_STARTUP_MS=%lld\nBENCH_VMRSS=%s\n",
                        static_cast<long long>(ms), rss.toUtf8().constData());
            std::fflush(stdout);
            app.quit();
        });
    }

    return app.exec();
}

#include "main.moc"
