// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs Pokedex Teleport with the real key guide on a made-up town; the game functions they call are small stand-ins that do what
// the game's do (the addresses are in main 3.0.0).
#include <sys/mman.h>

#include <cassert>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <tuple>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/host.h"
#include "ui/pkp_key_guide.h"

namespace pkp = nxrt::games::pkp;
namespace L = pkp::layout;
namespace nxrt::games::pkp { extern const Feature kDexTeleportFeature; }

namespace {
uint8_t* g_mem;
constexpr uint64_t kSize = 0x18000000, kFillSet = 0xfc11c0, kPartFilled = 0xfc1d94, kSetIcon = 0xb60b54;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t save() { return base() + 0x4000000; }
uint64_t world() { return base() + 0x8000000; }
uint64_t objects() { return base() + 0x11000000; }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }
uint64_t players() { return objects() + 0x10000; }
uint64_t player() { return objects() + 0x20000; }
uint64_t state() { return objects() + 0x400000; }
uint64_t page() { return objects() + 0x1000; }
uint64_t widget() { return objects() + 0x2000; }
uint64_t screens() { return objects() + 0x3000; }
uint64_t actor(int slot) { return objects() + 0x100000 + slot * 0x10000; }
uint64_t set_ids(uint32_t set) { return objects() + 0x5000 + set * 16; }
uint64_t guide(uint32_t id) { return objects() + 0x6000 + id * 16; }

std::map<uint64_t, nxrt::SiteHookFn> g_hooks;
nxrt::InlineHookFn g_part;
bool g_on = true, g_testing = true, g_online;
uint64_t g_buttons;
std::set<std::tuple<int, int, int>> g_solid, g_wet;
std::string g_prompt;      // the text of our part, empty when it is not in the key guide
int g_icon, g_fills, g_warps;
float g_to[4];

bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }
void log_line(const char*, ...) {}
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();

// The widget takes a set (0xfc11c0): it reads the six ids of the set's row and fills a part for each (0xfc1d94: x19 part, x20 text slot,
// x21 the key guide's row, [x29 + 0x38] the widget).
void take(Ctx c, uint32_t set) {
    c.x[0] = widget(), c.x[1] = set;
    g_hooks.at(base() + kFillSet)(&c, 0, nullptr);
    g_prompt.clear();
    g_icon = 0;
    ++g_fills;
    at<uint64_t>(objects() + 0x7038) = widget();
    for (int i = 0; i < 6; ++i)
        if (const uint16_t id = at<uint16_t>(set_ids(set) + 2 * i)) {
            c.x[19] = objects() + 0x8000, c.x[20] = 1, c.x[21] = guide(id), c.x[29] = objects() + 0x7000;
            g_part(&c, 0, nullptr);
        }
}
void frames(int n, bool entry) {
    for (Ctx c{}; n; --n) {
        c.x[0] = page();
        if (entry) assert(g_hooks.at(base() + L::kDexPageFrame)(&c, 0, nullptr) == 0 && c.x[0] == page());
        pkp::kDexTeleportFeature.game_frame(&c);
    }
}
void open_entry(uint16_t creature, uint32_t kind = 0, uint32_t set = 0x03) {
    g_buttons = 0;
    frames(5, false);
    at<uint64_t>(screens() + 8) = 2;
    take(Ctx{}, set);
    at<uint32_t>(page() + L::kDexPageState) = 2, at<uint32_t>(page() + L::kDexPageKind) = kind, at<uint16_t>(page() + L::kDexPageCreature) = creature;
    frames(3, true);
}
void press() { g_buttons = 1 << 11; frames(3, true); g_buttons = 0; frames(3, true); }
void close_menus() { at<uint64_t>(screens() + 8) = 0; frames(40, false); }
void resident(int slot, uint32_t chara, uint16_t creature, float x, float y, float z) {
    at<uint64_t>(players() + L::kManagerKind2 + slot * 8) = actor(slot);
    at<uint32_t>(actor(slot) + L::kResidentChara) = chara, at<uint16_t>(actor(slot) + 0x3c68) = creature;
    const float pos[4] = {x, y, z, 1};
    std::memcpy(reinterpret_cast<void*>(save() + L::kCharaStatus + chara * 0x30 + 0x10), pos, sizeof pos);
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
uint32_t hook_add_entry(uint64_t a, SiteHookFn fn, void*) { g_hooks[a] = fn; return 1; }
uint32_t hook_add_inline(uint64_t a, InlineHookFn fn, void*) { assert(a == base() + kPartFilled); g_part = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) { assert(k == Key::DexTeleport || k == Key::Testing); return k == Key::Testing ? g_testing : g_on; }
uint64_t guest::scratch_top() { return objects() + 0x10000 - 0x100; }
}  // namespace nxrt::games::pkp
extern "C" uint64_t pkp_pad_buttons(void) { return g_buttons; }

extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t sp) {
    const uint64_t f = fn - base();
    const auto cell = [&](int up) { return std::tuple<int, int, int>(c->x[0], c->x[1] + up, c->x[2]); };
    const float* pos = reinterpret_cast<const float*>(c->x[0]);
    if (f == L::kIsOnline) c->x[0] = g_online;
    else if (f == 0x100) c->x[0] += 0x40;                                                      // a table's rows
    else if (f == 0x200) c->x[0] = c->x[0] == objects() + 0x40 ? objects() + 0x9000 + c->x[1] * 16 : guide(c->x[1]);   // one row
    else if (f == kFillSet) take(*c, c->x[1]);
    else if (f == kSetIcon) g_icon = c->x[2];
    else if (f == L::kTextString) g_prompt = reinterpret_cast<const char*>(c->x[3]);
    else if (f == L::kActorCreature) {                                                         // 0x2ac698: a u16 id, 0x2000 | slot
        const uint16_t id = at<uint16_t>(c->x[0]);
        assert((id & 0xff80) == 0x2000);
        c->x[0] = at<uint16_t>(actor(id & 0x7f) + 0x3c68);
    } else if (f == L::kRoomAt) c->x[0] = (pos[0] + 102400) / 100 >= 0x720 && (pos[0] + 102400) / 100 < 0x7c0 ? 3 : 0;   // 0x80e2d8, x only
    else if (f == L::kParkedAt) c->x[0] = pos[0] >= 96650 && pos[0] <= 97050;                  // 0xa3fdd4, x only
    else if (f == L::kCellSolid) c->x[0] = g_solid.count(cell(0));
    else if (f == L::kCellRoom) c->x[0] = !g_solid.count(cell(0)) && !g_solid.count(cell(1));  // 0xc9590
    else if (f == L::kCellDry) c->x[0] = !g_wet.count(cell(0));                                // 0x290f0
    else if (f == L::kWarpPlayer) {                                                            // as at 0x5f74c
        assert(c->x[0] == player() && c->x[2] == 0 && c->x[3] == 1 && c->x[4] == 1 && c->x[5] == 1 && c->x[6] == 0 && c->x[7] == 0);
        assert(sp && !(sp & 15) && !(c->x[1] & 15) && at<uint64_t>(sp) == 0 && at<uint64_t>(sp + 8) == 0);
        std::memcpy(g_to, reinterpret_cast<void*>(c->x[1]), sizeof g_to);
        ++g_warps;
    } else assert(!"a game function the mod should not call here");
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    // The set table and the key guide table: manager -> table -> rows -> row, each lookup by its vtable.
    const uint64_t tables = objects() + 0x40000, vt = objects() + 0x200;
    at<uint64_t>(base() + L::kTables) = tables, at<uint32_t>(tables + L::kTableCount) = 0x300;
    at<uint64_t>(tables + 0x10 + 0x1218) = objects(), at<uint64_t>(tables + 0x10 + 0x1220) = objects() + 0x80;
    at<uint64_t>(vt + 0x38) = base() + 0x100, at<uint64_t>(vt + 0x30) = base() + 0x200;
    for (uint64_t o : {0x0, 0x40, 0x80, 0xc0}) at<uint64_t>(objects() + o) = vt;
    for (uint32_t set : {0x03, 0x05, 0x33, 0x35, 0x78}) {
        at<uint64_t>(objects() + 0x9000 + set * 16 + 8) = set_ids(set);
        at<uint16_t>(set_ids(set)) = 7, at<uint16_t>(set_ids(set) + 2) = 8;
    }
    at<uint16_t>(set_ids(0x05) + 4) = 158;                        // the list's own Search
    at<uint64_t>(guide(90) + 8) = objects() + 0xa000, at<uint16_t>(objects() + 0xa000 + L::kGuideAction) = 0x4d;
    at<uint32_t>(widget() + 0x90) = 2;
    // The town, by the pointers the game reads.
    at<uint64_t>(base() + L::kGameState) = state(), at<uint64_t>(base() + L::kPlayerManager) = players();
    at<uint64_t>(base() + L::kSaveRoot) = save(), at<uint64_t>(base() + L::kWorld) = world();
    at<uint64_t>(base() + L::kUiOwner) = objects() + 0x50000, at<uint64_t>(objects() + 0x50000 + L::kUiStacks) = screens();
    at<uint64_t>(players() + L::kManagerPlayer) = player();
    at<uint32_t>(state() + L::kTripRecord) = L::kTripRecordReady, at<uint8_t>(state() + L::kStateStage) = 3;
    for (int x = 1000; x < 1040; ++x)
        for (int z = 1000; z < 1040; ++z) g_solid.insert({x, 4, z});
    // Creature 25 at the middle of cell 1010 5 1020; 30 indoors; 40 off the map; 50 leaves; 60 in the middle of the water.
    resident(2, 700, 25, 1010 * 100 - 102350, 500, 1020 * 100 - 102350);
    resident(3, 701, 30, 0x730 * 100 - 102350, 500, 0);
    resident(4, 702, 40, 96900, 0, 96900);
    resident(5, 703, 50, 1015 * 100 - 102350, 500, 1015 * 100 - 102350);
    at<uint8_t>(actor(5) + L::kActorRemovedStateOff) = 8;
    resident(127, 704, 60, 1030 * 100 - 102350, 500, 1030 * 100 - 102350);
    for (int x = 1026; x < 1035; ++x)
        for (int z = 1026; z < 1035; ++z) g_wet.insert({x, 4, z});

    pkp::HookSet hooks;
    pkp::key_guide::kKeyGuideFeature.install({base(), hooks});
    pkp::kDexTeleportFeature.install({base(), hooks});
    assert(hooks.size() == 4);

    // Off, by its own switch or the tab's: nothing changes, and the widget is filled by the game alone.
    for (bool* sw : {&g_on, &g_testing}) {
        *sw = false, g_fills = 0;
        open_entry(25), press();
        assert(g_prompt.empty() && g_fills == 1 && at<uint16_t>(set_ids(3) + 4) == 0);
        close_menus();
        assert(!g_warps);
        *sw = true;
    }

    // On: the prompt has the Minus icon, one fill for each text; nothing moves while a screen is open.
    g_fills = 0;
    open_entry(25);
    assert(g_prompt == "Go There" && g_icon == 0x4d && g_fills == 2);
    press();
    assert(g_prompt == "Close the Menu to Go" && g_fills == 3);
    frames(100, false);
    assert(!g_warps);
    // Beside the resident: the first free cell around it, here past a wall and a step that is too low to stand in.
    g_solid.insert({1009, 5, 1019}), g_solid.insert({1009, 6, 1019}), g_solid.insert({1009, 7, 1019});
    g_solid.insert({1010, 6, 1019});
    close_menus();
    assert(g_warps == 1 && g_to[0] == 1011 * 100 - 102350 && g_to[1] == 500 && g_to[2] == 1019 * 100 - 102350 && g_to[3] == 1);
    close_menus();
    assert(g_warps == 1);

    // Another screen has its own set back, and the list keeps its own Search.
    take(Ctx{}, 0x03);
    assert(g_prompt.empty() && at<uint16_t>(set_ids(3) + 4) == 0);
    take(Ctx{}, 0x05);
    assert(g_prompt.empty() && at<uint16_t>(set_ids(5) + 4) == 158);

    // The refusals, each with its own text and no move.
    const auto refused = [&](uint16_t creature, const char* text, uint32_t set = 0x03) {
        const int before = g_warps;
        open_entry(creature, 0, set), press();
        assert(g_prompt == text);
        close_menus();
        assert(g_warps == before);
    };
    refused(99, "Not Here Right Now", 0x33);
    refused(50, "Not Here Right Now", 0x35);
    refused(30, "Is Indoors", 0x78);
    refused(40, "Is Indoors");
    refused(60, "No Safe Place Beside It");
    at<uint32_t>(world() + L::kWorldRoom) = 2;
    refused(25, "You Are Indoors");
    at<uint32_t>(world() + L::kWorldRoom) = 0;
    g_online = true;
    refused(25, "Not in Link Play");
    g_online = false;
    at<uint8_t>(state() + L::kStateStage) = L::kStageCloudIsland;
    refused(25, "Not Here Right Now");
    at<uint8_t>(state() + L::kStateStage) = 3;

    // A new registration has no prompt.
    open_entry(25, 2);
    press();
    assert(g_prompt.empty());
    close_menus();

    // The next entry forgets the last request; a town left in between does too; a locked player waits.
    open_entry(25), press();
    at<uint16_t>(page() + L::kDexPageCreature) = 99;
    frames(3, true);
    assert(g_prompt == "Go There");
    close_menus();
    open_entry(25), press();
    at<uint8_t>(state() + L::kStateStage) = 4;
    close_menus();
    at<uint8_t>(state() + L::kStateStage) = 3;
    assert(g_warps == 1);
    open_entry(25, 1), press();
    at<uint8_t>(player() + L::kInputLock) = L::kInputLockBit;
    close_menus();
    assert(g_warps == 1);
    at<uint8_t>(player() + L::kInputLock) = 0;
    frames(40, false);
    assert(g_warps == 2);
}
