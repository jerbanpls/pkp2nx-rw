// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_options_time.cpp (the Extras tab's clock rows and the Events tab);
// changes marked "Switch port".
// In-game Options, the Time tab (pkp_options_model.h): rows 0..5 are "Time travel" (Off / On), Year, Month, Day, Hour and Minute; they show
// the game's clock when the screen opens. Then, when the events do not fit, a "Page" row, then one button row per built-in event
// (pkp_time.cpp builtin_events(), in the order parse_events gives): pressing one fills the date rows with the event's first day at 12:00
// and turns Time travel On. Nothing of it reaches the settings or mods.ini (the clock is not saved, as in upstream game-layer).
// Switch port: the mods have no time zone access (the runtime's own clock_date is UTC too), so the player picks one: the "Time zone"
// row (issue #1, saved in mods.ini as time_zone, hours from UTC; UTC by default). The date rows show and take that zone's time; changing
// only the zone never moves the game clock. The console's time cannot be
// read on a game thread (no newlib or libnx calls there): the runtime's background thread samples it once a second (time_sample()), so the
// rows' "now" is up to a second old. The game's clock is console + clock offset; on commit the offset is chosen - console, and the game
// is saved and sent back to the title (save_now::save_and_quit) so that it reads the new time. A shift under a minute is not applied.
#include "ui/pkp_options_model.h"

#include "core/pkp_settings.h"

#include <ctime>

#include "nxrt/clock.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "nxrt/host.h"
#include "ui/pkp_save_now.h"
#include "ui/pkp_time.h"

// Switch port: the line starts with the literal "time travel: " (NXLOG_ would put the tag in an argument).
#define TT_LOG(fmt, ...) do { if (::nxrt::g_host) ::nxrt::g_host->log("mods: " fmt, ##__VA_ARGS__); } while (0)

namespace nxrt::games::pkp::options_detail {
namespace {

constexpr int kClockRows = 6;                 // Time travel, Year, Month, Day, Hour, Minute
constexpr int kZoneRow = kClockRows;           // "Time zone" (issue #1)
constexpr int kRealRow = kClockRows + 1;       // "Back to real time" (owner, 2026-12-16)
constexpr int kFixed = kClockRows + 2;         // rows before the events
constexpr int kEventHour = 12;                // the hour of the day an event row sets
constexpr int kMaxEvents = 12;
constexpr int kPerPage = kDirtySlot - kFixed - 1;   // event rows beside the Page row
constexpr int kDescLen = 200;
constexpr int64_t kMinShift = 60;             // a smaller change of the offset is not worth a reload

int64_t g_console_now = 0;                    // the console's posix time, as the background thread last read it (0: not yet)

// Switch port: the runtime's own console clock first (the runtime never sets up libnx's time service, so newlib's time() may be 0);
// the background thread's time() sample is the fallback.
int64_t console_now() {
    const int64_t t = ::nxrt::clock::console_now();
    return t ? t : __atomic_load_n(&g_console_now, __ATOMIC_RELAXED);
}

const char* const kOffOn[2] = {"Off", "On"};
const char* const kLabels[kClockRows] = {"Time travel", "Year", "Month", "Day", "Hour", "Minute"};
const char* const kDescs[kClockRows] = {
    "Off: the game follows the console's date and time. On: when you leave this screen the game is saved, goes back to the title and "
    "continues on the date and time below, in the time zone set below.",
    "The year the game clock is set to. Time travel must be On.",
    "The month the game clock is set to.",
    "The day of the month (a day past the end of the month becomes its last day).",
    "The hour of the day, 0 to 23, in the time zone set below.",
    "The minute.",
};
constexpr int kHi[kClockRows] = {1, kYearCount - 1, 11, 30, 23, 59};

TimeEvent g_events[kMaxEvents];
char g_dates[kMaxEvents][kDescLen];
int g_event_n = 0;
int g_set_event = -1;                         // the event row last pressed: its note says the date is set
char g_set_note[kDescLen];

// mods.ini's time zone in minutes (a half or quarter hour written there is kept) and the row position nearest it.
int g_file_zone = 0;

class TimeTab final : public TabModel {
public:
    constexpr TimeTab() = default;

