// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs Free Building on a made-up kit screen, laid out as main writes it: the materials (0x1168d60, 0x18 bytes each), the helpers
// (0x11693e0, 0x14 bytes each), and the game's two checks before a building starts.
#include <sys/mman.h>

#include <cassert>
#include <cstring>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_free_build.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;

namespace {
constexpr uint64_t kBase = 0x10000000;
constexpr int kNone = -1;
struct Kit {
    alignas(8) uint8_t screen[0x1230], materials[2 * 0x18], helpers[4 * 0x14];
};
Kit *g_kit, g_before;
nxrt::SiteHookFn g_hook;
bool g_on, g_testing = true, g_online;
int g_lines;

template <class T> T& at(uint8_t* p, uint64_t off) { return *reinterpret_cast<T*>(p + off); }
void log_line(const char*, ...) { g_lines++; }
bool readable(uint64_t, uint64_t) { return true; }
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();

// Opens a kit that wants two materials (the bag has neither) and `helpers` helpers, ids 11, 12, ..., and runs the hook.
void open_kit(uint8_t type, uint32_t helpers, int builder, int certain = kNone) {
    *g_kit = {};
    at<uint8_t>(g_kit->screen, 5) = type;
    at<uint8_t*>(g_kit->screen, 0x18) = g_kit->materials, at<uint64_t>(g_kit->screen, 0x20) = 2;
    at<uint32_t>(g_kit->materials, 4) = at<uint32_t>(g_kit->materials, 0x18 + 4) = 10;
    at<uint8_t*>(g_kit->screen, 0x210) = g_kit->helpers, at<uint64_t>(g_kit->screen, 0x218) = at<uint32_t>(g_kit->screen, 0x1228) = helpers;
    for (int i = 0; i < static_cast<int>(helpers); ++i) {
        at<uint16_t>(g_kit->helpers, i * 0x14) = 11 + i;
        at<uint16_t>(g_kit->helpers, i * 0x14 + 4) = i == certain ? 7 : 0;
        at<uint8_t>(g_kit->helpers, i * 0x14 + 0xe) = i == builder;
        at<uint8_t>(g_kit->helpers, i * 0x14 + 0x13) = 40 + i;   // the last byte goes along
    }
    g_before = *g_kit;
    Ctx c{};
    c.x[19] = reinterpret_cast<uint64_t>(g_kit->screen);
    assert(g_hook(&c, 0, nullptr) == 0);
}
bool untouched() { return !std::memcmp(&g_before, g_kit, sizeof g_before); }
// 0xfe45f0: every material of the list is there (deposited +0xc, needed +4).
bool materials_there() {
    for (uint64_t i = 0; i < at<uint64_t>(g_kit->screen, 0x20); ++i)
        if (at<uint32_t>(g_kit->materials, i * 0x18 + 0xc) < at<uint32_t>(g_kit->materials, i * 0x18 + 4)) return false;
    return true;
}
// 0x1168a80: exactly as many chosen as asked, here with every listed helper chosen.
bool helpers_right(uint32_t n) { return at<uint64_t>(g_kit->screen, 0x218) == n && at<uint32_t>(g_kit->screen, 0x1228) == n; }
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { assert(a == kBase + 0x116c5b4); g_hook = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::FreeBuild || k == Key::Testing); return k == Key::Testing ? g_testing : g_on; }
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    assert(fn == kBase + pkp::layout::kIsOnline);
    c->x[0] = g_online;
}

int main() {
    void* const mem = mmap(nullptr, sizeof(Kit), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);   // high up, as the game's heap
    assert(mem != MAP_FAILED);
    g_kit = static_cast<Kit*>(mem);
    pkp::HookSet hooks;
    pkp::kFreeBuildFeature.install({kBase, hooks});
    assert(g_hook);

    // Off, and on in Link Play: the game's own lists.
    open_kit(0, 3, 1);
    assert(untouched() && !materials_there());
    g_on = g_online = true;
    open_kit(0, 3, 1);
    assert(untouched() && g_lines == 0);
    g_online = g_testing = false;
    open_kit(0, 3, 1);
    assert(untouched() && g_lines == 0);
    g_testing = true;

    // On: no materials, and the builder alone, wherever the game listed it.
    for (int builder = 0; builder < 3; ++builder) {
        open_kit(0, 3, builder);
        assert(materials_there() && helpers_right(1) && at<uint16_t>(g_kit->helpers, 0) == 11 + builder);
        assert(at<uint8_t>(g_kit->helpers, 0xe) == 1 && at<uint8_t>(g_kit->helpers, 0x13) == 40 + builder);
    }
    assert(g_lines == 3);

    // One helper is one helper; no builder near, or a certain character asked for: the helpers stay, the materials go.
    open_kit(0, 1, 0);
    assert(materials_there() && helpers_right(1));
    open_kit(0, 3, kNone);
    assert(materials_there() && helpers_right(3));
    open_kit(0, 3, 0, 2);
    assert(materials_there() && helpers_right(3) && at<uint16_t>(g_kit->helpers, 0) == 11);

    // The orders that ask for materials, and no others (0xba4fb0; 0xff is a screen without a record).
    for (int type = 0; type < 256; ++type) {
        open_kit(static_cast<uint8_t>(type), 2, 0);
        assert(untouched() == !(type <= 3 || type == 7 || type == 8));
    }
}
