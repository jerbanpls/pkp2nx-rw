// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs a Resident Battle on a made-up town laid out as main reads it: the manager's residents at +0x58 (0x2a8478), an actor's ai at
// +0x3cc0 (0x26e278) and character at +0x2a4c (0x2cd804), an ai's actor at +8 (0x2cd7d0), the drawn position at +0x2200, and the
// AIState record with the behavior at +8 (0x2d0304) and the status at +0xa (0x2cd968). The stand-in for 0x2cd7ac reads the request at
// the offsets behavior 13 reads (0x37abc8 to 0x37ac68).
#include <sys/mman.h>

#include <cassert>
#include <cstring>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_battle.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace layout = nxrt::games::pkp::layout;

namespace {
constexpr uint64_t kStateAt = 0x7d28d8, kStateSize = 0x1e0;
constexpr int kActors = 4;
uint8_t *g_main, *g_root, *g_pm, *g_actor[kActors + 1], *g_ai[kActors];   // the last actor is the player
alignas(16) uint8_t g_stack[0x400];
nxrt::SiteHookFn g_hook;
bool g_testing = true, g_online, g_may = true;
int g_lines, g_refuse;
int64_t g_now;
struct Played { int who, gesture; float x, delay; } g_played[32];
int g_count;

template <class T> T& at(uint8_t* p, uint64_t off) { return *reinterpret_cast<T*>(p + off); }
uint64_t addr(const void* p) { return reinterpret_cast<uint64_t>(p); }
uint8_t* map(size_t n) {
    void* p = mmap(nullptr, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    assert(p != MAP_FAILED);
    return static_cast<uint8_t*>(p);
}
uint32_t chara(int i) { return 100 + i; }
uint8_t* state(int i) { return g_root + kStateAt + chara(i) * kStateSize; }
void log_line(const char*, ...) { g_lines++; }
bool readable(uint64_t, uint64_t) { return true; }
int64_t now() { return g_now; }
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; h.console_time = now; return h; }();

void tick(int i, float dt = 1 / 30.0f) {
    Ctx c{};
    c.x[19] = addr(g_ai[i]);
    c.v[8].f[0] = dt;
    assert(g_hook(&c, 0, nullptr) == 0);
}
void tick_all() { for (int i = 0; i < kActors; ++i) tick(i); }
void back_to_life() { for (int i = 0; i < kActors; ++i) at<uint16_t>(state(i), 8) = 2; }
bool start() { Ctx c{}; g_count = 0; return pkp::battle::start(&c); }
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { assert(a == addr(g_main) + 0x34d028); g_hook = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::Testing); return g_testing; }
uint64_t guest::scratch_top() { return addr(g_stack + sizeof g_stack); }
}  // namespace nxrt::games::pkp
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    const uint64_t off = fn - addr(g_main);
    if (off == layout::kIsOnline) { c->x[0] = g_online; return; }
    int who = 0;
    while (who < kActors && c->x[0] != addr(g_ai[who])) ++who;
    assert(who < kActors);
    if (off == 0x35d94c) { assert(c->x[1] == 0x14); c->x[0] = g_may; return; }
    assert(off == 0x2cd7ac && c->x[3] == 0 && c->x[4] == 0);
    assert(*reinterpret_cast<uint8_t*>(c->x[1]) == 13);
    uint8_t* const p = reinterpret_cast<uint8_t*>(c->x[2]);
    assert(at<uint64_t>(p, 0) == addr(g_main) + 0x33c8330 && at<uint32_t>(p, 0x20) == 1 && at<uint32_t>(p, 0x24) == 0);
    assert(at<float>(p, 0x3c) == 1.0f && at<float>(p, 0x44) == -1.0f && at<uint16_t>(p, 0x4e) == 0x7777 && at<uint8_t>(p, 0x54) == 1);
    assert(at<uint32_t>(p, 0x28) == 0 && at<uint32_t>(p, 0x48) == 0 && at<uint16_t>(p, 0x4c) == 0 && at<uint32_t>(p, 0x50) == 0);
    if (g_refuse) { --g_refuse; c->x[0] = 0; return; }
    g_played[g_count++] = {who, at<uint16_t>(p, 0x10), at<float>(p, 0x30), at<float>(p, 0x40)};
    at<uint16_t>(state(who), 8) = 13;
    c->x[0] = 1;
}

