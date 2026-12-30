// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// The Item Finder and its tab on a made-up town, laid out as main 3.0.0 reads it (addresses at each field).
#undef NDEBUG
#include <sys/mman.h>

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "mods/pkp_cheats.h"
#include "nxrt/host.h"
#include "ui/pkp_item_edit.h"
#include "ui/pkp_item_finder.h"
#include "ui/pkp_options_model.h"

using namespace nxrt::games::pkp;
using settings::Key;

namespace {
uint8_t* g_mem;
constexpr uint64_t kSave = 0x4000000, kWorldAt = 0x6000000, kPool = 0xd000000, kOther = 0xe000000, kSize = 0xf000000;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
template <class T> T& at(uint64_t offset) { return *reinterpret_cast<T*>(g_mem + offset); }
bool g_on = true, g_tabs = false, g_chest = false, g_offline = true;
int g_lines, g_slices;
void log_line(const char*, ...) { ++g_lines; }
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();

struct Type { int type, slots, first_slot, places, first_record; };   // main + 0x29531b0, 0x29531f8, 0x2953240, 0x2953288
constexpr Type kTypes[] = {{1, 20, 0, 271, 0}, {2, 60, 9055, 256, 749}, {8, 120, 1170, 1, 290}, {0x10, 20, 6508, 32, 645}, {0x15, 20, 7210, 32, 711},
                           {0x1b, 80, 1308, 64, 1294}, {0x1d, 20, 29291, 64, 1422}, {0x1e, 20, 24671, 32, 1262}, {0x22, 20, 30696, 32, 1552}};
const Type& type_of(int t) {
    for (const Type& k : kTypes) if (k.type == t) return k;
    assert(!"no such type");
    return kTypes[0];
}
bool shared(int t) { return t == 8 || t == 0x1b; }   // main + 0x294ff00: 0 = the store of all towns
void put(int t, int id, int slot, uint32_t item, uint32_t count) {
    const Type& k = type_of(t);
    // 0x61aaf0..0x61ab08: the two stores; 0x31d3a4: the item word at slot + 8; the count after it
    const uint64_t s = kSave + (shared(t) ? 0x1402e40 : 0x1417e78) + (k.first_slot + id * k.slots + slot) * 16ull;
    at<uint32_t>(s + 8) = item | 5u << 13;   // a color: not a part of the number
    at<uint8_t>(s + 12) = static_cast<uint8_t>(count);
}
int g_parts;
void box(int t, int id, int x, int y, int z, uint32_t part) {
    const uint64_t r = kSave + 0xa310e8 + (type_of(t).first_record + id) * 16ull;   // 0x7da6b4..0x7da6cc
    at<uint8_t>(r + 0xe) = 1, at<uint16_t>(r + 8) = x, at<uint16_t>(r + 10) = y, at<uint16_t>(r + 12) = z;   // 0x7da700..0x7da730
    // Its part: 0x7daf7c..0x7dafb8, the handle by 0x1c49f4 below
    const uint32_t handle = ++g_parts;
    at<uint32_t>(kPool + 0x640020) = 0x1000;
    at<uint32_t>(kPool + 0x18 + handle * 4) = handle + 7;
    at<uint32_t>(kOther + 0x100000 + (handle + 7) * 16 + 4) = part | static_cast<uint32_t>(x & 31) << 13;   // 0x1bd83c
    at<uint16_t>(kOther + 0x200000 + ((x >> 5) + (z >> 5) * 64) * 2) = 3;   // 0x7daf88: the chunk
    at<uint32_t>(kOther + 0x300000 + ((y << 10 | (z & 31) << 5 | (x & 31)) * 4)) = handle;
}
void player(float x, float y, float z, float look_x, float look_z) {   // cells
    float* p = &at<float>(kSave + 0x75fb10);                            // 0x3129c8
    p[0] = x * 100 - 102350, p[1] = y * 100, p[2] = z * 100 - 102350;
    float* camera = &at<float>(kOther + 0x400000 + 0x10);               // 0x866d4: one load; + 0x50 look-at, + 0x60 eye
    camera[0x50 / 4] = 500 + look_x * 300, camera[0x58 / 4] = 700 + look_z * 300, camera[0x60 / 4] = 500, camera[0x68 / 4] = 700;
}
std::string value(options_detail::TabModel& t, int i) {
    char text[64];
    Ctx c{};
    options_detail::g_draw_ctx = &c;
    const std::string s = t.value_text(i, t.cur[i], text, sizeof text);
    options_detail::g_draw_ctx = nullptr;
    return s;
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
namespace games::pkp {
bool settings::get_bool(Key k) {
    if (k == Key::BoxTabs) return g_tabs;
    if (k == Key::CheatersChest) return g_chest;
    assert(k == Key::Testing || k == Key::ItemFinder);
    return g_on;
}
bool cheats::offline_now() { return g_offline; }
namespace guest { uint64_t scratch_top() { return base() + kOther + 0x10000; } }
void item_edit::name_of(::Ctx*, uint32_t id, char* out, size_t len) {
    const char* const names[] = {"", "zinc ore", "<b>apple</b>", "marine chest", "wall storage box", ""};
    if (id < 6) std::snprintf(out, len, "%s", names[id]);
    else std::snprintf(out, len, "item %05u", id);
}
}
}
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    const uint64_t* x = c->x;
    const auto rd16 = [](uint64_t o) { return at<uint16_t>(o); };
    switch (fn - base()) {
        case 0x61a9c4: {   // 0x61aa1c..0x61aa50
            ++g_slices;
            const uint32_t t = x[1] & 0xff, size = rd16(0x29531b0 + t * 2);
            assert(t - 1 <= 0x22 && t != 4 && !(x[3] & 1));
            *reinterpret_cast<uint32_t*>(x[5]) = size;
            *reinterpret_cast<uint32_t*>(x[4]) = (t - 0x1b < 2 ? 0 : size * static_cast<uint32_t>(x[2])) + rd16(0x29531f8 + t * 2);
            c->x[0] = base() + kSave + (shared(t) ? 0x1402e40 : 0x1417e78);
            break;
        }
        case 0x80e2d8: {   // one room, over the rooms' own cells (0x80e2fc..0x80e35c)
            const float* p = reinterpret_cast<const float*>(x[0]);
            const int cx = static_cast<int>((p[0] + 102400) / 100), cz = static_cast<int>((p[2] + 102400) / 100);
            c->x[0] = cx >= 0x720 && cx < 0x7c0 && cz >= 0x7a0 && cz < 0x7c0 ? 1 + (cx - 0x720) / 32 : 0;
            break;
        }
        case 0x1c49f4:   // 0x1c4a00..0x1c4a54
            assert(x[0] == base() + kPool && x[1] == 3);
            c->x[0] = at<uint32_t>(kOther + 0x300000 + ((x[3] << 10 | x[6] << 5 | x[5]) * 4));
            break;
        case 0x11958: c->x[0] = x[0] == 0xabc ? 3 : x[0] == 0x123 ? 4 : 0; break;
        default: assert(!"a game function the finder should not call");
    }
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    for (const Type& k : kTypes) {
        at<uint16_t>(0x29531b0 + k.type * 2) = k.slots, at<uint16_t>(0x29531f8 + k.type * 2) = k.first_slot;
        at<uint16_t>(0x2953240 + k.type * 2) = k.places, at<uint16_t>(0x2953288 + k.type * 2) = k.first_record;
    }
    HookSet hooks;
    kItemFinderFeature.install({base(), hooks});
    assert(hooks.size() == 0);
    Ctx c{};
    auto& tab = options_detail::item_finder_tab();
    tab.open(&c), tab.shown(&c);   // the title: no save
    assert(tab.count() == 1 && value(tab, 0) == "Not in Your Town");

