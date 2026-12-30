// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs the Bigger Portal Pod on a made-up shared store. slice() is what main+0x31d290 does around the hook; pick_up() and put_down() are
// the screen's copy of a container (0xf657e0: at most 200 slots) and its way back (0xf653e0: slots past the copy's length are cleared).
#include <sys/mman.h>

#include <algorithm>
#include <cassert>
#include <map>
#include <vector>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_portal_pod.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;

namespace {
// The game's tables for the shared store (0x29531b0 count, 0x29531f8 first slot, 0x2953240 places).
struct Type { uint32_t first, count, places; };
const std::map<int, Type> kShared = {{5, {0, 20, 1}}, {8, {20, 60, 1}}, {17, {1295, 3, 1}}, {20, {80, 10, 1}}, {22, {90, 600, 2}},
                                     {24, {1290, 5, 1}}, {26, {1298, 10, 1}}, {27, {1308, 80, 1}}, {31, {1448, 60, 1}}};
constexpr uint32_t kStore = 1509;
constexpr int kPod = 27, kCloudPod = 28;

struct Hook { nxrt::SiteHookFn fn; void* user; };
std::map<uint64_t, Hook> g_hooks;
uint64_t g_base;
bool g_on, g_testing = true, g_online;
int g_store[kStore];
std::vector<int> g_copy;

void log_line(const char*, ...) {}
bool readable(uint64_t, uint64_t) { return true; }
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();

// The count a place answers for a type; every other register stays.
uint32_t count_at(uint64_t off, int type_reg, int count_reg, int type, uint32_t count) {
    Ctx c{};
    for (int i = 0; i < 31; ++i) c.x[i] = 0x1000 + i;
    c.x[type_reg] = type, c.x[count_reg] = count;
    const Hook& h = g_hooks.at(g_base + off);
    assert(h.fn(&c, 0, h.user) == 0);
    for (int i = 0; i < 31; ++i) assert(i == type_reg || i == count_reg || c.x[i] == 0x1000u + i);
    assert(c.x[type_reg] == static_cast<uint64_t>(type));
    return static_cast<uint32_t>(c.x[count_reg]);
}
uint32_t slots(int type, uint32_t count) {
    const uint32_t n = count_at(0x31d2f8, 8, 9, type, count);
    assert(n == count_at(0x61aa34, 8, 9, type, count) && n == count_at(0x61b4c4, 28, 8, type, count));
    return n;
}
uint32_t pod() { return slots(kPod, 80); }
uint8_t& held(int player) { return *reinterpret_cast<uint8_t*>(g_base + L::kItemTempFlag + player); }
void frame() { Ctx c{}; pkp::kPortalPodFeature.game_frame(&c); }
void pick_up(int player = 0) {
    g_copy.assign(g_store + 1308, g_store + 1308 + std::min(pod(), 200u));
    held(player) = 1;
}
void put_down(int player = 0) {
    for (uint32_t i = 0; i < pod(); ++i) g_store[1308 + i] = i < g_copy.size() ? g_copy[i] : 0;
    held(player) = 0;
}
bool all_there() {
    for (uint32_t i = 0; i < kStore; ++i)
        if (g_store[i] != static_cast<int>(i) + 1) return false;
    return true;
}
int pages(uint8_t kind, uint8_t type) {   // 0: the game's own answer
    uint8_t panel[0xd6] = {};
    panel[0xc0] = kind, panel[0xc1] = type;
    Ctx c{};
    c.x[0] = reinterpret_cast<uint64_t>(panel);
    const Hook& h = g_hooks.at(g_base + 0x1103c24);
    return h.fn(&c, 0, h.user) ? static_cast<int>(c.x[0]) : 0;
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void* user) { g_hooks[a] = {fn, user}; return 1; }
uint32_t hook_add_entry(uint64_t a, SiteHookFn fn, void* user) { g_hooks[a] = {fn, user}; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::PortalPod || k == Key::Testing); return k == Key::Testing ? g_testing : g_on; }
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    assert(fn == g_base + L::kIsOnline);
    c->x[0] = g_online;
}

int main() {
    void* const mem = mmap(nullptr, 0x4000000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    assert(mem != MAP_FAILED);
    g_base = reinterpret_cast<uint64_t>(mem);
    for (uint32_t i = 0; i < kStore; ++i) g_store[i] = static_cast<int>(i) + 1;
    pkp::HookSet hooks;
    pkp::kPortalPodFeature.install({g_base, hooks});
    assert(g_hooks.size() == 4);

    // Off, without the Testing switch, and in Link Play: the game's own numbers.
    frame();
    assert(pod() == 80 && pages(1, kPod) == 0);
    g_on = true, g_testing = false;
    frame();
    assert(pod() == 80);
    g_testing = g_online = true;
    frame();
    assert(pod() == 80 && pages(1, kPod) == 0);

    // On: seven pages for the pod alone, and its slots are no other container's.
    g_online = false;
    frame();
    assert(pod() == 140 && pages(1, kPod) == 7 && pages(0, kPod) == 0 && pages(4, kPod) == 0 && pages(1, 2) == 0 && pages(1, kCloudPod) == 0);
    assert(slots(kCloudPod, 80) == 80 && slots(1, 20) == 20 && pod() / 20 == 7);
    for (const auto& [type, t] : kShared) {
        if (type == kPod) continue;
        assert(slots(type, t.count) == t.count && (t.first + t.count * t.places <= 1308 || t.first >= 1308 + pod()));
    }

    // An item held while the switch, or Link Play, changes: the count waits, and nothing is cleared.
    for (int player = 0; player < 2; ++player) {
        pick_up(player);
        g_on = false;
        frame();
        assert(pod() == 140);
        put_down(player);
        assert(all_there());
        frame();
        assert(pod() == 80);
        pick_up(player);
        g_on = true;
        frame();
        assert(pod() == 80);
        put_down(player);
        assert(all_there());
        frame();
        assert(pod() == 140);
    }
    g_online = true;
    frame();
    pick_up();
    g_online = false;
    frame();
    put_down();
    assert(all_there());
}
