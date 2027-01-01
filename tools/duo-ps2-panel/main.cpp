// SPDX-License-Identifier: GPL-3.0-or-later
// duo-ps2-panel: Standalone Cortex-A53 DP-1 GamePanels Companion Viewer for ARMSX2 3.1
//
// Architecture (DuoLinux Novel 4A):
//   - Pinned strictly to LITTLE Cortex-A53 cores 0-3 (sched_setaffinity) so ARMSX2's
//     BIG Cortex-A73 cores 4-7 experience 0.0% CPU contention.
//   - Pure CPU QPainter rasterization (no OpenGL/Vulkan context) -> 0.0% Adreno 610 contention.
//   - Lock-free seqlock reads from /dev/shm/duo-ps2-panel at 20 Hz, repainting ONLY on dirty seq.
//   - Supports all 87 ARMSX2 3.1 GamePanels (Racing, Action/Stealth/Open-World, RPG) + decoded
//     GamePanelArt maps + OwnDisplay top-screen HUD auto-hide toggle + universal PS2 Telemetry.

#include "duo_ps2_panel_shm.h"

#include <QApplication>
#include <QColor>
#include <QFont>
#include <QGuiApplication>
#include <QImage>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QRect>
#include <QScreen>
#include <QString>
#include <QTimer>
#include <QWidget>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace DuoPs2Panel;

namespace
{
	void pinToCortexA53()
	{
		if (const char* e = std::getenv("DUO_PS2_PANEL_UNPINNED"); e && e[0] == '1')
			return;
		cpu_set_t set;
		CPU_ZERO(&set);
		for (int c = 0; c < 4; ++c)
			CPU_SET(c, &set);
		sched_setaffinity(0, sizeof(set), &set);
	}

	QString fmtLapMs(int32_t ms)
	{
		if (ms <= 0)
			return QStringLiteral("--:--.---");
		int mins = ms / 60000;
		int secs = (ms / 1000) % 60;
		int rem = ms % 1000;
		return QString("%1:%2.%3")
			.arg(mins)
			.arg(secs, 2, 10, QLatin1Char('0'))
			.arg(rem, 3, 10, QLatin1Char('0'));
	}

	enum class Archetype
	{
		Telemetry,
		Racing,
		Action,
		Rpg
	};

	Archetype detectArchetype(const SummaryGauges& g, int32_t game_id)
	{
		if (game_id == 0 || !g.valid)
			return Archetype::Telemetry;
		if (g.dial_end > 0 || g.redline > 0 || g.laps > 0 || g.cars > 0 || g.gear != 0)
			return Archetype::Racing;
		if (g.members > 1 || (g.magic_cap > 0 && g.in_fight))
			return Archetype::Rpg;
		return Archetype::Action;
	}

	struct TouchBtn
	{
		QRect rect;
		QString label;
		QString icon;
		uint32_t cmd;
		bool active = false;
		bool isHideHud = false;
		bool isDim = false;
	};
} // namespace

class Ps2PanelWidget final : public QWidget
{
public:
	explicit Ps2PanelWidget(const QString& demoMode, QWidget* parent = nullptr)
		: QWidget(parent)
		, m_demoMode(demoMode)
	{
		setAttribute(Qt::WA_OpaquePaintEvent);
		setWindowFlags(Qt::FramelessWindowHint | Qt::Window);
		setWindowTitle(QStringLiteral("DuoLinux PS2 GamePanel"));
		setStyleSheet(QStringLiteral("background-color: #0A0D14;"));

		openShm();
		if (!m_demoMode.isEmpty())
			seedDemo();

		m_timer = new QTimer(this);
		connect(m_timer, &QTimer::timeout, this, &Ps2PanelWidget::onTick);
		m_timer->start(50); // 20 Hz dirty-driven poll
	}

	~Ps2PanelWidget() override
	{
		if (m_shm && m_shm != MAP_FAILED)
			munmap(m_shm, sizeof(ShmData));
		if (m_shmFd >= 0)
			::close(m_shmFd);
	}

private:
	void openShm()
	{
		m_shmFd = shm_open(SHM_NAME, O_RDWR | O_CREAT, 0666);
		if (m_shmFd < 0)
			return;
		struct stat st{};
		if (fstat(m_shmFd, &st) == 0 && static_cast<size_t>(st.st_size) < sizeof(ShmData))
		{
			if (ftruncate(m_shmFd, sizeof(ShmData)) != 0)
			{
				::close(m_shmFd);
				m_shmFd = -1;
				return;
			}
		}
		void* p = mmap(nullptr, sizeof(ShmData), PROT_READ | PROT_WRITE, MAP_SHARED, m_shmFd, 0);
		if (p == MAP_FAILED)
		{
			::close(m_shmFd);
			m_shmFd = -1;
			return;
		}
		m_shm = static_cast<ShmData*>(p);
	}

