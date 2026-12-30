// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs two of the Pokopia mods on a made-up game memory: "Crafting Range" with the Portal Pod, and "Refill PP".
// The game functions they call are small stand-ins (pkp_native_call below).
#include <sys/mman.h>

#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_cheats.h"
#include "mods/pkp_craft_range.h"
#include "nxrt/host.h"
#include "nxrt/notices.h"
#include "ui/pkp_item_edit.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;

namespace {
uint8_t* g_mem;                       // main, then the save, then small objects
constexpr uint64_t kMain = 0x4000000, kSave = 0x3000000, kSize = kMain + kSave + 0x100000;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t save() { return base() + kMain; }
uint64_t objects() { return save() + kSave; }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }

constexpr uint64_t kList = 0xb94c, kAddBox = 0x7da360;
uint64_t player() { return objects() + 0x1000; }
uint64_t station() { return objects() + 0x20000; }
uint64_t list() { return player() + kList; }

std::string g_log;
void log_line(const char* f, ...) {
    char b[512];
    va_list a;
    va_start(a, f);
    vsnprintf(b, sizeof b, f, a);
    va_end(a);
    g_log += std::string(b) + "\n";
}
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }

nxrt::SiteHookFn g_scan_hook, g_range_hook;
int g_adds, g_fills;
bool g_online, g_cloud;

// A placed thing: its record in the save and its object in the game's map (a list to the right is a valid tree).
struct Thing { uint64_t left, right, pad[2], key, object; };
int g_things;
void place(uint32_t kind, uint32_t index, uint16_t placed_kind, uint16_t x, bool with_object = true) {
    const uint32_t first = at<uint16_t>(base() + L::kCabinetBases + 2 * kind);
    const uint64_t r = save() + L::kCabinetRecords + 16 * (first + index);
    at<uint16_t>(r + L::kCabinetCellX) = x, at<uint16_t>(r + L::kCabinetCellY) = 3, at<uint16_t>(r + L::kCabinetCellZ) = 7;
    at<uint8_t>(r + L::kCabinetFlags) = 1;
    if (!with_object) return;
    const uint64_t node = objects() + 0x30000 + 0x100 * g_things, g = node + 0x80, manager = at<uint64_t>(base() + L::kPlacedObjects);
    at<Thing>(node) = {0, 0, {}, x | 3ull << 16 | 7ull << 32, g};
    at<uint16_t>(g + 0xa) = static_cast<uint16_t>(0x4000 | placed_kind);   // the bits above the kind are not part of it
    at<uint16_t>(g + 0x18) = x, at<uint16_t>(g + 0x1a) = 3, at<uint16_t>(g + 0x1c) = 7;
    at<uint32_t>(g + 0x40) = kind;
    at<uint32_t>(g + 0x44) = index;
    if (g_things) at<Thing>(node - 0x100).right = node;   // callers place in rising x
    else at<uint64_t>(manager + 0x4720) = node;
    g_things++;
}

// The game's add-box: takes the first free entry.
void add_box(uint64_t g) {
    g_adds++;
    for (int i = 0; i < 9; i++) {
        const uint64_t e = list() + 8 * i;
        if (static_cast<uint8_t>(at<uint8_t>(e + 6) - 1) < 0x23) continue;
        at<uint32_t>(e) = at<uint16_t>(g + 0x18) | at<uint16_t>(g + 0x1a) << 12 | static_cast<uint32_t>(at<uint16_t>(g + 0x1c)) << 20;
        at<uint16_t>(e + 4) = static_cast<uint16_t>(at<uint32_t>(g + 0x44));
        at<uint8_t>(e + 6) = static_cast<uint8_t>(at<uint32_t>(g + 0x40));
        at<uint8_t>(e + 7) = 0x40;
        return;
    }
}
int entry(uint32_t kind) {
    int n = -1;
    for (int i = 0; i < 9; i++)
        if (at<uint8_t>(list() + 8 * i + 6) == kind) { assert(n < 0); n = i; }
    return n;
}
uint16_t index_of(int e) { return at<uint16_t>(list() + 8 * e + 4); }

const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();

