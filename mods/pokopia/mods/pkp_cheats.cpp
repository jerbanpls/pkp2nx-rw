// SPDX-License-Identifier: GPL-3.0-or-later AND MIT
// Simple Cheats. Original mod: "Simple Cheats" by Doker (https://github.com/tenn6871/poch, commit 158e4aeed51228f966bd97912af8c0a2cbbdfad5),
// a Modtopia code mod for game 2.0.1, from ~/GitHub/pokopia-sync-0253/mods/simple-cheats/mod.c.
// Ported to the Switch (Ounce2NX mod hooks) from that file, for game 3.0.0; changes marked "Switch port".
//
// MIT License
//
// Copyright (c) 2026 Doker
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
//
// Switch port, what changed:
//  * The F5 key and the per-frame refills are gone (no keyboard here; the settings flags "coins", "pp", "items" are gone): the three
//    cheats are one-shot functions (pkp_cheats.h) for the Settings tab. Refill PP is the game's own refill (layout::kSkillFill).
//  * The Water Gun hooks are always installed and read the area (set_water_area) and Key::Cheats live.
//  * 2.0.1 values -> 3.0.0: life coins save +0x7416ac -> layout::kSaveMoney; PP save +0x250c58 -> layout::kSaveSkills; bag
//    save + 0x13d4920 + 0x830 -> layout::kSaveCommon + kBagOffline; the item slot vtable main+0x322c1d8 -> layout::kItemSlotVtable;
//    game manager permissions +0x8c -> +0xac and online flag +0x90 -> +0xb0 (the game's IsOnline 0x20f10 reads +0xb0 bit 0; the
//    "GameMgr.permissions" / "GameMgr.online" fields of the 3.0.0 mapping); water gun count site main+0x5a1384 -> +0x608984 (the same
//    function, same code, only unrelated struct offsets differ).
//  * water_cell: the original hooked main+0x5a1494 (3.0.0 +0x608a94), a tbz, which cannot be hooked. It is the loop head of the
//    shot's cell list (x22 = index, x24 = target cell, x25 = the cell triple the iteration uses, all the same in 3.0.0). Every pass to
//    the next iteration goes through the latch 0x608a80..0x608a8c and the first one through the b at 0x6089a0, so the same work is done
//    at those two instructions (the cell for index 0 at the b, the cell for the next index at the latch's cmp, before it).
#include "mods/pkp_cheats.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <utility>

#include "core/pkp_guest.h"
#include "core/pkp_items.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "core/pkp_tables.h"
#include "nxrt/log.h"
#include "nxrt/notices.h"
#include "ui/pkp_item_edit.h"