int main() {
    g_main = map(0x3800000), g_root = map(0x900000), g_pm = map(0x1000);
    at<uint64_t>(g_main, layout::kCharaStatusRoot) = addr(g_main) + 8, at<uint64_t>(g_main, 8) = addr(g_root);   // two steps
    at<uint64_t>(g_main, layout::kPlayerManager) = addr(g_pm);
    at<uint16_t>(g_main, 0x3653fa8) = 0x7777;
    for (int i = 0; i <= kActors; ++i) g_actor[i] = map(0x6000);
    at<uint64_t>(g_pm, 0x38) = addr(g_actor[kActors]);
    const float far[kActors] = {900, 300, 500, 1100};   // 1 and 2 are the nearest
    for (int i = 0; i < kActors; ++i) {
        g_ai[i] = map(0x1000);
        at<uint64_t>(g_pm, 0x58 + 8 * (i * 40)) = addr(g_actor[i]);
        at<uint64_t>(g_actor[i], 0x3cc0) = addr(g_ai[i]), at<uint64_t>(g_ai[i], 8) = addr(g_actor[i]);
        at<uint32_t>(g_actor[i], 0x2a4c) = chara(i);
        at<float>(g_actor[i], 0x2200) = far[i];
        at<uint8_t>(state(i), 0xa) = 1;
    }
    back_to_life();
    pkp::HookSet hooks;
    pkp::battle::kBattleFeature.install({addr(g_main), hooks});
    assert(g_hook);

    // No match: nothing is called. Link Play, or no two free residents: no match.
    tick_all();
    assert(g_count == 0 && g_lines == 0);
    g_online = true;
    assert(!start());
    g_online = g_may = false;
    assert(!start());
    g_may = true;
    for (int i = 0; i < 3; ++i) at<uint8_t>(state(i), 0xa) = 2;
    assert(!start());
    for (int i = 0; i < 3; ++i) at<uint8_t>(state(i), 0xa) = 1;
    tick_all();
    assert(g_count == 0);

    // A whole match, either one winning: both face each other every turn, the winner strikes first and last.
    for (g_now = 0; g_now < 2; ++g_now) {
        const int winner = 1 + g_now, loser = 2 - g_now;
        g_lines = 0;
        assert(start() && g_lines == 1);
        const int want[5][2] = {{0xd4, 0xd4}, {0x19e, 0x7b}, {0x7b, 0x19e}, {0x19e, 0x7b}, {0xb5, 0xb7}};
        for (int turn = 0; turn < 5; ++turn) {
            for (int n = 0; n < 5; ++n) tick_all();   // one gesture each, however often they are updated
            assert(g_count == 2 * (turn + 1));
            for (int k = 2 * turn; k < g_count; ++k) {
                const Played& p = g_played[k];
                assert(p.who == winner || p.who == loser);
                assert(p.gesture == want[turn][p.who == loser] && p.x == far[3 - p.who]);
                assert(p.delay == (p.gesture == 0x7b ? 0.6f : 0.0f));
            }
            at<uint16_t>(state(winner), 8) = 2;   // done early: it waits for the other one
            tick_all();
            assert(g_count == 2 * (turn + 1));
            back_to_life();
        }
        for (int n = 0; n < 5; ++n) tick_all();
        assert(g_count == 10 && g_lines == 2);
    }

    // A refused start is asked again; a busy resident is left alone, and the match ends by itself.
    assert(start());
    g_refuse = 3;
    for (int n = 0; n < 5; ++n) tick_all();
    assert(g_count == 2);
    back_to_life();
    at<uint8_t>(state(1), 0xa) = 2;
    tick_all(), tick_all();
    assert(g_count == 3 && g_played[2].who == 2);
    back_to_life();
    g_lines = 0;
    tick(1, 61);
    at<uint8_t>(state(1), 0xa) = 1;
    tick_all();
    assert(g_count == 3 && g_lines == 1);

    // Link Play, Testing off, or another resident behind the same ai: it ends before the next gesture.
    for (int why = 0; why < 3; ++why) {
        assert(start());
        g_online = why == 0, g_testing = why != 1;
        if (why == 2) at<uint32_t>(g_actor[1], 0x2a4c) = 7;
        tick(1);
        g_online = false, g_testing = true, at<uint32_t>(g_actor[1], 0x2a4c) = chara(1);
        tick_all();
        assert(g_count == 0);
    }

    // The nearest one is leaving: the next two have the match.
    at<uint8_t>(g_actor[1], layout::kActorRemovedStateOff) = 8;
    assert(start());
    tick_all();
    assert(g_count == 2 && g_played[0].who == 0 && g_played[1].who == 2);
}