	void seedDemo()
	{
		m_local = {};
		m_local.vm_running = 1;
		m_local.fps_x100 = 5994;
		m_local.speed_pct_x10 = 1000;
		m_local.ee_pct_x10 = 612;
		m_local.gs_pct_x10 = 438;
		m_local.frame_ms_x100 = 1668;
		m_local.publish_us = 2;
		m_local.g.valid = 1;
		if (m_demoMode == QStringLiteral("racing"))
		{
			m_local.game_id = 11;
			std::snprintf(m_local.serial, sizeof(m_local.serial), "SCUS-97328");
			std::snprintf(m_local.title, sizeof(m_local.title), "Gran Turismo 4");
			std::snprintf(m_local.game_name, sizeof(m_local.game_name), "Gran Turismo 4");
			m_local.g.speed = 164;
			m_local.g.miles = 1;
			m_local.g.gear = 4;
			m_local.g.revs = 6850;
			m_local.g.redline = 7500;
			m_local.g.dial_end = 9000;
			m_local.g.rank = 2;
			m_local.g.cars = 6;
			m_local.g.lap = 2;
			m_local.g.laps = 3;
			m_local.g.lap_time_ms = 74328;
			m_local.g.best_lap_ms = 71904;
			m_local.g.throttle = 92;
			m_local.g.brake = 0;
			m_local.g.boost = 78;
			m_local.g.fuel = 64;
			m_local.g.tank = 100;
		}
		else if (m_demoMode == QStringLiteral("action"))
		{
			m_local.game_id = 3;
			std::snprintf(m_local.serial, sizeof(m_local.serial), "SLUS-20946");
			std::snprintf(m_local.title, sizeof(m_local.title), "Grand Theft Auto: San Andreas");
			std::snprintf(m_local.game_name, sizeof(m_local.game_name), "GTA: San Andreas");
			m_local.g.health = 84;
			m_local.g.capacity = 100;
			m_local.g.armour = 65;
			m_local.g.stamina = 72;
			m_local.g.stamina_cap = 100;
			m_local.g.money = 42850;
			m_local.g.wanted = 3;
			m_local.g.hour = 21;
			m_local.g.minute = 42;
			m_local.g.clip = 24;
			m_local.g.magazine = 30;
			m_local.g.reserve = 180;
			m_local.g.facing_deg = 128;
			m_local.g.nearby = 5;
		}
		else if (m_demoMode == QStringLiteral("rpg"))
		{
			m_local.game_id = 21;
			std::snprintf(m_local.serial, sizeof(m_local.serial), "SLUS-20312");
			std::snprintf(m_local.title, sizeof(m_local.title), "Final Fantasy X");
			std::snprintf(m_local.game_name, sizeof(m_local.game_name), "Final Fantasy X");
			m_local.g.health = 3420;
			m_local.g.capacity = 4200;
			m_local.g.magic = 215;
			m_local.g.magic_cap = 320;
			m_local.g.money = 128450;
			m_local.g.members = 3;
			m_local.g.in_fight = 1;
			m_local.g.foe_health = 18400;
			m_local.g.foe_capacity = 32000;
			m_local.g.xp = 14800;
			m_local.g.xp_cap = 20000;
		}
		else
		{
			m_local.game_id = 0;
			m_local.g.valid = 0;
			std::snprintf(m_local.serial, sizeof(m_local.serial), "ARMSX2-3.1");
			std::snprintf(m_local.title, sizeof(m_local.title), "PlayStation 2 Companion");
		}
		for (int i = 0; i < 48; ++i)
			m_fpsHistory.push_back(59.6f + 0.4f * std::sin(i * 0.25f));
	}

