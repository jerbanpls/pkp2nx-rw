// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// What's Missing on a made-up save and made-up lists: what is named, what is left out, the pages, and that nothing is written.
// The game's answers and the save are laid out from 3.0.0 main.asm: each address and offset below is written out from the code named.
#undef NDEBUG
#include <sys/mman.h>

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "core/pkp_guest.h"
#include "core/pkp_settings.h"
#include "mods/pkp_cheats.h"
__asm__(".macro mrs to, name\n.endm");   // its clock, for a log line only
#include "mods/pkp_cheats.cpp"
#include "ui/pkp_achievements.h"
#include "ui/pkp_item_edit.h"
#include "ui/pkp_missing.h"
#include "ui/pkp_options_model.h"

using namespace nxrt::games::pkp;
using settings::Key;

namespace {
uint8_t* g_mem;
constexpr uint64_t kMain = 0x4000000, kSave = 0x1500000, kSize = kMain + kSave + 0x200000;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t save() { return base() + kMain; }
uint64_t state() { return save() + kSave; }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
void log_line(const char*, ...) {}

constexpr uint64_t kItems = 0x6f3859;      // 0x314c90: + id, & 0x11
constexpr uint64_t kDex = 0x717e7c;        // 0x3f5d50: + the creature record's number (0xba0ca8)
constexpr uint64_t kHabitats = 0x71667c;   // 0x629cf0: + id * 0xc
constexpr uint64_t kCooking = 0x6ef7f4;    // 0xf55110: + id
constexpr uint64_t kTab3 = 0x6ed4be, kTab4 = 0x6ed4bf;   // 0xb7d6ec, 0xb7d6f0: bit 1

// Tables: manager *(main + 0x36e3e38), count + 0x2e50, table at + 0x10 + offset, vtable [0x38](0) -> rows, [0x30](id) -> row, record
// *(row + 8) (0xb9b464..0xb9b4b4). The items' at 0x6f8, the cooking list's at 0x380 (0xf575dc).
constexpr uint64_t kRowsFn = 0x100, kRowFn = 0x200;
uint64_t g_heap;
uint64_t make(uint64_t n) { const uint64_t a = g_heap; g_heap += (n + 15) & ~15ull; return a; }
struct Table { uint64_t object; uint64_t rows[6001]; };
Table g_item, g_cook;
void make_table(Table& t, uint64_t manager, uint64_t off) {
    t.object = make(8);
    at<uint64_t>(t.object) = make(0x40);
    at<uint64_t>(at<uint64_t>(t.object) + 0x38) = base() + kRowsFn;
    at<uint64_t>(at<uint64_t>(t.object) + 0x30) = base() + kRowFn;
    at<uint64_t>(manager + 0x10 + off) = t.object;
}
uint64_t record(Table& t, int id) {
    const uint64_t rec = make(0x40);
    t.rows[id] = make(16);
    at<uint64_t>(t.rows[id] + 8) = rec;
    return rec;
}
uint64_t text(const char* s) {
    const uint64_t a = make(std::strlen(s) + 1);
    std::strcpy(reinterpret_cast<char*>(a), s);
    return a;
}
uint64_t g_names[4001];   // by name id
int g_name_ids = 0;
void item(int id, const char* name, int category = 1, int group = 1, int pack = 0) {
    const uint64_t rec = record(g_item, id);
    if (name) at<uint16_t>(rec + 0x22) = static_cast<uint16_t>(++g_name_ids), g_names[g_name_ids] = text(name);
    at<uint8_t>(rec + 0x26) = static_cast<uint8_t>(category);   // 0x1147580
    at<uint8_t>(rec + 0x2d) = static_cast<uint8_t>(group);
    at<uint8_t>(rec + 0x30) = static_cast<uint8_t>(pack);       // 0xb9b440
}
void dish(int id, uint16_t what, uint16_t a, uint16_t b, uint16_t floor) {
    const uint16_t items[4] = {what, a, b, floor};              // 0xf575dc: + 2, + 4; 0xf55568: + 6
    std::memcpy(reinterpret_cast<void*>(record(g_cook, id)), items, sizeof items);
}
struct Entry { int number = 0, tab = 0, pack = 0; uint64_t name = 0; };
Entry g_habitat[501], g_creature[0x400];
bool g_dlc = false;

options_detail::TabModel& tab() { return options_detail::missing_tab(); }
Ctx g_ctx{};
void pick(int row, int pos) { tab().pick(row, pos), tab().shown(&g_ctx); }   // as the screen does (pkp_options.cpp, hook_store)
std::string value(int row) {
    char b[64];
    const int pos = row < 2 && tab().count() > 1 ? tab().cur[row] : 0;
    return tab().value_text(row, pos, b, sizeof b);
}
std::vector<std::string> names() {
    std::vector<std::string> v;
    for (int i = 2; i < tab().count(); ++i) v.push_back(value(i) + " " + tab().label(i));
    return v;
}
using Names = std::vector<std::string>;
}  // namespace

