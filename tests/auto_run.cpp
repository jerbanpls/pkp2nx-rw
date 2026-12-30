// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Auto-Run against the player's controller of main 3.0.0 as 0x789a94 works: the input lock first (0x789c54), then the raw stick
// (0x789cb0 to 0x789ce8) with x - 127 in s9 and y in w0 at the hook, then y - 127 (0x789d0c). A stick at rest is 127, 127.
#undef NDEBUG
#include <sys/mman.h>

#include <cassert>
#include <cstring>
#include <initializer_list>

#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "mods/pkp_auto_run.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
using pkp::settings::Key;

namespace {
constexpr uint64_t kBase = 0x1000000000;
constexpr uint64_t kL3 = 1 << 4, kA = 1 << 0, kB = 1 << 1, kX = 1 << 2, kR = 1 << 7, kZR = 1 << 9, kR3 = 1 << 5;
nxrt::SiteHookFn g_stick;
bool g_set = true, g_testing = true, g_online, g_locked;
uint64_t g_buttons;
alignas(8) uint8_t g_controller[0x480];
void quiet(const char*, ...) {}
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = quiet; h.readable = [](uint64_t, uint64_t) { return true; }; return h; }();

struct Move { int x, y; };
// One frame of the game with the stick at x, y (0..255, up is 0); the move the game makes of it, or none while it is locked.
Move frame(int x = 127, int y = 127, uint8_t pad = 0) {
    Ctx tick{};
    pkp::kAutoRunFeature.game_frame(&tick);
    if (g_locked) return {0, 0};
    if ((x - 127) * (x - 127) + (y - 127) * (y - 127) <= 0xfff) x = y = 127;   // 0x126c470
    g_controller[0xf5] = pad;                                                  // 0x789cb0: ldrb w1, [x19, #0xf5]
    Ctx c{};
    std::memset(&c, 0x5a, sizeof c);
    c.x[19] = reinterpret_cast<uint64_t>(g_controller);
    c.x[0] = static_cast<uint32_t>(y);
    c.v[9].f[0] = static_cast<float>(x) - 127.0f;
    const Ctx was = c;
    assert(g_stick(&c, 0, nullptr) == 0);
    const Move m{static_cast<int>(c.v[9].f[0]), static_cast<int>(static_cast<uint32_t>(c.x[0])) - 127};
    c.x[0] = was.x[0];
    assert(!std::memcmp(&c, &was, sizeof c));   // nothing else changes
    return m;
}
// The camera manager with two cameras: the follow camera and the photo camera.
uint8_t* g_manager;
void active_camera(int8_t index) { g_manager[0xd08] = static_cast<uint8_t>(index); }
bool runs(Move m) { return m.x == 0 && m.y == -127; }
bool stands(Move m) { return m.x == 0 && m.y == 0; }
Move press(uint64_t buttons) {
    g_buttons = 0, frame();
    g_buttons = buttons;
    frame();
    g_buttons = 0;
    return frame();
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { assert(a == kBase + 0x789cf0); g_stick = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::AutoRun || k == Key::Testing); return k == Key::AutoRun ? g_set : g_testing; }
}  // namespace nxrt::games::pkp
extern "C" uint64_t pkp_pad_buttons(void) { return g_buttons; }
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) { assert(fn == kBase + pkp::layout::kIsOnline); c->x[0] = g_online; }

int main() {
    const uint64_t page = (kBase + pkp::layout::kCameraManager) & ~uint64_t{0xfff};
    assert(mmap(reinterpret_cast<void*>(page), 0x1000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0) == reinterpret_cast<void*>(page));
    void* const heap = mmap(nullptr, 0x2000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    assert(heap != MAP_FAILED);
    g_manager = static_cast<uint8_t*>(heap);
    std::memcpy(reinterpret_cast<void*>(kBase + pkp::layout::kCameraManager), &g_manager, 8);
    uint64_t* const functions = reinterpret_cast<uint64_t*>(g_manager + 0x1000);   // of each camera: its table
    functions[0] = 0x1234, functions[1] = kBase + 0x3396e60;
    const uint64_t* const cameras[2] = {&functions[0], &functions[1]};
    std::memcpy(g_manager + 0xc98, cameras, sizeof cameras);
    pkp::HookSet hooks;
    pkp::kAutoRunFeature.install({kBase, hooks});
    assert(g_stick && hooks.size() == 1);

    // Off, with Testing off, or in Link Play: the game's own stick, always.
    for (bool* no : {&g_set, &g_testing}) { *no = false; assert(stands(press(kL3)) && stands(frame())); *no = true; }
    g_online = true;
    assert(stands(press(kL3)) && stands(frame()));
    g_online = false;

    // Not in photo mode, whose camera has the button too.
    active_camera(1);
    assert(stands(press(kL3)) && stands(frame()));
    active_camera(0);

    // On until the button again, which ends it as it goes down, however short. A long press does not start it.
    assert(runs(press(kL3)) && runs(frame()));
    g_buttons = kL3;
    assert(stands(frame()));
    g_buttons = 0;
    assert(stands(frame()) && stands(frame()));
    g_buttons = kL3;
    for (int i = 0; i < 30; ++i) assert(stands(frame()));
    g_buttons = 0;
    assert(stands(frame()) && runs(press(kL3)));

    // Moving the stick ends it, at once and for good; a stick inside the dead zone does not. The second player's is not touched.
    g_buttons = 0;
    assert(runs(frame(150, 100)) && stands(frame(127, 127, 1)));
    Move m = frame(255, 127);
    assert(m.x == 128 && m.y == 0 && stands(frame()));

    // Pressed while the stick is held: the stick leads until it is let go, then forward, then moving it ends it.
    g_buttons = kL3, frame(127, 255);
    g_buttons = 0;
    for (int i = 0; i < 50; ++i) { m = frame(127, 255); assert(m.x == 0 && m.y == 128); }
    assert(runs(frame()) && frame(127, 255).y == 128 && stands(frame()));

    // Run, jump and the camera's distance keep it; a talk's, a tool's or a menu's button ends it.
    press(kL3);
    assert(runs(press(kB)) && runs(press(kR)) && runs(press(kR3)));
    for (uint64_t b : {kA, kX, kZR}) { assert(stands(press(b)) && stands(frame())); assert(runs(press(kL3))); }

    // The game's lock (an event, a loading town): not ended by a frame or two, ended by more, and no start inside it.
    g_locked = true, frame(), frame(), g_locked = false;
    assert(runs(frame()));
    g_locked = true;
    for (int i = 0; i < 12; ++i) frame();
    press(kL3);
    g_locked = false;
    assert(stands(frame()) && stands(frame()) && runs(press(kL3)));
}
