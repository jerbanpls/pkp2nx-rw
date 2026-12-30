// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs Gathering Boost on a made-up game memory, laid out as main 3.0.0 reads it; its two game functions are small stand-ins.
#include <sys/mman.h>

#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_gather.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;

namespace {
uint8_t* g_mem;
constexpr uint64_t kSize = 0x8000000;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t objects() { return base() + 0x6000000; }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }

std::map<uint64_t, nxrt::SiteHookFn> g_hooks;
bool g_testing = true, g_online;
int g_times = 5;
uint32_t g_room = 999;                  // how many more items the bag takes
uint32_t g_bag, g_drops, g_on_ground;   // items in the bag, drops on the ground, items in those

constexpr uint32_t kStick = 10, kBerry = 11, kChair = 12, kBlock = 13, kKeyStone = 14;
uint64_t record(uint32_t id) { return objects() + 0x1000 + id * 0x40; }
uint64_t row(uint32_t id) { return objects() + 0x8000 + id * 16; }

int hook(uint64_t off, Ctx& c) { return g_hooks.at(base() + off)(&c, base() + off, nullptr); }

// 0xaad060: `count` single drops; the hook is at the store of a drop's count (0xaad178), before the loop up to w26 (0xaad210).
void ground(uint64_t slot) {
    const uint64_t sp = objects() + 0x20000;
    Ctx c{};
    c.x[31] = sp, c.x[26] = at<uint8_t>(slot + 0xc), c.x[8] = 1;
    at<uint32_t>(sp + 0x30) = at<uint32_t>(slot + 8) & 0x7fffffff;   // 0xaad16c
    assert(hook(0xaad178, c) == 0);
    g_drops += c.x[26], g_on_ground += c.x[26] * c.x[8];
}
// 0xa9b258 without "to the bag first": all of the slot on the ground.
void give_slot(uint64_t desc) { ground(at<uint64_t>(desc)); }

struct Got { uint32_t bag, drops, items; };
Got take() { const Got g{g_bag, g_drops, g_on_ground}; g_bag = g_drops = g_on_ground = 0; return g; }

uint64_t slot(uint32_t id, uint8_t count) {
    const uint64_t s = objects() + 0x30000;
    at<uint32_t>(s + 8) = id | 3u << 13, at<uint8_t>(s + 0xc) = count;   // with color bits above the id
    at<uint64_t>(objects() + 0x31000) = s;
    return objects() + 0x31000;
}
Got finish(uint64_t site, Ctx& c) {
    if (!hook(site, c)) give_slot(c.x[1]);   // the game's own bl
    else assert(c.x[0] == 1);
    return take();
}
// A rolled drop set (0x838928), given for the function that goes on at `from`.
Got drop_set(uint64_t from, bool placed, uint32_t id, uint8_t count) {
    Ctx c{};
    c.x[1] = slot(id, count), c.x[19] = objects() + 0x33000, c.x[29] = objects() + 0x34000;
    at<uint8_t>(c.x[19] + 0x38) = placed, at<uint64_t>(c.x[29] + 8) = base() + from;
    return finish(0x838928, c);
}
// The item a broken block or part turns back into (0x478598).
Got broken(uint64_t from, bool placed, uint8_t mode, uint32_t id) {
    Ctx c{};
    c.x[1] = slot(id, 1), c.x[25] = objects() + 0x33000, c.x[29] = objects() + 0x34000;
    at<uint8_t>(c.x[25] + 0x1a) = mode, at<uint64_t>(c.x[29] + 8) = base() + from;
    at<uint32_t>(c.x[29] + 0x10 + 0x6c) = placed;
    return finish(0x478598, c);
}
Got area(bool placed, uint8_t mode, uint32_t id) {
    Ctx c{};
    c.x[1] = slot(id, 1), c.x[19] = objects() + 0x33000, c.x[21] = placed;
    at<uint8_t>(c.x[19] + 0x1a) = mode;
    return finish(0x47afd0, c);
}
uint64_t bag_add(uint64_t item, uint64_t result) {   // 0x313880: takes what fits, the rest in the result; 1 when all of it fit
    const uint32_t n = at<uint16_t>(item + 0xc), in = n < g_room ? n : g_room;
    g_bag += in, g_room -= in, at<uint16_t>(result + 8) = n - in;
    return n == in;
}
// Picks a natural thing up by hand (0x1bdacc); true when it leaves the world (0x1bdad0).
bool by_hand(uint32_t id) {
    Ctx c{};
    c.x[1] = objects() + 0x35000, c.x[2] = objects() + 0x35100, c.x[3] = c.x[4] = 1;
    at<uint32_t>(c.x[1] + 8) = id, at<uint16_t>(c.x[1] + 0xc) = 1;
    if (!hook(0x1bdacc, c)) c.x[0] = bag_add(c.x[1], c.x[2]);
    return c.x[0] & 1;
}
bool is(const Got& g, uint32_t bag, uint32_t drops, uint32_t items) { return g.bag == bag && g.drops == drops && g.items == items; }