namespace nxrt::games::pkp {
namespace {

constexpr const char* kTag = "cheats";

constexpr uint64_t kWaterCount = M(0x608984);   // mid: ldrb w8, [sp, #0x182]: the shot's cell count (2.0.1 +0x5a1384)
constexpr uint64_t kWaterFirst = M(0x6089a0);   // mid: the b into the loop, index 0 (x22 = 0, x24 = target cell, x25 = sp + 0x4a)
constexpr uint64_t kWaterNext = M(0x608a8c);    // mid: the loop latch's cmp x22, x8 (x22 = the next index, x8 = the count)
constexpr uint64_t kGameMgrPermissions = 0xac, kGameMgrOnline = 0xb0;   // game manager (layout::kGameState): 2.0.1 +0x8c / +0x90
constexpr int kBagSlots = layout::kBagSlots;

uint64_t g_base = 0;
int g_water = 0;       // the Water Gun area in cells; 0 = the game's own
int g_weather = 0;     // the weather chosen with set_weather; 0 = the game's own
uint8_t g_own_weather = 0;   // the weather shown before one was chosen
int8_t g_offsets[100][2];

// The Water Gun's cells, nearest ring first (the original's order): offsets -4..5 in x and z, sorted by ring (Chebyshev) then distance.
void build_offsets() {
    unsigned n = 0;
    for (int z = -4; z <= 5; ++z)
        for (int x = -4; x <= 5; ++x) {
            g_offsets[n][0] = static_cast<int8_t>(x);
            g_offsets[n++][1] = static_cast<int8_t>(z);
        }
    for (unsigned i = 1; i < 100; ++i) {
        const int8_t x = g_offsets[i][0], z = g_offsets[i][1];
        const int rx = x < 0 ? -x : x, rz = z < 0 ? -z : z;
        const int ring = rx > rz ? rx : rz, distance = x * x + z * z;
        unsigned j = i;
        while (j > 0) {
            const int px = g_offsets[j - 1][0], pz = g_offsets[j - 1][1];
            const int prx = px < 0 ? -px : px, prz = pz < 0 ? -pz : pz;
            const int pring = prx > prz ? prx : prz;
            if (pring < ring || (pring == ring && px * px + pz * pz <= distance)) break;
            g_offsets[j][0] = static_cast<int8_t>(px);
            g_offsets[j][1] = static_cast<int8_t>(pz);
            --j;
        }
        g_offsets[j][0] = x;
        g_offsets[j][1] = z;
    }
}

bool enabled() { return settings::get_bool(settings::Key::Cheats); }
// The Testing tab's cheats follow its own switch, not Key::Cheats; `on` true: the Settings screen shows it on.
bool testing(bool on) { return on || settings::get_bool(settings::Key::Testing); }

}  // namespace

// A world is loaded and no Link Play session is open: the game manager's permission mask is nonzero and its online flag bit 0 clear
// (the game's own IsOnline, layout::kIsOnline, reads that flag; read here directly so a hook handler need not call game code).
bool cheats::offline_now() {
    const uint64_t mgr = guest::deref(g_base + layout::kGameState);
    uint32_t permissions = 0;
    uint8_t online = 0;
    return mgr && guest::read(mgr + kGameMgrPermissions, permissions) && permissions && guest::read(mgr + kGameMgrOnline, online) &&
           !(online & 1);
}

namespace {

using cheats::offline_now;
bool g_used = false;   // cheats::take_used

// The same, for the actions: the master switch is on (`on`: the switch to check, Cheats by default), and layout::kIsOnline (the game's
// check, Link Play host and visitor alike) says offline. Returns the save root, 0 when the action must not run.
uint64_t save_if_allowed(::Ctx* c, const char* what, bool on) {
    if (!on) return 0;
    if (!offline_now() || (guest::call(c, g_base + layout::kIsOnline, 0) & 1)) {
        notices::post("cheats", "single-player only");
        NXLOG_I(kTag, "%s: refused, no world or a Link Play session is open", what);
        return 0;
    }
    g_used = true;
    return guest::deref(g_base + layout::kSaveRoot);
}

// ---- the Water Gun's area ----
// The cell for shot index x22 goes to sp + 0x4a (x, y, z as int16), around the target cell x24 (x at +0, z at +4) at entry 0's row
// (sp + 0x4c); the iteration is made to read it (x25).
void water_cell(::Ctx* c) {
    const int desired = __atomic_load_n(&g_water, __ATOMIC_RELAXED);
    if (!desired || !enabled() || !offline_now()) return;
    const uint64_t sp = c->x[31], target = c->x[24], index = c->x[22];
    if (!sp || !target || index >= static_cast<uint64_t>(desired)) return;
    int16_t coords[3];
    if (!guest::read(target, coords[0]) || !guest::read(target + 4, coords[2]) || !guest::read(sp + 0x4c, coords[1])) return;
    coords[0] = static_cast<int16_t>(coords[0] + g_offsets[index][0]);
    coords[2] = static_cast<int16_t>(coords[2] + g_offsets[index][1]);
    std::memcpy(reinterpret_cast<void*>(sp + 0x4a), coords, sizeof coords);
    c->x[25] = sp + 0x4a;
}

int hook_water_count(::Ctx* c, uint64_t, void*) {
    const int desired = __atomic_load_n(&g_water, __ATOMIC_RELAXED);
    if (!desired || !enabled() || !offline_now()) return 0;
    const uint64_t sp = c->x[31];
    uint8_t count = 0;
    if (!sp || !guest::read(sp + 0x182, count) || !count) return 0;
    guest::wr<uint8_t>(sp + 0x182, static_cast<uint8_t>(desired));
    return 0;
}
int hook_water_first(::Ctx* c, uint64_t, void*) {
    water_cell(c);
    return 0;
}
int hook_water_next(::Ctx* c, uint64_t, void*) {
    if (c->x[22] < (c->x[8] & 0xff)) water_cell(c);   // only for an iteration that will run
    return 0;
}

// Gives a held weather back to the game: lock 0 with the weather from before it (cheats::set_weather); the game rolls the next one
// itself (kWeatherTick). With the held id instead, its rain went on after the release (V1, 2026-12-25). False when no world is there to ask.
bool release_weather(::Ctx* c) {
    const uint64_t save = guest::deref(g_base + layout::kSaveRoot), env = guest::deref(g_base + layout::kEnvironment);
    if (!save || !env || !guest::ok(env + layout::kEnvWeather, 0x50) || !guest::ok(save + layout::kWeatherId, 1)) return false;
    const uint8_t before = guest::rd<uint8_t>(save + layout::kWeatherId);
    guest::call_nf<3, 2>(c, g_base + layout::kSetWeather, {env + layout::kEnvWeather, g_own_weather, 0u}, {0.f, -1.f}, nullptr, guest::scratch(c));
    NXLOG_I(kTag, "weather: game's own: %u given back in place of %u (lock 0), kWeatherId now %u", g_own_weather, before,
            guest::rd<uint8_t>(save + layout::kWeatherId));
    __atomic_store_n(&g_weather, 0, __ATOMIC_RELAXED);
    return true;
}

// Once a frame, on the game thread: a held weather ends when a session opens (single player only).
void game_frame(::Ctx* c) {
    if (g_weather && (guest::call(c, g_base + layout::kIsOnline, 0) & 1)) release_weather(c);
}

void install(const FeatureInstall& in) {
    g_base = in.base;
    build_offsets();
    in.hooks.add_mid(in.base + kWaterCount, &hook_water_count);
    in.hooks.add_mid(in.base + kWaterFirst, &hook_water_first);
    in.hooks.add_mid(in.base + kWaterNext, &hook_water_next);
    NXLOG_I(kTag, "simple cheats: %s (water gun hooks main+0x%llx, +0x%llx, +0x%llx)", enabled() ? "on" : "off",
            static_cast<unsigned long long>(kWaterCount), static_cast<unsigned long long>(kWaterFirst),
            static_cast<unsigned long long>(kWaterNext));
}

}  // namespace

const Feature kCheatsFeature = {.name = "cheats", .install = &install, .game_frame = &game_frame};

namespace cheats {

bool any_on() {
    using settings::Key;
    const bool testing = settings::get_bool(Key::Testing) &&
                         (settings::get_bool(Key::FreeCraft) || settings::get_bool(Key::FreeBuild) || settings::get_bool(Key::BigStacks) ||
                          settings::get_int(Key::GatheringBoost) > 1 || settings::get_int(Key::LongPowerUps) > 1);
    return enabled() || settings::get_bool(Key::ItemEditor) || g_weather || testing;
}
bool take_used() { return std::exchange(g_used, false); }

bool add_coins(::Ctx* c, uint32_t amount) {
    if (!amount) return false;
    const uint64_t save = save_if_allowed(c, "add coins", enabled());
    if (!save) return false;
    uint32_t coins = 0;
    if (!guest::read(save + layout::kSaveMoney, coins) || coins >= layout::kMoneyMax) return false;
    const uint32_t room = layout::kMoneyMax - coins;
    guest::wr<uint32_t>(save + layout::kSaveMoney, coins + (amount > room ? room : amount));
    notices::post("cheats", amount >= room ? "Life Coins at the limit" : "Life Coins added");
    NXLOG_I(kTag, "add coins: %u -> %u", coins, coins + (amount > room ? room : amount));
    return true;
}

bool refill_pp(::Ctx* c) {
    const uint64_t save = save_if_allowed(c, "refill pp", enabled());
    if (!save) return false;
    const uint64_t at = save + layout::kSaveSkills + layout::kSkillPP;   // kSkillPP and kSkillPPOther: the game picks which one counts
    const uint64_t players = guest::deref(g_base + layout::kPlayerManager);
    const uint64_t me = players ? guest::deref(players + layout::kManagerPlayer) : 0;
    uint16_t had[2], has[2];
    if (!me || !guest::ok(me + layout::kPlayerAbilityComp, 0x500) || !guest::read(at, had, sizeof had)) {
        NXLOG_W(kTag, "refill pp: refused, no player character or PP to read");
        return false;
    }
    guest::call(c, g_base + layout::kSkillFill, me + layout::kPlayerAbilityComp, 0);
    if (!guest::read(at, has, sizeof has)) return false;
    NXLOG_I(kTag, "refill pp: own world %u -> %u, other world %u -> %u", had[0], has[0], had[1], has[1]);
    if (had[0] == has[0] && had[1] == has[1]) return false;
    notices::post("cheats", "PP refilled");
    return true;
}

bool refill_bag(::Ctx* c, int count) {
    const uint64_t save = save_if_allowed(c, "refill bag", enabled());
    if (!save) return false;
    const int target = count < 1 ? 1 : count > 99 ? 99 : count;
    uint8_t bag[kBagSlots * items::kSlotSize];
    const uint64_t at = save + layout::kSaveCommon + layout::kBagOffline;
    if (!guest::read(at, bag, sizeof bag)) return false;
    // Reject an unloaded bag or a changed layout before writing any slot.
    for (int i = 0; i < kBagSlots; ++i) {
        uint64_t vtable;
        std::memcpy(&vtable, bag + i * items::kSlotSize, sizeof vtable);
        if (vtable != g_base + layout::kItemSlotVtable) return false;
    }
    bool raised = false;
    for (int i = 0; i < kBagSlots; ++i) {
        const uint8_t* slot = bag + i * items::kSlotSize;
        uint32_t packed;
        std::memcpy(&packed, slot + items::kSlotPayload, sizeof packed);
        const uint8_t have = slot[items::kSlotPayload + 4];
        if ((packed & items::kIdMask) && have && have < target) {
            guest::wr<uint8_t>(at + i * items::kSlotSize + items::kSlotPayload + 4, static_cast<uint8_t>(target));
            raised = true;
        }
    }
    if (raised) notices::post("cheats", "Bag stacks refilled");
    return raised;
}

// The recipe is one the game has: its data table holds a record for it that makes an item (the save has room for
// ids 1..kRecipeMax, but only about two thirds are real recipes; learning the empty ones "in the event it causes future issues on a save"
// is not done).
bool real_recipe(::Ctx* c, uint32_t id) {
    const uint64_t row = tables::row_or_first(c, g_base, layout::kRecipeDataTable, id);
    const uint64_t rec = row && guest::ok(row + 8, 8) ? guest::rd<uint64_t>(row + 8) : 0;
    return rec && guest::ok(rec + layout::kRecipeDataItem, 2) && guest::rd<uint16_t>(rec + layout::kRecipeDataItem) != 0;
}

// Unlock all recipes. The records are set directly, not through the game's learner kRecipeLearn (layout.h: its
// args after id are not documented): save root + kSaveRecipes + id * kRecipeSize, +2 u16 learn order, +4 flags (kRecipeKnown).
bool unlock_recipes(::Ctx* c, bool on) {
    const uint64_t save = save_if_allowed(c, "unlock recipes", testing(on));
    if (!save) return false;
    constexpr uint32_t kBytes = (layout::kRecipeMax + 1) * layout::kRecipeSize;   // ids 1..kRecipeMax (record 0 unused), 0x2328 bytes
    static uint8_t rec[kBytes];
    const uint64_t at = save + layout::kSaveRecipes;
    if (!guest::ok(at, kBytes) || !guest::read(at, rec, kBytes)) return false;
    if (!real_recipe(c, 1)) {   // recipe 1 is real on 3.0.0: no table (not loaded, other layout) means nothing is learned
        NXLOG_W(kTag, "unlock recipes: refused, the game's recipe table is not readable");
        return false;
    }
    uint32_t highest = 0;
    for (uint32_t id = 1; id <= layout::kRecipeMax; ++id) {
        const uint8_t* r = rec + id * layout::kRecipeSize;
        if (r[layout::kRecipeFlags] & layout::kRecipeKnown) {
            uint16_t order;
            std::memcpy(&order, r + 2, sizeof order);
            if (order > highest) highest = order;
        }
    }
    // Only the two fields of a recipe that changes are written, with guest::wr (the range was checked above); the copy is only read.
    uint32_t changed = 0, order = highest, skipped = 0, real = 0;
    for (uint32_t id = 1; id <= layout::kRecipeMax && order < 0xffff; ++id) {
        const uint8_t flags = rec[id * layout::kRecipeSize + layout::kRecipeFlags];
        const bool is_real = real_recipe(c, id);
        real += is_real ? 1 : 0;
        if (flags & layout::kRecipeKnown) continue;
        if (!is_real) { ++skipped; continue; }   // an id the game has no recipe for stays unlearned
        const uint64_t r = at + id * layout::kRecipeSize;
        guest::wr<uint16_t>(r + 2, static_cast<uint16_t>(++order));
        guest::wr<uint8_t>(r + layout::kRecipeFlags, static_cast<uint8_t>(flags | layout::kRecipeKnown));
        ++changed;
    }
    NXLOG_I(kTag, "unlock recipes: %u newly learned, highest learn order was %u; %u real recipes, %u empty ids left alone", changed, highest,
            real, skipped);
    if (!changed) return false;
    notices::post("cheats", "All recipes unlocked");
    return true;
}

// Complete item list (PKP1.3-pre2). The history byte of an item (save root + kItemHistory + id), as the game's
// marker kItemHistoryMark (main 3.0.0 0x313bb0) sets it, read from its code:
//   bit 0 obtained: set on every call. The item list and the other readers test it with bit 4 (`& 0x11`, e.g. 0x4ef104, 0x314ca8).
//   bit 6 set as well when the player is on their own island and not a Link Play visitor (kIsVisitor clear); read alone by 0x316198,
//         0x6c6c18, 0x68b47c (what for is not known).
//   bit 1 set only on the first obtain (bits 0 and 4 both clear before), with kHistoryReport(3, id): a "collect" play report sent in
//         batches of 10 (0x127cc80 -> 0x127b3c0).
//   bit 2 is not the marker's: 0x113aa60 sets it and the list's readers (0x113b374, 0xf4f0c0) treat it clear as "new", so the items
//         marked here show as new until looked at, as after a real pickup.
// On Cloud Island the marker sets bit 0 only, plus a bit in another table (R+0x1013a6e) that the list reads there instead; this row
// refuses there. The marker is not called: 3,900 calls would send about 390 play reports, and its show_notice / w3 work (a notice
// queue entry per item, the acquire follow-ups) is not wanted. The bytes are written directly, with the same bits it sets on your
// island: | 0x41, and | 0x02 when bits 0 and 4 were clear. The save editor gives a newly added item 0x43 too (save_fields.cpp).
// kItemAcquireRecipes (0x314a00), which the game calls after the marker on a pickup, is not called: this row only fills the list;
// Unlock all recipes is its own row.
namespace {
uint64_t ticks() {   // cntpct_el0 (19.2 MHz), as libnx armGetSystemTick (pkp_http.cpp: EL0 reads of cntvct_el0 trap)
    uint64_t t;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(t));
    return t;
}
}  // namespace

bool complete_items(::Ctx* c, bool on) {
    const uint64_t save = save_if_allowed(c, "complete item list", testing(on));
    if (!save) return false;
    if (guest::call(c, g_base + layout::kCloudIsland, 0) & 1) {
        notices::post("cheats", "not on Cloud Island");
        NXLOG_I(kTag, "complete item list: refused on Cloud Island (its item list reads another table)");
        return false;
    }
    const uint64_t t0 = ticks();
    static uint8_t hist[layout::kItemHistoryMax];
    static uint16_t ids[item_edit::kAddIdMax];
    const uint64_t at = save + layout::kItemHistory;
    if (!guest::ok(at, sizeof hist) || !guest::read(at, hist, sizeof hist)) return false;
    const uint32_t n = item_edit::list_addable(c, ids, item_edit::kAddIdMax);   // one name lookup per id
    if (!n) {
        NXLOG_W(kTag, "complete item list: refused, no item has a record and a name (item data not readable)");
        return false;
    }
    // Only the byte of an item that changes is written, with guest::wr (the range was checked above); the copy is only read.
    uint32_t changed = 0, first = 0;
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t id = ids[k];
        if (id >= layout::kItemHistoryMax) continue;
        const uint8_t b = hist[id];
        if ((b & 0x41) == 0x41) continue;   // already obtained on your island
        const bool is_first = !(b & 0x11);
        guest::wr<uint8_t>(at + id, static_cast<uint8_t>(b | 0x41 | (is_first ? 0x02 : 0)));
        ++changed;
        first += is_first ? 1 : 0;
    }
    NXLOG_I(kTag, "complete item list: %u real items, %u bytes changed (%u not obtained before, %u had bit 0/4 without bit 6); %llu ms",
            n, changed, first, changed - first, static_cast<unsigned long long>((ticks() - t0) / 19200));
    if (!changed) return false;
    notices::post("cheats", "Item list complete");
    return true;
}

