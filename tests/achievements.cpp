// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Achievements on a made-up save, with the real cheats: when goals are earned, when not, their file and their tab.
// The save is laid out from the game's own readers (3.0.0 main.asm): each offset below is written out from the code at the address named.
#undef NDEBUG
#include <sys/mman.h>

#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/pkp_guest.h"
#include "core/pkp_items.h"
#include "core/pkp_settings.h"
#include "mods/pkp_cheats.h"
__asm__(".macro mrs to, name\n.endm");   // its clock, for a log line only
#include "mods/pkp_cheats.cpp"
#include "ui/pkp_achievements.h"
#include "ui/pkp_item_edit.h"
#include "ui/pkp_options_model.h"

using namespace nxrt::games::pkp;
using achievements::State;
using settings::Key;

namespace {
uint8_t* g_mem;
constexpr uint64_t kMain = 0x4000000, kSave = 0x3000000, kSize = kMain + kSave + 0x1000;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t save() { return base() + kMain; }
uint64_t manager() { return save() + kSave; }
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }
void log_line(const char*, ...) {}
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }

constexpr uint64_t kPlayTime = 0x4b1d38;      // 0x211d10: double
constexpr uint64_t kItems = 0x6f3859;         // 0x314c90: + id
constexpr uint64_t kFriends = 0x120 + 0x8;    // 0x2ac1c4, 0x2ac1f4: + creature * 0x180
constexpr uint64_t kUserId = 0x1400f59;       // 0x27eca8: 16 bytes
constexpr uint64_t kDex = 0x717e7c;           // 0x3f5d50: + number, bit 1
constexpr uint64_t kHabitats = 0x71667c;      // 0x629cf0: + id * 0xc, bit 1
constexpr uint64_t kCooking = 0x6ef7f4;       // 0xf55110: + id
constexpr uint64_t kRecipes = 0x6ed4d0;       // 0x39c784: + id * 6, bit 1
constexpr uint64_t kMoves = 0x6f5f48;         // 0x3f9acc: + id * 8
constexpr uint64_t kEmotes = 0x6f614c;        // 0x32496c: + id
constexpr uint64_t kFrames = 0x718861;        // 0x109cf30: + id
constexpr uint64_t kCoins = 0x75f794;         // 0x6c010c: u32

std::string g_dir;
Ctx g_ctx{};
void play(int seconds) {   // the game's frames, with the background thread's call each second
    for (int s = 0; s < seconds; ++s) {
        for (int f = 0; f < 30; ++f) kAchievementsFeature.game_frame(&g_ctx);
        achievements::background();
    }
}
State state(const char* id) {
    for (int i = 0; i < achievements::count(); ++i)
        if (!std::strcmp(achievements::goal(i).id, id)) return achievements::state(i);
    assert(!"no such goal");
    return State::Open;
}
int earned() {
    int n = 0;
    for (int i = 0; i < achievements::count(); ++i) n += achievements::state(i) == State::Earned;
    return n;
}
std::string file(const char* id) {
    std::stringstream s;
    s << std::ifstream(g_dir + "/achievements-" + id + ".ini").rdbuf();
    return s.str();
}
void mark(uint64_t first, int n, uint64_t stride, uint8_t bits) {
    for (int i = 0; i < n; ++i) at<uint8_t>(first + i * stride) = bits;
}
constexpr const char* kIdA = "11111111111111111111111111111111";
constexpr const char* kIdB = "22222222222222222222222222222222";
}  // namespace

// What the cheats' other functions would call: not used here.
namespace nxrt {
const O2nModHost* g_host;
uint32_t hook_add_mid(uint64_t, SiteHookFn, void*) { return 1; }
namespace games::pkp {
namespace guest { uint64_t scratch_top() { return 0; } }
namespace item_edit { uint32_t list_addable(::Ctx*, uint16_t*, uint32_t) { return 0; } }
}
}
extern "C" void pkp_native_call(Ctx* c, uint64_t, uint64_t) { c->x[0] = 0; }   // the game's IsOnline: no