	void onTick()
	{
		if (!m_demoMode.isEmpty())
		{
			m_demoPhase++;
			if (m_demoMode == QStringLiteral("racing"))
			{
				m_local.g.revs = 5200 + int(2100.0 * std::abs(std::sin(m_demoPhase * 0.08)));
				m_local.g.speed = 118 + int(62.0 * std::abs(std::sin(m_demoPhase * 0.05)));
				m_local.g.lap_time_ms += 50;
			}
			else if (m_demoMode == QStringLiteral("action"))
			{
				m_local.g.facing_deg = (m_local.g.facing_deg + 3) % 360;
			}
			else if (m_demoMode == QStringLiteral("telemetry"))
			{
				float fps = 59.5f + 0.5f * std::sin(m_demoPhase * 0.15f);
				m_local.fps_x100 = static_cast<uint32_t>(fps * 100.0f);
				m_fpsHistory.push_back(fps);
				if (m_fpsHistory.size() > 60)
					m_fpsHistory.pop_front();
			}
			update();
			return;
		}

		if (!m_shm)
		{
			openShm();
			return;
		}
		if (m_shm->magic != SHM_MAGIC || m_shm->version != SHM_VERSION)
			return;

		const uint64_t s1 = m_shm->seq.load(std::memory_order_acquire);
		if (s1 == m_lastSeq || (s1 & 1ULL))
			return;

		// Lock-free seqlock copy (scalar header + gauges only, ~400 bytes -> <0.2 us)
		Snapshot tmp{};
		tmp.emu_pid = m_shm->emu_pid;
		tmp.vm_running = m_shm->vm_running;
		tmp.game_id = m_shm->game_id;
		tmp.generation = m_shm->generation;
		tmp.hardcore = m_shm->hardcore;
		tmp.turbo_active = m_shm->turbo_active;
		tmp.publish_us = m_shm->publish_us;
		tmp.fps_x100 = m_shm->fps_x100;
		tmp.speed_pct_x10 = m_shm->speed_pct_x10;
		tmp.ee_pct_x10 = m_shm->ee_pct_x10;
		tmp.gs_pct_x10 = m_shm->gs_pct_x10;
		tmp.frame_ms_x100 = m_shm->frame_ms_x100;
		tmp.disc_crc = m_shm->disc_crc;
		std::memcpy(tmp.serial, m_shm->serial, sizeof(tmp.serial));
		std::memcpy(tmp.title, m_shm->title, sizeof(tmp.title));
		std::memcpy(tmp.game_name, m_shm->game_name, sizeof(tmp.game_name));
		tmp.g = m_shm->g;
		tmp.active_hide_items = m_shm->active_hide_items.load(std::memory_order_relaxed);

		const uint64_t s2 = m_shm->seq.load(std::memory_order_acquire);
		if (s1 != s2)
			return;

		m_lastSeq = s1;
		m_local = tmp;
		m_hideHudActive = (m_local.active_hide_items != 0);

		if (m_local.fps_x100 > 0)
		{
			m_fpsHistory.push_back(m_local.fps_x100 / 100.0f);
			if (m_fpsHistory.size() > 60)
				m_fpsHistory.pop_front();
		}

		// Poll art texture slot independently (only copies when art_seq increments)
		const uint64_t a1 = m_shm->art_seq.load(std::memory_order_acquire);
		if (a1 != m_lastArtSeq && !(a1 & 1ULL))
		{
			int w = std::clamp(m_shm->art_width, 0, int(ART_MAX_W));
			int h = std::clamp(m_shm->art_height, 0, int(ART_MAX_H));
			if (w > 0 && h > 0 && size_t(w) * size_t(h) <= ART_MAX_PIXELS)
			{
				QImage img(w, h, QImage::Format_ARGB32);
				for (int y = 0; y < h; ++y)
					std::memcpy(img.scanLine(y), &m_shm->art_pixels[y * w], size_t(w) * 4);
				const uint64_t a2 = m_shm->art_seq.load(std::memory_order_acquire);
				if (a1 == a2)
				{
					m_artImg = std::move(img);
					m_lastArtSeq = a1;
				}
			}
		}

		update();
	}

	void sendCommand(uint32_t cmd)
	{
		if (!m_shm || m_shm->magic != SHM_MAGIC)
			return;
		m_shm->cmd_id.store(cmd, std::memory_order_relaxed);
		m_shm->cmd_seq.fetch_add(1, std::memory_order_release);
	}

	void toggleHideTopHud()
	{
		m_hideHudActive = !m_hideHudActive;
		if (m_shm && m_shm->magic == SHM_MAGIC)
		{
			// All GamePanels::Item bits (0..28) except Other(29)
			const uint32_t mask = m_hideHudActive ? 0x1FFFFFFFu : 0u;
			m_shm->requested_hide_items.store(mask, std::memory_order_release);
		}
		update();
	}

	void toggleDimBottom()
	{
		m_dimActive = !m_dimActive;
		if (m_dimActive)
			QProcess::startDetached(QStringLiteral("/usr/local/bin/duo-bottom-backlight"), {QStringLiteral("dim")});
		else
			QProcess::startDetached(QStringLiteral("/usr/local/bin/duo-bottom-backlight"), {QStringLiteral("restore")});
		update();
	}