// The move is one the game has: its row of the move table holds a record whose learn message id (the one the game's learn message
// 0x4ad5a0 needs) is in range. Read from code only (2026-12-20): which ids pass on the developer's game is for the console log to show.
bool real_move(::Ctx* c, uint32_t id) {
    const uint64_t row = tables::row_or_first(c, g_base, layout::kSkillDataTable, id);
    const uint64_t rec = row && guest::ok(row + 8, 8) ? guest::rd<uint64_t>(row + 8) : 0;
    if (!rec || !guest::ok(rec + layout::kSkillDataMessage, 2)) return false;
    const uint16_t msg = guest::rd<uint16_t>(rec + layout::kSkillDataMessage);
    return msg >= 1 && msg <= layout::kSkillDataMessageMax;
}

// The save editor's move list (save_fields.hpp skill_public: the moves it lets a player learn, checked on a test save).
// Never set flags for ids the game does not use, so a move must be on this list as well as real in the table. Ids 20..24
// are learned by game code too (0x60e328) but have their own Link Play handling (layout.h), so they stay out until a console test says.
bool listed_move(uint32_t id) { return (id >= 1 && id <= 6) || (id >= 10 && id <= 13); }

// A function flag (save root + kSaveAbilities, bit n at byte n >> 3, bit n & 7): read, and set (true when it was clear).
bool has_flag(uint64_t flags, uint32_t n) { return (guest::rd<uint8_t>(flags + (n >> 3)) >> (n & 7)) & 1; }
bool set_flag(uint64_t flags, uint32_t n) {
    if (has_flag(flags, n)) return false;
    const uint64_t at = flags + (n >> 3);
    guest::wr<uint8_t>(at, static_cast<uint8_t>(guest::rd<uint8_t>(at) | (1u << (n & 7))));
    return true;
}

