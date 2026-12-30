// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port: the mods' settings (core/pkp_settings.h) from mods.ini. Reads and sets happen on game threads (plain loads and
// stores of a fixed table); the file is read at boot (launcher thread) and written by save() only where files may be used.
#include "core/pkp_settings.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

#include "nxrt/log.h"
#include "o2n/wholefile.h"

namespace nxrt::games::pkp::settings {
namespace {

constexpr Row kRows[] = {
    {"jump_momentum", true, 0, 0, 1, false, "A running jump keeps the running speed in the air."},
    {"jump_momentum_strength", false, 1.0, 0.0, 1.0, false, "How much of the extra running speed a jump keeps. Shown while Jump momentum is on."},
    {"camera_aim", true, 0, 0, 1, false, "Abilities and tools aim where the camera looks."},
    {"camera_aim_reach", false, 0, 0, 4, false, "Extra cells of reach for Camera aim (0: the game's own range). Shown while Camera aim is on."},
    {"inventory_sort", true, 0, 0, 1, false, "Allows Inventory auto-sort below; does nothing by itself. Holding the sort button always works."},
    {"inventory_autosort", true, 0, 0, 1, false, "Sort the bag each time the bag or a container screen opens."},
    {"auto_stack", true, 0, 0, 1, true, "Testing: each time the bag or a container screen opens, the game's sort tops up partial stacks of the same item (it also orders the bag)."},
    {"box_tabs", true, 0, 0, 1, true, "Extra pages and tabs for storage boxes. Off during Link Play. Turning it on shows its two rows below."},
    {"box_tab_pages", false, 4, 2, 12, false, "Pages per standard storage box (needs Box tabs on)."},
    {"big_box_tabs", false, 4, 1, 6, false, "Tabs per big storage box (needs Box tabs on)."},
    {"craft_search", true, 0, 0, 1, true, "A Search button in the crafting screen."},
    {"item_editor", true, 0, 0, 1, true, "Experimental: change the count of a stack in the bag."},
    {"save_now", true, 0, 0, 1, false, "A Save prompt in the pause menu that keeps you in the world."},
    {"craft_range", true, 0, 0, 1, true, "Crafting uses every storage box and the Portal Pod at any distance."},
    {"cheats", true, 0, 0, 1, true, "On shows the cheats below. Use now rows act at once; Add coins and Water Gun area apply when you leave Settings. Single player."},
    {"skip_build", true, 0, 0, 1, true, "Retired (2026-12-20): the Y-Y skip is gone; Cheats > Building time skip replaces it. Kept so old mods.ini files still read."},
    {"time_zone", false, 0, -12, 14, false, "Time travel's time zone, hours from UTC (7, 5.5, -3)."},
    {"testing", true, 0, 0, 1, true, "On shows the Testing tab: new mods and cheats that need reports (cheats: single player). While on, the game also writes a log."},
    {"text_speed", false, 0, 0, 3, true, "Testing: message text appears faster, letter by letter (0 the game's own, 1 Fast, 2 Faster, 3 Instant). Each message still waits for you."},
    {"walk_speed", false, 100, 100, 200, true, "Testing: how fast you walk and run, in percent (100: the game's own). Single player; Link Play keeps the game's speed."},
    {"day_length", false, 100, 100, 300, true, "Testing: how long an in-game day lasts, in percent of a normal day (100: the game's own, 200: twice as long). Single player."},
    {"title_skip", true, 0, 0, 1, true, "After the game starts, the title screen continues your save by itself. The title still waits for A after Save and Quit."},
    {"save_now_at_once", true, 0, 0, 1, true, "The Save prompt saves as soon as you press it, with no question first. Part of the Save now row."},
    {"cheaters_chest", true, 0, 0, 1, true, "Testing: the shop sells a Storage Box for 500 Life Coins that has the same 120 slots in every town. Off keeps its items. Not in Link Play."},
    {"go_home", true, 0, 0, 1, true, "Testing: stuck? Hold L + R + ZL + ZR for 3 seconds to go home in the town you are in. Not in Link Play."},
    {"skip_movies", true, 0, 0, 1, true, "Testing: skips the two story movies. Not in Link Play."},
    {"auto_run", true, 0, 0, 1, true, "Testing: press the left stick in shortly to keep going forward. Move the stick or press it again to stop. Not in Link Play."},
    {"hide_info", true, 0, 0, 1, true, "Testing: hold the left stick in for a second to hide or show all on-screen info. Menus and talks bring it back. Not in Link Play."},
    {"free_craft", true, 0, 0, 1, true, "Testing cheat: crafting needs no materials and takes none. The amounts shown stay your own. Not in Link Play."},
    {"achievements", true, 0, 0, 1, true, "Testing: goals read from your save. Its own tab in Settings, after the game's next start, shows them and your play time. Single player."},
    {"daily_checklist", true, 0, 0, 1, true, "Testing: today's challenges, shop, stamp card, Dream Island, and event on their own tab in Settings, from the game's next start. Single player."},
    {"missing", true, 0, 0, 1, true, "Testing: a tab in Settings, after the game's next start, names what your save still lacks. It only reads. Single player."},
    {"camera_distance", false, 100, 100, 200, true, "Testing: how far away the outdoor camera is, in percent (100: the game's own). Single player."},
    {"building_camera", true, 0, 0, 1, true, "Testing: outdoors, the camera moves up and back while you hold a block or furniture. Off in Link Play."},
    {"dex_teleport", true, 0, 0, 1, true, "Testing: press Minus on a Pokedex entry, then close the menus to stand beside it in this town. Not in Link Play."},
    {"gathering_boost", false, 1, 1, 5, true, "Testing cheat: breaking and picking natural things gives this many times as much (1: the game's own). Single player."},
    {"legendary_tracker", true, 0, 0, 1, true, "Testing: on, this text says if a legendary can appear on your next Dream Island trip, and with which doll. Single player."},
    {"resident_finder", true, 0, 0, 1, true, "Testing: open a resident's Pokedex entry, and it gets a large picture on the pause menu's map. Not in Link Play."},
    {"free_build", true, 0, 0, 1, true, "Testing cheat: a building needs no materials and one helper. Kits that ask for a certain helper keep all of theirs. Not in Link Play."},
    {"long_power_ups", false, 1, 1, 5, true, "Testing cheat: a meal's power-up lasts this many times as many uses of the move (1: the game's own). Single player."},
    {"own_music", true, 0, 0, 1, true, "Testing: plays your own WAV files, from the game's music folder on the SD card, in place of a town's music. Not in Link Play."},
    {"portal_pod", true, 0, 0, 1, true, "Testing: the Portal Pod has 140 slots on seven pages. Off or in Link Play, items on pages 5 to 7 wait in your save."},
    {"minimap", true, 0, 0, 1, true, "Testing: shows the pause menu's town map on the left while you are outdoors. It hides with the other screen info. Not in Link Play."},
    {"photo_camera", true, 0, 0, 1, true, "Testing: in photo mode, press L + R, then move the camera with the left stick, L, and R. L + R again puts it back. Not in Link Play."},
    {"item_finder", true, 0, 0, 1, true, "Testing: pick an item to see which boxes in this town hold it. Its own tab in Settings, after the game's next start. Single player."},
    {"look_at", true, 0, 0, 1, true, "Testing: shows the name of the block, furniture, or resident you look at. Not in Link Play."},
    {"play_as", true, 0, 0, 1, true, "Testing: you look like the resident nearest to you when you turn this on. A, B, Y, ZL, or ZR turns you back for a moment. Not in Link Play."},
    {"color_preset", false, 0, 0, 4, true, "Testing: the world's colors (0: the game's own, 1 Vivid, 2 Warm, 3 Cool, 4 Black and White). Single player."},
    {"colorblind_assist", false, 0, 0, 3, true, "Testing: moves colors apart that look alike to you (0 off, 1 red-blind, 2 green-blind, 3 blue-blind). Single player."},
    {"big_stacks", true, 0, 0, 1, true, "Testing cheat: up to 255 in a slot. Before Link Play or playing without PKP2NX, turn it off with free slots left: big stacks lose items there."},
    {"hide_mod_tabs", true, 0, 0, 1, true, "Hides the Mods, Cheats and Testing tabs. Set in the PKP2NX app; the mods keep their settings."},
    {"vanilla", true, 0, 0, 1, true, "The game with our repairs only: no mods, cheats or tabs. Set in the PKP2NX app; the mods keep their settings."},
};
static_assert(sizeof(kRows) / sizeof(kRows[0]) == static_cast<size_t>(Key::Count));

// Settings that are gone: an old file's line is skipped, and is not written again.
constexpr const char* kGone[] = {"link_interact_everywhere"};   // always on: a stray off broke building in Link Play

// On by default up to PKP1.4.2, off since. Who has played before keeps them on until they turn them off (load()).
constexpr Key kOnBefore[] = {Key::JumpMomentum, Key::CameraAim, Key::InventorySort, Key::SaveNow};

constexpr size_t kN = static_cast<size_t>(Key::Count);
double g_val[kN];
bool g_init;
std::atomic<bool> g_dirty;  // set by game threads after the value, taken by save() before it reads them
char g_path[640];

void defaults() {
    for (size_t i = 0; i < kN; ++i) g_val[i] = kRows[i].def;
    g_init = true;
}

// An earlier start of the game left its log, its list of files read at the start, or the summary of its last run (all that PKP1.3.2
// and older leave with the log off). Asked at boot, before this run writes any of them. A start that failed is no play.
bool played_before(const char* game_dir) {
    for (const char* left : {"logs/prev.log", "start-reads.bin", "logs/last-summary.txt"}) {
        char path[sizeof g_path], first[12] = {};
        std::snprintf(path, sizeof path, "%s/%s", game_dir ? game_dir : ".", left);
        if (FILE* f = o2n_file_open(path)) {
            const size_t n = std::fread(first, 1, sizeof first - 1, f);
            std::fclose(f);
            if (n < 11 || std::memcmp(first, "Boot failed", 11) != 0) return true;
        }
    }
    return false;
}

// The mods of kOnBefore with no line in the file: on for who has played before, off for a new player. Written down at once, so that
// the next start does not take a new player for an old one.
void settle(const char* game_dir, const bool* read) {
    bool open = false;
    for (Key k : kOnBefore) open |= !read[static_cast<size_t>(k)];
    if (!open) return;
    const bool before = played_before(game_dir);
    for (Key k : kOnBefore)
        if (!read[static_cast<size_t>(k)]) set_bool(k, before);
    NXLOG_I("mods", "%s: the mods that were on by default stay %s", g_path, before ? "on (played before)" : "off (new player)");
    if (!save()) NXLOG_W("mods", "%s could not be written", g_path);
}

}  // namespace

const Row& row(Key k) { return kRows[static_cast<size_t>(k)]; }
bool get_bool(Key k) { return get_double(k) != 0.0; }
int get_int(Key k) { return static_cast<int>(get_double(k)); }
double get_double(Key k) {
    if (!g_init) defaults();
    return g_val[static_cast<size_t>(k)];
}
void set_bool(Key k, bool v) { set_double(k, v ? 1.0 : 0.0); }
void set_int(Key k, int v) { set_double(k, static_cast<double>(v)); }
void set_double(Key k, double v) {
    if (!g_init) defaults();
    const Row& r = kRows[static_cast<size_t>(k)];
    v = v < r.lo ? r.lo : v > r.hi ? r.hi : v;
    if (g_val[static_cast<size_t>(k)] != v) {
        g_val[static_cast<size_t>(k)] = v;
        g_dirty = true;
    }
}
bool dirty() { return g_dirty; }

namespace {
bool text_is_on(const char* v) { return !std::strncmp(v, "on", 2) || !std::strncmp(v, "true", 4) || *v == '1'; }

// A switch as the file at `path` has it now; `on` when the file or its line is not there.
bool switch_in(const char* path, Key k, bool on) {
    const Row& r = kRows[static_cast<size_t>(k)];
    FILE* f = o2n_file_open(path);
    if (!f) return on;
    char line[256];
    const size_t n = std::strlen(r.name);
    while (std::fgets(line, sizeof line, f)) {
        const char* p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (std::strncmp(p, r.name, n)) continue;
        const char* q = p + n;
        while (*q == ' ' || *q == '\t') ++q;
        if (*q != '=') continue;
        ++q;
        while (*q == ' ' || *q == '\t') ++q;
        on = text_is_on(q);  // the last line wins, as in load()
    }
    std::fclose(f);
    return on;
}
}  // namespace

bool file_bool(const char* game_dir, Key k) {
    char path[sizeof g_path];
    std::snprintf(path, sizeof path, "%s/mods.ini", game_dir ? game_dir : ".");
    return switch_in(path, k, kRows[static_cast<size_t>(k)].def != 0.0);
}

void load(const char* game_dir) {
    defaults();
    std::snprintf(g_path, sizeof g_path, "%s/mods.ini", game_dir ? game_dir : ".");
    bool read[kN] = {};
    FILE* f = o2n_file_open(g_path);
    if (!f) {
        NXLOG_I("mods", "no %s: every mod at its default", g_path);
        settle(game_dir, read);
        return;
    }
    char line[256];
    unsigned n = 0, bad = 0;
    while (std::fgets(line, sizeof line, f)) {
        char* p = line;
        while (*p == ' ' || *p == '\t') ++p;
        if (*p == '#' || *p == ';' || *p == '\n' || *p == '\r' || !*p) continue;
        char* eq = std::strchr(p, '=');
        if (!eq) { ++bad; continue; }
        char* e = eq;
        while (e > p && (e[-1] == ' ' || e[-1] == '\t')) --e;
        *e = 0;
        char* v = eq + 1;
        while (*v == ' ' || *v == '\t') ++v;
        bool found = false;
        for (const char* gone : kGone) found |= !std::strcmp(p, gone);
        for (size_t i = 0; i < kN; ++i) {
            if (std::strcmp(p, kRows[i].name)) continue;
            found = true;
            const double d = kRows[i].is_bool ? (text_is_on(v) ? 1.0 : 0.0) : std::strtod(v, nullptr);
            set_double(static_cast<Key>(i), d);
            read[i] = true;
            ++n;
        }
        if (!found) ++bad;
    }
    std::fclose(f);
    g_dirty = false;
    NXLOG_I("mods", "%s: %u setting(s) read, %u line(s) not understood", g_path, n, bad);
    settle(game_dir, read);
}

bool save() {
    if (!g_path[0]) return false;
    // First, so that a change made from here on is saved the next time.
    g_dirty = false;
    // Only the apps change these, perhaps while the game is open: the file is right, not what was read at the start.
    for (Key k : {Key::HideModTabs, Key::Vanilla}) g_val[static_cast<size_t>(k)] = switch_in(g_path, k, get_bool(k)) ? 1.0 : 0.0;
    static char text[96 * (kN + 1)];
    size_t len = 0;
    const auto line = [&len](const char* form, const auto... values) {
        const int n = std::snprintf(text + len, sizeof text - len, form, values...);
        if (n > 0) len += static_cast<size_t>(n);
        return n > 0 && len < sizeof text;
    };
    bool ok = line("%s\n", "# Pokopia mods (Pokopia mods). Also changed by the game's Settings screen, Mods tab.");
    for (size_t i = 0; ok && i < kN; ++i) {
        if (kRows[i].is_bool) ok = line("%s = %s\n", kRows[i].name, g_val[i] != 0.0 ? "on" : "off");
        else ok = line("%s = %g\n", kRows[i].name, g_val[i]);
    }
    ok = ok && o2n_file_replace(g_path, text, len);
    if (!ok) g_dirty = true;
    return ok;
}

}  // namespace nxrt::games::pkp::settings
