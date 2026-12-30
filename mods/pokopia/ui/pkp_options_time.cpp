// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_options_time.cpp (the Extras tab's clock rows and the Events tab);
// changes marked "Switch port".
// In-game Options, the Time tab (pkp_options_model.h). Switch port ("straightforward and easy to use"), events first:
//   Back to real time   a button while the clock is shifted or a travel is pending ("Traveled" or "Picked" | "Use now"), else "Already real time"
//   Game clock          read-only: "Console time" or "Travel to Dec 26, 2026, 12:00"; its note says to close Settings to apply
//   Page                only when the events and the date do not fit together: the events first, the date rows on the last page
//   <events>            one button per built-in event (pkp_time.cpp builtin_events(), in parse_events' order); its value is its dates,
//                       "Now" while it runs on the shown clock, "Picked" once chosen; picking sets its first day at 12:00 local
//   Year .. Minute      a custom date: moving one means travelling there
//   Time zone           the zone the dates are shown and taken in; moving it converts the date (same moment)
// Every row rebuilds the list (Use::Rows, the cursor stays), so the clock line and the notes follow each press. The state lives in the
// tab (travel_, the date fields, the zone); the rows' positions are written from it. Nothing of the clock reaches the settings
// (as in upstream game-layer); the time zone is saved in mods.ini.
// Switch port: the mods have no time zone access (the runtime's own clock_date is UTC too), so the player picks one: the "Time zone"
// row (issue #1, saved in mods.ini as time_zone, hours from UTC; UTC by default). The date rows show and take that zone's time; changing
// only the zone never moves the game clock. The console's time cannot be
// read on a game thread (no newlib or libnx calls there): the runtime's background thread samples it once a second (time_sample()), so the
// rows' "now" is up to a second old. The game's clock is console + clock offset; on commit the travel (offset = chosen - console) is
// handed to save_now::travel: at the next idle pause menu the offset is set, the game saves and goes back to the title, so that it reads
// the new time. Until then the travel waits (the tab shows "Waiting") and the clock is unchanged. A shift under a minute is not applied.
#include "ui/pkp_options_model.h"

#include "core/pkp_settings.h"

#include <ctime>

#include "nxrt/clock.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "nxrt/host.h"
#include "nxrt/notices.h"
#include "ui/pkp_save_now.h"
#include "ui/pkp_time.h"

// Switch port: the line starts with the literal "time travel: " (NXLOG_ would put the tag in an argument).
#define TT_LOG(fmt, ...) do { if (::nxrt::g_host) ::nxrt::g_host->log("mods: " fmt, ##__VA_ARGS__); } while (0)

