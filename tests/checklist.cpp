// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Daily Checklist on a made-up world: which rows its tab has, what they say, and that it writes nothing to the save. The world is laid out
// from the game's own readers (3.0.0 main.asm): each offset below is written out from the code at the address named.
#undef NDEBUG
#include <sys/mman.h>

#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

#include "core/pkp_guest.h"
#include "nxrt/host.h"
#include "ui/pkp_achievements.h"
#include "ui/pkp_checklist.h"
#include "ui/pkp_options_model.h"

using namespace nxrt::games::pkp;

namespace {
uint8_t* g_mem;
constexpr uint64_t kMain = 0x4000000, kSave = 0x1500000, kRest = 0x100000, kSize = kMain + kSave + kRest;
uint64_t base() { return reinterpret_cast<uint64_t>(g_mem); }
uint64_t save() { return base() + kMain; }
uint64_t rest() { return save() + kSave; }              // the game's objects
uint64_t rows() { return rest() + 0x10000; }            // the challenge table's data
template <class T> T& at(uint64_t a) { return *reinterpret_cast<T*>(a); }
bool g_own = true;
int g_lines, g_daily_calls;
void log_line(const char*, ...) { ++g_lines; }
bool readable(uint64_t a, uint64_t n) { return a >= base() && a + n <= base() + kSize; }

uint64_t challenge(uint32_t id) { return save() + 0x718d86 + id * 0xd8; }   // 0x6b45c0: state; 0x6b45d4: + 1
uint64_t stock(uint32_t entry) { return save() + 0x6c3918 + entry * 8; }
constexpr uint64_t kStamps = 0x75ab92, kRally = 0x75f539, kDream = 0x6ed4bb;   // 0x6cb6a0; 0x6cad60; 0x62b8f8

const char* g_title = "Gather <fqty(1)><$iname(102)>!";
const char* g_expanded = "Gather <class>shells!";
uint32_t g_stamp_can = 1, g_stamp_why = 0;
bool g_stamp_writes = true;

void draw(uint32_t id, uint8_t state, uint8_t category, bool link_play) {
    at<uint8_t>(challenge(id)) = state, at<uint8_t>(challenge(id) + 1) = 2;
    at<uint8_t>(rows() + id * 56 + 0x2d) = category;     // 0xf46ef4
    at<uint8_t>(rows() + id * 56 + 0x34) = link_play ? 8 : 0;   // 0x6b4608
    at<uint16_t>(rows() + id * 56 + 0x12) = static_cast<uint16_t>(id);   // 0xf93ec8
}
void clock(int y, int m, int d, int h) {
    const uint64_t t = rest() + 0x2000 + 0x58;          // 0x6caf84
    at<uint16_t>(t) = y, at<uint16_t>(t + 2) = m, at<uint16_t>(t + 4) = d, at<uint16_t>(t + 6) = h;
}

options_detail::TabModel& tab() { return options_detail::checklist_tab(); }
Ctx g_ctx{};
int row(const char* label) {
    for (int i = 0; i < tab().count(); ++i)
        if (!std::strcmp(tab().label(i), label)) return i;
    return -1;
}
std::string value(const char* label) {
    char out[64];
    const int i = row(label);
    assert(i >= 0 && !*tab().value_text(i, 1, out, sizeof out));
    return tab().value_text(i, 0, out, sizeof out);
}
std::string value_now(const char* label) { tab().shown(&g_ctx); return value(label); }
}  // namespace

namespace nxrt {
const O2nModHost* g_host;
namespace games::pkp {
namespace guest { uint64_t scratch_top() { return 0; } }
namespace achievements { uint64_t own_save() { return g_own ? save() : 0; } }   // tests/achievements.cpp has the real one
}
}