    at<uint64_t>(0x36e3e78) = base() + kSave;               // 0x61aaac: the save root
    at<uint64_t>(0x36e3c50) = base() + kOther;              // the game state; + 0x30 the stage (0x80a39c)
    at<uint8_t>(kOther + 0x30) = 3;
    at<uint64_t>(0x36e3e90) = base() + kOther + 0x400000;   // the camera manager
    at<uint64_t>(layout::kWorld) = base() + kWorldAt;
    at<uint64_t>(kWorldAt + 0x6c050b0) = base() + kPool;    // 0x7daf6c
    at<uint64_t>(kWorldAt + 0x6000030) = base() + kOther + 0x200000;   // 0x7daf5c
    at<uint64_t>(0x35fa528) = base() + kOther + 0x20, at<uint64_t>(kOther + 0x20) = base() + kOther + 0x100000;   // 0x7dafbc, 0x7dafc0
    player(1000, 10, 1000, 0, 1);

    tab.open(&c), tab.shown(&c);
    assert(tab.count() == 1 && value(tab, 0) == "None Found");

    // Item 1 in a chest 12 cells ahead, a big box 3 to the right and 4 higher, a pod, a box in a building; 2 beside it.
    box(1, 0, 1000, 10, 1012, 0xabc), put(1, 0, 0, 1, 99), put(1, 0, 19, 1, 35), put(1, 0, 3, 2, 7);
    box(2, 255, 997, 14, 1000, 0x123), put(2, 255, 59, 1, 5);
    box(0x10, 2, 0x725, 6, 0x7a5, 0x555), put(0x10, 2, 0, 1, 4);
    put(0x1b, 0, 79, 1, 8);
    put(8, 0, 119, 1, 50);                  // the Cheaters Chest: its switch is off
    put(1, 270, 0, 1, 9), put(1, 7, 0, 1, 9);   // numbers no box has: 270 is the first tab of box 0
    put(1, 0, 4, 5, 3);                     // no name: not an item
    g_slices = 0;
    tab.open(&c);
    assert(g_slices == 0);
    kItemFinderFeature.game_frame(&c);
    assert(g_slices > 0 && item_finder::items() == 0);   // a part each frame
    for (int f = 0; f < 20; ++f) kItemFinderFeature.game_frame(&c);
    assert(item_finder::items() == 2);
    const int slices = g_slices;
    for (int f = 0; f < 20; ++f) kItemFinderFeature.game_frame(&c);
    assert(g_slices == slices);             // read once
    tab.shown(&c);
    assert(tab.count() == 3 && value(tab, 0) == "Page 1 of 1" && value(tab, 1) == "Apple" && !std::strcmp(tab.desc(1), "7 in 1 box."));
    assert(!std::strcmp(tab.label(2), "Marine Chest: 7") && value(tab, 2) == "12 Ahead");
    assert(options_detail::pick_keep(tab, 1, 1) == 1);
    tab.shown(&c);
    assert(value(tab, 1) == "Zinc Ore" && tab.count() == 6 && !tab.changed());
    assert(!std::strcmp(tab.desc(1), "151 in 4 boxes, nearest first."));
    assert(!std::strcmp(tab.label(2), "Portal Pod: 8") && value(tab, 2) == "In Every Town");
    assert(!std::strcmp(tab.label(3), "Wall Storage Box: 5") && value(tab, 3) == "3 Right");
    assert(!std::strcmp(tab.desc(3), "3 blocks to the right, 4 higher. Ahead is where the camera looks."));
    assert(!std::strcmp(tab.label(4), "Marine Chest: 134") && value(tab, 4) == "12 Ahead");
    assert(!std::strcmp(tab.label(5), "Box: 4") && value(tab, 5) == "In a Building");
    assert(std::string(tab.desc(0)).find("Apple to Zinc Ore.") != std::string::npos);

