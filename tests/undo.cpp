// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs Undo Last Block on a made-up world, laid out as main 3.0.0 reads it. Its game functions are small stand-ins that check what they
// are given. After every step, the blocks in the world and the items in the bag must add up to the same number.
#include <sys/mman.h>

#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_undo.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;

namespace {
uint8_t* g_mem;
constexpr uint64_t kSize = 0x20000000;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t objects() { return base() + 0x5000000; }
uint64_t world() { return base() + 0x8000000; }
uint64_t player() { return objects() + 0x100; }
uint64_t records() { return objects() + 0x10000; }
uint64_t frame_sp() { return objects() + 0x30000; }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }

std::map<uint64_t, nxrt::SiteHookFn> g_hooks;
bool g_testing, g_online, g_break_fails, g_place_fails;
uint32_t g_bag, g_room, g_calls;
std::string g_line;

constexpr uint32_t kStone = 10, kGrass = 11, kChair = 12;           // items; the grass block 0x21 gives kGrass, whose block is 0x20
constexpr uint32_t kStoneBlock = 0x10, kGrassBlock = 0x21, kFlower = 0x500;
constexpr uint32_t kRed = 3, kStoneWord = kStone | kRed << 13;      // the color above the id (0x47af48)

struct Cell { int16_t x, y, z; };
constexpr Cell kHere{100, 20, 70}, kAbove{100, 21, 70};

// 0x5fb82c: the chunk (64 a row), then 3 bytes a cell.
uint64_t cell(Cell a) {
    const uint32_t chunk = at<uint16_t>(at<uint64_t>(world() + 0x6000030) + 2 * ((a.x >> 5) + (a.z >> 5) * 64));
    return at<uint64_t>(world() + 0x6000018) + chunk * 0x60000 + 3 * (a.y * 1024 + (a.z & 31) * 32 + (a.x & 31));
}
uint16_t word(Cell a) { return at<uint16_t>(cell(a)); }
bool gone(Cell a) { return !(word(a) & 0x7ff); }
void set(Cell a, uint32_t block, uint32_t color, bool placed) { at<uint16_t>(cell(a)) = block | color << 11, at<uint8_t>(cell(a) + 2) = placed << 4; }
// A broken block leaves its color in the cell (console run on a Lite, 2026-12-30).
void clear(Cell a) { set(a, 0, word(a) >> 11, false); }

int hook(uint64_t off, Ctx& c) { return g_hooks.at(base() + off)(&c, base() + off, nullptr); }
uint64_t slot(uint32_t item) {
    const uint64_t s = objects() + 0x20000;
    at<uint32_t>(s + 8) = item, at<uint8_t>(s + 0xc) = 1;
    return s;
}

// 0x5fb190: 0 placed, 4 not. Stores the item's block with its color and marks the cell as placed by the player.
uint32_t place(const Ctx& c, uint64_t sp) {
    const Cell a = at<Cell>(c.x[2]);
    assert(c.x[0] == objects() + 0x7000 && c.x[6] == player() && static_cast<uint32_t>(c.x[3]) < 4);
    assert(at<uint8_t>(c.x[1] + 0xc) == 1 && c.x[7] == 1 && !at<uint8_t>(sp) && !at<uint8_t>(sp + 8));
    const Cell from = at<Cell>(c.x[4]), to = at<Cell>(c.x[4] + 6);
    assert(from.x == a.x && from.y == a.y && from.z == a.z && to.x == a.x + 1 && to.y == a.y + 1 && to.z == a.z + 1);
    if (g_place_fails || !gone(a)) return 4;
    const uint32_t item = at<uint32_t>(c.x[1] + 8);
    set(a, at<uint32_t>(records() + (item & 0x1fff) * 0x40 + 0xc), item >> 13 & 0x1f, true);
    return 0;
}