// Learn all moves (PKP1.3-pre2). Each move goes through the game's learner kSkillLearn with no learn message (w2 0):
// it sets the learned bit and, for a wheel move, does what the game does when one is learned (puts it on the wheel, hands it to the
// player). Surf and Glide also get their permission flag (raw bit, as the save editor sets it; no learner writes it).
// Issue #4: also the steps the move list leaves out, as raw flags the same way: Jump, Strength, Liquid absorption, Dive, Waterfall and the food
// boosts (layout.h kFlagJump..). Read from the save editor and PokoHex's flag names; Strength and Waterfall tried
// on a console (2026-12-23): a strength rock moves only with the flag, the Waterfall prompt climbs a fall.
bool learn_moves(::Ctx* c, bool on) {
    const uint64_t save = save_if_allowed(c, "learn moves", testing(on));
    if (!save) return false;
    const uint64_t hist = save + layout::kSaveSkillHistory, flags = save + layout::kSaveAbilities;
    if (!guest::ok(hist, (layout::kSkillIdMax + 1) * layout::kSkillHistorySize) || !guest::ok(flags, layout::kAbilityBytes)) return false;
    if (!real_move(c, 1)) {   // move 1 is on the list: no table (not loaded, other layout) means nothing is learned
        NXLOG_W(kTag, "learn moves: refused, the game's move table is not readable");
        return false;
    }
    uint64_t real = 0, learned = 0, unlisted = 0, missing = 0;   // bit id: real in the table / learned now / real, not listed / listed, not real
    uint32_t count = 0, flags_set = 0, failed = 0;
    for (uint32_t id = 1; id <= layout::kSkillIdMax; ++id) {
        const bool is_real = real_move(c, id), listed = listed_move(id);
        if (is_real) real |= 1ull << id;
        if (is_real && !listed) unlisted |= 1ull << id;
        if (!is_real && listed) missing |= 1ull << id;
        if (!is_real || !listed) continue;   // an id the game or the list does not have stays as it is
        const uint64_t bit = hist + id * layout::kSkillHistorySize + layout::kSkillHistoryLearned;
        if (!(guest::rd<uint8_t>(bit) & 1)) {
            guest::call(c, g_base + layout::kSkillLearn, save + layout::kSkillLearnThis, id, 0);
            if (guest::rd<uint8_t>(bit) & 1) {
                learned |= 1ull << id;
                ++count;
            } else {
                ++failed;
            }
        }
        const uint32_t flag = id == 10 ? layout::kFlagSurf : id == 11 ? layout::kFlagGlide : 0;
        if (flag && set_flag(flags, flag)) ++flags_set;
    }
    // The steps the move list does not hold, each only once its move is learned (the save editor's order: Dive before Surf's boost).
    auto known = [&](uint32_t id) { return (guest::rd<uint8_t>(hist + id * layout::kSkillHistorySize + layout::kSkillHistoryLearned) & 1) != 0; };
    uint32_t extras = 0;
    extras += set_flag(flags, layout::kFlagJump) + set_flag(flags, layout::kFlagStrength);
    if (known(3)) extras += set_flag(flags, layout::kFlagLiquidAbsorption) + set_flag(flags, layout::kFlagBoostWaterGun);
    if (known(10) && has_flag(flags, layout::kFlagSurf)) extras += set_flag(flags, layout::kFlagDive) + set_flag(flags, layout::kFlagWaterfall);
    if (known(1)) extras += set_flag(flags, layout::kFlagBoostLeafage);
    if (known(5)) extras += set_flag(flags, layout::kFlagBoostCut);
    if (known(4)) extras += set_flag(flags, layout::kFlagBoostRockSmash) + set_flag(flags, layout::kFlagBoostRockSmashExtra);
    if (known(10) && has_flag(flags, layout::kFlagDive)) extras += set_flag(flags, layout::kFlagBoostSurf);
    NXLOG_I(kTag, "learn moves: %u newly learned (ids mask 0x%llx), %u not taken by the learner, %u Surf/Glide flags set, %u Jump/Strength/"
            "Dive/Waterfall/absorption/food boost flags set; real in the table 0x%llx; real but not listed (left alone) 0x%llx; listed but not real (left "
            "alone) 0x%llx", count, static_cast<unsigned long long>(learned), failed, flags_set, extras, static_cast<unsigned long long>(real),
            static_cast<unsigned long long>(unlisted), static_cast<unsigned long long>(missing));
    flags_set += extras;
    if (!count && !flags_set) return false;
    notices::post("cheats", "All moves learned");
    return true;
}

