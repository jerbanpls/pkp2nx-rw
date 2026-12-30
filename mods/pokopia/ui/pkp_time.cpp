// SPDX-License-Identifier: GPL-3.0-or-later
// See pkp_time.h. Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_time.cpp; changes marked "Switch port".
#include "ui/pkp_time.h"

namespace nxrt::games::pkp {
namespace {

// Switch port: no sscanf. "2026-11-16" -> 20261116; 0 when it is not a date (a..b is the text, no terminator needed).
int parse_date(const char* a, const char* b) {
    int part[3] = {0, 0, 0}, digits[3] = {0, 0, 0}, k = 0;
    for (const char* p = a; p < b; ++p) {
        if (*p == '-') { if (++k > 2) return 0; continue; }
        if (*p < '0' || *p > '9' || ++digits[k] > 4) return 0;
        part[k] = part[k] * 10 + (*p - '0');
    }
    const int y = part[0], m = part[1], d = part[2];
    if (k != 2 || !digits[0] || !digits[1] || !digits[2]) return 0;
    if (y < 1970 || y > 2100 || m < 1 || m > 12 || d < 1 || d > days_in_month(y, m)) return 0;
    return y * 10000 + m * 100 + d;
}

const char* const kMonths[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

char* put(char* o, char* end, const char* s) {
    while (*s && o < end - 1) *o++ = *s++;
    *o = 0;
    return o;
}
char* put_num(char* o, char* end, int v) {
    char t[12];
    int k = 0;
    do { t[k++] = static_cast<char>('0' + v % 10); v /= 10; } while (v && k < 11);
    while (k && o < end - 1) *o++ = t[--k];
    *o = 0;
    return o;
}
char* day_text(char* o, char* end, int date, bool with_year) {
    o = put(o, end, kMonths[(date / 100) % 100 - 1]);
    o = put(o, end, " ");
    o = put_num(o, end, date % 100);
    if (with_year) {
        o = put(o, end, ", ");
        o = put_num(o, end, date / 10000);
    }
    return o;
}

// Days since 1970-01-01 of a civil date (proleptic Gregorian) and back (Howard Hinnant's algorithms).
int64_t days_from_civil(int64_t y, int m, int d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
void civil_from_days(int64_t z, int* y, int* m, int* d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t doe = z - era * 146097;
    const int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const int64_t mp = (5 * doy + 2) / 153;
    *d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
    *m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    *y = static_cast<int>(yoe + era * 400 + (*m <= 2));
}

}  // namespace

int days_in_month(int year, int month) {
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) return 31;
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return kDays[month - 1] + (month == 2 && leap ? 1 : 0);
}

int clamp_pos(int pos, int count) {
    const int hi = count > 1 ? count - 1 : 0;
    return pos < 0 ? 0 : pos > hi ? hi : pos;
}

int zone_pos(double hours) {
    if (!(hours == hours)) return clamp_pos(-kZoneFirst / kZoneStep, kZoneCount);   // NaN: UTC
    const double steps = (hours * 60.0 - kZoneFirst) / kZoneStep;
    const double r = steps < 0 ? steps - 0.5 : steps + 0.5;
    return clamp_pos(r < -1e6 ? -1 : r > 1e6 ? kZoneCount : static_cast<int>(r), kZoneCount);
}

int zone_minutes(int pos) { return kZoneFirst + clamp_pos(pos, kZoneCount) * kZoneStep; }

int zone_file_minutes(double hours) {
    if (!(hours == hours)) return 0;   // NaN: UTC
    const double q = hours * 4.0;
    const double r = q < 0 ? q - 0.5 : q + 0.5;
    const int quarters = r < -1e6 ? -1000000 : r > 1e6 ? 1000000 : static_cast<int>(r);
    const int m = quarters * 15;
    return m < kZoneFirst ? kZoneFirst : m > kZoneLast ? kZoneLast : m;
}

void zone_text(int minutes, char* out, size_t n) {
    if (!n) return;
    char* const end = out + n;
    char* o = put(out, end, "UTC");
    if (!minutes) return;
    o = put(o, end, minutes < 0 ? "-" : "+");
    const int a = minutes < 0 ? -minutes : minutes;
    o = put_num(o, end, a / 60);
    if (a % 60) {
        o = put(o, end, a % 60 < 10 ? ":0" : ":");
        put_num(o, end, a % 60);
    }
}

int64_t posix_of(int year, int month, int day, int hour, int minute) {
    if (month < 1) month = 1;
    if (month > 12) month = 12;
    const int dim = days_in_month(year, month);
    if (day < 1) day = 1;
    if (day > dim) day = dim;
    return days_from_civil(year, month, day) * 86400 + hour * 3600 + minute * 60;
}

void calendar_of(int64_t posix, int v[6]) {
    int64_t days = posix / 86400, rest = posix % 86400;
    if (rest < 0) { rest += 86400; --days; }
    civil_from_days(days, &v[0], &v[1], &v[2]);
    v[3] = static_cast<int>(rest / 3600);
    v[4] = static_cast<int>(rest / 60 % 60);
    v[5] = static_cast<int>(rest % 60);
}

int parse_events(const char* text, int today, TimeEvent* out, int limit) {
    constexpr int kAll = 64;
    static_assert(kAll >= 17, "room for the built-in list");
    TimeEvent all[kAll];   // Switch port: on the caller's stack (about 3 KB)
    int n = 0;
    const char* p = text;
    while (*p && n < kAll) {
        const char* line = p;
        while (*p && *p != '\n') ++p;
        const char* e = p;
        if (*p == '\n') ++p;
        if (e > line && e[-1] == '\r') --e;
        if (e == line || line[0] == '#') continue;
        const char* a = line;
        while (a < e && *a != '\t') ++a;
        const char* b = a < e ? a + 1 : e;
        while (b < e && *b != '\t') ++b;
        if (a >= e || b >= e) continue;
        TimeEvent ev;
        ev.start = parse_date(line, a);
        ev.end = parse_date(a + 1, b);
        int len = 0;
        for (const char* q = b + 1; q < e && len < kEventNameLen - 1; ++q) ev.name[len++] = *q;
        ev.name[len] = 0;
        if (!ev.start || !ev.end || ev.end < ev.start || !len) continue;
        all[n++] = ev;
    }
    // Over (end before today) after the others; among the others soonest start first, among the over ones latest first. Stable.
    for (int i = 1; i < n; ++i) {
        const TimeEvent x = all[i];
        int j = i;
        for (; j > 0; --j) {
            const TimeEvent& y = all[j - 1];
            const bool xo = x.end < today, yo = y.end < today;
            const bool x_first = xo != yo ? !xo : (xo ? x.start > y.start : x.start < y.start);
            if (!x_first) break;
            all[j] = y;
        }
        all[j] = x;
    }
    const int keep = n < limit ? n : limit;
    for (int i = 0; i < keep; ++i) out[i] = all[i];
    return keep;
}

// Dates as the event guides list them (Serebii's event list); each event starts at 5:00 local time on its first day. Those
// of 2027 are from the calendar of game version 3.0.0: a contest starts on the third Sunday of its two months, each year. The name of
// Swirlix's event is ours.
const char* builtin_events() {
    return "2026-03-10\t2026-03-25\tMore Spores for Hoppip\n"
           "2026-04-01\t2026-04-01\tCopycat Challenge\n"
           "2026-04-19\t2026-04-26\tBulbasaur's Jump Rope Contest\n"
           "2026-04-29\t2026-05-14\tSableye's Gem Hunt\n"
           "2026-06-23\t2026-07-08\tWish Upon a Jirachi\n"
           "2026-07-19\t2026-07-27\tZorua's Hide-and-Sneak Contest\n"
           "2026-08-13\t2026-08-28\tFetching Scales for Feebas\n"
           "2026-09-20\t2026-09-28\tBulbasaur's Jump Rope Contest\n"
           "2026-10-17\t2026-11-01\tPumpkaboo's Sweet Surprises\n"
           "2026-11-16\t2026-12-01\tApples to Applin\n"
           "2026-12-11\t2026-12-26\tDelibird's Gift Swap\n"
           "2026-12-26\t2027-01-10\tDelibird's Gift Swap Part 2\n"
           "2027-01-17\t2027-01-25\tZorua's Hide-and-Sneak Contest\n"
           "2027-01-31\t2027-02-15\tSwirlix's Sweet Heart Swap\n"
           "2027-04-18\t2027-04-26\tBulbasaur's Jump Rope Contest\n"
           "2027-07-18\t2027-07-26\tZorua's Hide-and-Sneak Contest\n"
           "2027-09-19\t2027-09-27\tBulbasaur's Jump Rope Contest\n";
}

void event_dates(const TimeEvent& e, int today, char* out, size_t n) {
    if (!n) return;
    char* const end = out + n;
    char* o = out;
    *o = 0;
    if (today >= e.start && today <= e.end) o = put(o, end, "Now: ");
    if (e.start == e.end) { day_text(o, end, e.start, true); return; }
    const bool same_year = e.start / 10000 == e.end / 10000;
    o = day_text(o, end, e.start, !same_year);
    o = put(o, end, " to ");
    day_text(o, end, e.end, true);
}

int64_t hour_offset(int64_t actual, bool waiting, int64_t wait, double daytime, int hour) {
    const int64_t old = waiting ? wait : actual;
    if (hour < 0 || hour > 23 || !(daytime >= 0.0 && daytime < 86400.0)) return old;
    int64_t local = (static_cast<int64_t>(daytime) + old - actual) % 86400;   // the time of day on the old offset
    if (local < 0) local += 86400;
    int64_t delta = int64_t{hour} * 3600 - local;
    if (!waiting && delta <= -kHourSlack) delta += 86400;   // that hour has passed today: the next day's
    if (delta > -kHourSlack && delta < kHourSlack) return old;
    return old + delta;
}

}  // namespace nxrt::games::pkp
