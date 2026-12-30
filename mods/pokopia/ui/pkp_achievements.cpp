// SPDX-License-Identifier: GPL-3.0-or-later
// Achievements (pkp_achievements.h), carried over from PKPal. Every kEvery frames of play the counts below are read from the save in
// memory, one a frame on the game thread, and compared with the targets when the last one is in. Only in the player's own world: not at
// the title, not in Link Play, not on Cloud Island; the wait starts again when one of these ends.
//
// Cheats: no goal is earned while a cheat is on (cheats::any_on). What a one-time cheat (coins, a completed list) carries over its target
// is marked "not counted" for good, or it would be earned once the cheat is off again.
//
// The file: <game folder>/achievements-<the save's own id>.ini, "<goal id> = <time>": seconds since 1970 (UTC), or -1 for "not counted".
// A goal is earned once: a count that drops later (spent coins) does not take it back. Files are touched on the background thread
// only. g_step says which side owns the state: the game thread leaves it alone from Load or Write until the background says Ready.
//
// How the game reads each count (3.0.0 main.asm): the save root is one load from main + kSaveRoot (0x3f5d40..0x3f5d48; elsewhere
// through the pointer at main + 0x35fa568, which holds that address, so two loads there), then a byte or word at a fixed offset.
#include "ui/pkp_achievements.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <utility>

#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "mods/pkp_cheats.h"
#include "nxrt/log.h"
#include "o2n/wholefile.h"