// ---- PKP1.3.2 testing cheats (issue #4): emotes, photo styles, the catalogue. Read from the 3.0.0 main (layout.h, 2026-12-21); not
// run on a console yet. Each sets only ids the game's own tables show as real, and refuses on game 2.0.1a. ----
namespace {
// The record of a table row (*(row + 8)), or 0 when the table (looked up only while the manager holds it) has no such row.
uint64_t record_of(::Ctx* c, uint64_t table, uint32_t id) {
    const uint64_t row = tables::row(c, g_base, table, id);
    const uint64_t rec = row && guest::ok(row + 8, 8) ? guest::rd<uint64_t>(row + 8) : 0;
    return rec;
}
// Sets `bits` in the byte at `at` (checked by the caller); true when any was clear.
bool set_bits(uint64_t at, uint8_t bits) {
    const uint8_t b = guest::rd<uint8_t>(at);
    if ((b & bits) == bits) return false;
    guest::wr<uint8_t>(at, static_cast<uint8_t>(b | bits));
    return true;
}
}  // namespace

// Unlock all emotes: each emote some item gives (the item table, kItemUseEmote) that is not learned yet goes through the game's own
// learner kEmoteLearn with w3 1, as its reward giver passes it (no learn notice per emote).
bool unlock_emotes(::Ctx* c, bool on) {
#if PKP_GAME_BUILD != 300
    (void)c;
    (void)on;
    NXLOG_I(kTag, "unlock emotes: only on game 3.0.0, nothing changed");
    return false;
#else
    const uint64_t save = save_if_allowed(c, "unlock emotes", testing(on));
    if (!save) return false;
    const uint64_t hist = save + layout::kSaveEmotes;
    const uint64_t pm = guest::deref(g_base + layout::kPlayerManager);
    const uint64_t me = pm && guest::ok(pm + layout::kManagerPlayer, 8) ? guest::rd<uint64_t>(pm + layout::kManagerPlayer) : 0;
    if (!me || !guest::ok(hist, layout::kEmoteIdMax + 1)) {
        NXLOG_W(kTag, "unlock emotes: refused, no player character or emote list");
        return false;
    }
    uint8_t real[layout::kEmoteIdMax + 1] = {};
    uint32_t items = 0;
    for (uint32_t id = 1; id <= layout::kItemIdMax; ++id) {
        const uint64_t rec = record_of(c, layout::kItemTable, id);
        if (!rec || !guest::ok(rec + layout::kItemUseKind, 1)) continue;
        if (guest::rd<uint8_t>(rec + layout::kItemUseKind) != layout::kItemUseEmote) continue;
        const uint8_t e = guest::rd<uint8_t>(rec + layout::kItemUseArg);
        if (e >= 1 && e <= layout::kEmoteIdMax) real[e] = 1, ++items;
    }
    if (!items) {
        NXLOG_W(kTag, "unlock emotes: refused, no emote item in the item table (table not readable)");
        return false;
    }
    uint32_t kinds = 0, learned = 0, failed = 0;
    for (uint32_t e = 1; e <= layout::kEmoteIdMax; ++e) {
        if (!real[e]) continue;
        ++kinds;
        if (guest::rd<uint8_t>(hist + e) & 1) continue;
        guest::call(c, g_base + layout::kEmoteLearn, me, e, 0, 1, 0);
        if (guest::rd<uint8_t>(hist + e) & 1) ++learned;
        else ++failed;
    }
    NXLOG_I(kTag, "unlock emotes: %u emote items, %u emotes, %u newly learned, %u not taken by the learner", items, kinds, learned, failed);
    if (!learned) return false;
    notices::post("cheats", "All emotes learned");
    return true;
#endif
}