// The game's functions the tab asks.
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    const uint32_t id = static_cast<uint32_t>(c->x[1]);
    const uint64_t cm = rest() + 0x3000;
    switch (fn - base()) {
        case 0x100: assert(c->x[0] == rest() + 0x1000 && !c->x[1]); c->x[0] = rest() + 0x1100; return;   // table -> rows (0x6b451c)
        case 0x104: c->x[0] = rest() + 0x4000 + id * 16; return;                                         // rows -> row (0x6b4534)
        case 0x6b44d0:
            assert(c->x[0] == cm && (at<uint8_t>(challenge(id) + 1) & 2));
            ++g_daily_calls;
            c->x[0] = !(at<uint8_t>(rows() + id * 56 + 0x34) & 8);
            return;
        case 0x6af16c: assert(c->x[0] == cm && static_cast<int32_t>(c->x[2]) == -1); c->x[0] = 2; return;   // 0xf498a4..0xf498b8
        case 0x6b3d1c: c->x[0] = 5; return;
        case 0xb183d4: c->x[0] = reinterpret_cast<uint64_t>(g_title); return;
        case 0xf8cda0: {                                                             // 0xf93ee4..0xf93f00
            assert(c->x[1] == 1 && c->x[3] == 0x1000 && c->x[4] == reinterpret_cast<uint64_t>(g_title));
            assert(!c->x[5] && !c->x[6] && !c->x[7] && !at<char>(c->x[2]) && !at<char>(c->x[2] + 0xfff));
            std::strcpy(&at<char>(c->x[2]), g_expanded);
            return;
        }
        case 0xf7bd14: assert(!c->x[1] && !c->x[2]); c->x[0] = c->x[0] != 1803; return;   // 0xff161c; 1803: not in this shop yet
        case 0xf7bff0: c->x[0] = at<uint8_t>(stock(static_cast<uint32_t>(c->x[0])) + 2); return;   // 0x6c0a84
        case 0x6cb5d4: if (g_stamp_writes) at<uint32_t>(c->x[1]) = g_stamp_why; c->x[0] = g_stamp_can; return;
    }
    assert(!"not a function the tab should call");
}

