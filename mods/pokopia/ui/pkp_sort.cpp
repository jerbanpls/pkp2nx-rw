// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_sort.cpp; changes marked "Switch port".
// Switch port: only the autosort path is kept (the click on Hold to Sort and the key guide client are PC-only; the hold on X is the game's own).
// The sort runs when [pkp] inventory_sort and [pkp] inventory_autosort are both on, read live.
// Inventory sort (#323): the game's own sort, reachable without holding a button. The bag screen (X) and the container screens already
// sort the panel under the cursor when X is held ("Hold to Sort" in their key guide, whatever button X is bound to); this module adds
// two ways to run that same sort: a left click on the "Hold to Sort" prompt ([pkp] inventory_sort, on by default) and a sort of the bag
// each time the screen opens ([pkp] inventory_autosort, off by default). There is one sort: the game's, with its order and its
// stack merging, offline and in Link Play alike.
//
// How the game sorts (main 2.0.1a, static; the hold was seen to sort by players):
//  * The bag / container screen is UI class 0x8d (vtable main+0x333ba60, the object holds +0x10; size 0x1a8). Its per-frame virtual
//    0x7100feee78 (x0 = the screen) is the entry hook. Fields: +0x30 player helper (0x7100a6fd58 -> player index), +0x148 container
//    type (u8), +0x154 container id (u16), +0x160 state (1 browsing, 3 holding an item), +0x168 the screen's container kind (0 = bag
//    only), +0x169 the kind of the panel under the cursor.
//  * X is action 0x82, registered twice by 0x7100fef76c with one handler 0x7100ff1bb0 (mode 3 tap, mode 2 hold); it calls
//    0x7100ff8f84 (screen, held). While browsing, a hold adds frame time at +0x17c until the game's hold time ([0x3483b70] +0x18 +0x2d0,
//    ms), then sorts: 0x7100e70130 (player, cursor kind, type, id), then 0x7100ff12e8 (screen) so the panels re-read their arrays.
//    It sorts unless the screen kind is 8 with the cursor on kind 8, or the screen kind is 9 with the cursor off kind 9. Before any
//    of this the handler checks 0x7100fef220 (screen): false when the container is gone (it then closes the screen itself).
//  * 0x7100e70130: on the temp copy (an item is held) it merges (0x71005b3420: equal packed words top each other up to the max stack)
//    and sorts (0x71005b25e0: std::sort on the item table's record +0x20 then +0x10, empty slots last) the array; otherwise it asks
//    the inventory manager [0x3561928] +0x30 / +0x38 (0x71002ef480; kind 4: 0x71002ef77c), the path that also works in Link Play.
#include "ui/pkp_sort.h"
#include "core/pkp_game_version.h"
#include "core/pkp_guest.h"
#include "core/pkp_settings.h"

#include <atomic>

#include "nxrt/hooks.h"
#include "nxrt/log.h"
#include "nxrt/memory.h"

namespace nxrt::games::pkp {
namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kScreenFrame = M(0x11081f8);      // bag / container screen virtual +0x48 (per frame), x0 = the screen
constexpr uint64_t kScreenVtable = M(0x34b2138);     // the vtable pointer the object holds (vtable 0x333ba60 + 0x10)
constexpr uint64_t kCanAct = M(0x11085a0);           // (screen) -> bit 0: the container is still there
constexpr uint64_t kGameSort = M(0xf64ad0);         // (player, kind, type, id): the game's sort of one panel
constexpr uint64_t kRefresh = M(0x110a668);          // (screen): panels re-read their arrays
constexpr uint64_t kPlayerOf = M(0xb52398);         // (screen + 0x30) -> player index
constexpr uint64_t kPlayerHelper = 0x30, kType = 0x148, kId = 0x154, kState = 0x160;
constexpr uint8_t kBrowsing = 1;
// Switch port: no clock on game threads. The screen's per-frame hook counts game frames (the tick below); no screen frame for this
// many game frames (about 330 ms at 30 fps) = the screen was closed.
constexpr uint32_t kReopenFrames = 10;

using guest::rd;
using guest::call;

struct State {
    uint64_t base = 0;
    std::atomic<uint32_t> frame{0};   // game frames since the start (game_frame)
    uint64_t screen = 0;
    uint32_t last_frame = 0;
    bool auto_pending = false;
    uint32_t sorted = 0;              // log lines spent
} g;

// Runs the game's sort of the bag panel (kind 0), as its hold does.
void game_sort(::Ctx* c, uint64_t screen, uint8_t kind, const char* why) {
    if (!(call(c, g.base + kCanAct, screen) & 1)) return;
    const uint8_t player = static_cast<uint8_t>(call(c, g.base + kPlayerOf, screen + kPlayerHelper));
    const uint8_t type = rd<uint8_t>(screen + kType);
    const uint16_t id = rd<uint16_t>(screen + kId);
    call(c, g.base + kGameSort, player, kind, type, id);
    call(c, g.base + kRefresh, screen);
    if (g.sorted++ < 12) NXLOG_I(kTag, "inventory sort: %s, player %u, kind %u, container type %u id %u", why, player, kind, type, id);
}

int hook_screen_frame(::Ctx* c, uint64_t, void*) {
    const uint64_t screen = c->x[0];
    if (!screen || !mem::is_mapped(screen, 0x1a8) || rd<uint64_t>(screen) != g.base + kScreenVtable) return 0;
    const uint32_t now = g.frame.load(std::memory_order_relaxed);
    const bool on = (settings::get_bool(settings::Key::InventorySort) && settings::get_bool(settings::Key::InventoryAutosort)) ||
                    (settings::get_bool(settings::Key::AutoStack) &&   // Auto-stack: the same game sort (it merges, then orders);
                     settings::get_bool(settings::Key::Testing));      // a Testing tab row (owner, 2026-12-20): off with Testing
    if (screen != g.screen || now - g.last_frame > kReopenFrames) {   // the screen (re)opened
        g.screen = screen;
        g.auto_pending = on;
    }
    g.last_frame = now;
    if (!g.auto_pending) return 0;
    if (!on) {
        g.auto_pending = false;
        return 0;
    }
    if (rd<uint8_t>(screen + kState) != kBrowsing) return 0;   // as the hold: never while an item is held (the autosort waits)
    g.auto_pending = false;
    game_sort(c, screen, 0, "bag opened");
    return 0;
}

// Switch port: the game thread's once-a-frame tick counts the frames (no clock on game threads).
void game_frame(::Ctx*) { g.frame.fetch_add(1, std::memory_order_relaxed); }

// Switch port: the hook is always installed (hooks can only be added at the game's start); both switches are read live.
void install(const FeatureInstall& in) {
    g.base = in.base;
    in.hooks.add_entry(in.base + kScreenFrame, &hook_screen_frame);
    NXLOG_I(kTag, "inventory sort: autosort %s at start (the game's sort, hook main+0x%llx; read live)",
            settings::get_bool(settings::Key::InventorySort) && settings::get_bool(settings::Key::InventoryAutosort) ? "on" : "off",
            static_cast<unsigned long long>(kScreenFrame));
}

}  // namespace

const Feature kSortFeature = {.name = "sort", .install = &install, .game_frame = &game_frame};

}  // namespace nxrt::games::pkp
