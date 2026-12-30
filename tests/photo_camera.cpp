// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Free Photo Camera, on a made-up game memory laid out as the 3.0.0 code reads it (addresses beside each part).
#undef NDEBUG
#include <sys/mman.h>

#include <cassert>
#include <cmath>
#include <cstring>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_photo_camera.h"
#include "nxrt/host.h"

using namespace nxrt::games::pkp;
using settings::Key;

namespace {
constexpr uint64_t kSize = 0x4000000 + 0x7000000;   // main, then the objects (the world holds the chunk map's pointer at 0x6000030)
constexpr uint64_t kL = 1 << 6, kR = 1 << 7, kZL = 1 << 8, kZR = 1 << 9;
uint8_t* g_mem;
nxrt::SiteHookFn g_update, g_placed, g_stick;
bool g_set = true, g_testing = true, g_online;
uint64_t g_buttons;
float g_wall = 1e9f;                                 // solid from this x on
float g_player[3] = {1000.f, 500.f, 3000.f}, g_yaw;  // the eye's place in the game's own way, and where it looks
float g_stick_x, g_stick_y;                          // -1 to 1, down is positive

uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
void quiet(const char*, ...) {}
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = quiet; h.readable = readable; return h; }();

uint64_t manager() { return base() + 0x4000000; }
uint64_t cam() { return manager() + 0x730; }         // player 0's (0x97a70's caller 0x1098480: + index * 0x110 + 0x730)
uint64_t views() { return base() + 0x4010000; }
uint64_t input() { return base() + 0x4020000; }
uint64_t controller() { return base() + 0x4021000; }
uint64_t map() { return base() + 0x4030000; }
uint64_t world() { return base() + 0x4800000; }

