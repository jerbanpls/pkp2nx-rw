// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs Resident Finder on a made-up town. The pointers and the map's stack frame are laid out as main 3.0.0 reads them (addresses below).
#include <sys/mman.h>

#include <cassert>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/host.h"
#include "ui/pkp_resident_finder.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;

namespace {
uint8_t* g_mem;
constexpr uint64_t kSize = 0x18000000, kOwnSize = 0x2000000020;   // 0x1079994: 32 by 32
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t save() { return base() + 0x4000000; }
uint64_t world() { return base() + 0x8000000; }
uint64_t objects() { return base() + 0x11000000; }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }
uint64_t players() { return objects() + 0x10000; }
uint64_t state() { return objects() + 0x400000; }
uint64_t page() { return objects() + 0x1000; }
uint64_t map_sp() { return objects() + 0x2000; }
uint64_t actor(int slot) { return objects() + 0x100000 + slot * 0x10000; }

std::map<uint64_t, nxrt::SiteHookFn> g_hooks;
bool g_on = true, g_testing = true, g_online, g_explored = true;
struct Face { float x, y, z; uint32_t picture; uint64_t size; };
std::vector<Face> g_faces;

bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
void log_line(const char*, ...) {}
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();

// 0x107986c: x0 the arguments, x2 position x and y, x3 z and w, w4 the picture. Not on the map (0x10798f4): it draws nothing.
void map_face(Ctx c) {
    assert(c.x[0] == map_sp() + 0x10 && c.x[4]);
    if (!g_explored) return;
    Face f{};
    std::memcpy(&f.x, &c.x[2], 8), std::memcpy(&f.z, &c.x[3], 4);
    f.picture = c.x[4];
    c.x[9] = kOwnSize;
    assert(g_hooks.at(base() + L::kMapFaceSize)(&c, 0, nullptr) == 0);
    f.size = c.x[9];
    g_faces.push_back(f);
}
// 0x10788c0: x29 = sp + 0x40; the map at x29 - 0x10, the arguments at sp + 0x10. It draws one resident of its own, then ends.
void draw_map() {
    g_faces.clear();
    Ctx c{};
    c.x[0] = map_sp() + 0x10, c.x[4] = 5;
    if (at<uint64_t>(map_sp() + 0x30)) map_face(c);
    c.x[29] = map_sp() + 0x40;
    const Ctx before = c;
    assert(g_hooks.at(base() + L::kMapFacesEnd)(&c, 0, nullptr) == 0 && !std::memcmp(&c, &before, sizeof c));
    if (!g_faces.empty()) assert(g_faces[0].size == kOwnSize && g_faces[0].picture == 5);
}
void open_entry(uint16_t creature, uint32_t kind = 0) {
    at<uint32_t>(page() + 0x90) = 2, at<uint32_t>(page() + 0xa4) = kind, at<uint16_t>(page() + 0xa8) = creature;   // 0x10a70c0
    Ctx c{};
    c.x[0] = page();
    assert(g_hooks.at(base() + L::kDexPageFrame)(&c, 0, nullptr) == 0 && c.x[0] == page());
}
// The manager's list 0x2a8478: + 0x58 + slot * 8; the place 0x6e2d54: save + 0x855ce0 + chara * 0x30 + 0x10.
void resident(int slot, uint32_t chara, uint16_t creature, float x, float y, float z) {
    at<uint64_t>(players() + 0x58 + slot * 8) = actor(slot);
    at<uint32_t>(actor(slot) + 0x3a9c) = chara, at<uint16_t>(actor(slot) + 0x3c68) = creature;
    const float pos[4] = {x, y, z, 1};
    std::memcpy(reinterpret_cast<void*>(save() + 0x855ce0 + chara * 0x30 + 0x10), pos, sizeof pos);
}
bool says(const char* part) {
    const char* s = pkp::resident_finder::status();
    return s && std::strlen(s) < 160 && std::strstr(s, part);
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
uint32_t hook_add_entry(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::ResidentFinder || k == Key::Testing); return k == Key::Testing ? g_testing : g_on; }
uint64_t guest::scratch_top() { return objects() + 0x10000 - 0x100; }
}  // namespace nxrt::games::pkp

extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    const uint64_t f = fn - base();
    const float* pos = reinterpret_cast<const float*>(c->x[0]);
    if (f == L::kIsOnline) c->x[0] = g_online;
    else if (f == L::kActorCreature) c->x[0] = at<uint16_t>(actor(at<uint16_t>(c->x[0]) & 0x7f) + 0x3c68);                 // 0x2ac698
    else if (f == L::kRoomAt) c->x[0] = (pos[0] + 102400) / 100 >= 0x720 && (pos[0] + 102400) / 100 < 0x7c0 ? 3 : 0;      // 0x80e2d8, x only
    else if (f == L::kParkedAt) c->x[0] = pos[0] >= 96650 && pos[0] <= 97050;                                             // 0xa3fdd4, x only
    else if (f == L::kCreatureFace) c->x[0] = c->x[0] + 1000;                                                             // 0xba635c
    else if (f == L::kMapFace) map_face(*c);
    else assert(!"a game function the mod should not call here");
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    at<uint64_t>(base() + L::kGameState) = state(), at<uint64_t>(base() + L::kPlayerManager) = players();
    at<uint64_t>(base() + L::kSaveRoot) = save(), at<uint64_t>(base() + L::kWorld) = world();
    at<uint32_t>(state() + L::kTripRecord) = L::kTripRecordReady, at<uint8_t>(state() + L::kStateStage) = 3;
    at<uint64_t>(map_sp() + 0x30) = objects() + 0x3000;
    resident(2, 700, 25, 1500, 500, -2500);
    resident(3, 701, 30, 0x730 * 100 - 102350, 500, 0);
    resident(9, 702, 40, 96900, 0, 96900), resident(10, 703, 40, 100, 200, 300), resident(127, 704, 40, 400, 500, 600);
    resident(5, 705, 50, 0, 500, 0);
    at<uint8_t>(actor(5) + L::kActorRemovedStateOff) = 8;

    pkp::HookSet hooks;
    pkp::resident_finder::kResidentFinderFeature.install({base(), hooks});
    assert(hooks.size() == 3);

    // Off, by its own switch or the tab's: an entry is not remembered and the map is the game's.
    for (bool* sw : {&g_on, &g_testing}) {
        *sw = false;
        open_entry(25), draw_map();
        *sw = true;
        draw_map();
        assert(g_faces.size() == 1 && !pkp::resident_finder::status());
    }

    // On: one picture more, after the game's own, twice as large, at the resident's place.
    open_entry(25);
    assert(!pkp::resident_finder::status());
    draw_map();
    assert(g_faces.size() == 2 && g_faces[1].size == (64ull << 32 | 64) && g_faces[1].picture == 1025);
    assert(g_faces[1].x == 1500 && g_faces[1].y == 500 && g_faces[1].z == -2500 && says("large picture"));
    open_entry(30, 2);   // a new registration does not change it
    draw_map();
    assert(g_faces.size() == 2 && g_faces[1].picture == 1025);
    g_explored = false, draw_map();
    assert(g_faces.empty() && says("does not show"));
    g_explored = true;

    // More than one of the same: each that is outdoors. Indoors, leaving, or not here: none, and the row says so.
    open_entry(40, 1), draw_map();
    assert(g_faces.size() == 3 && g_faces[1].x == 100 && g_faces[2].x == 400 && says("large picture"));
    open_entry(30), draw_map();
    assert(g_faces.size() == 1 && says("indoors"));
    open_entry(50), draw_map();
    assert(g_faces.size() == 1 && says("not in this town"));

    // Not in Link Play, on a Cloud Island, or while the widget has no map.
    open_entry(25);
    g_online = true, draw_map();
    assert(g_faces.size() == 1);
    g_online = false, at<uint8_t>(state() + L::kStateStage) = L::kStageCloudIsland, draw_map();
    assert(g_faces.size() == 1);
    at<uint8_t>(state() + L::kStateStage) = 3, at<uint64_t>(map_sp() + 0x30) = 0, draw_map();
    assert(g_faces.empty());
}
