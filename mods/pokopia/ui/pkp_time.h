// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_time.h; changes marked "Switch port".
// The pure part of the in-game Options "Time" tab (pkp_options_time.cpp): the event list, its order and its text, and the calendar
// arithmetic of the date rows. No game or runtime calls in here, so it can be tested on a PC (tests/pkp_time_test.cpp).
// Switch port: no std::string / vector / streams (the tab runs on game threads): fixed buffers, caller-owned arrays. The calendar is
// UTC (the mods have no time zone access): posix_of / calendar_of replace the runtime's local_calendar and posix_of_local.
#pragma once
#include <cstddef>
#include <cstdint>

namespace nxrt::games::pkp {

constexpr int kEventNameLen = 48;

// One game event from the events text. Dates are y * 10000 + m * 100 + d.
struct TimeEvent {
    int start = 0, end = 0;
    char name[kEventNameLen] = {};
};

// The text's lines `start<TAB>end<TAB>name` (ISO dates 2026-11-16; blank lines and lines starting with # are skipped; a bad line is
// skipped). Fills `out` (room for `limit`) ordered for the list: events that run now or come next first, soonest first, then the
// ones that are over, latest first. `today` is y * 10000 + m * 100 + d. Returns how many were kept (the first `limit` after sorting).
int parse_events(const char* text, int today, TimeEvent* out, int limit);

// The game's events so far, in the events text's format.
const char* builtin_events();

// "16 Nov to 1 Dec 2026", or "16 Nov 2026" for a one-day event; "Now: " in front while `today` falls inside it. Writes n bytes at out.
void event_dates(const TimeEvent& e, int today, char* out, size_t n);

int days_in_month(int year, int month);

// The Time tab's date rows keep a position per row; these turn a position into the value and back, clamped to the row's range.
constexpr int kFirstYear = 2025, kYearCount = 16;
inline int year_of(int pos) { return kFirstYear + pos; }
int clamp_pos(int pos, int count);

// Switch port: UTC calendar. posix_of: seconds since 1970-01-01 of that date and time (day clamped to the month); calendar_of: the
// reverse, v = year, month, day, hour, minute, second.
int64_t posix_of(int year, int month, int day, int hour, int minute);
void calendar_of(int64_t posix, int v[6]);

// The Time tab's "Time zone" row (issue #1): the date rows show and take the time of this zone, UTC-12 to UTC+14 in whole hours.
// mods.ini keeps it as hours from UTC (time_zone = 7, -3; a half or quarter hour such as 5.5 or 5.75 is kept as written until the row
// is moved). zone_pos: hours -> row position (nearest hour, clamped); zone_minutes: row position -> minutes from UTC;
// zone_file_minutes: mods.ini's hours -> minutes (nearest 15, clamped); zone_text: "UTC", "UTC+7", "UTC+5:30", "UTC-3:30".
constexpr int kZoneStep = 60, kZoneFirst = -12 * 60, kZoneLast = 14 * 60;
constexpr int kZoneCount = (kZoneLast - kZoneFirst) / kZoneStep + 1;
int zone_pos(double hours);
int zone_minutes(int pos);
int zone_file_minutes(double hours);
void zone_text(int minutes, char* out, size_t n);

// The Testing tab's "Time of day" row (owner, 2026-12-20): the clock offset that puts the game's time of day at `hour`:00.
// `daytime`: the game's seconds of the day now (save root + kDaytime, in the game's own time zone, so no zone is needed here) while the
// clock offset `actual` is in force. With a travel waiting (`waiting`, its offset `wait`), the hour is set on that travel's day (the
// Time tab's date stays, only the hour changes). Otherwise the clock moves on to the next `hour`:00, the next day once that hour has
// passed today (a change under kHourSlack seconds stays on today): never back, so building timers and the day counter see time pass
// as in play. Returns the new offset; equal to the old one (wait or actual) when it is already that hour.
constexpr int64_t kHourSlack = 60;
int64_t hour_offset(int64_t actual, bool waiting, int64_t wait, double daytime, int hour);

}  // namespace nxrt::games::pkp