void log_line(const char*, ...) {}
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
uint32_t hook_add_call(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::Testing); return g_testing; }
int settings::get_int(Key k) { assert(k == Key::GatheringBoost); return g_times; }
}  // namespace nxrt::games::pkp

extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    const uint64_t f = fn - base();
    if (f == L::kIsOnline) c->x[0] = g_online;
    else if (f == 0x100) c->x[0] = objects() + 0x40;                            // the item table's rows
    else if (f == 0x200) c->x[0] = c->x[1] <= kKeyStone ? row(c->x[1]) : 0;     // one row
    else if (f == 0xa9b258) give_slot(c->x[1]), c->x[0] = 1;
    else if (f == 0x313880) c->x[0] = bag_add(c->x[1], c->x[2]);
    else assert(!"a game function the mod should not call");
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    at<uint64_t>(base() + L::kTables) = objects() + 0x10000;
    at<uint64_t>(objects() + 0x10000 + 0x10 + 0x6f8) = objects(), at<uint32_t>(objects() + 0x10000 + 0x2e50) = 0xe0;   // 0xa9b414
    at<uint64_t>(objects()) = objects() + 0x200, at<uint64_t>(objects() + 0x200 + 0x38) = base() + 0x100;
    at<uint64_t>(objects() + 0x40) = objects() + 0x300, at<uint64_t>(objects() + 0x300 + 0x30) = base() + 0x200;
    const uint8_t kinds[] = {6, 7, 2, 1, 6};   // material, food, part, block, material (record + 0x2e, as 0xa9b258 reads it)
    for (uint32_t id = kStick; id <= kKeyStone; ++id) at<uint64_t>(row(id) + 8) = record(id), at<uint8_t>(record(id) + 0x2e) = kinds[id - kStick];
    at<uint8_t>(base() + 0x3740be4 + kKeyStone) = 1;

    pkp::HookSet hooks;
    pkp::kGatherFeature.install({base(), hooks});
    assert(hooks.size() == 5 && !pkp::kGatherFeature.in_vanilla);

    // Natural things: one drop with the whole count.
    assert(is(drop_set(0x4778b8, false, kStick, 3), 0, 1, 15) && is(drop_set(0x47af00, false, kBerry, 10), 0, 1, 50));
    assert(is(broken(0x47795c, false, 0, kStick), 0, 1, 5) && is(area(false, 0, kStick), 0, 1, 5));
    g_times = 2;
    assert(is(drop_set(0x4778b8, false, kStick, 3), 0, 1, 6));
    g_times = 5;
    // The player's own things, another caller of the same code, and "picked up whole": the game's own amount, as single drops.
    assert(is(drop_set(0x4778b8, true, kStick, 3), 0, 3, 3) && is(drop_set(0xaad4d4, false, kStick, 3), 0, 3, 3));
    assert(is(broken(0x47795c, true, 0, kStick), 0, 1, 1) && is(broken(0x1234, false, 0, kStick), 0, 1, 1) && is(broken(0x47795c, false, 3, kStick), 0, 1, 1));
    assert(is(area(true, 0, kStick), 0, 1, 1) && is(area(false, 3, kStick), 0, 1, 1));
    // Parts, blocks and important items are never multiplied.
    for (const uint32_t id : {kChair, kBlock, kKeyStone, 4000u}) assert(is(drop_set(0x4778b8, false, id, 2), 0, 2, 2));
    // By hand: all of it, what fits, and with a full bag the thing stays where it is.
    assert(by_hand(kStick) && take().bag == 5 && by_hand(kChair) && take().bag == 1);
    g_room = 2;
    assert(by_hand(kStick) && take().bag == 2 && !by_hand(kStick) && take().bag == 0);
    g_room = 999;
    // Off, Testing off, Link Play: the game's own amounts.
    for (int k = 0; k < 3; ++k) {
        g_times = k == 0 ? 1 : 5, g_testing = k != 1, g_online = k == 2;
        assert(is(drop_set(0x4778b8, false, kStick, 3), 0, 3, 3) && is(broken(0x47795c, false, 0, kStick), 0, 1, 1) && is(area(false, 0, kStick), 0, 1, 1));
        assert(by_hand(kStick) && take().bag == 1);
    }
}
