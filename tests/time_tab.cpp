// The in-game Time tab (issue #1 and the owner's 2026-12-18 review): events first, Back to real time on top, a Game clock line, a
// custom date and the time zone at the bottom. Drives the real tab (pkp_options_time.cpp), pkp_time.cpp and mods.ini (pkp_settings.cpp)
// on the host with a fake console clock, row by row as the player sees them. Build with -std=c++20 -Iinclude -Imods/pokopia and those
// three sources; run with a new empty directory. Prints "time tab passed".
#include "core/pkp_settings.h"
#include "nxrt/ctx.h"
#include "nxrt/host.h"
#include "ui/pkp_options_model.h"
#include "ui/pkp_time.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

static int64_t g_console, g_offset;
static int g_reloads;
static int64_t fake_offset() { return g_offset; }
static void fake_set_offset(int64_t s) { g_offset = s; }
static int64_t fake_console() { return g_console; }
static void fake_log(const char*, ...) {}
static O2nModHost make_host() {
    O2nModHost h{};
    h.log = fake_log;
    h.clock_offset = fake_offset;
    h.set_clock_offset = fake_set_offset;
    h.console_time = fake_console;
    return h;
}
static O2nModHost g_fake = make_host();

namespace nxrt {
const O2nModHost* g_host = &g_fake;
}
extern "C" void pkp_native_call(Ctx* c, uint64_t, uint64_t) { c->x[0] = 0; }   // the Link Play check: not in Link Play
// The pause menu: a travel waits there (save_now::travel); pause_menu() is the next idle pause menu, where it saves and reloads.
static bool g_wait;
static int64_t g_wait_target;
namespace nxrt::games::pkp::save_now {
void travel(int64_t t) { g_wait = true; g_wait_target = t; }
void cancel_travel() { g_wait = false; }
bool travel_waiting(int64_t* t) {
    if (g_wait && t) *t = g_wait_target;
    return g_wait;
}
}
static void pause_menu() {
    if (!g_wait) return;
    g_offset = g_wait_target;
    g_wait = false;
    ++g_reloads;
}

using namespace nxrt::games::pkp;
using options_detail::Use;
using settings::Key;
static auto& tab = options_detail::time_tab();
static ::Ctx ctx{};

static int row(const char* label) {
    for (int i = 0; i < tab.count(); ++i)
        if (!std::strcmp(tab.label(i), label)) return i;
    std::fprintf(stderr, "no row %s\n", label);
    assert(!"row missing");
    return -1;
}
static std::string value(int i) {
    char b[96];
    return tab.value_text(i, tab.cur[i], b, sizeof b);
}
static std::string value(const char* label) { return value(row(label)); }
static const char* desc(const char* label) { return tab.desc(row(label)); }
static void press(const char* label, int pos = 1) { tab.pick(row(label), pos); }
// Closing Settings; `stay` = the player stays on the pause menu it closes into (else closes that too, at once).
static void close_settings(bool stay = true) {
    tab.commit(&ctx);
    tab.accept();
    if (stay) pause_menu();
}
static void mods_ini(const char* dir, const char* text) {
    std::ofstream(std::filesystem::path(dir) / "mods.ini") << text;
    settings::load(dir);
}