namespace nxrt::games::pkp::options_detail {
namespace {

constexpr int kTop = 2;                       // Back to real time, Game clock
constexpr int kCustom = 6;                    // Year, Month, Day, Hour, Minute, Time zone
constexpr int kEventHour = 12;                // the hour of the day an event row sets (local, in the time zone)
constexpr int kEventTurn = 5;                 // events run from 05:00 local on the first day to 04:59 on the last (official notices)
constexpr int kMaxEvents = 24;
constexpr int kPerPage = kMaxRows - kTop - 1;   // event rows on a page, under the Page row
constexpr int kDescLen = 200;
constexpr int64_t kMinShift = 60;             // a smaller change of the offset is not worth a reload

int64_t g_console_now = 0;                    // the console's posix time, as the background thread last read it (0: not yet)

// Switch port: the runtime's own console clock first (the runtime never sets up libnx's time service, so newlib's time() may be 0);
// the background thread's time() sample is the fallback.
int64_t console_now() {
    const int64_t t = ::nxrt::clock::console_now();
    return t ? t : __atomic_load_n(&g_console_now, __ATOMIC_RELAXED);
}

const char* const kCustomLabels[kCustom] = {"Year", "Month", "Day", "Hour", "Minute", "Time zone"};
const char* const kMonths[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

TimeEvent g_events[kMaxEvents];
int g_event_n = 0;
int g_file_zone = 0;                          // mods.ini's time zone in minutes (a half or quarter hour written there is kept)

// The tab's clock: whether the game travels, to which local date and time, shown in which zone (row positions).
struct Clock {
    bool travel = false;
    int year = 0, month = 0, day = 0, hour = 0, minute = 0;   // year: position from kFirstYear; month, day: 0-based
    int zone = 0;                                            // time zone row position
    int picked = -1;                                         // the event last picked (index into g_events), -1 none
};

char* put_two(char* o, char* end, int v) {
    if (v < 10) o = put_str(o, end, "0");
    return put_int(o, static_cast<size_t>(end - o), v);
}

class TimeTab final : public TabModel {
public:
    constexpr TimeTab() = default;

    int count() const override { return custom_first() + (date_shown() ? kCustom : 0); }
    Shape shape(int i) const override {
        if (i == 0) return something_to_reset() ? Shape{2, 0, 1, Use::Rows} : Shape{2, 0, 1, Use::ReadOnly};
        if (i == 1) return Shape{2, 0, 1, Use::ReadOnly};
        if (is_page(i)) return Shape{0, 0, pages() - 1, Use::Rows};
        if (is_event(i)) return Shape{2, 0, 1, Use::Rows};
        static constexpr int kHi[kCustom] = {kYearCount - 1, 11, 30, 23, 59, kZoneCount - 1};
        return Shape{0, 0, kHi[i - custom_first()], Use::Rows};
    }
    const char* label(int i) const override {
        if (i == 0) return "Back to real time";
        if (i == 1) return "Game clock";
        if (is_page(i)) return "Page";
        if (is_event(i)) return g_events[event_of(i)].name;
        return kCustomLabels[i - custom_first()];
    }
    const char* desc(int i) const override {
        static char note[kDescLen];
        char* const end = note + kDescLen;
        if (i == 0)
            return something_to_reset() ? "Move to Use now to go back to the console's own date and time. It happens when you close Settings and stay on the pause menu."
                                        : "The game already follows the console's date and time.";
        if (i == 1) {
            if (!changed_clock() && waiting_) {
                char* e = put_str(note, end, "Waiting for the pause menu: there the game saves, goes back to the title and continues on ");
                e = now_.travel ? target_into(e, end) : put_str(e, end, "the console's own time");
                put_str(e, end, ". Back to real time, above, cancels it.");
                return note;
            }
            if (!changed_clock()) {
                if (!now_.travel) return "The game follows the console's date and time. Pick an event below, or set a date of your own (on the last page, if there are pages).";
                char* e = put_str(note, end, "The game runs on a time-travel clock (shown in ");
                e = zone_into(e, end, now_.zone);
                put_str(e, end, "). Back to real time, above, undoes it.");
                return note;
            }
            if (!now_.travel) return "Close Settings and stay on the pause menu: the game saves, goes back to the title and continues on the console's own time.";
            char* e = put_str(note, end, "Close Settings and stay on the pause menu: the game saves, goes back to the title and continues on ");
            e = target_into(e, end);
            put_str(e, end, ".");
            return note;
        }
        if (is_page(i)) return "Move left or right to see the other events. The last page sets a date of your own.";
        if (is_event(i)) {
            const int k = event_of(i);
            if (k == now_.picked) {
                char* e = put_str(note, end, "Picked. Close Settings and stay on the pause menu: the game saves, goes back to the title and continues on ");
                e = target_into(e, end);
                put_str(e, end, ".");
                return note;
            }
            char d[64];
            event_dates(g_events[k], 0, d, sizeof d);
            char* e = put_str(note, end, d);
            put_str(e, end, ", from 05:00 on the first day to 04:59 on the last. Move to Travel here to pick it: you travel to its first day at 12:00.");
            return note;
        }
        const int c = i - custom_first();
        if (c == 5)
            return "Your time zone: set it to your console's (for example UTC-5 or UTC+7) so the dates here are your local time. "
                   "Saved. Changing only this does not move the game clock.";
        return "Move left or right to set a date and time of your own (in your time zone). Close Settings and stay on the pause menu to travel there.";
    }
    const char* value_text(int i, int pos, char* out, size_t n) const override {
        char* const end = out + n;
        // as the cheats' "Not used | Use now": the left value is the state, the right one the action (empty on a
        // read-only row, so a text never shows twice).
        if (i == 0) {
            if (pos) return something_to_reset() ? "Use now" : "";
            return something_to_reset() ? (now_.travel ? "Traveled" : "Picked") : "Already real time";
        }
        if (i == 1 && pos) return "";
        if (i == 1) {
            const bool wait = waiting_ && !changed_clock();
            if (!now_.travel) return wait ? "Waiting: console time" : now_travelled() && changed_clock() ? "Back to console time" : "Console time";
            char* e = put_str(out, end, changed_clock() ? "Travel to " : wait ? "Waiting: " : "");
            target_date_into(e, end);
            return out;
        }
        if (is_page(i)) {
            char* e = put_str(out, end, "Page ");
            e = put_int(e, static_cast<size_t>(end - e), pos + 1);
            e = put_str(e, end, " of ");
            put_int(e, static_cast<size_t>(end - e), pages());
            return out;
        }
        if (is_event(i)) {
            if (pos) return "Travel here";
            const TimeEvent& ev = g_events[event_of(i)];
            if (event_of(i) == now_.picked) return "Picked";
            const int64_t at = shown_hour();   // yyyymmddhh, local
            if (at >= int64_t{ev.start} * 100 + kEventTurn && at < int64_t{ev.end} * 100 + kEventTurn) return "Now";
            short_dates(ev, out, n);
            return out;
        }
        switch (i - custom_first()) {
            case 0: put_int(out, n, year_of(pos)); return out;
            case 1: put_str(out, end, kMonths[clamp_pos(pos, 12)]); return out;
            case 2: {   // the day as it will be set
                const int dim = days_in_month(year_of(now_.year), now_.month + 1);
                put_int(out, n, pos + 1 > dim ? dim : pos + 1);
                return out;
            }
            case 3: case 4: put_two(out, end, pos); return out;
            default: zone_text(zone_min(pos), out, n); return out;
        }
    }
    int def(int i) const override { return i == custom_first() + 5 ? zone_pos(0.0) : 0; }

    void open(::Ctx*) override {
        g_file_zone = zone_file_minutes(settings::get_double(settings::Key::TimeZone));
        file_zone_pos_ = zone_pos(g_file_zone / 60.0);
        Clock c;
        c.zone = file_zone_pos_;
        int64_t wait = 0;
        waiting_ = save_now::travel_waiting(&wait);   // a travel from an earlier visit still waits for the pause menu
        const int64_t eff = waiting_ ? wait : nxrt::clock::offset();
        c.travel = eff != 0;
        if (console_now()) set_fields(c, console_now() + eff + zone_seconds(c.zone));
        else TT_LOG("time travel: the console time is not read yet: the date rows start at %d-01-01", kFirstYear);
        in_force_ = now_ = c;
        const int today = console_now() ? date_of(console_now() + zone_seconds(c.zone)) : 0;
        g_event_n = parse_events(builtin_events(), today, g_events, kMaxEvents);
        page_ = 0;
        sync();
        TT_LOG("time travel: Time tab open, %d events, %s, time zone %d min, %s", g_event_n, paged() ? "paged" : "one page", g_file_zone,
               now_.travel ? (waiting_ ? "travel waiting" : "travelled") : (waiting_ ? "back to real time waiting" : "console time"));
    }

    void commit(::Ctx* c) override {
        if (now_.zone != in_force_.zone) {   // saved by the background thread (pkp_mods.cpp), like the Mods tab
            settings::set_double(settings::Key::TimeZone, zone_min(now_.zone) / 60.0);
            g_file_zone = zone_min(now_.zone);
            file_zone_pos_ = now_.zone;
            TT_LOG("time travel: time zone now %d min from UTC", g_file_zone);
        }
        if (!changed_clock()) return;
        // Link Play: the game allows no Save and Quit, so there would be no reload (V1, 2026-12-16: the offset went live unsaved).
        if (guest::call(c, base_ + layout::kIsOnline, 0) & 1) { TT_LOG("time travel: not during Link Play: nothing changed"); return; }
        const int64_t base = console_now();
        if (!base) { TT_LOG("time travel: the console time is not read yet: nothing changed"); return; }
        const int64_t actual = nxrt::clock::offset();
        int64_t old = actual;
        save_now::travel_waiting(&old);   // the offset in force once a waiting travel happens
        int64_t target = 0;
        if (now_.travel) {
            target = moment(now_) - base;
            const int64_t d = target > old ? target - old : old - target;
            if (d < kMinShift) { TT_LOG("time travel: offset stays %lld s (the new date is within a minute of it)", static_cast<long long>(old)); return; }
        } else if (old == 0) {
            return;
        }
        const int64_t back = target > actual ? target - actual : actual - target;
        if (back < kMinShift) {   // back to the clock the game runs on: only a waiting travel to drop
            save_now::cancel_travel();
            waiting_ = false;
            TT_LOG("time travel: back to the clock in force (offset %lld s): nothing to reload", static_cast<long long>(actual));
            return;
        }
        save_now::travel(target);
        waiting_ = true;
        TT_LOG("time travel: offset %lld s asked for, waits for the pause menu", static_cast<long long>(target));
    }
    void accept() override {
        in_force_ = now_;
        in_force_.picked = -1;
        now_.picked = -1;
        sync();
    }
    void revert() override {
        now_ = in_force_;
        sync();
    }

    void pick(int i, int pos) override {
        TT_LOG("time travel: row %d (%s) pressed, position %d", i, label(i), pos);
        if (i == 0) {
            if (something_to_reset()) real_pick();
        } else if (is_page(i)) {
            page_ = clamp_pos(pos, pages());
        } else if (is_event(i)) {
            const int k = event_of(i);
            const int date = g_events[k].start;
            now_.travel = true;
            now_.year = clamp_pos(date / 10000 - kFirstYear, kYearCount);
            now_.month = date / 100 % 100 - 1;
            now_.day = date % 100 - 1;
            now_.hour = kEventHour;
            now_.minute = 0;
            now_.picked = k;
            TT_LOG("time travel: %s picked: %04d-%02d-%02d %02d:00 (time zone %d min)", g_events[k].name, date / 10000, date / 100 % 100,
                   date % 100, kEventHour, zone_min(now_.zone));
        } else if (i >= custom_first() && i < count()) {
            const int c = i - custom_first();
            if (c == 5) {
                zone_pick(pos);
            } else {
                int* f[5] = {&now_.year, &now_.month, &now_.day, &now_.hour, &now_.minute};
                static constexpr int kN[5] = {kYearCount, 12, 31, 24, 60};
                *f[c] = clamp_pos(pos, kN[c]);
                now_.travel = true;
                now_.picked = -1;
            }
        }
        sync();
    }

    bool changed() const override { return changed_clock() || now_.zone != in_force_.zone; }

private:
    // The local date and time in the fields, as a UTC moment, in the zone they are shown in.
    int64_t moment(const Clock& c) const {
        return posix_of(year_of(c.year), c.month + 1, c.day + 1, c.hour, c.minute) - zone_seconds(c.zone);
    }
    void set_fields(Clock& c, int64_t local_posix) const {
        int v[6];
        calendar_of(local_posix, v);
        c.year = clamp_pos(v[0] - kFirstYear, kYearCount);
        c.month = v[1] - 1;
        c.day = v[2] - 1;
        c.hour = v[3];
        c.minute = v[4];
    }
    // Travel switched, or (while travelling) another moment; a time zone change alone converts the fields and is not one.
    bool changed_clock() const {
        if (now_.travel != in_force_.travel) return true;
        if (!now_.travel) return false;
        const int64_t a = moment(now_), b = moment(in_force_);
        return (a > b ? a - b : b - a) >= kMinShift;
    }
    bool now_travelled() const { return in_force_.travel; }
    bool something_to_reset() const { return in_force_.travel || now_.travel; }
    void zone_pick(int pos) {
        const int64_t m = moment(now_);
        now_.zone = clamp_pos(pos, kZoneCount);
        set_fields(now_, m + zone_seconds(now_.zone));
        TT_LOG("time travel: time zone row now %d min; the date follows", zone_min(now_.zone));
    }
    // Back to real time: no travel, the fields on the console's own local time; commit() sets the offset to 0 and reloads.
    void real_pick() {
        now_.travel = false;
        now_.picked = -1;
        if (console_now()) set_fields(now_, console_now() + zone_seconds(now_.zone));
        TT_LOG("time travel: back to real time asked (offset now %lld s)", static_cast<long long>(nxrt::clock::offset()));
    }
    // The rows' positions from the state (cur and orig alike: the tab, not the game's vector, knows what changed).
    void sync() {
        for (int s = 0; s < kSlots; ++s) cur[s] = orig[s] = 0;
        if (paged()) cur[kTop] = orig[kTop] = page_;
        const int f = custom_first();
        const int v[kCustom] = {now_.year, now_.month, now_.day, now_.hour, now_.minute, now_.zone};
        if (!date_shown()) return;
        for (int k = 0; k < kCustom; ++k) cur[f + k] = orig[f + k] = v[k];
    }
    // "Dec 26, 2026, 12:00" (+ " UTC-5" in target_into).
    char* target_date_into(char* o, char* end) const {
        const int dim = days_in_month(year_of(now_.year), now_.month + 1);
        o = put_str(o, end, kMonths[clamp_pos(now_.month, 12)]);
        o = put_str(o, end, " ");
        o = put_int(o, static_cast<size_t>(end - o), now_.day + 1 > dim ? dim : now_.day + 1);
        o = put_str(o, end, ", ");
        o = put_int(o, static_cast<size_t>(end - o), year_of(now_.year));
        o = put_str(o, end, ", ");
        o = put_two(o, end, now_.hour);
        o = put_str(o, end, ":");
        return put_two(o, end, now_.minute);
    }
    char* target_into(char* o, char* end) const {
        o = target_date_into(o, end);
        o = put_str(o, end, " ");
        return zone_into(o, end, now_.zone);
    }
    char* zone_into(char* o, char* end, int pos) const {
        char z[16];
        zone_text(zone_min(pos), z, sizeof z);
        return put_str(o, end, z);
    }
    // "Dec 11 - 26", "Dec 26 - Jan 10", "Apr 1".
    static void short_dates(const TimeEvent& e, char* out, size_t n) {
        char* const end = out + n;
        char* o = put_str(out, end, kMonths[e.start / 100 % 100 - 1]);
        o = put_str(o, end, " ");
        o = put_int(o, static_cast<size_t>(end - o), e.start % 100);
        if (e.start == e.end) return;
        o = put_str(o, end, " - ");
        if (e.start / 100 != e.end / 100) {
            o = put_str(o, end, kMonths[e.end / 100 % 100 - 1]);
            o = put_str(o, end, " ");
        }
        put_int(o, static_cast<size_t>(end - o), e.end % 100);
    }
    // The local date and hour the tab shows, yyyymmddhh: the travel target, else the console's time (both in the chosen zone).
    int64_t shown_hour() const {
        if (now_.travel) {
            const int dim = days_in_month(year_of(now_.year), now_.month + 1);
            return (int64_t{year_of(now_.year)} * 10000 + (now_.month + 1) * 100 + (now_.day + 1 > dim ? dim : now_.day + 1)) * 100 + now_.hour;
        }
        if (!console_now()) return 0;
        int v[6];
        calendar_of(console_now() + zone_seconds(now_.zone), v);
        return (int64_t{v[0]} * 10000 + v[1] * 100 + v[2]) * 100 + v[3];
    }
    // The zone at a row position: mods.ini's own value at the position it opened on, else the whole hour of the position.
    int zone_min(int pos) const { return pos == file_zone_pos_ ? g_file_zone : zone_minutes(pos); }
    int64_t zone_seconds(int pos) const { return static_cast<int64_t>(zone_min(pos)) * 60; }
    static int date_of(int64_t posix) {
        int v[6];
        calendar_of(posix, v);
        return v[0] * 10000 + v[1] * 100 + v[2];
    }
    static bool paged() { return g_event_n > kMaxRows - kTop - kCustom; }
    static int pages() { return paged() ? (g_event_n + kPerPage - 1) / kPerPage + 1 : 1; }
    bool date_shown() const { return !paged() || page_ == pages() - 1; }
    int page_rows() const {
        if (!paged()) return g_event_n;
        const int left = g_event_n - page_ * kPerPage;
        return left < 0 ? 0 : left > kPerPage ? kPerPage : left;
    }
    static int first_event() { return kTop + (paged() ? 1 : 0); }
    int custom_first() const { return first_event() + page_rows(); }
    bool is_page(int i) const { return paged() && i == kTop; }
    bool is_event(int i) const { return i >= first_event() && i < custom_first(); }
    int event_of(int i) const { return (paged() ? page_ * kPerPage : 0) + i - first_event(); }

    Clock now_, in_force_;
    bool waiting_ = false;   // a travel waits for the pause menu (save_now::travel_waiting)
    int page_ = 0;
    int file_zone_pos_ = 0;
public:
    uint64_t base_ = 0;   // main's base (set by the options feature's install)
};

constinit TimeTab g_time;

}  // namespace

TabModel& time_tab() { return g_time; }

// The Testing tab's "Time of day". It moves the same clock offset as this tab (no game memory is written): the
// travel waits for the pause menu like any other, and the Time tab shows it afterwards ("Waiting: ..." / the travelled clock; Back to
// real time undoes it). The Testing tab commits after this one, so a date picked here in the same visit keeps its day and takes the
// hour. The game's own seconds of the day (**(main + kCharaStatusRoot) + kDaytime, read by 0x451cc) give the hour in the game's time
// zone, which the mods cannot read; the Time tab's zone row is not used.
bool time_of_day(::Ctx* c, int hour) {
    const uint64_t base = g_time.base_;
    if (!base || !c || hour < 0 || hour > 23) return false;
    // As the cheats (pkp_cheats.cpp offline_now): a world is loaded (the game manager's permission mask is nonzero) and no Link Play.
    constexpr uint64_t kGameMgrPermissions = V300(0xacull, 0x8cull);
    const uint64_t mgr = guest::deref(base + layout::kGameState);
    uint32_t permissions = 0;
    if (!mgr || !guest::read(mgr + kGameMgrPermissions, permissions) || !permissions || (guest::call(c, base + layout::kIsOnline, 0) & 1)) {
        notices::post("cheats", "single-player only");
        TT_LOG("time travel: time of day %d:00 refused, no world or a Link Play session is open", hour);
        return false;
    }
    const uint64_t root = guest::deref(guest::deref(base + layout::kCharaStatusRoot));
    float daytime = -1.0f;
    if (!root || !guest::read(root + layout::kDaytime, daytime) || !(daytime >= 0.0f && daytime < 86400.0f)) {
        TT_LOG("time travel: time of day %d:00: the game's time of day cannot be read, nothing changed", hour);
        return false;
    }
    const int64_t actual = nxrt::clock::offset();
    int64_t wait = 0;
    const bool waiting = save_now::travel_waiting(&wait);
    const int64_t old = waiting ? wait : actual;
    const int64_t target = hour_offset(actual, waiting, wait, daytime, hour);
    if (target == old) {
        TT_LOG("time travel: time of day %d:00: already that hour (game time %d s of the day), nothing changed", hour, static_cast<int>(daytime));
        return false;
    }
    const int64_t back = target > actual ? target - actual : actual - target;
    if (back < kMinShift) {   // back to the clock in force: only a waiting travel to drop
        save_now::cancel_travel();
        TT_LOG("time travel: time of day %d:00 is the clock in force: the waiting travel is dropped", hour);
        return true;
    }
    save_now::travel(target);
    TT_LOG("time travel: time of day %d:00 (game time %d s of the day, offset %lld s): offset %lld s asked for, waits for the pause menu", hour,
           static_cast<int>(daytime), static_cast<long long>(old), static_cast<long long>(target));
    return true;
}
void time_tab_base(uint64_t base) { g_time.base_ = base; }

// The runtime's background thread (pkp_mods.cpp): newlib is fine there.
void time_sample() { __atomic_store_n(&g_console_now, static_cast<int64_t>(::time(nullptr)), __ATOMIC_RELAXED); }

}  // namespace nxrt::games::pkp::options_detail