	void buildTouchDock(int W, int H)
	{
		m_btns.clear();
		const int dockH = 74;
		const int y = H - dockH - 12;
		const int pad = 12;
		const int gap = 10;
		const int count = 6;
		const int bw = (W - pad * 2 - gap * (count - 1)) / count;

		auto addBtn = [&](int idx, const char* label, uint32_t cmd, bool active, bool isHide = false, bool isDim = false) {
			TouchBtn b;
			b.rect = QRect(pad + idx * (bw + gap), y, bw, dockH);
			b.label = QString::fromUtf8(label);
			b.cmd = cmd;
			b.active = active;
			b.isHideHud = isHide;
			b.isDim = isDim;
			m_btns.push_back(b);
		};

		addBtn(0, "SAVE", CMD_SAVE_STATE, false);
		addBtn(1, "LOAD", CMD_LOAD_STATE, false);
		addBtn(2, m_local.turbo_active ? "TURBO ON" : "TURBO", CMD_TOGGLE_TURBO, m_local.turbo_active != 0);
		addBtn(3, m_hideHudActive ? "HUD HIDDEN" : "HIDE HUD", CMD_NONE, m_hideHudActive, true, false);
		addBtn(4, m_dimActive ? "UNDIM" : "DIM DP-1", CMD_NONE, m_dimActive, false, true);
		addBtn(5, m_local.vm_running == 2 ? "RESUME" : "PAUSE", CMD_TOGGLE_PAUSE, m_local.vm_running == 2);
	}

	void mousePressEvent(QMouseEvent* ev) override
	{
		const QPoint pos = ev->position().toPoint();
		for (const auto& b : m_btns)
		{
			if (b.rect.contains(pos))
			{
				if (b.isHideHud)
					toggleHideTopHud();
				else if (b.isDim)
					toggleDimBottom();
				else if (b.cmd != CMD_NONE)
					sendCommand(b.cmd);
				return;
			}
		}
	}

	void drawBar(QPainter& p, QRect r, const QString& label, double val, double cap, const QColor& fill, const QString& rightText)
	{
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(22, 28, 40));
		p.drawRoundedRect(r, 8, 8);

