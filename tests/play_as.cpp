// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Play as a Resident against the player of main 3.0.0: a request filed as 0x320350 does, taken by the player's next update as
// 0x320f20 and 0x321a40 do, and the motion counts of 0x98d300 / 0x98cf84.
#undef NDEBUG
#include <cassert>
#include <cstring>
#include <vector>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_play_as.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace layout = pkp::layout;
using pkp::settings::Key;

namespace {
constexpr uint64_t kA = 1 << 0, kX = 1 << 2, kZR = 1 << 9, kMayChange = 0x100, kInZone = 0x200;   // the last two: made-up addresses
// Each large enough for pages of its own: a small one can come to lie below what guest::ok takes for the game's memory.
constexpr size_t kObject = 0x40000;
static_assert(kObject >= layout::kPlayerObjectSize);
std::vector<uint8_t> g_main(0x3800000), g_manager(kObject), g_player(kObject), g_near(kObject), g_far(kObject), g_ditto(kObject), g_ui(kObject);
uint8_t g_body[0x40];
uint64_t g_screens[2];   // data, count
alignas(16) uint8_t g_stack[0x200];
nxrt::SiteHookFn g_power, g_clear;
bool g_set, g_testing = true, g_online, g_may = true, g_zone, g_loaded;
uint64_t g_buttons;
int g_packs, g_far_packs, g_changes;   // the motions of resident 77, of resident 88
void quiet(const char*, ...) {}
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = quiet; h.readable = [](uint64_t, uint64_t) { return true; }; return h; }();

uint64_t at(std::vector<uint8_t>& v, uint64_t o = 0) { return reinterpret_cast<uint64_t>(v.data()) + o; }
template <class T> void put(std::vector<uint8_t>& v, uint64_t o, T x) { std::memcpy(v.data() + o, &x, sizeof x); }
template <class T> T get(std::vector<uint8_t>& v, uint64_t o) { T x; std::memcpy(&x, v.data() + o, sizeof x); return x; }
uint16_t form() { return get<uint16_t>(g_player, 0x6874); }

// The mod's tick, then the player's update: 0x320f20 builds the number asked for, 0x321a40 clears the request.
void frame(int n = 1) {
    while (n--) {
        Ctx c{};
        pkp::kPlayAsFeature.game_frame(&c);
        if (const uint16_t want = get<uint16_t>(g_player, 0x39a8)) {
            assert(want == 1 || (want == 300 ? g_packs : g_far_packs) >= 1);   // never a body without its motions
            assert(!g_screens[1]);                                             // nor a change behind an open screen
            put<uint16_t>(g_player, 0x6874, want);
            put<uint16_t>(g_player, 0x39a8, 0);
            ++g_changes;
        }
    }
}
bool drains() {
    Ctx c{};
    c.x[0] = at(g_player);
    return g_power(&c, 0, nullptr) == 0 || c.x[0] != 0;
}
void resident(std::vector<uint8_t>& r, int slot, uint16_t number, uint16_t id, float x) {
    put<uint16_t>(r, 0x3bfc, number);
    put<uint16_t>(r, 0x3c68, id);
    put<float>(r, 0x2200, x);
    put<uint64_t>(g_manager, 0x58 + slot * 8, at(r));
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_entry(uint64_t a, SiteHookFn fn, void*) {
    if (a == at(g_main, 0x32360c)) return g_power = fn, 1;
    assert(a == at(g_main, 0x98b0e0) || a == at(g_main, 0x98a860));
    return g_clear = fn, 1;
}
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::PlayAs || k == Key::Testing); return k == Key::PlayAs ? g_set : g_testing; }
uint64_t guest::scratch_top() { return reinterpret_cast<uint64_t>(g_stack + sizeof g_stack); }
}  // namespace nxrt::games::pkp
extern "C" uint64_t pkp_pad_buttons(void) { return g_buttons; }
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t sp) {
    const uint64_t packs = 0x5000000 + 0x8e040;
    switch (fn - at(g_main)) {
    case layout::kIsOnline: c->x[0] = g_online; return;
    case kMayChange: assert(c->x[0] == at(g_player)); c->x[0] = g_may && g_body[0x22] == 2; return;
    case kInZone: assert(c->x[0] == at(g_player)); c->x[0] = g_zone; return;
    case 0x98d300: assert(c->x[0] == packs && (c->x[1] == 77 ? !g_packs : c->x[1] >= 88)); ++(c->x[1] == 77 ? g_packs : g_far_packs); return;
    case 0x98cf84: assert(c->x[0] == packs && (c->x[1] == 77 ? g_packs : g_far_packs) >= 1); c->x[0] = g_loaded; return;
    case 0x320350: {
        const uint16_t number = static_cast<uint16_t>(c->x[1]);
        assert(c->x[0] == at(g_player, 0x3998) && (number == 1 || number == 300 || number == 400));
        assert(c->x[2] == (number != 1) && c->x[5] == (number == 1 ? 0u : 0x64u) && !c->x[3] && !c->x[4] && !c->x[6] && !c->x[7]);
        assert(sp && !(sp & 15));
        for (int i = 0; i < 3; ++i) assert(*reinterpret_cast<uint8_t*>(sp + i * 8) == 0);   // read as bytes at sp, + 8, + 0x10
        assert(!get<uint16_t>(g_player, 0x39a8));
        put<uint16_t>(g_player, 0x39a8, number);
        return;
    }
    default: assert(!"a call the mod should not make");
    }
}