    int count() const override { return kFixed + (paged() ? 1 : 0) + page_rows(); }
    Shape shape(int i) const override {
        if (i < kClockRows) return i == 0 ? Shape{2, 0, 1, Use::Value} : Shape{0, 0, kHi[i], Use::Value};
        if (i == kZoneRow) return Shape{0, 0, kZoneCount - 1, Use::Rows};   // the date rows follow at once (pick)
        if (i == kRealRow) return Shape{2, 0, 1, Use::Rows};
        if (is_page(i)) return Shape{0, 0, pages() - 1, Use::Rows};
        return Shape{2, 0, 1, Use::Rows};
    }
    const char* label(int i) const override {
        if (i < kClockRows) return kLabels[i];
        if (i == kZoneRow) return "Time zone";
        if (i == kRealRow) return "Back to real time";
        return is_page(i) ? "Event page" : g_events[event_of(i)].name;
    }
    const char* desc(int i) const override {
        if (i < kClockRows && clock_rows_changed()) return pending_note();   // the cursor lands on the first rows after a press
        if (i < kClockRows) return kDescs[i];
        if (i == kZoneRow)
            return "The time zone of the date and time rows: set it to your console's (for example UTC+7) to travel in local time. "
                   "The rows above change with it. Saved; changing only this does not move the game clock.";
        if (i == kRealRow)
            return nxrt::clock::offset() == 0 && !cur[0] ? "The game already follows the console's date and time."
                                                          : "Press, then leave Settings: the game saves and reloads on the console's own date and time.";
        return is_page(i) ? "Which page of the game's events is shown." : event_of(i) == g_set_event ? g_set_note : g_dates[event_of(i)];
    }
    const char* value_text(int i, int pos, char* out, size_t n) const override {
        if (i == 0) return kOffOn[pos ? 1 : 0];
        if (i == 1) { put_int(out, n, year_of(pos)); return out; }
        if (i == 2) { put_int(out, n, pos + 1); return out; }
        if (i == 3) {   // the day as it will be set
            const int dim = days_in_month(year_of(clamp_pos(cur[1], kYearCount)), clamp_pos(cur[2], 12) + 1);
            put_int(out, n, pos + 1 > dim ? dim : pos + 1);
            return out;
        }
        if (i < kClockRows) {   // hour, minute: two digits
            char* e = out;
            if (pos < 10) e = put_str(e, out + n, "0");
            put_int(e, static_cast<size_t>(out + n - e), pos);
            return out;
        }
        if (i == kZoneRow) { zone_text(zone_min(pos), out, n); return out; }
        if (is_page(i)) {
            char* e = put_str(out, out + n, "Page ");
            e = put_int(e, static_cast<size_t>(out + n - e), pos + 1);
            e = put_str(e, out + n, " of ");
            put_int(e, static_cast<size_t>(out + n - e), pages());
            return out;
        }
        return "Press";
    }
    int def(int i) const override { return i == kZoneRow ? zone_pos(0.0) : 0; }

    void open(::Ctx*) override {
        g_file_zone = zone_file_minutes(settings::get_double(settings::Key::TimeZone));
        const int zp = zone_pos(g_file_zone / 60.0);
        orig[kZoneRow] = zp;   // zone_min() below reads it
        const int64_t now = console_now() + nxrt::clock::offset() + zone_seconds(zp);
        int v[6] = {kFirstYear, 1, 1, 0, 0, 0};
        if (console_now()) calendar_of(now, v);
        else TT_LOG("time travel: the console time is not read yet: the date rows start at %d-01-01", kFirstYear);
        const int rows[kClockRows] = {nxrt::clock::offset() != 0 ? 1 : 0, clamp_pos(v[0] - kFirstYear, kYearCount), v[1] - 1, v[2] - 1, v[3], v[4]};
        const int cd = console_now() ? date_of(console_now()) : 0;
        char tmp[kDescLen];
        g_event_n = parse_events(builtin_events(), cd, g_events, kMaxEvents);
        for (int i = 0; i < g_event_n; ++i) {
            event_dates(g_events[i], cd, tmp, sizeof tmp);
            char* e = put_str(g_dates[i], g_dates[i] + kDescLen, tmp);
            put_str(e, g_dates[i] + kDescLen, ". Press to set the date rows to this day at 12:00 and turn Time travel on.");
        }
        page_ = 0;
        g_set_event = -1;
        for (int i = 0; i < kSlots; ++i) cur[i] = orig[i] = 0;
        for (int i = 0; i < kClockRows; ++i) cur[i] = orig[i] = rows[i];
        cur[kZoneRow] = orig[kZoneRow] = zp;
        zone_shown_ = zp;
        TT_LOG("time travel: Time tab open, %d events, %s, time zone %d min", g_event_n, paged() ? "paged" : "one page", g_file_zone);
    }

