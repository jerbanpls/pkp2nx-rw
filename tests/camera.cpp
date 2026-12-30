// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Camera Distance and Building Camera, on a made-up game memory laid out as the 3.0.0 code reads it.
#undef NDEBUG
#include <sys/mman.h>

#include <cassert>
#include <cmath>
#include <cstring>

#include "core/pkp_feature.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_camera.h"
#include "nxrt/host.h"

using namespace nxrt::games::pkp;
using settings::Key;

namespace {
constexpr uint64_t kSize = 0x4000000 + 0x9000000;   // main, then the objects (the world is 0x8bdff48 long at least)
uint8_t* g_mem;
nxrt::SiteHookFn g_hook;
bool g_testing = true, g_build, g_online, g_ceiling;
int g_percent = 100, g_calls;
float g_sphere_y;

uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
void quiet(const char*, ...) {}
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = quiet; h.readable = readable; return h; }();

uint64_t cam() { return base() + 0x4000010; }                 // manager + index * 0x1b0 + 0x10 (0x7d800..0x7d808)
uint64_t tuning() { return base() + 0x4002000; }
uint64_t player() { return base() + 0x4004000; }
uint64_t hold() { return player() + 0x2300; }
uint64_t items_at() { return base() + 0x4020000; }                // the item table, its rows, and their records
uint64_t save() { return base() + 0x5000000; }
uint64_t bag_slot() { return base() + 0x4018000; }
uint16_t& selected() { return at<uint16_t>(save() + 0x140de60); }
uint32_t& in_slot() { return at<uint32_t>(bag_slot() + 8); }
uint64_t sp() { return base() + 0x4008000; }
uint64_t world() { return base() + 0x4010000; }

// The game's own numbers. The camera keeps its wanted distance and height from one frame to the next; 0x7d910 and 0x7d91c copy the
// two distances to the stack in every frame.
constexpr int kWanted[] = {575, 400, 800};
constexpr float kLongest = 900.f, kHeight = 110.f;

void frame(int player_index = 0) {
    at<float>(sp() + 0x90) = at<float>(cam() + 0xb4);
    at<float>(sp() + 0x4c) = kLongest;
    Ctx c{};
    c.x[0] = hold(), c.x[19] = player_index, c.x[20] = player(), c.x[23] = world(), c.x[26] = cam(), c.x[31] = sp();
    c.v[8].f[0] = 1.f / 30;
    assert(g_hook(&c, 0, nullptr) == 0);   // the game's own instruction still runs
    assert(c.x[0] == hold() && c.x[26] == cam() && c.v[8].f[0] == 1.f / 30);
}
void frames(int n = 60) { while (n--) frame(); }
void mode(int m) { at<uint8_t>(cam() + 0x11a) = m; if (m < 3) at<float>(cam() + 0xb4) = kWanted[m]; }
bool is(float wanted, float longest, float height) {
    return std::fabs(at<float>(cam() + 0xb4) - wanted) < 0.01f && std::fabs(at<float>(sp() + 0x90) - wanted) < 0.01f &&
           std::fabs(at<float>(sp() + 0x4c) - longest) < 0.01f && std::fabs(at<float>(cam() + 0xe0) - height) < 0.01f;
}
bool own() {   // to the bit
    return at<float>(cam() + 0xb4) == 575.f && at<float>(sp() + 0x90) == 575.f && at<float>(sp() + 0x4c) == kLongest && at<float>(cam() + 0xe0) == kHeight;
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { assert(a == base() + 0x7d9d4 && !g_hook); g_hook = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::Testing || k == Key::BuildingCamera); return k == Key::Testing ? g_testing : g_build; }
int settings::get_int(Key k) { assert(k == Key::CameraDistance); return g_percent; }
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp

extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    ++g_calls;
    if (fn - base() == layout::kIsOnline) c->x[0] = g_online;
    else if (fn - base() == 0x316b88) {   // the item in a bag slot; "none selected" is 0xffff
        assert(c->x[0] == player());
        c->x[0] = c->x[1] == 0xffff ? 0 : bag_slot();
    } else if (fn == base() + 0x100) c->x[0] = items_at();
    else if (fn == base() + 0x200) c->x[0] = items_at() + 0x1000 + c->x[1] * 16;
    else {
        assert(fn - base() == 0x83ba0 && c->x[1] == 0x1180);   // {x, y, z, w, radius}, as 0x7e3f0..0x7e408 fills it
        const float* s = reinterpret_cast<const float*>(c->x[0]);
        assert(s[0] == 1000.f && s[2] == 3000.f && s[4] == 25.f);
        g_sphere_y = s[1];
        c->x[0] = g_ceiling;
    }
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    HookSet hooks;
    kCameraFeature.install({base(), hooks});
    assert(g_hook && !kCameraFeature.in_vanilla);

    const uint64_t root = base() + 0x4001000;
    at<uint64_t>(base() + 0x3852568) = root, at<uint64_t>(root + 0x40) = tuning();   // 0x8d36c..0x8d378
    at<int32_t>(tuning() + 0xd4) = kWanted[0], at<int32_t>(tuning() + 0xd0) = kWanted[1], at<int32_t>(tuning() + 0xd8) = kWanted[2];
    at<int32_t>(tuning() + 0x120) = 110, at<int32_t>(tuning() + 0x6a8) = 25;
    at<float>(cam() + 0xe0) = kHeight;
    float* pos = &at<float>(player() + layout::kPosition);
    pos[0] = 1000.f, pos[1] = 2000.f, pos[2] = 3000.f;
    mode(0);
    at<uint64_t>(base() + layout::kSaveRoot) = save(), selected() = 0xffff;
    at<uint64_t>(base() + layout::kTables) = items_at() + 0x8000, at<uint32_t>(items_at() + 0x8000 + layout::kTableCount) = 2000;
    at<uint64_t>(items_at() + 0x8000 + 0x10 + layout::kItemTable) = items_at();
    at<uint64_t>(items_at()) = items_at() + 0x100;
    at<uint64_t>(items_at() + 0x100 + 0x38) = base() + 0x100, at<uint64_t>(items_at() + 0x100 + 0x30) = base() + 0x200;
    for (uint32_t id : {1, 2, 7}) {   // a block, furniture, food: the item's use (0xb1e268, 0xb1e29c)
        at<uint64_t>(items_at() + 0x1000 + id * 16 + 8) = items_at() + 0x4000 + id * 0x40;
        at<uint8_t>(items_at() + 0x4000 + id * 0x40 + 0x2e) = id;
    }

    // Off, or only Testing off: nothing is written and no function of the game is called.
    at<float>(cam() + 0xe0) = 7.f, at<float>(cam() + 0xb4) = 8.f;
    frames(3);
    g_testing = false, g_percent = 200, g_build = true;
    frames(3);
    assert(at<float>(cam() + 0xe0) == 7.f && at<float>(cam() + 0xb4) == 8.f && at<float>(sp() + 0x4c) == kLongest && g_calls == 0);
    at<float>(cam() + 0xe0) = kHeight, mode(0);

    // Camera Distance: moves there over some frames, for each of the player's own three distances.
    g_testing = true, g_percent = 150, g_build = false;
    frame();
    assert(at<float>(cam() + 0xb4) > 575.f && at<float>(cam() + 0xb4) < 700.f);
    frames();
    assert(is(575 * 1.5f, 900 * 1.5f, kHeight));
    for (int m : {1, 2, 0}) mode(m), frame(), assert(is(kWanted[m] * 1.5f, 900 * 1.5f, kHeight));
    // A second player's camera is left alone.
    mode(0), frame(1);
    assert(own());

    // A camera the game set (an event, first person): the wanted distance is not touched and the rest goes back.
    mode(4), at<float>(cam() + 0xb4) = 333.f;
    frames();
    assert(is(333.f, kLongest, kHeight));
    mode(0), frames();
    assert(is(575 * 1.5f, 900 * 1.5f, kHeight));

    // Indoors and in Link Play: the game's own, to the bit; then no writes at all once it is switched off.
    at<uint8_t>(world() + layout::kWorldIndoorFlagOff) = 1, frames();
    assert(own());
    at<uint8_t>(world() + layout::kWorldIndoorFlagOff) = 0, frames();
    assert(!own());
    g_online = true, frames();
    assert(own());
    g_online = false, frames(), g_percent = 100, frames();
    assert(own());
    g_calls = 0, frames(3);
    assert(g_calls == 0);

    // Building Camera: only with a block or furniture selected in the bag.
    g_build = true, frames();
    assert(own());
    selected() = 0x7a, in_slot() = 0, frames();   // an empty slot
    assert(own());
    in_slot() = 7, frames();
    assert(own());
    in_slot() = 1 | 3 << 13, frames();   // a dyed block
    assert(is(575 * 1.35f, 900 * 1.35f, kHeight + 60) && std::fabs(g_sphere_y - 2170.f) < 0.01f);
    selected() = 0xffff, frames();       // "Spit Out"
    assert(own());
    selected() = 0x7a, in_slot() = 2, g_percent = 200, frames();
    assert(is(575 * 2.7f, 900 * 2.7f, kHeight + 60));
    g_ceiling = true, frames();   // no room above: farther back only
    assert(is(575 * 2.7f, 900 * 2.7f, kHeight));
    g_testing = false, frames();
    assert(own());

    // The tuning is not there yet: nothing happens.
    g_testing = true, at<uint64_t>(root + 0x40) = 0, frames(3);
    assert(own());
}
