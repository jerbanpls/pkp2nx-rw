// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs the Cheaters Chest and "Go Home When Stuck" on a made-up game memory; the game functions they call are small stand-ins.
#include <sys/mman.h>

#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_cheaters_chest.h"
#include "mods/pkp_rescue.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;

namespace {
uint8_t* g_mem;
constexpr uint64_t kSize = 0x18000000;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t save() { return base() + 0x4000000; }
uint64_t world() { return base() + 0x8000000; }
uint64_t objects() { return base() + 0x10000000; }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }

std::map<uint64_t, nxrt::SiteHookFn> g_hooks;
std::map<uint32_t, uint16_t> g_data;
bool g_on[2], g_testing = true, g_online;
uint64_t g_buttons;
int g_moves;
constexpr uint32_t kPart = 40;   // the handle of the one placed part
uint64_t row() { return objects() + 0x100; }
uint64_t goods() { return objects() + 0x20000 + 0x17e4a + 10; }
uint64_t left() { return save() + 0x6c3918 + 1794 * 8; }

void log_line(const char*, ...) {}
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
bool data(uint32_t off, const void* was, const void* now, uint32_t size, const char*) {
    assert(size == 2 && !std::memcmp(was, off == L::kContainerSlotCounts + 16 ? "\x3c\0" : "\x14\0", 2));
    std::memcpy(&g_data[off], now, 2);
    return true;
}
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; h.data = data; return h; }();

int hook(uint64_t off, Ctx& c) { return g_hooks.at(base() + off)(&c, 0, nullptr); }
void frames(const pkp::Feature& f, int n) { for (Ctx c{}; n; --n) f.game_frame(&c); }

