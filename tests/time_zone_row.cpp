// Issue #1: the Time tab's "Time zone" row. Drives the real Time tab (pkp_options_time.cpp), pkp_time.cpp and mods.ini
// (pkp_settings.cpp) on the host with a fake console clock. Build with -std=c++20 -Iinclude -Imods/pokopia and those three sources;
// run with a new empty directory. Prints "time zone row passed".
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
namespace nxrt::games::pkp::save_now {
void save_and_quit(int64_t) { ++g_reloads; }
}

using namespace nxrt::games::pkp;
using settings::Key;

static int row_of(options_detail::TabModel& t, const char* label) {
    for (int i = 0; i < t.count(); ++i)
        if (!std::strcmp(t.label(i), label)) return i;
    assert(!"row missing");
    return -1;
}

int main(int argc, char** argv) {
    if (argc != 2 || !std::filesystem::create_directory(argv[1])) return 2;
    // Pure helpers.
    char t[16];
    const int utc = zone_pos(0.0);
    assert(zone_minutes(utc) == 0);
    zone_text(0, t, sizeof t); assert(!std::strcmp(t, "UTC"));
    zone_text(7 * 60, t, sizeof t); assert(!std::strcmp(t, "UTC+7"));
    zone_text(330, t, sizeof t); assert(!std::strcmp(t, "UTC+5:30"));
    zone_text(-210, t, sizeof t); assert(!std::strcmp(t, "UTC-3:30"));
    zone_text(345, t, 6); assert(!std::strcmp(t, "UTC+5"));   // cut to fit, still terminated
    assert(zone_minutes(zone_pos(7)) == 420 && zone_minutes(zone_pos(-3)) == -180);
    assert(zone_minutes(zone_pos(5.4)) == 300 && zone_minutes(zone_pos(1)) - zone_minutes(zone_pos(0)) == 60);   // whole hours
    assert(zone_file_minutes(5.5) == 330 && zone_file_minutes(5.75) == 345 && zone_file_minutes(5.6) == 330);    // mods.ini: nearest 15
    assert(zone_file_minutes(-99) == -12 * 60 && zone_file_minutes(0.0 / 0.0) == 0);
    assert(zone_minutes(zone_pos(99)) == 14 * 60 && zone_minutes(zone_pos(-99)) == -12 * 60);
    assert(zone_minutes(zone_pos(0.0 / 0.0)) == 0);

    // mods.ini: absent -> UTC; "time_zone = 7" -> +7; saved as hours.
    settings::load(argv[1]);
    assert(settings::get_double(Key::TimeZone) == 0.0);
    std::ofstream(std::filesystem::path(argv[1]) / "mods.ini") << "time_zone = 7\n";
    settings::load(argv[1]);
    assert(settings::get_double(Key::TimeZone) == 7.0);

    static ::Ctx ctx{};
    auto& tab = options_detail::time_tab();
    g_console = posix_of(2026, 12, 18, 3, 0);   // 03:00 UTC = 10:00 at UTC+7
    g_offset = 0;
    tab.open(nullptr);
    const int zone = row_of(tab, "Time zone");
    assert(tab.cur[zone] == zone_pos(7) && tab.def(zone) == utc);
    char v[32];
    assert(!std::strcmp(tab.value_text(zone, tab.cur[zone], v, sizeof v), "UTC+7"));
    assert(tab.cur[4] == 10 && tab.cur[3] == 17);                 // the rows show local time: day 18, 10:00

    // The issue: travel to 00:00 local of the 19th on a UTC+7 console -> the game clock is 00:00 local (17:00 UTC of the 18th).
    tab.cur[0] = 1; tab.cur[3] = 18; tab.cur[4] = 0; tab.cur[5] = 0;
    assert(tab.changed());
    tab.commit(&ctx); tab.accept();
    assert(g_offset == posix_of(2026, 12, 18, 17, 0) - g_console && g_reloads == 1);

    // Changing only the zone saves it and never moves the game clock.
    tab.open(nullptr);
    assert(tab.cur[3] == 18 && tab.cur[4] == 0);                  // reopened: still 00:00 local of the 19th
    const int64_t before = g_offset;
    tab.cur[zone] = zone_pos(-3);
    assert(tab.changed());
    tab.commit(&ctx); tab.accept();
    assert(g_offset == before && g_reloads == 1);
    assert(settings::dirty() && settings::save());
    settings::load(argv[1]);
    assert(settings::get_double(Key::TimeZone) == -3.0);
    tab.open(nullptr);
    assert(tab.cur[3] == 17 && tab.cur[4] == 14);                 // the same moment shown at UTC-3: the 18th, 14:00

    // Back to real time fills the rows with the console's local time and keeps the zone.
    tab.pick(row_of(tab, "Back to real time"), 1);
    assert(tab.cur[zone] == zone_pos(-3) && tab.cur[0] == 0 && tab.cur[4] == 0 && tab.cur[3] == 17);   // 03:00 UTC = 00:00 at UTC-3
    tab.commit(&ctx); tab.accept();
    assert(g_offset == 0 && g_reloads == 2);

    // An event row keeps the zone row and names the zone.
    tab.open(nullptr);
    int ev = row_of(tab, "Back to real time") + 1;
    while (ev < tab.count() && !std::strcmp(tab.label(ev), "Event page")) ++ev;
    assert(ev < tab.count());                                     // the built-in events give at least one row
    tab.pick(ev, 1);
    assert(tab.cur[zone] == zone_pos(-3) && tab.cur[4] == 12);
    assert(std::strstr(tab.desc(ev), "12:00 UTC-3"));
    // Moving the time zone row converts the date rows at once (same moment), and leaving does not reload or move the clock.
    std::ofstream(std::filesystem::path(argv[1]) / "mods.ini") << "time_zone = 7\n";
    settings::load(argv[1]);
    g_offset = 0;
    tab.open(nullptr);
    assert(tab.cur[3] == 17 && tab.cur[4] == 10 && tab.shape(zone).use == options_detail::Use::Rows);   // 10:00 at UTC+7
    tab.pick(zone, zone_pos(-3));
    assert(tab.cur[zone] == zone_pos(-3) && tab.cur[3] == 17 && tab.cur[4] == 0);                       // 00:00 at UTC-3
    tab.pick(zone, zone_pos(9));
    assert(tab.cur[3] == 17 && tab.cur[4] == 12);                                                         // 12:00 at UTC+9
    assert(tab.changed());
    const int reloads = g_reloads;
    tab.commit(&ctx); tab.accept();
    assert(g_offset == 0 && g_reloads == reloads && settings::get_double(Key::TimeZone) == 9.0);
    // With Time travel on, a zone change alone is no new moment: no reload, the offset stays.
    tab.open(nullptr);
    tab.cur[0] = 1; tab.cur[4] = 20;                                                                      // 20:00 at UTC+9 = 11:00 UTC
    tab.commit(&ctx); tab.accept();
    const int64_t travelled = g_offset;
    assert(travelled == posix_of(2026, 12, 18, 11, 0) - g_console && g_reloads == reloads + 1);
    tab.open(nullptr);
    tab.pick(zone, zone_pos(0));
    assert(tab.cur[4] == 11 && tab.cur[0] == 1);                                                          // the same moment in UTC
    tab.commit(&ctx); tab.accept();
    assert(g_offset == travelled && g_reloads == reloads + 1);
    g_offset = 0;

    // A half-hour zone written in mods.ini is used as written and shown as such until the row is moved.
    std::ofstream(std::filesystem::path(argv[1]) / "mods.ini") << "time_zone = 5.5\n";
    settings::load(argv[1]);
    tab.open(nullptr);
    assert(!std::strcmp(tab.value_text(zone, tab.cur[zone], v, sizeof v), "UTC+5:30"));
    assert(tab.cur[3] == 17 && tab.cur[4] == 8 && tab.cur[5] == 30);            // 03:00 UTC = 08:30 at UTC+5:30
    assert(!std::strcmp(tab.value_text(zone, tab.cur[zone] + 1, v, sizeof v), "UTC+7"));   // moved: whole hours
    tab.cur[0] = 1; tab.cur[4] = 0; tab.cur[5] = 0;                               // 00:00 local of the 18th at UTC+5:30
    tab.commit(&ctx); tab.accept();
    assert(g_offset == posix_of(2026, 12, 17, 18, 30) - g_console);
    assert(settings::get_double(Key::TimeZone) == 5.5);                           // the zone row did not move: kept
    std::puts("time zone row passed");
}