struct Seen { float eye[3], look[3], tilt; int walk_x, walk_y; };
// One frame, in the game's order: the update (0xc25d8), the place (0x96370), the player's stick (0x789a94).
Seen frame() {
    at<float>(input() + 0x2d0) = g_stick_x, at<float>(input() + 0x2d4) = g_stick_y;   // 0x126bd7c
    at<float>(input() + 0x120 + 0x2d0) = 1.f;                                         // the second pad's: never read
    Ctx c{};
    c.x[0] = cam();
    c.v[0].f[0] = 1.f / 30;
    assert(g_update(&c, 0, nullptr) == 0 && c.x[0] == cam() && c.v[0].f[0] == 1.f / 30);

    // 0x953e4, 0x9567c..0x957a4: a tilt has a speed (+ 0xf0) and goes on from it; with no speed a held button does nothing after its first frame.
    static uint64_t before;
    const uint64_t down = g_buttons & ~before;
    before = g_buttons;
    float& speed = at<float>(cam() + 0xf0);
    if (down & kR) speed = 0.001f;
    else if (speed != 0.f && g_buttons & kR) speed += 0.001f;
    else speed = 0.f;
    at<float>(cam() + 0x88) += speed;

    if (at<uint32_t>(cam() + 0xf4) != 4) {   // 0x963dc: made anew except in state 4
        const float dir[3] = {std::sin(g_yaw), 0.f, std::cos(g_yaw)};
        for (int i = 0; i < 3; ++i) {
            at<float>(cam() + 0x50 + i * 4) = at<float>(views() + 0x49c0 + i * 4) = g_player[i];
            at<float>(cam() + 0x60 + i * 4) = at<float>(views() + 0x49d0 + i * 4) = g_player[i] + 10.f * dir[i];
        }
        at<float>(cam() + 0x5c) = at<float>(views() + 0x49cc) = 1.f;
    }
    Ctx p{};
    p.x[19] = cam();
    assert(g_placed(&p, 0, nullptr) == 0 && p.x[19] == cam());
    assert(!std::memcmp(&at<char>(cam() + 0x50), &at<char>(views() + 0x49c0), 16) && at<float>(cam() + 0x5c) == 1.f);
    assert(!std::memcmp(&at<char>(cam() + 0x60), &at<char>(views() + 0x49d0), 12));

    alignas(16) float sp[8];
    const int raw_x = 127 + static_cast<int>(g_stick_x * 127), raw_y = 127 + static_cast<int>(g_stick_y * 127);
    Ctx s{};
    s.x[19] = controller(), s.x[31] = reinterpret_cast<uint64_t>(sp), s.x[0] = raw_y;
    s.v[9].f[0] = sp[4] = static_cast<float>(raw_x - 127);   // 0x789ce0, 0x789ce4
    assert(g_stick(&s, 0, nullptr) == 0);
    assert(sp[4] == s.v[9].f[0]);                            // 0x789d40 reads the stack, 0x789d08 the register
    Seen r{{}, {}, at<float>(cam() + 0x88), static_cast<int>(sp[4]), static_cast<int>(static_cast<uint32_t>(s.x[0])) - 127};
    std::memcpy(r.eye, &at<char>(views() + 0x49c0), 12), std::memcpy(r.look, &at<char>(views() + 0x49d0), 12);
    return r;
}
Seen frames(int n) { Seen s{}; while (n--) s = frame(); return s; }
Seen chord() { g_buttons = kL | kR, frame(); g_buttons = 0; return frame(); }
bool near(float a, float b) { return std::fabs(a - b) < 0.1f; }
bool own(const Seen& s) { return !std::memcmp(s.eye, g_player, 12); }
void stick(float x, float y) { g_stick_x = x, g_stick_y = y; }
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) {
    assert(a == base() + 0x96498 || a == base() + 0x789cf0);
    (a == base() + 0x96498 ? g_placed : g_stick) = fn;
    return 1;
}
uint32_t hook_add_entry(uint64_t a, SiteHookFn fn, void*) { assert(a == base() + 0x94040); g_update = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::Testing || k == Key::PhotoCamera); return k == Key::Testing ? g_testing : g_set; }
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp
extern "C" uint64_t pkp_pad_buttons(void) { return g_buttons; }
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    if (fn - base() == layout::kIsOnline) { c->x[0] = g_online; return; }
    assert(fn - base() == 0x83ba0 && c->x[1] == 0x1180);   // {x, y, z, w, radius}, as 0x7e3f0..0x7e408 fills it
    const float* s = reinterpret_cast<const float*>(c->x[0]);
    assert(s[3] == 1.f && s[4] > 0.f);
    c->x[0] = s[0] + s[4] > g_wall;
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    HookSet hooks;
    kPhotoCameraFeature.install({base(), hooks});
    assert(g_update && g_placed && g_stick && hooks.size() == 3 && !kPhotoCameraFeature.in_vanilla);

    at<uint64_t>(base() + 0x36e3e90) = manager();
    at<uint8_t>(manager() + 0xd08) = 3, at<uint64_t>(manager() + 0xc98 + 3 * 8) = cam();   // 0x963ac..0x963c4
    at<uint64_t>(base() + 0x36e3c98) = views();                                              // 0x963e4..0x9641c
    at<uint64_t>(base() + 0x36e3c58) = input();                                              // 0x94cd0..0x94ce4
    at<uint64_t>(base() + 0x3671fd8) = world(), at<uint64_t>(world() + 0x6000030) = map();   // 0x87650..0x876d8
    for (int i = 0; i < 64 * 64; ++i) at<uint16_t>(map() + i * 2) = 0xffff;
    for (int z = 31; z < 35; ++z) for (int x = 31; x < 35; ++x) at<uint16_t>(map() + (x + z * 64) * 2) = x + z;   // -3200 to 9600
    at<uint32_t>(cam() + 0xf4) = 2;

    // Off, Testing off or Link Play: the game's own picture, tilt and walk.
    for (bool* no : {&g_set, &g_testing, &g_online}) {
        *no = !*no;
        stick(0, -1);
        assert(own(chord()) && own(frame()) && frame().walk_y == -127);
        *no = !*no;
        at<float>(cam() + 0x88) = 0.f;
    }
    // On but not let go: the same, and one of the two buttons tilts as always. ZL and ZR with them are Go Home's.
    Seen s = frame();
    assert(own(s) && s.walk_y == -127 && s.tilt == 0.f);
    g_buttons = kR, s = frames(5), g_buttons = 0;
    assert(own(s) && s.tilt > 0.f);
    g_buttons = kL | kR | kZL | kZR, frame(), g_buttons = 0, frame();
    assert(frame().walk_y == -127);

    // L + R lets it go with the tilt it had. The stick moves it by where the camera looks, and the player stands.
    at<float>(cam() + 0x88) = 0.5f;
    stick(0, 0), frame();
    g_buttons = kR, frame();
    assert(near(chord().tilt, 0.5f) && own(frame()));
    stick(0, -1), s = frames(30);
    assert(near(s.eye[0], 1000) && near(s.eye[1], 500) && near(s.eye[2], 4000) && near(s.look[2] - s.eye[2], 10) && !s.walk_x && !s.walk_y);
    stick(1, 0), s = frames(30);                                       // looking along +z, right is -x
    assert(near(s.eye[0], 0) && near(s.eye[2], 4000) && !s.walk_x);
    g_yaw = 1.5707964f, stick(0, -1), frame(), s = frames(30);         // the game's own turn is kept; the first frame still goes the old way
    assert(near(s.eye[0], 1000) && near(s.look[0] - s.eye[0], 10));
    stick(0.2f, 0.2f), g_buttons = kR, s = frames(30);                 // a stick at rest; R raises, L lowers, neither tilts
    assert(near(s.eye[0], 1000) && near(s.eye[1], 1100) && near(s.tilt, 0.5f));
    g_buttons = kL, s = frames(15), g_buttons = 0;
    assert(near(s.eye[1], 800) && near(frame().tilt, 0.5f));

    // It stays when the player is moved, in the selfie, and behind the fade between the two (nothing is made anew then).
    const float eye = s.eye[2];
    g_player[2] += 300, g_buttons = 0, stick(0, 0);
    at<uint32_t>(cam() + 0xf4) = 4, s = frames(3);
    at<uint8_t>(cam() + 0x94) = 1, at<uint32_t>(cam() + 0xf4) = 6, frame(), at<uint32_t>(cam() + 0xf4) = 2;
    assert(near(s.eye[2], eye) && near(frame().eye[2], eye) && near(frame().eye[1], 800));

    // A picture or an open list: it stands still, but stays.
    at<uint8_t>(cam() + 0xfc) = 1, stick(0, -1);
    assert(near(frames(9).eye[0], s.eye[0]) && !own(frame()));
    at<uint8_t>(cam() + 0xfc) = 0;

    // Not into a wall, but along it; out of one it already touches; not out of the town's columns, nor under or over them.
    g_wall = 2000.f, s = frames(90);
    assert(s.eye[0] > 1900 && s.eye[0] <= 1975);
    const float z = s.eye[2];
    stick(1, -1), s = frames(10);
    assert(s.eye[0] <= 1975 && s.eye[2] > z + 100);
    g_wall = 1500.f, stick(0, 1);
    assert(frames(30).eye[0] < 1475);
    g_wall = 1e9f, stick(0, -1), s = frames(900);
    assert(s.eye[0] > 9500 && s.eye[0] < 9600);
    stick(0, 1), s = frames(900);
    assert(s.eye[0] < -3100 && s.eye[0] >= -3200);
    stick(0, 0), g_buttons = kL, s = frames(200);
    assert(s.eye[1] >= 0 && s.eye[1] < 50);
    g_buttons = kR, s = frames(900), g_buttons = 0;
    assert(s.eye[1] > 12700 && s.eye[1] < 12800);

    // L + R again, the camera left standing somewhere (kind 2), closing (7), and photo mode cut off: the game's own, and the player walks.
    stick(0, -1);
    s = chord();
    assert(own(s) && s.walk_y == -127);
    assert(chord().walk_y == 0);
    at<uint8_t>(cam() + 0x94) = 2, s = frame();
    assert(own(s) && s.walk_y == -127);
    at<uint8_t>(cam() + 0x94) = 0, chord();
    at<uint32_t>(cam() + 0xf4) = 7;
    assert(own(frame()) && frame().walk_y == -127);
    at<uint32_t>(cam() + 0xf4) = 2, chord();
    at<uint8_t>(manager() + 0xd08) = 0;
    frame();
    assert(own(frame()) && frame().walk_y == -127);
    at<uint8_t>(manager() + 0xd08) = 3;

    // The second player's camera and controller are never touched.
    at<uint8_t>(cam() + 8) = 1;
    assert(own(chord()));
    at<uint8_t>(cam() + 8) = 0, chord();
    at<uint8_t>(controller() + 0xf5) = 1;
    assert(frame().walk_y == -127);
}