// Opens big box 5, at 40 3 70; the type the game then opens.
int open_box(uint32_t third_color) {
    const uint64_t r = save() + L::kCabinetRecords + (749 + 5) * 16, p = objects() + 0x1000;
    at<uint16_t>(r + 8) = 40, at<uint16_t>(r + 10) = 3, at<uint16_t>(r + 12) = 70;
    at<uint32_t>(objects() + 0x8000 + 9 * 16 + 12) = 7 | 3u << 9 | third_color << 14 | 1u << 20;
    at<uint8_t>(p + 0xa0) = 2, at<uint16_t>(p + 0xac) = 5;
    Ctx c{};
    c.x[2] = p;
    assert(hook(0x1109b1c, c) == 0);
    assert(at<uint16_t>(p + 0xac) == (at<uint8_t>(p + 0xa0) == 8 ? 0 : 5));
    return at<uint8_t>(p + 0xa0);
}
uint32_t buy(uint32_t entry, uint32_t item) {
    Ctx c{};
    c.x[20] = entry, c.x[29] = objects() + 0x3010;
    at<uint32_t>(objects() + 0x3008) = item;
    assert(hook(0xf7e380, c) == 0);
    return at<uint32_t>(objects() + 0x3008);
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
uint32_t hook_add_entry(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) {
    assert(k == Key::CheatersChest || k == Key::GoHome || k == Key::Testing);
    return k == Key::Testing ? g_testing : g_on[k == Key::GoHome];
}
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp
extern "C" uint64_t pkp_pad_buttons(void) { return g_buttons; }

extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    const uint64_t f = fn - base();
    if (f == L::kIsOnline) c->x[0] = g_online;
    else if (f == 0x100) c->x[0] = objects() + 0x40;                                     // the shop table's rows
    else if (f == 0x200) c->x[0] = c->x[1] == 1794 ? objects() + 0x80 : 0;               // one row
    else if (f == L::kPartHandleAt) {
        assert(c->x[0] == objects() + 0x100000 && c->x[1] == 6 && c->x[2] == 1 && c->x[3] == 3 && c->x[4] == 2 && c->x[5] == 8 && c->x[6] == 6);
        c->x[0] = kPart;
    } else if (f == 0x1103318) {
        assert(at<uint8_t>(c->x[0] + 0xc1) == 2);   // the big box's frame
        c->x[0] = 77;
    } else if (f == L::kMoveByStage) {
        assert(c->x[0] == objects() + 0x400000 + L::kTripRecord && c->x[1] == 3 && c->x[2] == 0 && c->x[3] == 1);
        g_moves++;
    } else assert(!"a game function the mods should not call here");
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    // The shop table: manager -> table -> rows -> row, each lookup by its vtable.
    at<uint64_t>(base() + L::kTables) = objects() + 0x10000;
    at<uint64_t>(objects() + 0x10000 + 0x10 + 0x4b * 8) = objects();
    at<uint64_t>(objects()) = objects() + 0x200, at<uint64_t>(objects() + 0x200 + 0x38) = base() + 0x100;
    at<uint64_t>(objects() + 0x40) = objects() + 0x300, at<uint64_t>(objects() + 0x300 + 0x30) = base() + 0x200;
    at<uint64_t>(objects() + 0x88) = row();
    at<uint16_t>(row() + 4) = 9999;
    uint8_t unused[36];
    std::memcpy(unused, reinterpret_cast<void*>(row()), 36);
    // The world's parts, and the save.
    at<uint64_t>(base() + L::kWorld) = world();
    at<uint64_t>(world() + L::kPartPool) = objects() + 0x100000;
    at<uint64_t>(world() + L::kWorldChunkMap) = objects() + 0x80000;   // a pointer, as the game reads it (0x309408)
    at<uint16_t>(objects() + 0x80000 + (1 + 2 * 64) * 2) = 6;
    at<uint32_t>(objects() + 0x100000 + L::kPartPoolCap) = 1000;
    at<uint32_t>(objects() + 0x100000 + L::kPartPoolIndex + kPart * 4) = 9;
    at<uint64_t>(base() + L::kPartRecordsGot) = objects() + 0x50;
    at<uint64_t>(objects() + 0x50) = objects() + 0x8000;
    at<uint16_t>(base() + L::kCabinetBases + 4) = 749;
    at<uint64_t>(base() + L::kSaveRoot) = save();
    at<uint16_t>(left() + 6) = 0xffff;   // as every save has it for a row without a place in the shop
    at<uint64_t>(base() + L::kChallengeManager) = objects() + 0x20000;

    pkp::HookSet hooks;
    pkp::kCheatersChestFeature.install({base(), hooks});
    pkp::kRescueFeature.install({base(), hooks});
    assert(hooks.size() == 5 && g_data[L::kContainerSlotCounts + 16] == 120 && g_data[L::kContainerSlotBases + 16] == 1170);

    // Off: nothing in the shop, no mark, a marked box is an ordinary one.
    frames(pkp::kCheatersChestFeature, 60);
    assert(!std::memcmp(reinterpret_cast<void*>(row()), unused, 36) && buy(1794, 2067) == 2067 && open_box(21) == 2);

    // On: the entry is for sale, one in stock once the shop is open; a bought entry stays sold out.
    g_on[0] = true;
    g_testing = false;
    frames(pkp::kCheatersChestFeature, 60);
    assert(!std::memcmp(reinterpret_cast<void*>(row()), unused, 36));
    g_testing = true;
    frames(pkp::kCheatersChestFeature, 60);
    assert(at<uint16_t>(row() + 8) == 2067 && at<uint16_t>(row() + 12) == 500 && at<uint8_t>(left() + 2) == 0);
    at<uint8_t>(goods()) = 1;
    frames(pkp::kCheatersChestFeature, 30);
    assert(at<uint8_t>(left() + 2) == 1 && at<uint16_t>(left() + 6) == 1);
    at<uint8_t>(left() + 2) = 0, at<uint8_t>(left() + 1) = 2;
    frames(pkp::kCheatersChestFeature, 60);
    assert(at<uint8_t>(left() + 2) == 0);
    at<uint16_t>(left() + 6) = 0xffff;   // the game filled the record again while the mod was off
    frames(pkp::kCheatersChestFeature, 60);
    assert(at<uint8_t>(left() + 2) == 0);

    // The mark: only our entry gets it, its other colors stay; only a marked box opens the shared slots.
    assert(buy(1794, 2067 | 5 << 13) == (2067u | 5u << 13 | 21u << 26) && buy(1757, 2067) == 2067 && buy(1794, 12) == 12);
    assert(open_box(21) == 8 && open_box(0) == 2 && open_box(20) == 2);

    // Six pages and the big box's frame for ours, the game's own for the others.
    Ctx c{};
    const uint64_t panel = objects() + 0x4000;
    c.x[0] = panel, at<uint8_t>(panel + 0xc1) = 8;
    assert(hook(0x1103c24, c) == 1 && c.x[0] == 6);
    c.x[0] = panel;
    assert(hook(0x1103318, c) == 1 && c.x[0] == 77 && at<uint8_t>(panel + 0xc1) == 8);
    c.x[0] = panel, at<uint8_t>(panel + 0xc1) = 2;
    assert(hook(0x1103c24, c) == 0 && hook(0x1103318, c) == 0 && c.x[0] == panel);

    // Link Play counts as off, and the game's own row comes back.
    g_online = true;
    assert(open_box(21) == 2);
    frames(pkp::kCheatersChestFeature, 30);
    assert(!std::memcmp(reinterpret_cast<void*>(row()), unused, 36));
    g_online = false;

    // Go home: once per hold, only with the setting on, a loaded town and nobody visiting.
    const uint64_t state = objects() + 0x400000, loader = objects() + 0x5000;
    at<uint64_t>(base() + L::kGameState) = state;
    at<uint32_t>(state + L::kTripRecord) = L::kStageRecordReady;
    at<uint8_t>(state + L::kStateStage) = 3;
    at<uint32_t>(loader + L::kStepState) = L::kLoaderSettled;
    c.x[0] = loader;
    hook(L::kLoaderStep, c);
    const auto hold = [&](uint64_t buttons, int n) { g_buttons = 0; frames(pkp::kRescueFeature, 1); g_buttons = buttons; frames(pkp::kRescueFeature, n); };
    hold(15 << 6, 200);
    assert(g_moves == 0);
    g_on[1] = true;
    g_testing = false;
    hold(15 << 6, 200);
    g_testing = true;
    hold(15 << 6, 89), hold(7 << 6, 200);
    assert(g_moves == 0);
    hold(15 << 6, 300);
    assert(g_moves == 1);
    g_online = true;
    hold(15 << 6, 200);
    g_online = false;
    at<uint8_t>(state + L::kStateStage) = L::kStageDreamIsland;
    hold(15 << 6, 200);
    assert(g_moves == 1);
}