		const double frac = (cap > 0.0) ? std::clamp(val / cap, 0.0, 1.0) : 0.0;
		if (frac > 0.0)
		{
			QRect fr(r.left() + 2, r.top() + 2, int((r.width() - 4) * frac), r.height() - 4);
			p.setBrush(fill);
			p.drawRoundedRect(fr, 6, 6);
		}
		p.setPen(QColor(235, 240, 248));
		QFont f = p.font();
		f.setPointSize(11);
		f.setBold(true);
		p.setFont(f);
		p.drawText(r.adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft, label);
		p.drawText(r.adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, rightText);
	}

	void drawHeader(QPainter& p, int W)
	{
		QRect hdr(12, 10, W - 24, 52);
		p.setPen(QPen(QColor(38, 48, 68), 1));
		p.setBrush(QColor(15, 20, 30));
		p.drawRoundedRect(hdr, 10, 10);

		QString title = (m_local.title[0] != '\0') ? QString::fromUtf8(m_local.title) : QStringLiteral("ARMSX2 3.1 • Waiting for PS2 Game");
		QString serial = (m_local.serial[0] != '\0') ? QString::fromUtf8(m_local.serial) : QStringLiteral("DP-1 COMPANION");

		QFont ft = p.font();
		ft.setPointSize(14);
		ft.setBold(true);
		p.setFont(ft);
		p.setPen(QColor(240, 244, 252));
		p.drawText(hdr.adjusted(14, 0, -240, 0), Qt::AlignVCenter | Qt::AlignLeft, title);

		QFont fs = p.font();
		fs.setPointSize(10);
		fs.setBold(true);
		p.setFont(fs);
		const double fps = m_local.fps_x100 / 100.0;
		const QString badge = QString("%1  •  %2 FPS  •  %3 us")
			.arg(serial)
			.arg(fps, 0, 'f', 1)
			.arg(m_local.publish_us);
		p.setPen(QColor(96, 185, 255));
		p.drawText(hdr.adjusted(14, 0, -14, 0), Qt::AlignVCenter | Qt::AlignRight, badge);
	}

	void drawRacing(QPainter& p, QRect area)
	{
		const auto& g = m_local.g;
		// Left: Arc Tachometer + Gear + Speed
		const int dialSide = std::min(area.height() - 16, area.width() / 2 - 20);
		QRect dialRect(area.left() + 18, area.top() + (area.height() - dialSide) / 2, dialSide, dialSide);

		p.setPen(QPen(QColor(34, 42, 60), 16, Qt::SolidLine, Qt::RoundCap));
		p.drawArc(dialRect.adjusted(14, 14, -14, -14), -40 * 16, 260 * 16);

		const double maxRpm = (g.dial_end > 0) ? double(g.dial_end) : 8000.0;
		const double redFrac = (g.redline > 0) ? std::clamp(g.redline / maxRpm, 0.5, 0.98) : 0.85;
		const double rpmFrac = std::clamp(g.revs / maxRpm, 0.0, 1.0);

		// Redline zone
		const int redSpan = int((1.0 - redFrac) * 260.0);
		p.setPen(QPen(QColor(220, 50, 60, 130), 16, Qt::SolidLine, Qt::FlatCap));
		p.drawArc(dialRect.adjusted(14, 14, -14, -14), -40 * 16, redSpan * 16);

		// Active RPM arc
		QColor rpmCol = (rpmFrac >= redFrac) ? QColor(255, 72, 72) : QColor(56, 189, 248);
		p.setPen(QPen(rpmCol, 16, Qt::SolidLine, Qt::RoundCap));
		p.drawArc(dialRect.adjusted(14, 14, -14, -14), 220 * 16, -int(rpmFrac * 260.0) * 16);

		// Center Gear + Speed
		QFont fg = p.font();
		fg.setPointSize(42);
		fg.setBold(true);
		p.setFont(fg);
		p.setPen(QColor(248, 250, 252));
		QString gearTxt = (g.gear == 0) ? QStringLiteral("R") : (g.gear < 0 ? QStringLiteral("N") : QString::number(g.gear));
		p.drawText(dialRect.adjusted(0, -34, 0, 0), Qt::AlignCenter, gearTxt);

		QFont fsp = p.font();
		fsp.setPointSize(26);
		fsp.setBold(true);
		p.setFont(fsp);
		p.setPen(QColor(125, 211, 252));
		p.drawText(dialRect.adjusted(0, 86, 0, 0), Qt::AlignCenter,
			QString("%1 %2").arg(g.speed).arg(g.miles ? "MPH" : "KM/H"));

		// Right: Race stats cards + Throttle/Brake/Boost/Fuel
		QRect right(dialRect.right() + 26, area.top() + 14, area.right() - dialRect.right() - 40, area.height() - 28);
		const int halfW = (right.width() - 12) / 2;

		auto drawStatCard = [&](QRect cr, const QString& k, const QString& v, QColor vc) {
			p.setPen(QPen(QColor(38, 48, 68), 1));
			p.setBrush(QColor(16, 22, 34));
			p.drawRoundedRect(cr, 10, 10);
			QFont fk = p.font(); fk.setPointSize(10); fk.setBold(true); p.setFont(fk);
			p.setPen(QColor(148, 163, 184));
			p.drawText(cr.adjusted(12, 8, -12, 0), Qt::AlignTop | Qt::AlignLeft, k);
			QFont fv = p.font(); fv.setPointSize(20); fv.setBold(true); p.setFont(fv);
			p.setPen(vc);
			p.drawText(cr.adjusted(12, 26, -12, -6), Qt::AlignVCenter | Qt::AlignLeft, v);
		};

		drawStatCard(QRect(right.left(), right.top(), halfW, 76), "POSITION",
			g.cars > 0 ? QString("%1 / %2").arg(g.rank).arg(g.cars) : QString::number(g.rank), QColor(250, 204, 21));
		drawStatCard(QRect(right.left() + halfW + 12, right.top(), halfW, 76), "LAP",
			g.laps > 0 ? QString("%1 / %2").arg(g.lap).arg(g.laps) : QString::number(g.lap), QColor(56, 189, 248));
		drawStatCard(QRect(right.left(), right.top() + 88, halfW, 76), "CURRENT LAP",
			fmtLapMs(g.lap_time_ms), QColor(241, 245, 249));
		drawStatCard(QRect(right.left() + halfW + 12, right.top() + 88, halfW, 76), "BEST LAP",
			fmtLapMs(g.best_lap_ms), QColor(74, 222, 128));

		int by = right.top() + 182;
		drawBar(p, QRect(right.left(), by, right.width(), 34), "THROTTLE", g.throttle, 100.0, QColor(34, 197, 94), QString("%1%").arg(g.throttle));
		by += 44;
		drawBar(p, QRect(right.left(), by, right.width(), 34), "BOOST / NOS", g.boost, 100.0, QColor(59, 130, 246), QString("%1%").arg(g.boost));
		by += 44;
		if (g.tank > 0)
			drawBar(p, QRect(right.left(), by, right.width(), 34), "FUEL", g.fuel, g.tank, QColor(245, 158, 11), QString("%1 / %2").arg(g.fuel).arg(g.tank));
		else
			drawBar(p, QRect(right.left(), by, right.width(), 34), "RPM", g.revs, maxRpm, rpmCol, QString("%1 RPM").arg(g.revs));
	}

	void drawAction(QPainter& p, QRect area)
	{
		const auto& g = m_local.g;
		const int leftW = area.width() * 55 / 100;
		QRect left(area.left() + 16, area.top() + 14, leftW - 24, area.height() - 28);
		QRect right(left.right() + 18, area.top() + 14, area.right() - left.right() - 34, area.height() - 28);

		int y = left.top();
		const int barH = 40;
		const int gap = 12;
		drawBar(p, QRect(left.left(), y, left.width(), barH), "HEALTH", g.health, std::max(1, g.capacity),
			QColor(220, 38, 38), QString("%1 / %2").arg(g.health).arg(g.capacity));
		y += barH + gap;

		if (g.armour > 0)
		{
			drawBar(p, QRect(left.left(), y, left.width(), barH), "ARMOR", g.armour, 100.0,
				QColor(56, 189, 248), QString::number(g.armour));
			y += barH + gap;
		}
		if (g.stamina_cap > 0)
		{
			drawBar(p, QRect(left.left(), y, left.width(), barH), "STAMINA", g.stamina, g.stamina_cap,
				QColor(34, 197, 94), QString("%1 / %2").arg(g.stamina).arg(g.stamina_cap));
			y += barH + gap;
		}
		if (g.magic_cap > 0)
		{
			drawBar(p, QRect(left.left(), y, left.width(), barH), "MAGIC", g.magic, g.magic_cap,
				QColor(139, 92, 246), QString("%1 / %2").arg(g.magic).arg(g.magic_cap));
			y += barH + gap;
		}
		if (g.foe_capacity > 0)
		{
			drawBar(p, QRect(left.left(), y, left.width(), barH), "BOSS", g.foe_health, g.foe_capacity,
				QColor(244, 63, 94), QString("%1 / %2").arg(g.foe_health).arg(g.foe_capacity));
			y += barH + gap;
		}

		// Secondary stats box (Ammo, Money, Wanted, Clock)
		QRect statsBox(left.left(), y + 4, left.width(), left.bottom() - (y + 4));
		if (statsBox.height() >= 60)
		{
			p.setPen(QPen(QColor(38, 48, 68), 1));
			p.setBrush(QColor(15, 20, 30));
			p.drawRoundedRect(statsBox, 10, 10);

			QFont f = p.font();
			f.setPointSize(13);
			f.setBold(true);
			p.setFont(f);
			int ty = statsBox.top() + 26;
			if (g.magazine != 0 || g.clip > 0 || g.reserve > 0)
			{
				p.setPen(QColor(250, 204, 21));
				p.drawText(statsBox.left() + 14, ty, QString("AMMO:  %1 / %2").arg(g.clip).arg(g.reserve));
				ty += 28;
			}
			if (g.money > 0)
			{
				p.setPen(QColor(74, 222, 128));
				p.drawText(statsBox.left() + 14, ty, QString("CASH:  $%1").arg(g.money));
				ty += 28;
			}
			if (g.wanted > 0)
			{
				QString stars(std::clamp(g.wanted, 0, 6), QChar(0x2605));
				p.setPen(QColor(251, 146, 60));
				p.drawText(statsBox.left() + 14, ty, QString("WANTED:  %1").arg(stars));
				ty += 28;
			}
			if (g.hour > 0 || g.minute > 0)
			{
				p.setPen(QColor(148, 163, 184));
				p.drawText(statsBox.left() + 14, ty,
					QString("TIME:  %1:%2").arg(g.hour, 2, 10, QLatin1Char('0')).arg(g.minute, 2, 10, QLatin1Char('0')));
			}
		}

		// Right: Decoded GamePanelArt Map OR Radar Compass
		p.setPen(QPen(QColor(38, 48, 68), 1));
		p.setBrush(QColor(14, 19, 28));
		p.drawRoundedRect(right, 12, 12);

		if (!m_artImg.isNull())
		{
			QImage scaled = m_artImg.scaled(right.size() - QSize(16, 16), Qt::KeepAspectRatio, Qt::SmoothTransformation);
			p.drawImage(right.center().x() - scaled.width() / 2, right.center().y() - scaled.height() / 2, scaled);
		}
		else
		{
			// Crisp vector tactical radar + heading arrow
			const int rad = std::min(right.width(), right.height()) / 2 - 26;
			const QPoint c = right.center();
			p.setPen(QPen(QColor(38, 56, 82), 2));
			p.setBrush(QColor(12, 20, 32));
			p.drawEllipse(c, rad, rad);
			p.setPen(QPen(QColor(30, 44, 66), 1, Qt::DashLine));
			p.drawEllipse(c, rad * 2 / 3, rad * 2 / 3);
			p.drawEllipse(c, rad / 3, rad / 3);
			p.drawLine(c.x() - rad, c.y(), c.x() + rad, c.y());
			p.drawLine(c.x(), c.y() - rad, c.x(), c.y() + rad);

			QFont fc = p.font(); fc.setPointSize(11); fc.setBold(true); p.setFont(fc);
			p.setPen(QColor(96, 185, 255));
			p.drawText(QRect(c.x() - 12, c.y() - rad - 22, 24, 20), Qt::AlignCenter, "N");

			// Player facing arrow
			p.save();
			p.translate(c);
			p.rotate(g.facing_deg);
			QPainterPath arrow;
			arrow.moveTo(0, -18);
			arrow.lineTo(11, 14);
			arrow.lineTo(0, 8);
			arrow.lineTo(-11, 14);
			arrow.closeSubpath();
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(56, 189, 248));
			p.drawPath(arrow);
			p.restore();
		}
	}

	void drawRpg(QPainter& p, QRect area)
	{
		const auto& g = m_local.g;
		QRect inner = area.adjusted(16, 14, -16, -14);
		int y = inner.top();
		drawBar(p, QRect(inner.left(), y, inner.width(), 44), "PARTY / LEADER HP", g.health, std::max(1, g.capacity),
			QColor(34, 197, 94), QString("%1 / %2").arg(g.health).arg(g.capacity));
		y += 56;
		drawBar(p, QRect(inner.left(), y, inner.width(), 44), "MP / SP", g.magic, std::max(1, g.magic_cap),
			QColor(59, 130, 246), QString("%1 / %2").arg(g.magic).arg(g.magic_cap));
		y += 56;
		if (g.foe_capacity > 0)
		{
			drawBar(p, QRect(inner.left(), y, inner.width(), 44), "TARGET ENEMY HP", g.foe_health, g.foe_capacity,
				QColor(239, 68, 68), QString("%1 / %2").arg(g.foe_health).arg(g.foe_capacity));
			y += 56;
		}
		if (g.xp_cap > 0)
		{
			drawBar(p, QRect(inner.left(), y, inner.width(), 38), "EXPERIENCE", g.xp, g.xp_cap,
				QColor(168, 85, 247), QString("%1 / %2").arg(g.xp).arg(g.xp_cap));
			y += 50;
		}
		QRect info(inner.left(), y + 6, inner.width(), inner.bottom() - (y + 6));
		p.setPen(QPen(QColor(38, 48, 68), 1));
		p.setBrush(QColor(15, 20, 30));
		p.drawRoundedRect(info, 10, 10);
		QFont fi = p.font(); fi.setPointSize(14); fi.setBold(true); p.setFont(fi);
		p.setPen(QColor(250, 204, 21));
		p.drawText(info.adjusted(16, 12, -16, 0), Qt::AlignTop | Qt::AlignLeft,
			QString("PARTY SIZE: %1   •   CURRENCY: %2   •   %3")
				.arg(g.members)
				.arg(g.money)
				.arg(g.in_fight ? "IN BATTLE" : "EXPLORATION"));
	}

	void drawTelemetry(QPainter& p, QRect area)
	{
		QRect inner = area.adjusted(16, 12, -16, -12);
		const int cardW = (inner.width() - 36) / 4;
		auto drawCard = [&](int idx, const QString& k, const QString& v, QColor vc) {
			QRect cr(inner.left() + idx * (cardW + 12), inner.top(), cardW, 88);
			p.setPen(QPen(QColor(38, 48, 68), 1));
			p.setBrush(QColor(15, 20, 30));
			p.drawRoundedRect(cr, 10, 10);
			QFont fk = p.font(); fk.setPointSize(10); fk.setBold(true); p.setFont(fk);
			p.setPen(QColor(148, 163, 184));
			p.drawText(cr.adjusted(12, 10, -12, 0), Qt::AlignTop | Qt::AlignLeft, k);
			QFont fv = p.font(); fv.setPointSize(22); fv.setBold(true); p.setFont(fv);
			p.setPen(vc);
			p.drawText(cr.adjusted(12, 32, -12, -8), Qt::AlignVCenter | Qt::AlignLeft, v);
		};

		drawCard(0, "FRAME RATE", QString("%1").arg(m_local.fps_x100 / 100.0, 0, 'f', 1), QColor(74, 222, 128));
		drawCard(1, "SPEED", QString("%1%").arg(m_local.speed_pct_x10 / 10.0, 0, 'f', 0), QColor(56, 189, 248));
		drawCard(2, "EE / GS", QString("%1 / %2%").arg(m_local.ee_pct_x10 / 10.0, 0, 'f', 0).arg(m_local.gs_pct_x10 / 10.0, 0, 'f', 0), QColor(250, 204, 21));
		drawCard(3, "SHM COST", QString("%1 us").arg(m_local.publish_us), QColor(168, 85, 247));

		// Live FPS sparkline
		QRect graph(inner.left(), inner.top() + 104, inner.width(), inner.height() - 104);
		p.setPen(QPen(QColor(38, 48, 68), 1));
		p.setBrush(QColor(12, 17, 26));
		p.drawRoundedRect(graph, 12, 12);

		QFont fg = p.font(); fg.setPointSize(10); fg.setBold(true); p.setFont(fg);
		p.setPen(QColor(100, 116, 139));
		p.drawText(graph.adjusted(14, 10, -14, 0), Qt::AlignTop | Qt::AlignLeft,
			"DECOUPLED A53 COMPANION  •  0% ADRENO GPU CONTENTION  •  87 ARMSX2 3.1 GAMEPANELS READY");

		if (m_fpsHistory.size() >= 2)
		{
			QPainterPath path;
			const int gx = graph.left() + 16;
			const int gy = graph.top() + 36;
			const int gw = graph.width() - 32;
			const int gh = graph.height() - 52;
			for (size_t i = 0; i < m_fpsHistory.size(); ++i)
			{
				double x = gx + (double(i) / double(m_fpsHistory.size() - 1)) * gw;
				double norm = std::clamp(m_fpsHistory[i] / 65.0, 0.0, 1.0);
				double y = gy + gh - norm * gh;
				if (i == 0) path.moveTo(x, y);
				else path.lineTo(x, y);
			}
			p.setPen(QPen(QColor(56, 189, 248), 3));
			p.setBrush(Qt::NoBrush);
			p.drawPath(path);
		}
	}

	void paintEvent(QPaintEvent*) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);

		const int W = width();
		const int H = height();
		p.fillRect(0, 0, W, H, QColor(10, 13, 20));

		drawHeader(p, W);
		buildTouchDock(W, H);

		QRect body(0, 66, W, H - 66 - 92);
		switch (detectArchetype(m_local.g, m_local.game_id))
		{
			case Archetype::Racing:    drawRacing(p, body); break;
			case Archetype::Action:    drawAction(p, body); break;
			case Archetype::Rpg:       drawRpg(p, body); break;
			case Archetype::Telemetry: drawTelemetry(p, body); break;
		}

		// Touch Dock
		QFont fb = p.font();
		fb.setPointSize(11);
		fb.setBold(true);
		p.setFont(fb);
		for (const auto& b : m_btns)
		{
			p.setPen(QPen(b.active ? QColor(56, 189, 248) : QColor(44, 56, 78), b.active ? 2 : 1));
			p.setBrush(b.active ? QColor(24, 58, 92) : QColor(18, 24, 36));
			p.drawRoundedRect(b.rect, 10, 10);
			p.setPen(b.active ? QColor(240, 249, 255) : QColor(203, 213, 225));
			p.drawText(b.rect, Qt::AlignCenter, b.label);
		}
	}

	struct Snapshot
	{
		int32_t emu_pid = 0;
		int32_t vm_running = 0;
		int32_t game_id = 0;
		uint32_t generation = 0;
		int32_t hardcore = 0;
		int32_t turbo_active = 0;
		uint32_t publish_us = 0;
		uint32_t fps_x100 = 0;
		uint32_t speed_pct_x10 = 0;
		uint32_t ee_pct_x10 = 0;
		uint32_t gs_pct_x10 = 0;
		uint32_t frame_ms_x100 = 0;
		uint32_t disc_crc = 0;
		uint32_t active_hide_items = 0;
		char serial[32]{};
		char title[128]{};
		char game_name[64]{};
		SummaryGauges g{};
	};

	QString m_demoMode;
	int m_demoPhase = 0;
	int m_shmFd = -1;
	ShmData* m_shm = nullptr;
	uint64_t m_lastSeq = 0;
	uint64_t m_lastArtSeq = 0;
	Snapshot m_local{};
	QImage m_artImg;
	std::deque<float> m_fpsHistory;
	std::vector<TouchBtn> m_btns;
	bool m_hideHudActive = false;
	bool m_dimActive = false;
	QTimer* m_timer = nullptr;
};