    // Box Tabs shows what is in a tab's number; the chest counts when it is on.
    item_finder::Found f;
    g_tabs = g_chest = true;
    item_finder::find(&c, 1, &f);
    assert(f.boxes == 5 && f.total == 151 + 9 + 50 && f.box[3].count == 143 && !std::strcmp(f.box[1].name, "Cheaters Chest"));
    g_tabs = g_chest = false;

    // The eight directions, against the game's own turn of the stick: right of the camera's yaw is (-cos, sin) (0xae74d0..0xae74e4).
    using item_finder::Where;
    for (int yaw = 0; yaw < 360; yaw += 15)
        for (int turn = 0; turn < 8; ++turn) {
            const float a = yaw * 3.14159265f / 180, s = std::sin(a), k = std::cos(a), t = turn * 3.14159265f / 4;
            const float ahead = std::cos(t) * 20, right = std::sin(t) * 20;
            player(1000 - (ahead * s - right * k), 10, 1012 - (ahead * k + right * s), s, k);
            item_finder::find(&c, 2, &f);
            assert(f.box[0].where == static_cast<Where>(turn) && f.box[0].blocks == 20);
        }

    // In the building: its box is near, the others are outdoors.
    player(0x724, 6, 0x7a5, 0, 1);
    item_finder::find(&c, 1, &f);
    assert(f.box[1].count == 4 && f.box[1].blocks == 1 && f.box[2].where == Where::Outdoors);
    player(1000, 10, 1000, 0, 1);

    // More boxes than rows: the nearest eight, in order. More items than a page.
    for (int i = 0; i < 12; ++i) box(1, 20 + i, 1000, 10, 1040 - i, 0xabc), put(1, 20 + i, 0, 6, i + 1);
    for (int i = 0; i < 60; ++i) put(2, 255, i, 100 + i, 1);
    tab.open(&c), tab.shown(&c);
    assert(item_finder::items() == 63 && tab.shape(0).hi == 1 && tab.shape(1).hi == 49);
    item_finder::find(&c, 6, &f);
    assert(f.boxes == 12 && f.shown == 8 && f.total == 78 && f.box[0].blocks == 29 && f.box[7].blocks == 36 && f.box[7].count == 5);
    tab.pick(0, 1), tab.shown(&c);
    assert(value(tab, 0) == "Page 2 of 2" && tab.cur[1] == 0 && tab.shape(1).hi == 12);

    assert(g_lines < 60);
    assert(!mprotect(g_mem + kSave, 0x1a00000, PROT_READ));   // it only reads the save
    tab.open(&c), tab.shown(&c);
    assert(tab.count() > 2);

    // Not on an island, not in Link Play, not when it is off.
    for (int stage : {0, 0xb, 0xc, 0x11}) {
        at<uint8_t>(kOther + 0x30) = static_cast<uint8_t>(stage);
        tab.open(&c), tab.shown(&c);
        assert(tab.count() == 1 && value(tab, 0) == "Not in Your Town");
    }
    at<uint8_t>(kOther + 0x30) = 3;
    for (bool* off : {&g_on, &g_offline}) {
        *off = false;
        tab.open(&c);
        g_slices = 0;
        kItemFinderFeature.game_frame(&c), tab.shown(&c);
        assert(tab.count() == 1 && g_slices == 0);
        *off = true;
    }
    std::puts("item finder ok");
}