int main() {
    std::memset(g_stack, 0x5a, sizeof g_stack);
    put<uint64_t>(g_main, 0x36e3e70, at(g_manager));
    put<uint64_t>(g_main, 0x36e3c78, 0x5000000);
    put<uint64_t>(g_main, layout::kUiOwner, at(g_ui));
    put<uint64_t>(g_ui, layout::kUiStacks, reinterpret_cast<uint64_t>(g_screens));
    put<uint64_t>(g_main, 0x3399e18 + 0x4d8, at(g_main, kMayChange));
    put<uint64_t>(g_main, 0x3399e18 + 0x240, at(g_main, kInZone));
    put<uint64_t>(g_player, 0, at(g_main, 0x3399e18));
    put<uint16_t>(g_player, 0x6874, 1);
    put<uint64_t>(g_player, 0x19d0, reinterpret_cast<uint64_t>(g_body));
    put<uint8_t>(g_player, 0x2606, 0x80);
    g_body[0x22] = 2;

    pkp::HookSet hooks;
    pkp::kPlayAsFeature.install({at(g_main), hooks});
    assert(g_power && g_clear && hooks.size() == 3);

    // Off, no player yet, Link Play, or nobody around: nothing at all.
    frame(300);
    g_set = true;
    frame(300);
    put<uint64_t>(g_manager, 0x38, at(g_player));
    frame(300);
    resident(g_far, 3, 400, 88, 900.f);
    resident(g_near, 90, 300, 77, -200.f);
    resident(g_ditto, 5, 0x46, 99, 10.f);   // the nearest, but a form of the game's own
    g_online = true;
    frame(300);
    g_online = false, g_testing = false;
    frame(300);
    g_testing = true;
    assert(!g_packs && !g_changes && form() == 1 && drains());

    // The nearest is chosen, and worn once its motions are there and the game allows a change.
    frame(300);
    assert(g_packs == 1 && form() == 1);
    g_loaded = true, g_may = false;
    frame(300);
    g_may = true, g_zone = true;
    frame(300);
    put<uint8_t>(g_player, 0x39ae, 1);      // an event holds the form
    g_zone = false;
    frame(300);
    assert(form() == 1 && drains());
    put<uint8_t>(g_player, 0x39ae, 0);
    frame(2);
    assert(form() == 300 && !drains());     // no power is taken for our form
    resident(g_far, 3, 400, 88, 0.f);
    frame(500);
    assert(form() == 300 && g_changes == 1);

    // X (the menu) keeps it. A tool's button gives the human body, once, and the look returns after a quiet time.
    g_buttons = kX, frame(5);
    assert(form() == 300);
    g_buttons = kZR, frame(1);
    assert(form() == 1 && drains());
    frame(300);
    g_buttons = 0, frame(100);
    assert(form() == 1 && g_changes == 2);
    for (const uint32_t hand : {0x6927u, 0x57c8u}) {   // food or a material, a block or furniture
        put<uint8_t>(g_player, hand, hand == 0x6927 ? 1 : 2);
        frame(300);
        assert(form() == 1);
        put<uint8_t>(g_player, hand, 0);
    }
    put<uint32_t>(g_player, 0x57c8, 1);   // the game's other states do not count
    frame(30);
    assert(form() == 300 && g_packs == 1);

    // A goes to the game first: when a talk comes of it, the game gives the human body itself. Else the mod does, a moment later.
    g_buttons = kA, frame(2), g_buttons = 0, frame(20);
    assert(form() == 300);
    put<uint16_t>(g_player, 0x6874, 1), g_may = false;
    frame(400);
    assert(form() == 1);
    g_may = true;
    frame(200);
    assert(form() == 300);
    g_buttons = kA, frame(1), g_buttons = 0, frame(28);
    assert(form() == 300);
    frame(3);
    assert(form() == 1);
    frame(190);
    assert(form() == 300);

    // A press while the body is still being built is kept until it is complete, but not for ever.
    g_body[0x22] = 0;
    g_buttons = kZR, frame(1), g_buttons = 0, frame(10);
    assert(form() == 300);
    g_body[0x22] = 2, frame(1);
    assert(form() == 1);
    frame(190);
    g_body[0x22] = 0, g_buttons = kZR, frame(1), g_buttons = 0, frame(310);
    assert(form() == 1);
    g_body[0x22] = 2, frame(190);
    assert(form() == 300);

    // An event, or a new town, gives the human body itself; the look returns with no second request for the motions.
    put<uint16_t>(g_player, 0x6874, 1);
    frame(170);
    assert(form() == 1);
    frame(15);
    assert(form() == 300 && g_packs == 1);

    // Behind an open screen nothing is asked, whatever is pressed or switched; what is left to do follows when it closes.
    g_screens[1] = 1;
    g_buttons = kA | kZR, frame(100), g_buttons = 0;
    g_set = false, frame(400);
    assert(form() == 300 && g_packs == 1);
    g_screens[1] = 0, frame(1);
    assert(form() == 1);

    // Link Play or the switch: human, and the motions stay, as an action of the player may have them still. On again: the resident
    // nearest now, here the same, with no second request.
    resident(g_far, 3, 400, 88, 900.f);
    g_set = true;
    frame(400);
    assert(form() == 300 && g_packs == 1);
    for (bool* no : {&g_online, &g_set}) {
        *no = no == &g_online;
        frame(400);
        assert(form() == 1 && g_packs == 1);
        *no = no != &g_online;
        frame(400);
        assert(form() == 300 && g_packs == 1 && !g_far_packs);
    }

    // Another resident: its motions as well; those of the first stay to the end.
    g_set = false, frame(10);
    resident(g_far, 3, 400, 88, 0.f);
    g_set = true, frame(800);
    assert(form() == 400 && g_packs == 1 && g_far_packs == 1);
    // A new town: the game has unloaded all, so they are asked for again before the look returns.
    put<uint16_t>(g_player, 0x6874, 1), g_packs = g_far_packs = 0;
    Ctx town{};
    assert(g_clear(&town, 0, nullptr) == 0);
    frame(300);
    assert(form() == 400 && !g_packs && g_far_packs == 1);
    g_set = false, frame(10);
    resident(g_far, 3, 400, 88, 900.f);
    g_set = true, frame(800);
    assert(form() == 300 && g_packs == 1);
    resident(g_far, 3, 400, 88, 0.f);
    // Eight different ones are the most per town: then the nearest of those, not a new one.
    for (uint16_t id = 101; id <= 107; ++id) {
        g_set = false, frame(10);
        put<uint16_t>(g_far, 0x3c68, id);
        g_set = true, frame(800);
        assert(form() == (id < 107 ? 400 : 300) && g_packs == 1);
    }

    // One of the game's own forms is not touched.
    put<uint16_t>(g_player, 0x6874, 0x1f);
    g_buttons = kA, frame(3), g_buttons = 0, frame(300);
    assert(form() == 0x1f && drains());
}