namespace nxrt::games::pkp::achievements {
namespace {

constexpr const char* kTag = "achievements";
constexpr int kEvery = 150;        // frames between two passes, about 5 s
constexpr int kRetry = 30;         // calls (seconds) until a file that failed is tried again
constexpr int64_t kNotCounted = -1, kJustNow = 1;   // kJustNow: write() puts the time in

enum class Metric : uint8_t { PlayHours, Items, CreaturesMet, CreatureList, Habitats, Dishes, Recipes, Moves, Emotes, PhotoFrames, Coins, Count };
constexpr size_t kMetrics = static_cast<size_t>(Metric::Count);

struct Row {
    Metric metric;
    Goal goal;
};
constexpr Row kRows[] = {
    {Metric::PlayHours, {"play_1h", "Settling In", "Play for 1 hour.", 1}},
    {Metric::PlayHours, {"play_10h", "Regular", "Play for 10 hours.", 10}},
    {Metric::PlayHours, {"play_50h", "Old Friend of the Island", "Play for 50 hours.", 50}},
    {Metric::Items, {"items_50", "First Finds", "Find 50 different items.", 50}},
    {Metric::Items, {"items_500", "Collector", "Find 500 different items.", 500}},
    {Metric::Items, {"items_2000", "Treasure Trove", "Find 2,000 different items.", 2000}},
    {Metric::CreaturesMet, {"met_10", "Friendly Faces", "Meet 10 creatures.", 10}},
    {Metric::CreaturesMet, {"met_50", "Whole Neighborhood", "Meet 50 creatures.", 50}},
    {Metric::CreatureList, {"dex_25", "Field Notes", "Fill in 25 creature list entries.", 25}},
    {Metric::CreatureList, {"dex_100", "Field Guide", "Fill in 100 creature list entries.", 100}},
    {Metric::Habitats, {"habitats_10", "Explorer", "Find 10 habitats.", 10}},
    {Metric::Habitats, {"habitats_75", "Cartographer", "Find 75 habitats.", 75}},
    {Metric::Dishes, {"dishes_1", "First Course", "Cook your first dish.", 1}},
    {Metric::Dishes, {"dishes_20", "Head Chef", "Cook 20 different dishes.", 20}},
    {Metric::Recipes, {"recipes_50", "Handy", "Know 50 recipes.", 50}},
    {Metric::Recipes, {"recipes_300", "Master Maker", "Know 300 recipes.", 300}},
    {Metric::Moves, {"moves_5", "Quick Learner", "Learn 5 moves.", 5}},
    {Metric::Emotes, {"emotes_10", "Expressive", "Learn 10 emotes.", 10}},
    {Metric::PhotoFrames, {"frames_10", "Photographer", "Unlock 10 photo frames.", 10}},
    {Metric::Coins, {"coins_100000", "Comfortable", "Hold 100,000 Life Coins at once.", 100000}},
};
constexpr int kCount = static_cast<int>(sizeof kRows / sizeof kRows[0]);

enum class Step : uint8_t { None, Load, Ready, Write };
std::atomic<Step> g_step{Step::None};
uint64_t g_base = 0;
uint8_t g_id[layout::kUserIdSize];   // the save the state is of
int64_t g_at[kCount];                // when each goal was earned; 0 not yet, or kNotCounted
uint32_t g_counts[kMetrics];
bool g_below[kCount];                // an earlier pass found the goal not reached
size_t g_metric = 0;                 // the pass: the next count to read
int g_wait = kEvery;                 // frames until it goes on
bool g_cheated = false;              // a one-time cheat ran since the last pass

uint32_t count_of(int i) { return g_counts[static_cast<size_t>(kRows[i].metric)]; }

// ---- the counts ----

// How many of the records of ids first..last (`stride` bytes each, id 0 at `at`) have a bit of `mask` in their first byte.
bool count_flags(uint64_t at, uint32_t first, uint32_t last, uint64_t stride, uint8_t mask, uint32_t* out) {
    if (!guest::ok(at + first * stride, (last - first) * stride + 1)) return false;
    *out = 0;
    for (uint32_t id = first; id <= last; ++id) *out += (guest::rd<uint8_t>(at + id * stride) & mask) != 0;
    return true;
}

// Items obtained: bit 0 or bit 4 (0x314c8c..0x314cac, ids 1..kItemIdMax). Learned hairstyles and looks are hidden items of the same
// list, not things the player found.
bool count_items(uint64_t save, uint32_t* out) {
    const uint64_t at = save + layout::kSaveItemHistory;
    const auto part = [at](uint32_t first, uint32_t last, uint32_t* n) { return count_flags(at, first, last, 1, 0x11, n); };
    uint32_t all = 0, hair = 0, looks = 0;
    if (!part(1, layout::kItemIdMax, &all) || !part(layout::kHairItemFirst, layout::kHairItemFirst + layout::kHairItemCount - 1, &hair) ||
        !part(layout::kLookItemFirst, layout::kLookItemFirst + layout::kLookItemCount - 1, &looks))
        return false;
    *out = all - hair - looks;
    return true;
}

// Creatures whose friend record holds the player's own user id (the game's test, 0x2ac1ac..0x2ac214).
bool count_met(uint64_t save, uint32_t* out) {
    const uint64_t at = save + layout::kFriendOwn;
    if (!guest::ok(at, layout::kFriendCount * layout::kFriendSize)) return false;
    *out = 0;
    for (uint32_t chara = 0; chara < layout::kFriendCount; ++chara)
        *out += !std::memcmp(reinterpret_cast<const void*>(at + chara * layout::kFriendSize + layout::kFriendUserId), g_id, sizeof g_id);
    return true;
}

bool read_seconds(uint64_t save, uint32_t* out) {   // a double (0x211d0c..0x211d20)
    double s = 0;
    if (!guest::read(save + layout::kSavePlayTime, s) || !(s >= 0 && s < 4e9)) return false;
    *out = static_cast<uint32_t>(s);
    return true;
}

// False when the save's data is not there to read.
bool read_count(Metric m, uint64_t save, uint32_t* out) {
    using namespace layout;
    switch (m) {
        case Metric::PlayHours:
            if (!read_seconds(save, out)) return false;
            *out /= 3600;
            return true;
        case Metric::Items: return count_items(save, out);
        case Metric::CreaturesMet: return count_met(save, out);
        case Metric::CreatureList: return count_flags(save + kSaveDex, 1, kDexMax, 1, 0x02, out);                            // 0x3f5d30
        case Metric::Habitats: return count_flags(save + kHabitatHistory, 1, kHabitatMax, kHabitatHistorySize, 0x02, out);   // 0x629ccc
        case Metric::Dishes: return count_flags(save + kSaveCooking, 1, kCookingMax, 1, 0x01, out);                          // 0xf55100
        case Metric::Recipes:   // 0x39c770..0x39c798
            return count_flags(save + kSaveRecipes + kRecipeFlags, 1, kRecipeMax, kRecipeSize, kRecipeKnown, out);
        case Metric::Moves:     // 0x3f9ab0..0x3f9ae0
            return count_flags(save + kSaveSkillHistory + kSkillHistoryLearned, 1, kSkillIdMax, kSkillHistorySize, 0x01, out);
        case Metric::Emotes: return count_flags(save + kSaveEmotes, 1, kEmoteIdMax, 1, 0x01, out);                           // 0x324960
        case Metric::PhotoFrames: return count_flags(save + kSavePhotoFrames, 1, kPhotoFrameCount - 1, 1, 0x01, out);        // 0x109cf50
        case Metric::Coins: return guest::read(save + kSaveMoney, *out);                                                     // 0x6c0108
        case Metric::Count: break;
    }
    return false;
}

// ---- the pass (game thread) ----

void wait_again() {
    g_metric = 0;
    g_wait = kEvery;
}

void pass_done() {
    const bool cheat_on = cheats::any_on();
    bool changed = false;
    for (int i = 0; i < kCount; ++i) {
        const bool reached = count_of(i) >= kRows[i].goal.target;
        if (reached && !g_at[i]) {
            if (g_cheated && g_below[i]) g_at[i] = kNotCounted;
            else if (!cheat_on) g_at[i] = kJustNow;
            if (g_at[i]) {
                changed = true;
                NXLOG_I(kTag, "%s: %s", kRows[i].goal.id, g_at[i] > 0 ? "earned" : "reached with a cheat, not counted");
            }
        }
        g_below[i] = !reached;
    }
    g_cheated = false;
    if (changed) g_step.store(Step::Write, std::memory_order_release);
}

void game_frame(::Ctx*) {
    if (!on()) return;
    const Step step = g_step.load(std::memory_order_acquire);
    if (step == Step::Load || step == Step::Write) return;   // the background thread's turn
    if (cheats::take_used()) {   // the counts read so far may be from before it: the pass starts over
        g_cheated = true;
        g_metric = 0;
    }
    const uint64_t save = own_save();
    if (!save) return wait_again();
    if (g_wait > 0) {
        --g_wait;
        return;
    }
    if (g_metric == 0) {
        static constexpr uint8_t kNoId[sizeof g_id] = {};
        uint8_t id[sizeof g_id];
        if (!guest::read(save + layout::kOwnUserId, id, sizeof id) || !std::memcmp(id, kNoId, sizeof id)) return wait_again();
        if (step == Step::None || std::memcmp(id, g_id, sizeof id)) {   // another save: its own file first
            std::memcpy(g_id, id, sizeof id);
            std::memset(g_below, 0, sizeof g_below);
            g_step.store(Step::Load, std::memory_order_release);
            return;
        }
    }
    if (!read_count(static_cast<Metric>(g_metric), save, &g_counts[g_metric])) return wait_again();
    if (++g_metric < kMetrics) return;
    wait_again();
    pass_done();
}

void install(const FeatureInstall& in) {
    g_base = in.base;
    NXLOG_I(kTag, "%s", on() ? "on" : "off");
}

// ---- the file (background thread) ----

bool load(const char* path) {
    std::memset(g_at, 0, sizeof g_at);
    FILE* f = o2n_file_open(path);
    if (!f) return errno == ENOENT;
    char line[128];
    while (std::fgets(line, sizeof line, f)) {
        const char* const eq = std::strstr(line, " = ");
        if (!eq) continue;
        for (int i = 0; i < kCount; ++i) {
            const char* const id = kRows[i].goal.id;
            if (std::strlen(id) == static_cast<size_t>(eq - line) && !std::memcmp(line, id, eq - line)) g_at[i] = std::strtoll(eq + 3, nullptr, 10);
        }
    }
    const bool ok = !std::ferror(f);
    std::fclose(f);
    return ok;
}

bool write(const char* path) {
    static char text[64 * (kCount + 1)];
    int n = std::snprintf(text, sizeof text, "# Achievements: when each was earned (-1: a cheat reached it).\n");
    for (int i = 0; i < kCount; ++i) {
        if (g_at[i] == kJustNow) g_at[i] = std::time(nullptr);
        if (g_at[i]) n += std::snprintf(text + n, sizeof text - n, "%s = %lld\n", kRows[i].goal.id, static_cast<long long>(g_at[i]));
    }
    return o2n_file_replace(path, text, n);
}

}  // namespace

uint64_t own_save() {
    uint8_t stage = 0;
    if (!cheats::offline_now() || !guest::read(guest::deref(g_base + layout::kGameState) + layout::kStateStage, stage) ||
        stage == layout::kStageCloudIsland)
        return 0;
    return guest::deref(g_base + layout::kSaveRoot);
}

void background() {
    static int wait;
    const Step step = g_step.load(std::memory_order_acquire);
    if ((step != Step::Load && step != Step::Write) || (wait && --wait)) return;
    char path[640];
    int n = std::snprintf(path, sizeof path, "%s/achievements-", g_host->game_dir);
    for (uint8_t b : g_id) n += std::snprintf(path + n, sizeof path - n, "%02x", b);
    std::snprintf(path + n, sizeof path - n, ".ini");
    const bool ok = step == Step::Load ? load(path) : write(path);
    NXLOG_I(kTag, "the save's file: %s %s", step == Step::Load ? "read" : "written", ok ? "ok" : "FAILED, next try in 30 s");
    if (ok) g_step.store(Step::Ready, std::memory_order_release);
    else wait = kRetry;
}

int count() { return kCount; }
const Goal& goal(int i) { return kRows[i].goal; }
uint32_t progress(int i) { return std::min(count_of(i), kRows[i].goal.target); }
State state(int i) {
    const int64_t at = g_step.load(std::memory_order_acquire) == Step::Load ? 0 : g_at[i];
    return at > 0 ? State::Earned : at < 0 ? State::NotCounted : State::Open;
}
uint64_t own_save() {
    uint8_t stage = 0;
    if (!cheats::offline_now() || !guest::read(guest::deref(g_base + layout::kGameState) + layout::kStateStage, stage) ||
        stage == layout::kStageCloudIsland)
        return 0;
    return guest::deref(g_base + layout::kSaveRoot);
}
bool play_time(uint32_t* seconds) {
    const uint64_t save = own_save();
    return save && read_seconds(save, seconds);
}

}  // namespace nxrt::games::pkp::achievements

namespace nxrt::games::pkp {
const Feature kAchievementsFeature = {.name = "achievements", .install = &achievements::install, .game_frame = &achievements::game_frame};
}  // namespace nxrt::games::pkp