namespace nxrt {
const O2nModHost* g_host;
uint32_t hook_add_mid(uint64_t, SiteHookFn, void*) { return 1; }
namespace games::pkp::guest { uint64_t scratch_top() { return 0; } }
}

extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    const uint64_t a = c->x[0];
    uint64_t r = 0;
    const auto pack_open = [](int pack) { return pack == 0 || g_dlc; };   // 0xba1c08
    switch (fn - base()) {
        case kRowsFn: r = a; break;
        case kRowFn: r = (a == g_item.object ? g_item : g_cook).rows[c->x[1]]; break;
        case 0xb14f9c: r = g_names[a]; break;
        case 0xb9b440: r = pack_open(at<uint8_t>(at<uint64_t>(g_item.rows[a] + 8) + 0x30)); break;
        case 0xba1c08: r = pack_open(static_cast<int>(a)); break;
        case 0xba1730: r = a != 7; break;                                // category 7 is not shown
        case 0xb9d718: r = static_cast<uint32_t>(g_habitat[a].number); break;
        case 0xb9d838: r = 0xab00 | g_habitat[a].tab; break;             // only the low byte is the answer (0xb7d744)
        case 0xb9d958: r = g_habitat[a].pack; break;
        case 0xb160d8: assert(c->x[1] == 0), r = g_habitat[a].name; break;
        case 0xb9cfc0: r = static_cast<uint32_t>(g_creature[a].number); break;
        case 0xb9d274: r = g_creature[a].tab; break;
        case 0xb9d0e0: r = g_creature[a].pack; break;
        case 0xb15528: r = g_creature[a].name; break;
        case 0xba1390: assert(c->x[1] == 0), r = (at<uint8_t>(save() + kDex + a) & 3) != 0; break;   // here number = id
        default: break;
    }
    for (int i = 0; i < 18; ++i) c->x[i] = 0xdead;   // what a call may change
    c->x[0] = r;
}