int main(int argc, char** argv) {
    if (argc != 2 || !std::filesystem::create_directory(argv[1])) return 2;
    // Pure helpers (pkp_time.cpp).
    char t[16];
    zone_text(0, t, sizeof t); assert(!std::strcmp(t, "UTC"));
    zone_text(7 * 60, t, sizeof t); assert(!std::strcmp(t, "UTC+7"));
    zone_text(330, t, sizeof t); assert(!std::strcmp(t, "UTC+5:30"));
    zone_text(-210, t, sizeof t); assert(!std::strcmp(t, "UTC-3:30"));
    zone_text(345, t, 6); assert(!std::strcmp(t, "UTC+5"));
    assert(zone_minutes(zone_pos(7)) == 420 && zone_minutes(zone_pos(-3)) == -180 && zone_minutes(zone_pos(5.4)) == 300);
    assert(zone_file_minutes(5.5) == 330 && zone_file_minutes(5.75) == 345 && zone_file_minutes(-99) == -12 * 60);
    assert(zone_minutes(zone_pos(99)) == 14 * 60 && zone_file_minutes(0.0 / 0.0) == 0);

    // A console at 2026-12-18 03:00 UTC, set to UTC-5 in mods.ini: 22:00 on the 17th, local.
    g_console = posix_of(2026, 12, 18, 3, 0);
    mods_ini(argv[1], "time_zone = -5\n");
    tab.open(nullptr);

    // Layout: Back to real time, Game clock, Event page, 2 events, then the custom date and the time zone; at most 11 rows
    // (kMaxRows: the screen keeps ids 0x26, 0x27 and 0x2b for itself).
    assert(row("Back to real time") == 0 && row("Game clock") == 1 && row("Event page") == 2);
    assert(row("Year") == 5 && row("Minute") == 9 && row("Time zone") == 10 && tab.count() == 11);
    for (int i = 0; i < tab.count(); ++i) assert(tab.shape(i).use == Use::Rows || tab.shape(i).use == Use::ReadOnly);
    assert(value("Back to real time") == "Already real time" && tab.shape(0).use == Use::ReadOnly);
    assert(value("Game clock") == "Console time" && tab.shape(1).use == Use::ReadOnly);
    {   // owner, 2026-12-19: state on the left, the action on the right; read-only rows have an empty right value
        char b[96];
        assert(std::string(tab.value_text(0, 1, b, sizeof b)).empty() && std::string(tab.value_text(1, 1, b, sizeof b)).empty());
        assert(std::string(tab.value_text(3, 1, b, sizeof b)) == "Travel here" && std::strstr(tab.desc(3), "Travel here"));
    }
    assert(value("Time zone") == "UTC-5" && value("Day") == "17" && value("Hour") == "22" && value("Month") == "Dec");
    assert(!tab.changed());

    // The events, current and next first; "Now" by the local date (the 17th at UTC-5 is inside 11-26 Dec).
    assert(std::string(tab.label(3)) == "Delibird's Gift Swap" && value(3) == "Now");
    assert(std::string(tab.label(4)) == "Delibird's Gift Swap Part 2" && value(4) == "26 Dec - 10 Jan");
    assert(std::strstr(tab.desc(4), "Move to Travel here to pick it") && std::strstr(tab.desc(4), "26 Dec 2026 to 10 Jan 2027, from 05:00"));

    // Picking an event: travel to its first day at 12:00 local, the row says Picked, the clock line and notes say what happens.
    press("Delibird's Gift Swap Part 2");
    assert(value("Delibird's Gift Swap Part 2") == "Picked");
    assert(value("Game clock") == "Travel to 26 Dec 2026, 12:00");
    assert(std::strstr(desc("Game clock"), "Close Settings and stay on the pause menu") && std::strstr(desc("Game clock"), "26 Dec 2026, 12:00 UTC-5"));
    assert(std::strstr(desc("Delibird's Gift Swap Part 2"), "Picked. Close Settings and stay on the pause menu: the game saves, goes back to the title and continues on 26 Dec 2026, 12:00 UTC-5"));
    assert(value("Day") == "26" && value("Hour") == "12" && value("Year") == "2026");
    assert(value("Back to real time") == "Travelled" && tab.shape(0).use == Use::Rows);
    {
        char b[96];
        assert(std::string(tab.value_text(0, 1, b, sizeof b)) == "Use now" && std::strstr(tab.desc(0), "Use now"));
    }
    assert(tab.changed() && g_reloads == 0);
    close_settings();
    assert(g_offset == posix_of(2026, 12, 26, 17, 0) - g_console && g_reloads == 1);   // 12:00 at UTC-5 = 17:00 UTC

    // Reopened: the travelled clock, Back to real time offered, nothing pending.
    tab.open(nullptr);
    assert(value("Game clock") == "26 Dec 2026, 12:00" && value("Back to real time") == "Travelled" && !tab.changed());
    assert(std::strstr(desc("Game clock"), "travelled clock"));
    close_settings();                                             // nothing changed: no reload
    assert(g_reloads == 1);

    // "Now" follows the events' 05:00 turn: on 26 Dec at 12:00 only Part 2 runs (Part 1 ended at 04:59).
    tab.open(nullptr);
    assert(value("Delibird's Gift Swap Part 2") == "Now" && value("Delibird's Gift Swap") != "Now");
    press("Hour", 4);                                             // 26 Dec 04:00: still Part 1
    assert(value("Delibird's Gift Swap") == "Now" && value("Delibird's Gift Swap Part 2") != "Now");
    tab.revert();

    // An event page change keeps the pick visible state and moves nothing.
    tab.open(nullptr);
    press("Event page", 1);
    assert(value("Event page") == "Page 2 of 6" && !tab.changed());   // 12 events, 2 a page (kMaxRows)
    press("Event page", 0);

    // A time zone change alone converts the shown date, is saved, and never reloads.
    press("Time zone", zone_pos(9));
    assert(value("Time zone") == "UTC+9" && value("Day") == "27" && value("Hour") == "02");   // 26 Dec 17:00 UTC = 27 Dec 02:00 at UTC+9
    assert(tab.changed());
    close_settings();
    assert(g_reloads == 1 && settings::get_double(Key::TimeZone) == 9.0 && settings::dirty() && settings::save());
    settings::load(argv[1]);
    assert(settings::get_double(Key::TimeZone) == 9.0);

    // A custom date: moving a row means travelling there.
    tab.open(nullptr);
    press("Hour", 20);
    assert(value("Game clock") == "Travel to 27 Dec 2026, 20:00" && tab.changed());
    close_settings();
    assert(g_offset == posix_of(2026, 12, 27, 11, 0) - g_console && g_reloads == 2);   // 20:00 at UTC+9 = 11:00 UTC

    // Back to real time: console time again on closing.
    tab.open(nullptr);
    press("Back to real time");
    assert(value("Game clock") == "Back to console time" && value("Back to real time") == "Picked" && tab.changed());
    assert(std::strstr(desc("Game clock"), "console's own time"));
    close_settings();
    assert(g_offset == 0 && g_reloads == 3);
    tab.open(nullptr);
    assert(value("Back to real time") == "Already real time" && value("Game clock") == "Console time");

    // V1, 2026-12-18: Settings closed, then the pause menu at once. The travel waits for the pause menu; the clock is unchanged.
    const int64_t part2 = posix_of(2026, 12, 26, 3, 0) - g_console;   // 12:00 at UTC+9 = 03:00 UTC
    press("Delibird's Gift Swap Part 2");
    close_settings(false);
    assert(g_wait && g_offset == 0 && g_reloads == 3);
    tab.open(nullptr);
    assert(value("Game clock") == "Waiting: 26 Dec 2026, 12:00" && value("Back to real time") == "Travelled" && !tab.changed());
    assert(std::strstr(desc("Game clock"), "Waiting for the pause menu") && std::strstr(desc("Game clock"), "26 Dec 2026, 12:00 UTC+9"));
    close_settings(false);                                        // nothing changed: it still waits, same target
    assert(g_wait && g_wait_target == part2 && g_reloads == 3);
    // Back to real time cancels a waiting travel: nothing to reload.
    tab.open(nullptr);
    press("Back to real time");
    assert(value("Game clock") == "Back to console time");
    close_settings(false);
    assert(!g_wait && g_offset == 0 && g_reloads == 3);
    tab.open(nullptr);
    assert(value("Game clock") == "Console time" && value("Back to real time") == "Already real time");
    // Picked again and the pause menu left; the next pause menu travels.
    press("Delibird's Gift Swap Part 2");
    close_settings(false);
    pause_menu();
    assert(g_offset == part2 && g_reloads == 4);
    // Back to real time from a travelled clock, pause menu left: "Waiting: console time" until the next pause menu.
    tab.open(nullptr);
    press("Back to real time");
    close_settings(false);
    assert(g_wait && g_wait_target == 0 && g_offset == part2);
    tab.open(nullptr);
    assert(value("Game clock") == "Waiting: console time" && value("Back to real time") == "Already real time");
    assert(std::strstr(desc("Game clock"), "the console's own time"));
    pause_menu();
    assert(g_offset == 0 && g_reloads == 5);
    tab.open(nullptr);
    assert(value("Game clock") == "Console time");

    // Discarding the screen (B without saving) forgets a pick.
    press("Delibird's Gift Swap Part 2");
    assert(tab.changed());
    tab.revert();
    assert(!tab.changed() && value("Game clock") == "Console time");

    // A custom date while on console time, starting from the console's own: a one-minute move is a travel.
    press("Minute", (std::stoi(value("Minute")) + 1) % 60);
    assert(tab.changed() && value("Game clock").rfind("Travel to ", 0) == 0);
    tab.revert();

    // A half-hour zone written in mods.ini is used as written until the row is moved.
    mods_ini(argv[1], "time_zone = 5.5\n");
    tab.open(nullptr);
    assert(value("Time zone") == "UTC+5:30" && value("Hour") == "08" && value("Minute") == "30");   // 03:00 UTC = 08:30
    char b[32];
    assert(!std::strcmp(tab.value_text(row("Time zone"), tab.cur[row("Time zone")] + 1, b, sizeof b), "UTC+7"));
    press("Hour", 0);
    press("Minute", 0);
    close_settings();
    assert(g_offset == posix_of(2026, 12, 17, 18, 30) - g_console && settings::get_double(Key::TimeZone) == 5.5);
    // The mods' built-in events and the profile's event lines (games/pokopia/profile.ini, copied into game.ini) list the same dates in
    // the same order (run from the repository's root).
    {
        std::ifstream prof("games/pokopia/profile.ini");
        assert(prof);
        std::string line, mine;
        while (std::getline(prof, line))
            if (line.rfind("event = ", 0) == 0) mine += line.substr(8, 21) + "\n";   // "2026-03-10 2026-03-25"
        std::string builtin;
        for (const char* q = builtin_events(); *q;) {
            const char* e = std::strchr(q, '\n');
            const std::string l(q, e ? e - q : std::strlen(q));
            builtin += l.substr(0, 10) + " " + l.substr(11, 10) + "\n";
            q = e ? e + 1 : q + l.size();
        }
        if (mine != builtin) std::fprintf(stderr, "profile:\n%sbuilt-in:\n%s", mine.c_str(), builtin.c_str());
        assert(!mine.empty() && mine == builtin);
    }
    std::puts("time tab passed");
}
