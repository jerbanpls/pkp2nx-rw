// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port: the mods' settings (core/pkp_settings.h) from mods.ini. Reads and sets happen on game threads (plain loads and
// stores of a fixed table); the file is read at boot (launcher thread) and written by save() only where files may be used.
#include "core/pkp_settings.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "nxrt/log.h"

namespace nxrt::games::pkp::settings {
namespace {

constexpr Row kRows[] = {
    {"jump_momentum", true, 1, 0, 1, false, "A running jump keeps the running speed in the air."},
    {"jump_momentum_strength", false, 1.0, 0.0, 1.0, false, "How much of the extra running speed a jump keeps. Shown while Jump momentum is on."},
    {"camera_aim", true, 1, 0, 1, false, "Abilities and tools aim where the camera looks."},
    {"camera_aim_reach", false, 0, 0, 4, false, "Extra cells of reach for Camera aim (0: the game's own range). Shown while Camera aim is on."},
    {"inventory_sort", true, 1, 0, 1, false, "Allows Inventory auto-sort below; does nothing by itself. Holding the sort button always works."},
    {"inventory_autosort", true, 0, 0, 1, false, "Sort the bag each time the bag or a container screen opens."},
    {"auto_stack", true, 0, 0, 1, true, "Testing: each time the bag or a container screen opens, the game's sort tops up partial stacks of the same item (it also orders the bag)."},
    {"box_tabs", true, 0, 0, 1, true, "Extra pages and tabs for storage boxes. Off during Link Play. Turning it on shows its two rows below."},
    {"box_tab_pages", false, 4, 2, 12, false, "Pages per standard storage box (needs Box tabs on)."},
    {"big_box_tabs", false, 4, 1, 6, false, "Tabs per big storage box (needs Box tabs on)."},
    {"craft_search", true, 0, 0, 1, true, "A Search button in the crafting screen."},
    {"item_editor", true, 0, 0, 1, true, "Experimental: change the count of a stack in the bag."},
    {"save_now", true, 1, 0, 1, false, "A Save prompt in the pause menu that keeps you in the world."},
    {"craft_range", true, 0, 0, 1, true, "Crafting uses every storage box at any distance."},
    {"cheats", true, 0, 0, 1, true, "On shows the cheats below. Use now rows act at once; Add coins and Water Gun area apply when you leave Settings. Single player."},
    {"link_interact_everywhere", true, 1, 0, 1, false, "Link Play: build and interact in every area (on by default). Both players need it on."},
    {"skip_build", true, 0, 0, 1, true, "Retired (2026-12-20): the Y-Y skip is gone; Testing > Building time skip replaces it. Kept so old mods.ini files still read."},
    {"time_zone", false, 0, -12, 14, false, "Time travel's time zone, hours from UTC (7, 5.5, -3)."},
    {"testing", true, 0, 0, 1, true, "On shows the Testing tab: new mods and cheats that need reports (cheats: single player). While on, the game also writes a log."},
    {"text_speed", false, 0, 0, 3, true, "Testing: message text appears faster, letter by letter (0 the game's own, 1 Fast, 2 Faster, 3 Instant). Each message still waits for you."},
    {"walk_speed", false, 100, 100, 200, true, "Testing: how fast you walk and run, in percent (100: the game's own). Single player; Link Play keeps the game's speed."},
    {"day_length", false, 100, 100, 300, true, "Testing: how long an in-game day lasts, in percent of a normal day (100: the game's own, 200: twice as long). Single player."},
    {"title_skip", true, 0, 0, 1, true, "After the game starts, the title screen continues your save by itself. The title still waits for A after Save and Quit."},
};
static_assert(sizeof(kRows) / sizeof(kRows[0]) == static_cast<size_t>(Key::Count));

constexpr size_t kN = static_cast<size_t>(Key::Count);
double g_val[kN];
bool g_init, g_dirty;
char g_path[640];

void defaults() {
    for (size_t i = 0; i < kN; ++i) g_val[i] = kRows[i].def;
    g_init = true;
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
}  // namespace

bool file_bool(const char* game_dir, Key k) {
    const Row& r = kRows[static_cast<size_t>(k)];
    bool on = r.def != 0.0;
    char path[sizeof g_path];
    std::snprintf(path, sizeof path, "%s/mods.ini", game_dir ? game_dir : ".");
    FILE* f = std::fopen(path, "r");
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

void load(const char* game_dir) {
    defaults();
    std::snprintf(g_path, sizeof g_path, "%s/mods.ini", game_dir ? game_dir : ".");
    FILE* f = std::fopen(g_path, "r");
    if (!f) {
        NXLOG_I("mods", "no %s: every mod at its default", g_path);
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
        for (size_t i = 0; i < kN; ++i) {
            if (std::strcmp(p, kRows[i].name)) continue;
            found = true;
            const double d = kRows[i].is_bool ? (text_is_on(v) ? 1.0 : 0.0) : std::strtod(v, nullptr);
            set_double(static_cast<Key>(i), d);
            ++n;
        }
        if (!found) ++bad;
    }
    std::fclose(f);
    g_dirty = false;
    NXLOG_I("mods", "%s: %u setting(s) read, %u line(s) not understood", g_path, n, bad);
}

bool save() {
    if (!g_path[0]) return false;
    FILE* f = std::fopen(g_path, "w");
    if (!f) return false;
    std::fputs("# Pokopia mods (Pokopia mods). Also changed by the game's Settings screen, Mods tab.\n", f);
    for (size_t i = 0; i < kN; ++i) {
        if (kRows[i].is_bool) std::fprintf(f, "%s = %s\n", kRows[i].name, g_val[i] != 0.0 ? "on" : "off");
        else std::fprintf(f, "%s = %g\n", kRows[i].name, g_val[i]);
    }
    const bool ok = std::fclose(f) == 0;
    if (ok) g_dirty = false;
    return ok;
}

}  // namespace nxrt::games::pkp::settings