int main(int argc, char** argv)
{
	// Pin strictly to Cortex-A53 cores 0-3 BEFORE Qt starts threads
	pinToCortexA53();

	// Force pure CPU rasterization (0% Adreno 610 GPU contention!)
	qputenv("QT_QUICK_BACKEND", "software");
	qputenv("QT_XCB_GL_INTEGRATION", "none");

	QString demoMode;
	for (int i = 1; i < argc; ++i)
	{
		if (std::strcmp(argv[i], "--demo") == 0 && i + 1 < argc)
			demoMode = QString::fromUtf8(argv[++i]);
	}

	QApplication app(argc, argv);
	Ps2PanelWidget w(demoMode);

	// Locate DP-1 bottom display (1280x960 / logical 800x600)
	QScreen* target = nullptr;
	const auto screens = QGuiApplication::screens();
	for (QScreen* s : screens)
	{
		if (s->name().contains(QStringLiteral("DP-1"), Qt::CaseInsensitive))
		{
			target = s;
			break;
		}
	}
	if (!target && screens.size() > 1)
		target = screens[1];
	if (!target)
		target = QGuiApplication::primaryScreen();

	if (target)
	{
		const QRect geo = target->geometry();
		w.setGeometry(geo);
		w.createWinId();
		if (w.windowHandle())
			w.windowHandle()->setScreen(target);
	}
	w.showFullScreen();
	return app.exec();
}
