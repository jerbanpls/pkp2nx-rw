// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs Look-At Info on a made-up world. box_frame() does what the game's 0x107aa94 does to the Nearby Habitats box, with our hook at its
// place; the calls the mod makes are checked against what the game's functions take and answered as they do.
#include <sys/mman.h>

#include <cassert>
#include <cstring>
#include <string>

#include "core/pkp_cells.h"
#include "core/pkp_feature.h"
#include "core/pkp_settings.h"
#include "nxrt/host.h"
#include "nxrt/hooks.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;
namespace nxrt::games::pkp { extern const Feature kLookAtFeature; extern const Feature kAimFeature; }

namespace {
uint8_t* g_mem;
constexpr uint64_t kSize = 0x40000000;
constexpr int kBlocks = 7, kChunk = 5, kHandle = 33, kPlayerX = 1024, kPlayerZ = 1024;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t world() { return base() + 0x10000000; }
uint64_t objects() { return base() + 0x20000000; }
uint64_t cell_words() { return base() + 0x21000000; }
uint64_t save() { return base() + 0x24000000; }
uint64_t state() { return base() + 0x28000000; }
uint64_t camera() { return base() + 0x2a000000; }
uint64_t player() { return base() + 0x2b000000; }
uint64_t actor() { return base() + 0x2b100000; }
uint64_t box() { return base() + 0x2c000000; }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }

bool g_on, g_testing = true, g_online, g_allowed = true;
uint32_t g_home, g_room;      // what the game's search finds
int g_part[3] = {-1, -1, -1};
int g_texts, g_draws, g_lookups;
std::string g_heading, g_name;
nxrt::InlineHookFn g_hook;

bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
void log_line(const char*, ...) {}
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();

uint32_t& box_state() { return at<uint32_t>(box() + 0x90); }

void box_frame() {
    Ctx c{};
    c.x[19] = box(), c.x[21] = 0;
    at<uint64_t>(box() + 0xa4) = 0;                       // 0x107aab0
    if (g_allowed) {
        at<uint32_t>(box() + 0xa4) = g_home, at<uint32_t>(box() + 0xa8) = g_room;   // 0x107aad4
        g_hook(&c, base() + L::kHomeBoxFilled, nullptr);
        if (at<uint32_t>(box() + 0xa4)) g_name = "a home", at<uint64_t>(box() + 0xb8) = 2;   // 0x107ab98: only with a home
        assert(at<uint32_t>(box() + 0xa8) == g_room || at<uint32_t>(box() + 0xa8) > 0xff);   // 0x7aa510: no room has it
    }
    const bool show = at<uint32_t>(box() + 0xa4) | at<uint32_t>(box() + 0xa8), up = box_state() - 1 < 2;   // 0x107aaec .. 0x107ab24
    if (show && !up) box_state() = 1;
    else if (!show && up) box_state() = 4, g_name.clear();   // the end of the hide: 0x107a960
    else if (up) box_state() = 2;
}

void frames(int n) {
    for (Ctx c{}; n; --n) {
        pkp::kLookAtFeature.game_frame(&c);
        box_frame();
    }
}