// Unlock photo frames and filters: bit 0 of every frame 1..63 and filter 1..15 the game's style list walks.
bool unlock_photo_styles(::Ctx* c, bool on) {
#if PKP_GAME_BUILD != 300
    (void)c;
    (void)on;
    NXLOG_I(kTag, "unlock photo styles: only on game 3.0.0, nothing changed");
    return false;
#else
    const uint64_t save = save_if_allowed(c, "unlock photo styles", testing(on));
    if (!save) return false;
    const uint64_t frames = save + layout::kSavePhotoFrames, filters = save + layout::kSavePhotoFilters;
    if (!guest::ok(frames, layout::kPhotoFrameCount) || !guest::ok(filters, layout::kPhotoFilterCount)) return false;
    uint32_t nf = 0, nl = 0;
    for (uint32_t i = 1; i < layout::kPhotoFrameCount; ++i) nf += set_bits(frames + i, 1);
    for (uint32_t i = 1; i < layout::kPhotoFilterCount; ++i) nl += set_bits(filters + i, 1);
    NXLOG_I(kTag, "unlock photo styles: %u frames and %u filters unlocked", nf, nl);
    if (!nf && !nl) return false;
    notices::post("cheats", "Photo frames and filters unlocked");
    return true;
#endif
}

// Completes one list of the catalogue: every real dex number gets seen + registered (bits 0 and 1, as the save editor sets them), every
// real habitat found + registered (bits 0 and 1), or every real dish cooked (bit 0). Written directly, as complete_items does; the
// game's per-entry calls (notices, play reports) are not made.
bool complete_catalogue(::Ctx* c, Catalogue list, bool on) {
#if PKP_GAME_BUILD != 300
    (void)c;
    (void)list;
    (void)on;
    NXLOG_I(kTag, "complete catalogue: only on game 3.0.0, nothing changed");
    return false;
#else
    struct List {
        const char* name;
        const char* done;
        uint64_t at;             // the save's flags, one entry of `step` bytes per number
        uint32_t step, numbers;  // the highest number
        uint32_t ids;            // the table's highest id
        uint8_t bits;
    };
    const uint64_t save = save_if_allowed(c, "complete catalogue", testing(on));
    if (!save) return false;
    if (guest::call(c, g_base + layout::kCloudIsland, 0) & 1) {
        notices::post("cheats", "not on Cloud Island");
        NXLOG_I(kTag, "complete catalogue: refused on Cloud Island");
        return false;
    }
    const List l = list == Catalogue::Pokedex    ? List{"Pokedex", "Pokedex complete", save + layout::kSaveDex, 1, layout::kDexMax, layout::kCreatureMax, 3}
                   : list == Catalogue::Habitats ? List{"habitats", "Habitats complete", save + layout::kHabitatHistory, layout::kHabitatHistorySize,
                                                        layout::kHabitatMax, layout::kHabitatMax, 3}
                                                 : List{"cooking", "Cooking complete", save + layout::kSaveCooking, 1, layout::kCookingMax, layout::kCookingMax, 1};
    if (!guest::ok(l.at, uint64_t{l.numbers + 1} * l.step)) return false;
    // The game's number of a table entry, 0 for one that is not real. Several creature ids can share a dex number.
    const auto number = [&](uint32_t id) -> uint32_t {
        if (list == Catalogue::Habitats) return record_of(c, layout::kHabitatTable, id) ? id : 0;
        if (list == Catalogue::Pokedex) {
            const uint64_t rec = record_of(c, layout::kDexTable, id);
            const uint32_t n = rec && guest::ok(rec + layout::kDexNumber, 2) ? guest::rd<uint16_t>(rec + layout::kDexNumber) : 0;
            return n <= layout::kDexMax ? n : 0;
        }
        const uint64_t rec = record_of(c, layout::kCookingTable, id);
        const uint32_t item = rec && guest::ok(rec, 2) ? guest::rd<uint16_t>(rec) : 0;
        return item >= 1 && item <= layout::kItemIdMax ? id : 0;
    };
    // The table is read before the first write, so one that is not readable changes nothing.
    constexpr uint32_t kMost = std::max({uint32_t{layout::kDexMax}, uint32_t{layout::kHabitatMax}, uint32_t{layout::kCookingMax}});
    static uint8_t real[kMost + 1];   // game thread only
    std::memset(real, 0, sizeof real);
    uint32_t found = 0, changed = 0;
    for (uint32_t id = 1; id <= l.ids; ++id)
        if (const uint32_t n = number(id); n && !real[n]) real[n] = 1, ++found;
    if (!found) {
        NXLOG_W(kTag, "complete catalogue: refused, the %s table is not readable, nothing changed", l.name);
        return false;
    }
    for (uint32_t n = 1; n <= l.numbers; ++n)
        if (real[n]) changed += set_bits(l.at + uint64_t{n} * l.step, l.bits);
    NXLOG_I(kTag, "complete catalogue: %s, %u of %u real changed", l.name, changed, found);
    if (!changed) return false;
    notices::post("cheats", l.done);
    return true;
#endif
}