int main() {
    g_mem = static_cast<uint8_t*>(mmap(nullptr, kSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0));
    assert(g_mem != MAP_FAILED);
    O2nModHost host{};
    host.main_base = base(), host.log = log_line, host.readable = readable;
    nxrt::g_host = &host;
    HookSet hooks;
    kChecklistFeature.install({base(), hooks});
    assert(hooks.size() == 0 && !kChecklistFeature.in_vanilla && !checklist::on() && settings::row(settings::Key::Checklist).opt_in);
    assert(std::strlen(settings::row(settings::Key::Checklist).note) < 160);

    at<uint64_t>(base() + 0x36e8070) = rest() + 0x3000;                              // 0xf498a4: one load
    at<uint64_t>(base() + 0x36e3c38) = rest() + 0x2000;                              // 0x6caf60: one load (through the pointer at 0x35fa690)
    at<uint64_t>(base() + 0x361b660) = rest() + 0x10, at<uint8_t>(rest() + 0x10) = 1;   // 0xf93e20, 0xf93e38: the pointer, then the slot
    at<uint64_t>(base() + 0x36e3e38) = rest() + 0x8000;                              // 0x6b3d44: the tables
    at<uint32_t>(rest() + 0x8000 + 0x2e50) = 0x400;                                  // 0x6b3d50: how many
    at<uint64_t>(rest() + 0x8000 + 0x10 + 0x230) = rest() + 0x1000;                  // 0x6b3d64
    at<uint64_t>(rest() + 0x1000) = rest() + 0x1200, at<uint64_t>(rest() + 0x1200 + 0x38) = base() + 0x100;
    at<uint64_t>(rest() + 0x1100) = rest() + 0x1300, at<uint64_t>(rest() + 0x1300 + 0x30) = base() + 0x104;
    for (uint32_t id = 1; id <= 0x4b0; ++id) at<uint64_t>(rest() + 0x4000 + id * 16 + 8) = rows() + id * 56;   // 0x6b45f4

    // Not in the own world: one row that says so, and the game is not asked.
    g_own = false;
    tab().open(&g_ctx);
    assert(tab().count() == 1 && value("Daily Checklist") == "Not in Your World");
    g_own = true;

    // As a real save has it: three challenges drawn for one player, three for Link Play; a claimed one keeps its row.
    draw(705, 2, 2, false), draw(720, 4, 2, false), draw(722, 3, 2, false), draw(803, 1, 2, true), draw(813, 1, 2, true);
    draw(300, 2, 1, false);                                                          // drawn, but not a daily one
    clock(2027, 1, 20, 12);
    tab().open(&g_ctx);
    assert(tab().count() == 7 && !std::strcmp(tab().label(0), "Gather shells!"));
    char out[64];
    assert(!std::strcmp(tab().value_text(0, 0, out, sizeof out), "2 of 5"));
    assert(!std::strcmp(tab().value_text(1, 0, out, sizeof out), "Claimed") && !std::strcmp(tab().value_text(2, 0, out, sizeof out), "Ready to Claim"));
    for (int i = 0; i < tab().count(); ++i) {
        const auto s = tab().shape(i);
        assert(s.use == options_detail::Use::ReadOnly && s.choices == 2 && tab().def(i) == 0 && std::strlen(tab().desc(i)) < 160);
    }
    assert(!tab().changed());

    // A title: longer than a row is cut before a whole character; an empty one gets a name.
    std::string longer(126, 'a');
    longer += "\xe3\x81\x82\xe3\x81\x82";
    g_expanded = longer.c_str();
    tab().shown(&g_ctx);
    assert(tab().label(0) == std::string(126, 'a'));
    g_expanded = "";
    tab().shown(&g_ctx);
    assert(!std::strcmp(tab().label(0), "Daily Challenge"));

    // The shop: only today's goods it shows and has left.
    assert(value("Shop: Today Only") == "None Left");
    at<uint8_t>(stock(3)) = 4, at<uint8_t>(stock(3) + 2) = 1;
    at<uint8_t>(stock(2047)) = 0xc, at<uint8_t>(stock(2047) + 2) = 10;
    at<uint8_t>(stock(652)) = 4;                                                     // bought
    at<uint8_t>(stock(1803)) = 4, at<uint8_t>(stock(1803) + 2) = 1;                  // not shown
    at<uint8_t>(stock(9)) = 8, at<uint8_t>(stock(9) + 2) = 5;                        // not one of today's
    assert(value_now("Shop: Today Only") == "2 Left");

    // The stamp card.
    assert(value("Stamp Card") == "Check a Computer");
    at<uint8_t>(save() + kRally) = 8;
    at<uint8_t>(save() + kStamps) = 1, at<uint8_t>(save() + kStamps + 1) = 24, at<uint8_t>(save() + kStamps + 2) = 25;
    assert(value_now("Stamp Card") == "Ready, 2 of 5");
    g_stamp_can = 0, g_stamp_why = 3;
    assert(value_now("Stamp Card") == "Stamped, 2 of 5");
    g_stamp_writes = false;                                                          // 0x6cb714: no stamp today, and it writes no reason
    assert(value_now("Stamp Card") == "Not Now, 2 of 5");

    assert(value("Dream Island") == "Not Yet Today");
    at<uint8_t>(save() + kDream) = 0xfd;                                             // bit 1 alone is today's trip
    assert(value_now("Dream Island") == "Not Yet Today");
    at<uint8_t>(save() + kDream) = 2;
    assert(value_now("Dream Island") == "Visited Today");

    // The event: from 05:00 on its first day to 04:59 on its last; a one-day event; two that meet; none after the list.
    const auto on = [](const char* name) { return row(name) == 6 && value(name) == "On Now"; };
    assert(on("Zorua's Hide-and-Sneak Contest"));
    clock(2027, 1, 17, 4), tab().shown(&g_ctx);
    assert(value("Event") == "None Today" && std::string(tab().desc(6)).find("Next: Zorua's Hide-and-Sneak Contest, ") == 0);
    clock(2027, 1, 17, 5), tab().shown(&g_ctx);
    assert(on("Zorua's Hide-and-Sneak Contest"));
    clock(2027, 1, 25, 4), tab().shown(&g_ctx);
    assert(on("Zorua's Hide-and-Sneak Contest"));
    clock(2027, 1, 25, 5), tab().shown(&g_ctx);
    assert(value("Event") == "None Today" && std::string(tab().desc(6)).find("Next: Swirlix") == 0);
    clock(2026, 4, 1, 23), tab().shown(&g_ctx);
    assert(on("Copycat Challenge"));
    clock(2026, 12, 26, 4), tab().shown(&g_ctx);
    assert(on("Delibird's Gift Swap"));
    clock(2026, 12, 26, 5), tab().shown(&g_ctx);
    assert(on("Delibird's Gift Swap Part 2"));
    clock(2030, 1, 1, 12), tab().shown(&g_ctx);
    assert(value("Event") == "None Today" && !std::strcmp(tab().desc(6), "No event is listed after today."));
    clock(0, 0, 0, 0), tab().shown(&g_ctx);                                          // the clock is not set yet
    assert(value("Event") == "None Today");

    // It only reads: the whole world is read-only now. One log line each time the tab is shown.
    assert(!mprotect(g_mem, kSize, PROT_READ));
    const int lines = g_lines, asked = g_daily_calls;
    tab().shown(&g_ctx);
    tab().commit(&g_ctx);
    assert(g_lines == lines + 1 && g_daily_calls == asked + 4);   // 300, 705, 720, 722: it stops at three
    std::puts("daily checklist ok");
}
