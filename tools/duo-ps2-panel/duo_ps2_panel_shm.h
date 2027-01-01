// SPDX-License-Identifier: GPL-3.0-or-later
// DuoLinux Lock-Free Shared Memory Contract for ARMSX2 3.1 DP-1 GamePanels
// Shared between armsx2-qt (EE thread writer, <5 us/frame) and duo-ps2-panel
// (standalone Qt6/Wayland CPU-rasterized companion pinned to Cortex-A53 cores 0-3).

#pragma once

#include <atomic>
#include <cstdint>

namespace DuoPs2Panel
{
	static constexpr const char* SHM_NAME = "/duo-ps2-panel";
	static constexpr uint64_t SHM_MAGIC = 0x44554F5053325031ULL; // "DUOPS2P1"
	static constexpr uint32_t SHM_VERSION = 1;
	static constexpr uint32_t MAX_FRAME_INTS = 1024; // covers GamePanels::FRAME_SIZE (~600) with headroom

	// Touch commands written by duo-ps2-panel -> executed by armsx2-qt on CPU thread
	enum Cmd : uint32_t
	{
		CMD_NONE = 0,
		CMD_SAVE_STATE = 1,
		CMD_LOAD_STATE = 2,
		CMD_TOGGLE_TURBO = 3,
		CMD_TOGGLE_PAUSE = 4,
		CMD_SCREENSHOT = 5,
	};

	// Optional decoded GamePanelArt texture slot (ARGB8888, written by A53 art worker)
	static constexpr uint32_t ART_MAX_W = 512;
	static constexpr uint32_t ART_MAX_H = 512;
	static constexpr uint32_t ART_MAX_PIXELS = ART_MAX_W * ART_MAX_H;

	// Key GamePanels::Field indices (kept in sync with pcsx2/GamePanels/GamePanels.h)
	// Stored explicitly in the header snapshot as well so duo-ps2-panel renders accurately
	// even if upstream reorders fields in future ARMSX2 releases.
	struct SummaryGauges
	{
		int32_t valid;
		int32_t health;
		int32_t capacity;
		int32_t armour;
		int32_t stamina;
		int32_t stamina_cap;
		int32_t magic;
		int32_t magic_cap;
		int32_t rage;
		int32_t money;
		int32_t wanted;
		int32_t hour;
		int32_t minute;
		int32_t clip;
		int32_t reserve;
		int32_t magazine;
		int32_t speed;
		int32_t miles;
		int32_t gear;
		int32_t revs;
		int32_t redline;
		int32_t dial_end;
		int32_t rank;
		int32_t cars;
		int32_t lap;
		int32_t laps;
		int32_t lap_time_ms;
		int32_t last_lap_ms;
		int32_t best_lap_ms;
		int32_t boost;
		int32_t fuel;
		int32_t tank;
		int32_t throttle;
		int32_t brake;
		int32_t east;
		int32_t north;
		int32_t facing_deg;
		int32_t camo;
		int32_t heat;
		int32_t energy;
		int32_t members;
		int32_t in_fight;
		int32_t halted;
		int32_t foe_health;
		int32_t foe_capacity;
		int32_t nearby;
		int32_t scene;
		int32_t xp;
		int32_t xp_cap;
	};

	struct ShmData
	{
		uint64_t magic;
		uint32_t version;
		uint32_t reserved0;

		// Lock-free seqlock: odd while armsx2-qt EE thread writes, even when stable
		std::atomic<uint64_t> seq;

		// Process / VM metadata
		int32_t emu_pid;
		int32_t vm_running;     // 0=stopped, 1=running, 2=paused
		int32_t game_id;        // static_cast<int32_t>(GamePanels::Game)
		uint32_t generation;
		int32_t hardcore;
		int32_t turbo_active;
		uint32_t frame_count;   // number of valid ints in raw_frame[]
		uint32_t publish_us;    // measured EE-thread publish latency in microseconds

		// Live emulator performance telemetry (fixed-point x100 / x10)
		uint32_t fps_x100;
		uint32_t speed_pct_x10;
		uint32_t ee_pct_x10;
		uint32_t gs_pct_x10;
		uint32_t frame_ms_x100;
		uint32_t disc_crc;

		char serial[32];
		char title[128];
		char game_name[64];

		SummaryGauges g;
		int32_t raw_frame[MAX_FRAME_INTS];

		// Bidirectional atomic control (duo-ps2-panel -> armsx2-qt)
		std::atomic<uint32_t> requested_hide_items; // bitmask of GamePanels::Item
		std::atomic<uint32_t> active_hide_items;    // acknowledged by armsx2-qt
		std::atomic<uint32_t> cmd_seq;
		std::atomic<uint32_t> cmd_id;

		// Primary decoded map/art texture slot (seqlock-guarded separately so EE never waits!)
		std::atomic<uint64_t> art_seq;
		uint32_t art_generation;
		int32_t art_scene;
		int32_t art_width;
		int32_t art_height;
		char art_name[32];
		uint32_t art_pixels[ART_MAX_PIXELS]; // 0xAARRGGBB (1 MiB)
	};
} // namespace DuoPs2Panel