// Max friendship. only the
// creatures loaded nearby, through the game's own setter kFriendSet, so its level-up steps (the thanks meter, the threshold flag, the
// telemetry) happen as the game does them. Each live resident slot (kind-2 actor id 0x2000 | slot) gives its component through the
// game's kFriendComp; the setter is asked for the highest s16 and clamps it to the creature's own maximum. It refuses a creature not
// met (0x2ac158, the record's user id is not the own one) by itself; those are counted here with the same test on the record, which
// is only read. Flag 0, as the game's own absolute caller 0x2340d0 passes it (bit 0 adds a pass over the players per call).
bool max_friendship(::Ctx* c, bool on) {
#if PKP_GAME_BUILD != 300
    (void)c;
    (void)on;
    NXLOG_I(kTag, "max friendship: only on game 3.0.0, nothing changed");
    return false;
#else
    const uint64_t save = save_if_allowed(c, "max friendship", testing(on));
    if (!save) return false;
    if (guest::call(c, g_base + layout::kCloudIsland, 0) & 1) {   // there the game reads Cloud Island's own set, met by another test
        notices::post("cheats", "not on Cloud Island");
        NXLOG_I(kTag, "max friendship: refused on Cloud Island");
        return false;
    }
    const uint64_t pm = guest::deref(g_base + layout::kPlayerManager);
    const uint64_t recs = save + layout::kFriendOwn;
    uint8_t own[layout::kUserIdSize];
    if (!pm || !guest::ok(pm + layout::kManagerKind2, layout::kManagerKind2Count * 8) ||
        !guest::ok(recs, uint64_t{layout::kFriendCount} * layout::kFriendSize) || !guest::read(save + layout::kOwnUserId, own, sizeof own))
        return false;
    bool any_id = false;
    for (uint8_t b : own) any_id |= b != 0;
    if (!any_id) {   // a zero own id would make every record no one has met look met
        NXLOG_W(kTag, "max friendship: refused, the save's own user id is empty");
        return false;
    }
    auto met = [&](uint32_t chara) {
        return std::memcmp(reinterpret_cast<const void*>(recs + uint64_t{chara} * layout::kFriendSize + layout::kFriendUserId), own,
                           sizeof own) == 0;
    };
    static uint8_t seen[(layout::kFriendCount + 7) / 8];   // the met charas reached through a live component (game thread only)
    std::memset(seen, 0, sizeof seen);
    const uint64_t sp = guest::scratch(c, 0x100), id_at = sp + 0x10;   // the setter's &id argument, on the scratch stack
    uint32_t live = 0, raised = 0, full = 0, not_met = 0, refused = 0;
    for (uint32_t slot = 0; slot < layout::kManagerKind2Count; ++slot) {
        if (!guest::rd<uint64_t>(pm + layout::kManagerKind2 + slot * 8)) continue;
        guest::wr<uint16_t>(id_at, static_cast<uint16_t>(layout::kResidentIdKind | slot));
        const uint64_t comp = guest::call(c, g_base + layout::kFriendComp, id_at, 0, 0, 0, 0, sp);
        if (!comp || comp == g_base + layout::kNoComponent || !guest::ok(comp, layout::kFriendCompChara + 4)) continue;
        const uint32_t chara = guest::rd<uint32_t>(comp + layout::kFriendCompChara);
        if (chara >= layout::kFriendCount) continue;
        ++live;
        if (!met(chara)) { ++not_met; continue; }
        seen[chara / 8] |= static_cast<uint8_t>(1u << (chara % 8));
        const uint64_t at = recs + uint64_t{chara} * layout::kFriendSize + layout::kFriendPoints;
        const int16_t before = guest::rd<int16_t>(at);
        guest::call(c, g_base + layout::kFriendSet, comp, 0x7fff, 0, 0, 0, sp);
        const int16_t after = guest::rd<int16_t>(at);
        if (after > before) {
            if (++raised <= 8) NXLOG_I(kTag, "max friendship: chara %u (slot %u) %d -> %d", chara, slot, before, after);
        } else if (after == before) {
            ++full;   // at its maximum already, or the setter's own gates said no (see the log's counts)
        } else {
            ++refused;   // lower: not expected (the setter clamps down only above the maximum)
            NXLOG_W(kTag, "max friendship: chara %u went DOWN %d -> %d (above its maximum before?)", chara, before, after);
        }
    }
    uint32_t away = 0;
    for (uint32_t chara = 0; chara < layout::kFriendCount; ++chara)
        if (met(chara) && !(seen[chara / 8] & (1u << (chara % 8)))) ++away;
    NXLOG_I(kTag, "max friendship: %u loaded creatures: %u raised, %u unchanged (at max or refused by the game), %u lowered, %u not met; "
                  "%u met creatures skipped, not loaded nearby", live, raised, full, refused, not_met, away);
    if (!raised) return false;
    notices::post("cheats", "Friendship maxed nearby");
    return true;
#endif
}