// The player places what is in hand: the placement 0x5fadc4, back at 0x5fadc8, then the item is taken (0x316744) unless it costs nothing.
void by_hand_place(Cell a, bool costs = true) {
    at<Cell>(objects() + 0x20100) = a;
    at<Cell>(objects() + 0x20108) = a, at<Cell>(objects() + 0x2010e) = {static_cast<int16_t>(a.x + 1), static_cast<int16_t>(a.y + 1), static_cast<int16_t>(a.z + 1)};
    Ctx c{};
    c.x[0] = objects() + 0x7000, c.x[1] = slot(kStoneWord), c.x[2] = objects() + 0x20100, c.x[4] = objects() + 0x20108, c.x[6] = player(), c.x[7] = 1;
    assert(hook(0x5fadc4, c) == 0);
    std::memset(reinterpret_cast<void*>(frame_sp()), 0, 0x40);
    c.x[0] = place(c, frame_sp());
    assert(hook(0x5fadc8, c) == 0);
    if (static_cast<uint32_t>(c.x[0]) || !costs) return;
    Ctx t{};
    t.x[0] = player(), t.x[1] = slot(kStoneWord), t.x[3] = 1;
    if (!hook(0x316744, t)) { assert(g_bag); --g_bag; }
}
// The player breaks a block: the leaf 0xa99c70, then its item at 0x477958 or 0x47afcc. item 0: it gave something else.
void by_hand_break(Cell a, uint32_t item, bool area = false, bool by_player = true) {
    Ctx c{};
    c.x[0] = word(a) & 0x7ff, c.x[1] = a.x, c.x[2] = a.y, c.x[3] = a.z, c.x[4] = by_player;
    assert(hook(0xa99c70, c) == 0);
    clear(a);
    if (!item) return;
    Ctx g{};
    g.x[area ? 31 : 1] = slot(item);
    assert(hook(area ? 0x47afcc : 0x477958, g) == 0);
    ++g_bag;
}
bool undo(const char* says, int line = __builtin_LINE()) {
    g_line.clear();
    Ctx c{};
    const bool done = pkp::undo::last_block(&c);
    if (std::strcmp(pkp::undo::result_text(), says)) std::fprintf(stderr, "line %d: %s\n", line, pkp::undo::result_text());
    assert(std::string(pkp::undo::result_text()) == says && done == !std::strcmp(says, "Undone"));
    return done;
}
void next_frame() { Ctx c{}; pkp::undo::kUndoFeature.game_frame(&c); }
void fresh() {   // another stage and back: no steps, an empty place
    at<uint8_t>(objects() + 0x1000 + 0x30) ^= 1;
    next_frame();
    for (int16_t x = 90; x < 120; ++x) for (int16_t y = 19; y < 23; ++y) set({x, y, 70}, 0, 0, false);
    g_bag = 50, g_room = 999;
    undo("Nothing to undo");
}

void log_line(const char* f, ...) { g_line = f; }
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
uint32_t hook_add_call(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
uint32_t hook_add_entry(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::Testing); return g_testing; }
uint64_t guest::scratch_top() { return objects() + 0x40000; }
}  // namespace nxrt::games::pkp

extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t sp) {
    const uint64_t f = fn - base();
    const auto& x = c->x;
    if (f == L::kIsOnline) { c->x[0] = g_online; return; }
    if (f == 0x100) { c->x[0] = objects() + 0x40; return; }                    // the item table's rows
    if (f == 0x200) { c->x[0] = objects() + 0x8000 + x[1] * 16; return; }      // one row
    if (f == 0x161a18) {                                                       // the part that stands in this cell
        assert(x[0] == world());
        c->x[0] = (word({static_cast<int16_t>(x[1]), static_cast<int16_t>(x[2]), static_cast<int16_t>(x[3])}) & 0x7ff) >= 0x486;
        return;
    }
    if (f == 0x1938c0) {
        c->x[0] = at<uint8_t>(cell({static_cast<int16_t>(x[0]), static_cast<int16_t>(x[1]), static_cast<int16_t>(x[2])}) + 2) >> 4 & 1;
        return;
    }
    if (f == 0x2e352c) { assert(x[0] == objects() + 0x2000 + 0x1870 && x[1] == 1); c->x[0] = objects() + 0x7000; return; }
    ++g_calls;
    if (f == 0x316eac) {   // the player's own placement: how many were not taken
        assert(x[0] == player() && x[3] == 1);
        if (g_bag) --g_bag, c->x[0] = 0; else c->x[0] = 1;
    } else if (f == 0x313290) {
        assert(x[0] == player() && at<uint64_t>(x[1]) == base() + 0x33961f8 && at<uint16_t>(x[1] + 0xc) == 1 && at<uint32_t>(x[2]) == 2);
        assert(!at<uint64_t>(x[2] + 4) && x[3] == 1 && x[4] == 1);
        if (g_room) --g_room, ++g_bag, c->x[0] = 1; else c->x[0] = 0;
    } else if (f == 0x31741c) {
        assert(x[0] == player() && at<uint16_t>(x[1] + 0xc) == 1);
        if (g_bag) --g_bag, ++g_room, c->x[0] = 0; else c->x[0] = 1;
    } else if (f == 0x5fb190) {
        c->x[0] = place(*c, sp);
    } else if (f == 0xa99c70) {   // as 0x473048 calls it
        const Cell a{static_cast<int16_t>(x[1]), static_cast<int16_t>(x[2]), static_cast<int16_t>(x[3])};
        assert(x[0] == (word(a) & 0x7ffu) && !x[4] && x[5] == 2 && !x[6] && !x[7]);
        assert(at<uint32_t>(sp) == 0x4012 && !at<uint8_t>(sp + 8) && at<uint32_t>(sp + 0x10) == 1 && !at<uint32_t>(sp + 0x18) &&
               !at<uint16_t>(sp + 0x20) && !at<uint8_t>(sp + 0x28) && !at<uint16_t>(sp + 0x30));
        if (!g_break_fails) clear(a);
    } else {
        assert(!"a game function the mod should not call");
    }
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    at<uint64_t>(base() + 0x36e3e70) = objects() + 0x3000, at<uint64_t>(objects() + 0x3000 + 0x38) = player();
    at<uint64_t>(base() + 0x36e3c50) = objects() + 0x1000, at<uint64_t>(objects() + 0x1000 + 0xc8) = objects() + 0x2000;   // 0x83ca44
    at<Cell>(base() + 0x3852502) = {1, 1, 1};
    at<uint64_t>(base() + 0x3671fd8) = world();
    at<uint64_t>(world() + 0x6000030) = world() + 0x7000000, at<uint64_t>(world() + 0x6000018) = world() + 0x8000000;
    std::memset(reinterpret_cast<void*>(world() + 0x7000000), 0xff, 2 * 64 * 64);
    at<uint16_t>(world() + 0x7000000 + 2 * (3 + 2 * 64)) = 5;   // x 96..127, z 64..95
    at<uint16_t>(world() + 0x7000000 + 2 * (2 + 2 * 64)) = 6;
    at<uint64_t>(base() + L::kTables) = objects() + 0x50000, at<uint32_t>(objects() + 0x50000 + L::kTableCount) = 2000;
    at<uint64_t>(objects() + 0x50000 + 0x10 + L::kItemTable) = objects() + 0x40;
    at<uint64_t>(objects() + 0x40) = objects() + 0x4000;
    at<uint64_t>(objects() + 0x4000 + 0x38) = base() + 0x100, at<uint64_t>(objects() + 0x4000 + 0x30) = base() + 0x200;
    for (uint32_t id : {kStone, kGrass, kChair}) at<uint64_t>(objects() + 0x8000 + id * 16 + 8) = records() + id * 0x40;
    auto item = [](uint32_t id, uint8_t kind, uint32_t block) {   // 0xb1e250, 0x5fadac
        at<uint8_t>(records() + id * 0x40 + 0x2e) = kind, at<uint32_t>(records() + id * 0x40 + 0xc) = block, at<uint16_t>(records() + id * 0x40 + 0x35) = 2;
    };
    item(kStone, 1, kStoneBlock), item(kGrass, 1, kGrassBlock - 1), item(kChair, 2, 7);

    pkp::HookSet hooks;
    pkp::undo::kUndoFeature.install({base(), hooks});
    assert(g_hooks.size() == 6);

    // Off, and on in Link Play: nothing is noted.
    fresh();
    by_hand_place(kHere), by_hand_break(kHere, kStoneWord);
    undo("Nothing to undo");
    g_testing = g_online = true;
    fresh();
    by_hand_place(kHere), by_hand_break(kHere, kStoneWord);
    undo("Nothing to undo");
    g_online = false;

    // Place, then break with either tool, and back again.
    for (bool area : {false, true}) {
        fresh();
        by_hand_place(kHere);
        const uint16_t was = word(kHere);
        assert(g_bag == 49 && was == (kStoneBlock | kRed << 11));
        by_hand_break(kHere, kStoneWord, area);
        assert(undo("Undone") && word(kHere) == was && g_bag == 49 && !g_line.empty());
        assert(undo("Undone") && gone(kHere) && g_bag == 50);
        undo("Nothing to undo");
    }

    // Undone in Link Play: refused, and still there after it.
    by_hand_place(kHere);
    g_online = true, undo("Not in Link Play");
    g_online = false, undo("Undone");

    // A placement the game refused, or one that cost nothing: no steps.
    fresh();
    g_place_fails = true, by_hand_place(kHere), g_place_fails = false;
    undo("Nothing to undo");
    by_hand_place(kHere, false);
    undo("Nothing to undo");
    // Somebody else's break, and a flower.
    by_hand_break(kHere, 0, false, false);
    set(kHere, kFlower, 0, false), by_hand_break(kHere, kChair);
    undo("Nothing to undo");

    // A placed block: changed, gone, not the player's any more, or with something on it.
    auto refused = [](const char* says, void (*change)()) {
        fresh();
        by_hand_place({101, 20, 70}), by_hand_place(kHere);
        change();
        const uint32_t calls = g_calls;
        undo(says);
        assert(g_calls == calls && g_bag == 48);   // nothing was moved
        assert(undo("Undone") && g_bag == 49);     // the one before it
    };
    refused("Block has changed", [] { set(kHere, kStoneBlock, kRed + 1, true); });
    refused("Block has changed", [] { set(kHere, 0, 0, false); });
    refused("Block has changed", [] { set(kHere, kStoneBlock, kRed, false); });
    refused("Something is on it", [] { set(kAbove, kFlower, 0, true); });

    // A full bag: refused, and it works once there is room.
    fresh();
    by_hand_place(kHere);
    g_room = 0, undo("Bag is full");
    assert(!gone(kHere) && g_bag == 49);
    g_room = 1, undo("Undone");
    assert(gone(kHere) && g_bag == 50);
    g_room = 999;

    // The game does not break it, or does not place it: the item goes back.
    by_hand_place(kHere);
    g_break_fails = true, undo("Block did not break"), g_break_fails = false;
    assert(!gone(kHere) && g_bag == 49);
    by_hand_break(kHere, kStoneWord);
    g_place_fails = true, undo("No room there"), g_place_fails = false;
    assert(gone(kHere) && g_bag == 50);

    // A broken block: something is there now, or its item is not in the bag.
    set(kHere, kStoneBlock, kRed, false), by_hand_break(kHere, kStoneWord);
    set(kHere, kFlower, 0, false), undo("Something is there");
    set(kHere, kStoneBlock, kRed, false), by_hand_break(kHere, kStoneWord);
    g_bag = 0, undo("Item not in bag");
    assert(gone(kHere) && g_bag == 0);
    g_bag = 1, undo("Undone");
    assert(!gone(kHere) && g_bag == 0);

    // A block that gave something else, or an item that makes another block or none.
    for (uint32_t gave : {0u, kGrass, kChair}) {
        fresh();
        set(kHere, kGrassBlock, 0, false), by_hand_break(kHere, gave);
        const uint32_t bag = g_bag;
        undo("Can't put it back");
        assert(gone(kHere) && g_bag == bag);
    }

    // Ten steps, the newest first.
    fresh();
    for (int16_t i = 0; i < 12; ++i) by_hand_place({static_cast<int16_t>(90 + i), 20, 70});
    for (int16_t i = 11; i >= 2; --i) assert(undo("Undone") && gone({static_cast<int16_t>(90 + i), 20, 70}));
    undo("Nothing to undo");
    assert(!gone({90, 20, 70}) && !gone({91, 20, 70}) && g_bag == 48);

    // Another stage, or Testing off: the steps go.
    by_hand_place(kHere), next_frame();
    fresh();
    by_hand_place(kHere);
    g_testing = false, next_frame(), g_testing = true;
    undo("Nothing to undo");
}