void block(int x, int y, int z, uint16_t id) {   // all in the player's column of 32 x 32
    at<uint16_t>(cell_words() + kChunk * 0x60000ull + ((x & 31) | (z & 31) << 5 | y << 10) * 3) = id;
}
void view(float dx, float dy, float dz) {   // the eye is behind the player, along the way it looks
    const float look[3] = {kPlayerX * 100.f - 102350.f, 1130.f, kPlayerZ * 100.f - 102350.f}, d[3] = {dx, dy, dz};
    for (int i = 0; i < 3; ++i) at<float>(camera() + 0x10 + 0x50 + i * 4) = look[i], at<float>(camera() + 0x10 + 0x60 + i * 4) = look[i] - d[i] * 600.f;
}
void resident(float x, float y, float z) {
    const uint64_t r = save() + 0x855ce0 + 12 * 0x30;
    at<float>(r + 0x10) = x, at<float>(r + 0x14) = y, at<float>(r + 0x18) = z;
    at<uint16_t>(r + 0x24) = 321;
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_entry(uint64_t, SiteHookFn, void*) { return 1; }
uint32_t hook_add_mid(uint64_t, SiteHookFn, void*) { return 1; }
uint32_t hook_add_call(uint64_t, SiteHookFn, void*) { return 1; }
uint32_t hook_add_inline(uint64_t a, InlineHookFn fn, void*) { assert(a == base() + 0x107aad8); g_hook = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { return k == Key::Testing ? g_testing : k == Key::LookAt && g_on; }
int settings::get_int(Key) { return 0; }
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    const uint64_t f = fn - base();
    const uint64_t* x = c->x;
    if (f == L::kIsOnline) { c->x[0] = g_online; return; }
    if (f == L::kPartHandleAt) {   // 0x1c49f4: chunk, x and y and z of the cell
        const bool hit = static_cast<int>(x[2] * 32 + x[5]) == g_part[0] && static_cast<int>(x[3]) == g_part[1] && static_cast<int>(x[4] * 32 + x[6]) == g_part[2];
        c->x[0] = hit && x[1] == kChunk ? kHandle : 0;
        return;
    }
    if (f == 0x11958) { g_lookups++; c->x[0] = x[0] == 0x123 ? 777 : 0; return; }   // the part's item
    if (f == 0xb1d400) {   // the block's part row: + 8 its record (0xb1eb54), u16 + 6 the item (0x11a48)
        g_lookups++;
        at<uint64_t>(objects() + 0x100 + 8) = objects() + 0x200;
        at<uint16_t>(objects() + 0x200 + 6) = static_cast<uint16_t>(1000 + x[0]);
        c->x[0] = x[0] == 9 ? 0 : objects() + 0x100;
        return;
    }
    assert(x[0] == box());
    if (f == 0x107a780) { g_draws++; return; }
    g_texts++;
    if (f == 0xfb5100) { assert(x[1] == 0xb && x[2] == 64); g_heading = "Nearby Habitats"; return; }
    if (f == L::kTextString) { assert(x[1] == 0xb && x[2] == 0xa8); g_heading = reinterpret_cast<const char*>(x[3]); return; }
    assert(f == 0xfb54e0 && x[1] == 0xc && x[4] == 0 && (x[2] == 15 || x[2] == 29));
    g_name = (x[2] == 15 ? "item " : "resident ") + std::to_string(x[3]);
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    pkp::HookSet hooks;
    pkp::kAimFeature.install({base(), hooks});
    pkp::kLookAtFeature.install({base(), hooks});
    g_heading = "Nearby Habitats";
    at<uint64_t>(box() + 0xb0) = objects() + 0x300;   // five faces, u32 each
    at<uint64_t>(box() + 0xc0) = 5;
    g_on = true;
    frames(8);   // the title: nothing is there yet

    at<uint64_t>(base() + L::kGameState) = state();
    at<uint32_t>(state() + L::kTripRecord) = L::kStageRecordReady;
    at<uint64_t>(base() + L::kSaveRoot) = save();
    const uint64_t pm = objects() + 0x1000;
    at<uint64_t>(base() + L::kPlayerManager) = pm;
    at<uint64_t>(pm + L::kManagerPlayer) = player();
    at<uint64_t>(base() + 0x36e3e90) = camera();      // the camera manager: the follow camera at + 0x10 is the active one
    at<uint64_t>(camera() + 0xc98) = camera() + 0x10;
    at<uint64_t>(base() + L::kWorld) = world();
    at<uint64_t>(world() + L::kWorldChunkMap) = objects() + 0x80000;
    at<uint64_t>(world() + L::kWorldCells) = cell_words();
    for (int i = 0; i < 64 * 64; ++i) at<uint16_t>(objects() + 0x80000 + i * 2) = 0xffff;
    at<uint16_t>(objects() + 0x80000 + ((kPlayerX >> 5) + (kPlayerZ >> 5) * 64) * 2) = kChunk;
    at<uint64_t>(world() + L::kPartPool) = objects() + 0x100000;
    at<uint32_t>(objects() + 0x100000 + L::kPartPoolCap) = 1000;
    at<uint32_t>(objects() + 0x100000 + L::kPartPoolIndex + kHandle * 4) = 9;
    at<uint64_t>(base() + L::kPartRecordsGot) = objects() + 0x50;
    at<uint64_t>(objects() + 0x50) = objects() + 0x8000;
    at<uint32_t>(objects() + 0x8000 + 9 * 16 + 4) = 0xabcd1000 | 0x123;   // the part's number in the low 12 bits

    view(1, 0, 0);   // the sky
    frames(12);
    assert(!g_texts && !g_draws && box_state() == 0);

    block(kPlayerX + 3, 11, kPlayerZ, kBlocks);   // a block three cells ahead
    frames(6);
    assert(g_name == "item 1007" && g_heading == "Looking At" && box_state() == 2 && at<uint64_t>(box() + 0xb8) == 0);
    const int texts = g_texts, draws = g_draws, lookups = g_lookups;
    frames(1000);   // the same target: no text, no drawing, no lookup
    assert(g_texts == texts && g_draws == draws && g_lookups == lookups);

    g_part[0] = kPlayerX + 2, g_part[1] = 11, g_part[2] = kPlayerZ;   // furniture before it
    frames(5);
    assert(g_name == "item 777");

    at<uint64_t>(pm + L::kManagerKind2 + 8 * 100) = actor();
    at<uint32_t>(actor() + L::kResidentChara) = 12;
    resident(kPlayerX * 100.f - 102350.f + 120.f, 1090.f, kPlayerZ * 100.f - 102350.f + 30.f);   // a resident before that
    frames(5);
    assert(g_name == "resident 321" && at<uint64_t>(box() + 0xb8) == 1 && at<uint32_t>(objects() + 0x300) == 321);
    at<uint8_t>(actor() + L::kActorRemovedStateOff) = 8;
    frames(5);
    assert(g_name == "item 777" && at<uint64_t>(box() + 0xb8) == 0);
    at<uint8_t>(actor() + L::kActorRemovedStateOff) = 0;
    resident(kPlayerX * 100.f - 102350.f + 120.f, 1090.f, kPlayerZ * 100.f - 102350.f + 130.f);   // beside the line
    frames(5);
    assert(g_name == "item 777");

    g_home = 5;   // a home is near: ours goes first, and the game's comes back whole
    frames(5);
    assert(g_name == "item 777" && box_state() == 2);
    view(0, 1, 0);
    frames(5);
    assert(g_name == "a home" && g_heading == "Nearby Habitats" && box_state() == 2);
    g_home = 0;
    frames(1);
    assert(box_state() == 4);

    view(1, 0, 0);   // the game hides its info, and shows it again
    frames(6);
    assert(g_name == "item 777");
    g_allowed = false;
    frames(5);
    assert(box_state() == 4 && g_name.empty());
    g_allowed = true;
    frames(3);
    assert(box_state() == 2 && g_name == "item 777" && g_heading == "Looking At");

    for (bool* off : {&g_on, &g_testing, &g_online}) {   // off, Testing off, Link Play
        *off = !*off;
        frames(5);
        assert(box_state() == 4 && g_heading == "Nearby Habitats");
        *off = !*off;
        frames(6);
        assert(g_name == "item 777" && g_heading == "Looking At");
    }

    g_part[0] = -1;
    block(kPlayerX + 3, 11, kPlayerZ, 9);   // a block that is no item has no name
    frames(5);
    assert(box_state() == 4);
    block(kPlayerX + 3, 11, kPlayerZ, 0);
    block(kPlayerX + 9, 11, kPlayerZ, kBlocks);   // too far
    frames(5);
    assert(box_state() == 4);
    block(kPlayerX, 9, kPlayerZ, kBlocks);   // the ground
    view(0, -1, 0);
    frames(5);
    assert(g_name == "item 1007");
    return 0;
}