int main(int, char** argv) {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(g_mem != MAP_FAILED);
    g_heap = state() + 0x1000;
    O2nModHost host{};
    host.main_base = base(), host.game_dir = argv[1], host.log = log_line, host.readable = readable;
    nxrt::g_host = &host;
    settings::load(argv[1]);
    assert(!missing::on());   // off by default, and behind the Testing switch
    settings::set_bool(Key::Missing, true);
    assert(!missing::on());
    settings::set_bool(Key::Testing, true);
    assert(missing::on());
    HookSet hooks;
    kCheatsFeature.install({base(), hooks});
    kAchievementsFeature.install({base(), hooks});
    kItemEditFeature.install({base(), hooks});
    kMissingFeature.install({base(), hooks});

    // The player's own world: the save root (0x3f5d40), the game state.
    at<uint64_t>(base() + 0x36e3e78) = save();
    at<uint64_t>(base() + 0x36e3c50) = state();
    at<uint32_t>(state() + 0xac) = 1;
    const uint64_t manager = make(0x3000);
    at<uint64_t>(base() + 0x36e3e38) = manager;
    at<uint32_t>(manager + 0x2e50) = 0x600;
    make_table(g_item, manager, 0x6f8);
    make_table(g_cook, manager, 0x380);

    // Items: 1 and 2 had (either bit), 3 seen only, then the ones the game does not list, and a DLC's.
    item(1, "had one"), item(2, "had two"), item(3, "seen only"), item(4, "odd kind", 7), item(5, "no kind", 0), item(6, "far kind", 21);
    item(7, "no group", 1, 0), item(8, nullptr), item(9, "dlc thing", 1, 10, 1), item(10, "$ <a:b>x<$2>y"), item(0x176f, "last one");
    at<uint8_t>(save() + kItems + 1) = 0x01, at<uint8_t>(save() + kItems + 2) = 0x10, at<uint8_t>(save() + kItems + 3) = 0x40;
    // Dishes: item 20 made two ways, one of them cooked; no dish; a DLC's.
    item(20, "test soup", 7), item(21, "tea leaf"), item(22, "salt"), item(23, "dlc soup", 1, 1, 1);
    for (int i = 20; i < 23; ++i) at<uint8_t>(save() + kItems + i) = 1;
    dish(1, 20, 0, 0, 21), dish(2, 20, 22, 21, 21), dish(3, 0, 22, 0, 0), dish(4, 23, 0, 0, 21);
    at<uint8_t>(save() + kCooking + 1) = 1;
    // Habitats, by the number shown: 5 comes before 4. 6 has no number, 7 and 8 are on tabs a flag opens, 9 is on none, 10 has no name.
    g_habitat[4] = {12, 1, 0, text("tall grass")}, g_habitat[5] = {3, 1, 0, text("short grass")}, g_habitat[6] = {0, 1, 0, text("no number")};
    g_habitat[7] = {1, 3, 0, text("third tab")}, g_habitat[8] = {1, 4, 0, text("fourth tab")}, g_habitat[9] = {1, 5, 0, text("fifth tab")};
    g_habitat[10] = {13, 1, 0, 0}, g_habitat[11] = {14, 2, 0, text("found")}, g_habitat[12] = {1, 2, 0, text("event place")};
    at<uint8_t>(save() + kHabitats + 11 * 0xc) = 2, at<uint8_t>(save() + kHabitats + 5 * 0xc) = 1;   // 5: only a hint
    // Creatures: 1 met, 2 seen, 1023 the last id, 30 a DLC's; -1 not listed.
    g_creature[1] = {1, 1, 0, text("met")}, g_creature[2] = {2, 1, 0, text("seen")}, g_creature[3] = {3, 1, 0, text("Aaa")};
    g_creature[1023] = {3, 1, 0, text("Aaa")}, g_creature[30] = {4, 1, 2, text("Dlc")}, g_creature[31] = {-1, 1, 0, text("Hidden")};
    at<uint8_t>(save() + kDex + 1) = 3, at<uint8_t>(save() + kDex + 2) = 2;

    const std::vector<uint8_t> before(g_mem + kMain, g_mem + kMain + kSave);

    // Settings opens: one row until the player comes to the tab.
    tab().open(&g_ctx);
    assert(tab().count() == 1 && tab().shape(0).use == options_detail::Use::ReadOnly);
    tab().shown(&g_ctx);
    assert(value(0) == "Items" && value(1) == "Page 1 of 1" && !tab().changed());
    assert((names() == Names{"No. 3 Seen only", "No. 10 $ axy", "No. 5999 Last one"}));
    assert(!std::strncmp(tab().desc(0), "3 of 7 still missing.", 21));   // items 1, 2, 3, 10, 21, 22, 5999

    pick(0, 1);
    assert(value(0) == "Habitats" && (names() == Names{"No. 3 Short grass", "No. 12 Tall grass", "No. 1 Event place"}));
    pick(0, 2);
    assert(value(0) == "Dishes" && (names() == Names{"Not Cooked Test soup"}));
    assert(!std::strcmp(tab().desc(2), "Not cooked yet. Made with: salt, tea leaf, tea leaf."));
    pick(0, 3);
    assert(value(0) == "Pokedex" && (names() == Names{"No. 3 Aaa", "No. 3 Aaa"}) && !tab().changed());

    // With the DLC, and with the two tabs the save's flags open.
    g_dlc = true, at<uint8_t>(save() + kTab3) = 2, at<uint8_t>(save() + kTab4) = 2;
    tab().open(&g_ctx), tab().shown(&g_ctx);
    assert((names() == Names{"No. 3 Seen only", "No. 9 Dlc thing", "No. 10 $ axy", "No. 23 Dlc soup", "No. 5999 Last one"}));
    pick(0, 1);
    assert((names() == Names{"No. 3 Short grass", "No. 12 Tall grass", "No. 1 Event place", "No. 1 Third tab", "No. 1 Fourth tab"}));
    pick(0, 2);
    assert(names().size() == 2);
    pick(0, 3);
    assert(names().back() == "No. 4 Dlc");
    g_dlc = false, at<uint8_t>(save() + kTab3) = 0, at<uint8_t>(save() + kTab4) = 0;

    // Not in Link Play, on Cloud Islands (0x77ecb0: stage 0x11), or at the title.
    const auto away = [] {
        tab().shown(&g_ctx);
        return tab().count() == 1 && value(0) == "Not in Your World";
    };
    at<uint8_t>(state() + 0xb0) = 1;   // bit 0: a Link Play session (0x20f10)
    assert(away());
    at<uint8_t>(state() + 0xb0) = 0, at<uint8_t>(state() + 0x30) = 0x11;
    assert(away());
    at<uint8_t>(state() + 0x30) = 0, at<uint32_t>(state() + 0xac) = 0;
    assert(away());
    at<uint32_t>(state() + 0xac) = 1;

    // The save is as it was.
    assert(!std::memcmp(before.data(), g_mem + kMain, kSave));

    // Pages: 8 a page, the last one shorter; another list starts at its first page again.
    for (int id = 100; id < 114; ++id) item(id, "thing");   // 17 with the three above
    tab().open(&g_ctx), tab().shown(&g_ctx);
    assert(value(1) == "Page 1 of 3" && tab().count() == options_detail::kMaxRows && tab().shape(1).hi == 2);
    pick(1, 2);
    assert(value(1) == "Page 3 of 3" && (names() == Names{"No. 5999 Last one"}) && tab().cur[1] == 2);
    pick(0, 1);
    assert(value(1) == "Page 1 of 1" && names().size() == 3);

    // All of a list found: only the two rows on top.
    for (int id : {4, 5, 12}) at<uint8_t>(save() + kHabitats + id * 0xc) = 2;
    tab().open(&g_ctx), pick(0, 1);
    assert(tab().count() == 2 && !std::strncmp(tab().desc(0), "0 of 4 still missing.", 21));
    std::puts("missing ok");
}
