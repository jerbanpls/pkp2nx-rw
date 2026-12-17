// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port only (no upstream game-layer counterpart): a log-only look at the game's rumble, to find why the V1 sends amplitude 0 every frame
// (2026-12-16). Nothing is changed in the game: every hook is inline (the game goes on) and only reads.
//
// What it relies on (main 3.0.0, read from the disassembly on the PC):
//  * The rumble manager's update (0x1270bcc, x19 = the manager): +2780 the rumble playing now (a file index 0..0x60, 0x61 / 0x62 the
//    built-in constant ones, 0xff none), +2800 a fade is running, +2801 the manager's "rumble on" gate (0 = every request is dropped).
//  * The play-rumble function 0x12775cc (hook after its prologue at 0x12775f4: x0 the manager, w2 the rumble index): it loads file
//    [manager + 0x630 + index * 8] of size [manager + 0x938 + index * 4] into the SDK's VibrationPlayer (bl at 0x1277664), or loads
//    nothing when that entry is empty.
//  * VibrationPlayer::Play from the update (bl at 0x1270c58).
// The log says which step is missing: no "play" line = the game never asks (its own setting, or the gate); "play" with an empty file
// = the rumble data was not loaded; "Load" and "Play" both seen = the SDK's player turns the file into amplitude 0 (look below the game).
#include <atomic>
#include <cstdint>

#include "core/pkp_feature.h"
#include "core/pkp_guest.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp {
namespace {

constexpr const char* kTag = "pkp";

constexpr uint64_t kUpdate = 0x1270bcc;      // ldrb w8, [x19, #2780]
constexpr uint64_t kPlayRumble = 0x12775f4;  // add x20, x0, #0x400 (after the prologue of 0x12775cc)
constexpr uint64_t kLoadCall = 0x1277664;    // bl VibrationPlayer::Load (x1 data, x2 size)
constexpr uint64_t kPlayCall = 0x1270c58;    // bl VibrationPlayer::Play

constexpr uint64_t kNow = 2780, kFading = 2800, kGate = 2801, kFiles = 0x630, kSizes = 0x938;
constexpr uint32_t kFileCount = 0x61;        // indexes 0..0x60 are files (0x61 / 0x62 are built in)

using guest::ok;
using guest::rd;

std::atomic<uint32_t> g_lines{0}, g_plays{0}, g_loads{0}, g_player_plays{0}, g_updates{0};
uint64_t g_last = ~0ull;   // the update's last snapshot (one game thread)

bool line() { return g_lines.fetch_add(1, std::memory_order_relaxed) < 120; }

uint32_t files_loaded(uint64_t m) {
    if (!ok(m + kFiles, kFileCount * 8) || !ok(m + kSizes, kFileCount * 4)) return 0xffff;
    uint32_t n = 0;
    for (uint32_t i = 0; i < kFileCount; ++i) n += rd<uint64_t>(m + kFiles + i * 8) && rd<uint32_t>(m + kSizes + i * 4);
    return n;
}

void on_update(::Ctx* c, uint64_t, void*) {
    const uint64_t m = c->x[19];
    const uint32_t n = g_updates.fetch_add(1, std::memory_order_relaxed);
    if (!ok(m + kNow, kGate - kNow + 1)) return;
    const uint8_t now = rd<uint8_t>(m + kNow), fading = rd<uint8_t>(m + kFading), gate = rd<uint8_t>(m + kGate);
    const uint64_t snap = now | static_cast<uint64_t>(fading) << 8 | static_cast<uint64_t>(gate) << 16;
    if (snap == g_last && n % 9000) return;   // on a change, and every 9000 updates (about 5 min at 30 a second)
    g_last = snap;
    if (line())
        NXLOG_I(kTag, "rumble check: manager 0x%llx update %u: rumble now 0x%x, fading %u, rumble gate %u, %u of %u files loaded; "
                      "asked %u, loaded %u, played %u",
                static_cast<unsigned long long>(m), n, now, fading, gate, files_loaded(m), kFileCount, g_plays.load(),
                g_loads.load(), g_player_plays.load());
}

void on_play_rumble(::Ctx* c, uint64_t, void*) {
    const uint64_t m = c->x[0];
    const uint32_t id = static_cast<uint32_t>(c->x[2] & 0xff);
    const uint32_t n = g_plays.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n > 40 && n % 50) return;
    uint64_t file = 0;
    uint32_t size = 0;
    if (id < kFileCount && ok(m + kFiles + id * 8, 8) && ok(m + kSizes + id * 4, 4)) {
        file = rd<uint64_t>(m + kFiles + id * 8);
        size = rd<uint32_t>(m + kSizes + id * 4);
    }
    const uint8_t gate = ok(m + kGate, 1) ? rd<uint8_t>(m + kGate) : 0xff;
    if (line())
        NXLOG_I(kTag, "rumble check: play #%u rumble 0x%x (%s), file 0x%llx size %u, rumble gate %u, strength %d%%", n, id,
                id < kFileCount ? "file" : id == 0x61 || id == 0x62 ? "built in" : "out of range", static_cast<unsigned long long>(file),
                size, gate, static_cast<int>(c->v[1].f[0] * 100.0f));   // the log has no %f
}

void on_load(::Ctx* c, uint64_t, void*) {
    const uint32_t n = g_loads.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n > 40 && n % 50) return;
    const uint64_t p = c->x[1];
    const uint32_t magic = ok(p, 4) ? rd<uint32_t>(p) : 0;
    if (line())
        NXLOG_I(kTag, "rumble check: VibrationPlayer::Load #%u data 0x%llx size %llu, first word 0x%08x", n,
                static_cast<unsigned long long>(p), static_cast<unsigned long long>(c->x[2]), magic);
}

void on_player_play(::Ctx*, uint64_t, void*) {
    const uint32_t n = g_player_plays.fetch_add(1, std::memory_order_relaxed) + 1;
    if ((n <= 20 || n % 100 == 0) && line()) NXLOG_I(kTag, "rumble check: VibrationPlayer::Play #%u", n);
}

void install(const FeatureInstall& in) {
    const bool a = in.hooks.add_inline(in.base + kUpdate, &on_update);
    const bool b = in.hooks.add_inline(in.base + kPlayRumble, &on_play_rumble);
    const bool d = in.hooks.add_inline(in.base + kLoadCall, &on_load);
    const bool e = in.hooks.add_inline(in.base + kPlayCall, &on_player_play);
    NXLOG_I(kTag, "rumble check: log only, hooks %s %s %s %s (update, play, load, player play)", a ? "on" : "FAILED",
            b ? "on" : "FAILED", d ? "on" : "FAILED", e ? "on" : "FAILED");
}

}  // namespace

extern const Feature kVibTraceFeature;   // external linkage, so the registry's weak reference finds it (a namespace const is internal)
const Feature kVibTraceFeature = {.name = "vib_trace", .install = &install};

}  // namespace nxrt::games::pkp