    void commit(::Ctx* c) override {
        if (cur[kZoneRow] != orig[kZoneRow]) {   // saved by the background thread (pkp_mods.cpp), like the Mods tab
            settings::set_double(settings::Key::TimeZone, zone_min(cur[kZoneRow]) / 60.0);
            g_file_zone = zone_minutes(cur[kZoneRow]);
            TT_LOG("time travel: time zone now %d min from UTC", g_file_zone);
        }
        if (!clock_rows_changed()) return;
        // Link Play: the game allows no Save and Quit, so there would be no reload (V1, 2026-12-16: the offset went live unsaved).
        if (guest::call(c, base_ + layout::kIsOnline, 0) & 1) { TT_LOG("time travel: not during Link Play: nothing changed"); return; }
        const int64_t base = console_now();
        if (!base) { TT_LOG("time travel: the console time is not read yet: nothing changed"); return; }
        const int64_t old = nxrt::clock::offset();
        int64_t target = 0;
        if (cur[0]) {
            const int year = year_of(clamp_pos(cur[1], kYearCount)), month = clamp_pos(cur[2], 12) + 1;
            target = posix_of(year, month, cur[3] + 1, clamp_pos(cur[4], 24), clamp_pos(cur[5], 60)) - zone_seconds(cur[kZoneRow]) - base;
            const int64_t d = target > old ? target - old : old - target;
            if (d < kMinShift) { TT_LOG("time travel: offset stays %lld s (the new date is within a minute of it)", static_cast<long long>(old)); return; }
        } else if (old == 0) {
            return;
        }
        nxrt::clock::set_offset(target);
        TT_LOG("time travel: offset %lld s, reload asked", static_cast<long long>(target));
        save_now::save_and_quit(old);
    }

    void pick(int i, int pos) override {
        TT_LOG("time travel: row %d pressed (position %d; %d events, first event row %d, page %d)", i, pos, g_event_n, first_event_slot(), page_);
        if (i == kZoneRow) {
            zone_pick(pos);
        } else if (i == kRealRow) {
            real_pick();
        } else if (is_page(i)) {
            page_ = clamp_pos(pos, pages());
            g_set_event = -1;
        } else if (i >= first_event_slot() && event_of(i) < g_event_n) {
            const int date = g_events[event_of(i)].start;
            cur[0] = 1;
            cur[1] = clamp_pos(date / 10000 - kFirstYear, kYearCount);
            cur[2] = date / 100 % 100 - 1;
            cur[3] = date % 100 - 1;
            cur[4] = kEventHour;
            cur[5] = 0;
            char* e = put_str(g_set_note, g_set_note + kDescLen, "Date set: ");
            e = put_int(e, static_cast<size_t>(g_set_note + kDescLen - e), date / 10000);
            e = put_str(e, g_set_note + kDescLen, date / 100 % 100 < 10 ? "-0" : "-");
            e = put_int(e, static_cast<size_t>(g_set_note + kDescLen - e), date / 100 % 100);
            e = put_str(e, g_set_note + kDescLen, date % 100 < 10 ? "-0" : "-");
            e = put_int(e, static_cast<size_t>(g_set_note + kDescLen - e), date % 100);
            e = put_str(e, g_set_note + kDescLen, " 12:00 ");
            char z[16];
            zone_text(zone_min(cur[kZoneRow]), z, sizeof z);
            e = put_str(e, g_set_note + kDescLen, z);
            put_str(e, g_set_note + kDescLen, ". Apply to travel.");
            g_set_event = event_of(i);
            zone_shown_ = cur[kZoneRow];
            TT_LOG("time travel: %s: the date rows are %04d-%02d-%02d %02d:00 (time zone %d min)", g_events[event_of(i)].name, date / 10000,
                   date / 100 % 100, date % 100, kEventHour, zone_min(cur[kZoneRow]));
        }
        for (int s = kRealRow; s < kSlots; ++s) cur[s] = orig[s] = s == kFixed && paged() ? page_ : 0;   // the event rows stay buttons
    }