void fresh() {
    std::memset(g_mem, 0, 0x4000);
    std::memset(reinterpret_cast<void*>(save() + L::kCabinetRecords), 0, 0x6b0 * 16);
    std::memset(reinterpret_cast<void*>(objects()), 0, 0x100000);
    at<uint64_t>(base() + L::kSaveRoot) = save();
    at<uint64_t>(base() + L::kPlacedObjects) = objects() + 0x50000;
    at<uint64_t>(base() + L::kPlayerManager) = objects() + 0x100;
    at<uint64_t>(objects() + 0x100 + L::kManagerPlayer) = player();
    at<uint64_t>(base() + L::kGameState) = objects() + 0x200;
    at<uint32_t>(objects() + 0x200 + 0xac) = 1;   // a world is loaded
    const struct { uint32_t kind; uint16_t first, n, slots; } kinds[] = {{1, 0, 271, 20}, {2, 749, 256, 60}, {0x1b, 1294, 64, 80}, {0x1c, 1358, 64, 80}};
    for (const auto& k : kinds) {
        at<uint16_t>(base() + L::kCabinetBases + 2 * k.kind) = k.first;
        at<uint16_t>(base() + L::kCabinetCounts + 2 * k.kind) = k.n;
        at<uint16_t>(base() + L::kContainerSlotCounts + 2 * k.kind) = k.slots;
    }
    g_things = g_adds = g_fills = 0;
    g_online = g_cloud = false;
}
void scan() {
    Ctx c{};
    c.x[19] = station();
    assert(g_scan_hook(&c, 0, nullptr) == 0);
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { if (a == base() + 0x7d8190) g_scan_hook = fn; return 1; }
uint32_t hook_add_entry(uint64_t, SiteHookFn fn, void*) { g_range_hook = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key) { return true; }
int settings::get_int(Key) { return 1; }
uint64_t guest::scratch_top() { return 0; }
void item_edit::name_of(::Ctx*, uint32_t, char* out, size_t) { *out = 0; }
bool item_edit::is_recipe(::Ctx*, uint32_t) { return false; }
uint32_t item_edit::list_addable(::Ctx*, uint16_t*, uint32_t) { return 0; }
}  // namespace nxrt::games::pkp

extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    const uint64_t f = fn - base();
    if (f == L::kIsOnline) c->x[0] = g_online;
    else if (f == L::kCloudIsland) c->x[0] = g_cloud;
    else if (f == kAddBox) add_box(c->x[1]);
    else if (f == 0x20f34) c->x[0] = 0;
    else if (f == 0x329040) {   // the game's PP refill, maximum 80
        assert(c->x[0] == player() + 0x3c50 && !(c->x[1] & 1));
        g_fills++;
        at<uint16_t>(save() + L::kSaveSkills) = 80;
    } else assert(!"a game function the mods should not call here");
}

// The cheats read the console's tick counter; here that instruction does nothing. Nothing tested uses it.
#ifndef __aarch64__
__asm__(".macro mrs to, name\n.endm");
#endif
#include "mods/pkp_cheats.cpp"

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    pkp::HookSet hooks;
    pkp::kCraftRangeFeature.install({base(), hooks});
    pkp::kCheatsFeature.install({base(), hooks});

    fresh();   // boxes and two pods far away: one entry each, the pod with its own index
    place(1, 4, 0x1a, 10), place(1, 9, 0x1a, 11), place(0x1b, 5, 0xd1, 20), place(0x1b, 6, 0xd1, 21);
    scan();
    assert(entry(1) == 0 && index_of(0) == 0xfffe);
    assert(entry(0x1b) == 1 && index_of(1) == 5 && g_adds == 2);
    assert(g_log.find("2 placed, 2 objects found, 2 of placed kind 0xd1, near the station no, in the list yes") != std::string::npos);

    fresh();   // the game's own scan already has the pod: left as it is
    place(0x1b, 5, 0xd1, 20);
    add_box(objects() + 0x30080);
    scan();
    assert(entry(0x1b) == 0 && index_of(0) == 5 && g_adds == 1);

    fresh();   // Cloud Island has a storage kind of its own
    g_cloud = true;
    place(0x1c, 2, 0xd1, 20);
    scan();
    assert(entry(0x1c) == 0 && index_of(0) == 2 && entry(0x1b) < 0);

    fresh();   // another object at the pod's place, or none: nothing is added
    place(0x1b, 5, 0xd0, 20), place(0x1b, 6, 0xd1, 21, false);
    scan();
    assert(entry(0x1b) < 0 && !g_adds);

    fresh();   // tables that are not the known ones: nothing is added
    place(0x1b, 5, 0xd1, 20);
    at<uint16_t>(base() + L::kContainerSlotCounts + 2 * 0x1b) = 20;
    scan();
    assert(!g_adds);

    fresh();   // no room in the list: the game is not asked, it would mark the pod as in use
    place(0x1b, 5, 0xd1, 20);
    for (int i = 0; i < 9; i++) at<uint8_t>(list() + 8 * i + 6) = 5;
    scan();
    assert(!g_adds);

    fresh();   // Link Play: the game's own range
    place(0x1b, 5, 0xd1, 20);
    g_online = true;
    scan();
    assert(!g_adds);

    const size_t before = g_log.size();   // five scans were logged by now
    fresh();
    scan();
    assert(g_log.size() == before);

    // Refill PP: works while the value for other worlds is 0 and without having seen a higher one (issue #4)
    fresh();
    Ctx c{};
    auto& pp = at<uint16_t[2]>(save() + L::kSaveSkills);
    pp[0] = 12, pp[1] = 0;
    assert(pkp::cheats::refill_pp(&c) && pp[0] == 80 && pp[1] == 0 && g_fills == 1);
    assert(!pkp::cheats::refill_pp(&c) && pp[0] == 80);   // full: "No change"
    at<uint64_t>(objects() + 0x100 + L::kManagerPlayer) = 0;
    pp[0] = 12;
    assert(!pkp::cheats::refill_pp(&c) && pp[0] == 12 && g_fills == 2);
    g_online = true;
    assert(!pkp::cheats::refill_pp(&c) && g_fills == 2);
    std::puts("ok");
}