// Weather. kSetWeather(W, id, lock 1, s0 0, s1 -1), W = *(main + kEnvironment) + kEnvWeather (layout.h). Ids 1..4
// are the ones the earlier test bridge documents (its code accepts 1..5); what each looks like is
// not recorded, so every commit logs the id the save shows before and after (kWeatherId). id 0 = the game's own (release_weather).
bool set_weather(::Ctx* c, int id, bool on) {
    if (id < 0 || id > 5) return false;
    if (!id) return g_weather && release_weather(c);   // always allowed, in Link Play too
    const uint64_t save = save_if_allowed(c, "weather", testing(on));
    if (!save) return false;
    const uint64_t env = guest::deref(g_base + layout::kEnvironment);
    if (!env || !guest::ok(env + layout::kEnvWeather, 0x50) || !guest::ok(save + layout::kWeatherId, 1)) return false;
    const uint8_t before = guest::rd<uint8_t>(save + layout::kWeatherId);
    if (!g_weather) g_own_weather = before;
    guest::call_nf<3, 2>(c, g_base + layout::kSetWeather, {env + layout::kEnvWeather, static_cast<uint64_t>(id), 1u}, {0.f, -1.f}, nullptr,
                         guest::scratch(c));
    const uint8_t after = guest::rd<uint8_t>(save + layout::kWeatherId);
    NXLOG_I(kTag, "weather: asked id %d (lock 1), kWeatherId was %u, now %u", id, before, after);
    __atomic_store_n(&g_weather, id, __ATOMIC_RELAXED);
    return true;
}
int weather_choice() { return __atomic_load_n(&g_weather, __ATOMIC_RELAXED); }

void set_water_area(int cells) {
    const int v = cells >= 100 ? 100 : cells >= 75 ? 75 : cells >= 50 ? 50 : cells >= 25 ? 25 : 0;
    __atomic_store_n(&g_water, v, __ATOMIC_RELAXED);
}
int water_area() { return __atomic_load_n(&g_water, __ATOMIC_RELAXED); }

}  // namespace cheats

}  // namespace nxrt::games::pkp