    bool changed() const override { return clock_rows_changed() || cur[kZoneRow] != orig[kZoneRow]; }

private:
    // The rows' moment (UTC) with the zone they are shown in.
    int64_t rows_moment(const int* r, int zone_pos_) const {
        return posix_of(year_of(clamp_pos(r[1], kYearCount)), clamp_pos(r[2], 12) + 1, r[3] + 1, clamp_pos(r[4], 24), clamp_pos(r[5], 60)) -
               zone_seconds(zone_pos_);
    }
    // Time travel switched, or (while On) the rows name another moment; a time zone change alone converts the rows and is not one.
    bool clock_rows_changed() const {
        if (cur[0] != orig[0]) return true;
        if (!cur[0]) return false;   // Off before and after: the game stays on the console's time, the rows do nothing
        return rows_moment(cur, zone_shown_) != rows_moment(orig, orig[kZoneRow]);
    }
    // The time zone row moved: the date rows show the same moment in the new zone.
    void zone_pick(int pos) {
        const int64_t moment = rows_moment(cur, zone_shown_);
        zone_shown_ = clamp_pos(pos, kZoneCount);
        cur[kZoneRow] = zone_shown_;
        int v[6];
        calendar_of(moment + zone_seconds(zone_shown_), v);
        cur[1] = clamp_pos(v[0] - kFirstYear, kYearCount);
        cur[2] = v[1] - 1;
        cur[3] = v[2] - 1;
        cur[4] = v[3];
        cur[5] = v[4];
        TT_LOG("time travel: time zone row now %d min; the date rows follow", zone_min(zone_shown_));
    }
    // Row 0's note while the rows differ from the clock in force: where leaving the screen goes (the cursor is on row 0 after a press).
    const char* pending_note() const {
        static char note[kDescLen];
        char* const end = note + kDescLen;
        if (!cur[0]) {
            put_str(note, end, "Time travel Off: when you leave Settings the game goes back to the console's date and time (it saves and reloads).");
            return note;
        }
        char* e = put_str(note, end, "When you leave Settings the game saves and reloads on ");
        const int year = year_of(clamp_pos(cur[1], kYearCount)), month = clamp_pos(cur[2], 12) + 1;
        e = put_int(e, static_cast<size_t>(end - e), year);
        e = put_str(e, end, month < 10 ? "-0" : "-");
        e = put_int(e, static_cast<size_t>(end - e), month);
        e = put_str(e, end, cur[3] + 1 < 10 ? "-0" : "-");
        e = put_int(e, static_cast<size_t>(end - e), cur[3] + 1);
        e = put_str(e, end, cur[4] < 10 ? " 0" : " ");
        e = put_int(e, static_cast<size_t>(end - e), cur[4]);
        e = put_str(e, end, cur[5] < 10 ? ":0" : ":");
        e = put_int(e, static_cast<size_t>(end - e), cur[5]);
        char z[16];
        zone_text(zone_min(cur[kZoneRow]), z, sizeof z);
        e = put_str(e, end, " ");
        e = put_str(e, end, z);
        if (g_set_event >= 0 && g_set_event < g_event_n) {
            e = put_str(e, end, " (");
            e = put_str(e, end, g_events[g_set_event].name);
            e = put_str(e, end, ")");
        }
        put_str(e, end, ".");
        return note;
    }
    // Back to real time: Time travel Off and the date rows on the console's own time; commit() sets the offset to 0 and reloads.
    void real_pick() {
        g_set_event = -1;
        zone_shown_ = cur[kZoneRow];
        cur[0] = 0;
        if (console_now()) {
            int v[6];
            calendar_of(console_now() + zone_seconds(cur[kZoneRow]), v);
            cur[1] = clamp_pos(v[0] - kFirstYear, kYearCount);
            cur[2] = v[1] - 1;
            cur[3] = v[2] - 1;
            cur[4] = v[3];
            cur[5] = v[4];
        }
        TT_LOG("time travel: back to real time asked (offset now %lld s)%s", static_cast<long long>(nxrt::clock::offset()),
               nxrt::clock::offset() == 0 ? ": already real time, nothing to do" : "");
    }
    // The zone at a row position: mods.ini's own value while the row is where it opened, else the whole hour of the position.
    int zone_min(int pos) const { return pos == orig[kZoneRow] ? g_file_zone : zone_minutes(pos); }
    int64_t zone_seconds(int pos) const { return static_cast<int64_t>(zone_min(pos)) * 60; }
    static int date_of(int64_t posix) {
        int v[6];
        calendar_of(posix, v);
        return v[0] * 10000 + v[1] * 100 + v[2];
    }
    static int pages() { return (g_event_n + kPerPage - 1) / kPerPage > 1 ? (g_event_n + kPerPage - 1) / kPerPage : 1; }
    static bool paged() { return g_event_n > kDirtySlot - kFixed; }
    int page_rows() const {
        if (!paged()) return g_event_n;
        const int left = g_event_n - page_ * kPerPage;
        return left < 0 ? 0 : left > kPerPage ? kPerPage : left;
    }
    static int first_event_slot() { return kFixed + (paged() ? 1 : 0); }
    bool is_page(int i) const { return paged() && i == kFixed; }
    int event_of(int i) const { return (paged() ? page_ * kPerPage : 0) + i - first_event_slot(); }

    int page_ = 0;
    int zone_shown_ = 0;   // the time zone position the date rows are shown in now
public:
    uint64_t base_ = 0;   // main's base (set by the options feature's install)
};

constinit TimeTab g_time;

}  // namespace

TabModel& time_tab() { return g_time; }
void time_tab_base(uint64_t base) { g_time.base_ = base; }

// The runtime's background thread (pkp_mods.cpp): newlib is fine there.
void time_sample() { __atomic_store_n(&g_console_now, static_cast<int64_t>(::time(nullptr)), __ATOMIC_RELAXED); }

}  // namespace nxrt::games::pkp::options_detail