int main(int, char** argv) {
    g_dir = argv[1];
    std::filesystem::create_directories(g_dir);
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(g_mem != MAP_FAILED);
    O2nModHost host{};
    host.main_base = base(), host.game_dir = g_dir.c_str(), host.log = log_line, host.readable = readable;
    nxrt::g_host = &host;
    settings::load(g_dir.c_str());
    HookSet hooks;
    kCheatsFeature.install({base(), hooks});
    kAchievementsFeature.install({base(), hooks});

    // A world is loaded: the save root (0x3f5d40: one load from main + 0x36e3e78), the game state with its permissions.
    at<uint64_t>(base() + 0x36e3e78) = save();
    at<uint64_t>(base() + 0x36e3c50) = manager();
    at<uint32_t>(manager() + 0xac) = 1;
    std::memset(g_mem + kMain + kUserId, 0x11, 16);
    at<double>(save() + kPlayTime) = 11 * 3600 + 125;   // 2 of 3 goals
    mark(save() + kItems + 1, 49, 1, 0x01);
    mark(save() + kItems + 2400, 5, 1, 0x01);           // learned looks and hairstyles are not finds
    mark(save() + kItems + 2460, 5, 1, 0x01);
    mark(save() + kItems + 100, 20, 1, 0x40);           // a mark, not obtained
    for (int i = 0; i < 10; ++i) std::memset(g_mem + kMain + kFriends + (i + 3) * 0x180, 0x11, 16);
    std::memset(g_mem + kMain + kFriends + 20 * 0x180, 0x22, 16);   // another player's
    mark(save() + kDex + 1, 25, 1, 0x02);
    mark(save() + kDex + 26, 200, 1, 0x01);             // seen only
    mark(save() + kHabitats + 0xc, 10, 0xc, 0x02);
    mark(save() + kCooking + 1, 1, 1, 0x01);
    mark(save() + kRecipes + 6, 50, 6, 0x02);
    mark(save() + kMoves + 8, 5, 8, 0x01);
    mark(save() + kEmotes + 1, 10, 1, 0x01);
    mark(save() + kFrames + 1, 9, 1, 0x01);
    at<uint32_t>(save() + kCoins) = 99999;

    // Off, and with Testing off: nothing is read or written.
    play(20);
    settings::set_bool(Key::Achievements, true);
    play(20);
    assert(earned() == 0 && file(kIdA).empty());

    // On: not while a cheat is on; then what the save has.
    settings::set_bool(Key::Testing, true);
    settings::set_bool(Key::Cheats, true);
    play(20);
    assert(earned() == 0 && file(kIdA).empty());
    settings::set_bool(Key::Cheats, false);
    play(20);
    assert(earned() == 9 && state("play_10h") == State::Earned && state("play_50h") == State::Open);
    for (const char* open : {"items_50", "met_50", "dex_100", "habitats_75", "frames_10", "coins_100000"}) assert(state(open) == State::Open);
    assert(file(kIdA).find("met_10 = 1") != std::string::npos && file(kIdA).find("met_10 = 1\n") == std::string::npos);   // a time

    // Not in Link Play, not on Cloud Island, not at the title.
    at<uint8_t>(save() + kItems + 50) = 0x10;   // the 50th
    at<uint8_t>(manager() + 0xb0) = 1;
    play(20);
    at<uint8_t>(manager() + 0xb0) = 0, at<uint8_t>(manager() + 0x30) = 0x11;
    play(20);
    at<uint8_t>(manager() + 0x30) = 1, at<uint32_t>(manager() + 0xac) = 0;
    play(20);
    assert(state("items_50") == State::Open);
    at<uint32_t>(manager() + 0xac) = 1;
    play(20);
    assert(state("items_50") == State::Earned);

    // Coins from the cheat take the goal over its target: not counted, also after the cheat is off.
    settings::set_bool(Key::Cheats, true);
    assert(cheats::add_coins(&g_ctx, 5000) && at<uint32_t>(save() + kCoins) == 104999);
    play(20);
    settings::set_bool(Key::Cheats, false);
    play(20);
    assert(state("coins_100000") == State::NotCounted && file(kIdA).find("coins_100000 = -1\n") != std::string::npos);
    // A goal reached in play while a cheat is on waits, and is earned when it is off.
    settings::set_bool(Key::ItemEditor, true);
    at<uint8_t>(save() + kFrames + 10) = 1;
    play(20);
    assert(state("frames_10") == State::Open);
    settings::set_bool(Key::ItemEditor, false);
    play(20);
    assert(state("frames_10") == State::Earned && earned() == 11);

    // Another save has goals of its own; back on the first, its file gives them again, also what the counts no longer show.
    std::memset(g_mem + kMain + kUserId, 0x22, 16);
    at<double>(save() + kPlayTime) = 60;
    play(20);
    assert(state("play_1h") == State::Open && state("met_10") == State::Open && file(kIdB).find("play_1h") == std::string::npos);
    std::memset(g_mem + kMain + kUserId, 0x11, 16);
    // A power cut between the two steps of a write leaves only the new file (o2n/wholefile.h).
    std::filesystem::rename(g_dir + "/achievements-" + kIdA + ".ini", g_dir + "/achievements-" + kIdA + ".ini.new");
    play(20);
    assert(state("play_10h") == State::Earned && state("coins_100000") == State::NotCounted && earned() == 11);

    // The tab: page, play time, goals.
    options_detail::TabModel& tab = options_detail::achievements_tab();
    char b[64];
    at<double>(save() + kPlayTime) = 11 * 3600 + 125;
    tab.open(nullptr);
    assert(tab.count() == options_detail::kMaxRows && !tab.changed());
    assert(!std::strcmp(tab.value_text(0, 0, b, sizeof b), "Page 1 of 3") && !std::strcmp(tab.value_text(1, 0, b, sizeof b), "11 h 2 min"));
    assert(!std::strcmp(tab.value_text(2, 0, b, sizeof b), "Earned") && !std::strcmp(tab.value_text(4, 0, b, sizeof b), "0 of 50"));
    play(20);
    assert(!std::strcmp(tab.value_text(4, 0, b, sizeof b), "11 of 50") && std::strstr(tab.desc(0), "11 of 20 earned."));
    tab.pick(0, 2);
    assert(tab.count() == 6 && !std::strcmp(tab.label(5), "Comfortable") && !std::strcmp(tab.value_text(5, 0, b, sizeof b), "Not Counted"));
    assert(std::strstr(tab.desc(5), "does not count") && !tab.changed());
    std::puts("achievements ok");
}
