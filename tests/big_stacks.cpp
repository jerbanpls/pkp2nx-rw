// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Runs Bigger Stacks on a made-up save, laid out as main reads it, with the game's own slot arithmetic written from its code: random
// moves, merges, sorts, splits, gifts and drops, the switch turned over in between. No item may appear or go.
#include <sys/mman.h>

#include <cassert>
#include <cstring>
#include <random>
#include <vector>

#include "core/pkp_items.h"
#include "core/pkp_settings.h"
#include "mods/pkp_big_stacks.h"
#include "nxrt/host.h"

namespace pkp = nxrt::games::pkp;
namespace layout = pkp::layout;

namespace {
constexpr uint64_t kBase = 0x1000000000, kMainSize = 0x3850000, kSaveSize = 0x1493000;
constexpr uint32_t kKeep = 0x80000000;   // a slot word's bit that never moves
struct Slot {
    uint64_t vtable;
    uint32_t word;
    uint8_t count, pad[3];
};
static_assert(sizeof(Slot) == 16);
uint8_t* g_save;
std::vector<nxrt::SiteHookFn> g_hooks;
nxrt::SiteHookFn g_loader;
bool g_on, g_testing = true, g_vanilla, g_visitor;
int g_lines;
uint16_t g_row0 = 99;   // row 0 of the game's table 0xe4
std::mt19937 g_random(1);

uint32_t dice(uint32_t n) { return g_random() % n; }
template <class T> T& game(uint64_t off) { return *reinterpret_cast<T*>(kBase + off); }
Slot* slots(uint64_t at) { return reinterpret_cast<Slot*>(g_save + at); }
Slot* bag() { return slots(0x1401df0 + 0x830); }
Slot* stage() { return slots(0x1417e78); }
Slot* pod() { return slots(0x1402e40) + 1308; }
void log_line(const char*, ...) { g_lines++; }
bool readable(uint64_t, uint64_t) { return true; }
const O2nModHost g_test_host = [] { O2nModHost h{}; h.log = log_line; h.readable = readable; return h; }();

void frame(int n = 1) {
    Ctx c{};
    while (n--) pkp::kBigStacksFeature.game_frame(&c);
}
// 0x2d1e7c and the other reads: x8 = the row's data, `ldrh w, [x8]`.
uint32_t limit() {
    uint32_t got = 0;
    for (size_t i = 0; i < g_hooks.size(); ++i) {
        Ctx c{};
        c.x[8] = reinterpret_cast<uint64_t>(&g_row0);
        assert(g_hooks[i](&c, 0, nullptr) == 0);
        const uint32_t v = *reinterpret_cast<uint16_t*>(c.x[8]);
        assert(!i || v == got);
        got = v;
    }
    return got;
}
bool same(const Slot& a, const Slot& b) { return !((a.word ^ b.word) & ~kKeep); }   // 0xaa8f88
void clear(Slot& s) { s.word &= kKeep, s.count = 0; }
void copy(Slot& to, uint32_t word, uint32_t count) { to.word = (to.word & kKeep) | (word & ~kKeep), to.count = static_cast<uint8_t>(count); }

// 0xf651e0: the working copy goes back, each count cut to the limit.
void commit(Slot* to, const std::vector<Slot>& from) {
    for (size_t i = 0; i < from.size(); ++i) copy(to[i], from[i].word, std::min<uint32_t>(from[i].count, limit()));
}
// 0x61c4d4: n of `a` onto `b`, which is empty or holds the same.
void move(Slot& a, Slot& b, uint32_t n) {
    uint32_t left = 0;
    if (!(b.word & 0x1fff)) {
        copy(b, a.word, n);
    } else {
        const uint32_t sum = b.count + n, most = limit();
        left = sum > most ? sum - most : 0;
        b.count = static_cast<uint8_t>(sum > most ? most : sum);
    }
    const int32_t rest = static_cast<int32_t>(a.count - static_cast<uint16_t>(n - left));
    if (rest <= 0) clear(a); else a.count = static_cast<uint8_t>(rest);
}
// 0x61c720 then 0x61b8e0: tops up stacks from later equal ones, orders them, writes min(count, limit).
void sort(Slot* s, uint32_t n) {
    for (uint32_t i = 0; i < n; ++i)
        for (uint32_t k = i + 1; k < n && (s[i].word & 0x1fff) && s[i].count < limit(); ++k)
            if (same(s[i], s[k])) move(s[k], s[i], s[k].count);
    std::vector<Slot> order(s, s + n);
    std::stable_sort(order.begin(), order.end(), [](const Slot& a, const Slot& b) { return ((a.word & 0x1fff) - 1) < ((b.word & 0x1fff) - 1); });
    commit(s, order);
}
// 0x61a740: fills equal stacks, then empty slots; returns what does not fit.
uint32_t give(Slot* s, uint32_t n, uint32_t word, uint32_t left) {
    for (const bool empty : {false, true})
        for (uint32_t i = 0; i < n && left; ++i) {
            if (empty ? (s[i].word & 0x1fff) != 0 : ((s[i].word ^ word) & ~kKeep) != 0) continue;
            const uint32_t sum = (empty ? 0 : s[i].count) + left, most = limit();
            copy(s[i], word, std::min(sum, most));
            left = sum > most ? sum - most : 0;
        }
    return left;
}
struct Area {
    Slot* first;
    uint32_t n;
};
std::vector<Area> areas() { return {{bag(), 60}, {stage() + 40, 20}, {stage() + 9055 + 60, 60}, {pod(), 80}}; }
uint64_t total(uint32_t word, const uint64_t* ground) {
    uint64_t t = ground[word & 7];
    for (const Area& a : areas())
        for (uint32_t i = 0; i < a.n; ++i) t += (a.first[i].word & ~kKeep) == word ? a.first[i].count : 0;
    return t;
}
uint32_t biggest() {
    uint32_t m = 0;
    for (const Area& a : areas())
        for (uint32_t i = 0; i < a.n; ++i) m = std::max<uint32_t>(m, a.first[i].count);
    return m;
}
void empty_all() {
    for (const Area& a : areas()) std::memset(static_cast<void*>(a.first), 0, a.n * sizeof(Slot));
}
}  // namespace

namespace nxrt {
const O2nModHost* g_host = &g_test_host;
uint32_t hook_add_mid(uint64_t a, SiteHookFn fn, void*) { assert(a > kBase); g_hooks.push_back(fn); return 1; }
uint32_t hook_add_entry(uint64_t a, SiteHookFn fn, void*) { assert(a == kBase + layout::kLoaderStep); g_loader = fn; return 1; }
bool hook_remove(uint32_t) { return true; }
}  // namespace nxrt
namespace nxrt::games::pkp {
bool settings::get_bool(Key k) {
    assert(k == Key::BigStacks || k == Key::Testing || k == Key::Vanilla);
    return k == Key::BigStacks ? g_on : k == Key::Testing ? g_testing : g_vanilla;
}
uint64_t guest::scratch_top() { return 0; }
}  // namespace nxrt::games::pkp
extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t) {
    assert(fn == kBase + layout::kBagCapacity || fn == kBase + layout::kOnline);
    c->x[0] = fn == kBase + layout::kOnline ? g_visitor : 60;
}

int main() {
    assert(mmap(reinterpret_cast<void*>(kBase), kMainSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) != MAP_FAILED);
    g_save = static_cast<uint8_t*>(mmap(nullptr, kSaveSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(g_save != MAP_FAILED);
    uint8_t* const state = static_cast<uint8_t*>(mmap(nullptr, 0x440000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    assert(state != MAP_FAILED);
    uint32_t& trip = *reinterpret_cast<uint32_t*>(state + layout::kTripRecord);
    trip = 5;   // no move is under way
    game<uint64_t>(0x36e3c50) = reinterpret_cast<uint64_t>(state);    // one load each: 0x319ec8 (state), 0x2d1c2c (save root)
    game<uint64_t>(0x36e3e78) = reinterpret_cast<uint64_t>(g_save);
    const uint16_t boxes[][5] = {{1, 20, 0, 271, 0}, {2, 60, 9055, 256, 749}, {0x1b, 80, 1308, 64, 1294}};   // the values in main
    for (const auto& b : boxes) {
        game<uint16_t>(0x29531b0 + 2 * b[0]) = b[1], game<uint16_t>(0x29531f8 + 2 * b[0]) = b[2];
        game<uint16_t>(0x2953240 + 2 * b[0]) = b[3], game<uint16_t>(0x2953288 + 2 * b[0]) = b[4];
    }
    pkp::HookSet hooks;
    const auto start = [&](bool vanilla) {   // the game starts, in Vanilla Mode or not
        g_vanilla = vanilla;
        hooks.clear();
        g_hooks.clear();
        pkp::kBigStacksFeature.install({kBase, hooks});
    };
    start(false);
    assert(g_hooks.size() == 14 && g_loader && hooks.size() == 15 && pkp::kBigStacksFeature.in_vanilla);

    // The title, then a save with nothing large in it: the game's own limit from the first frame on. No row (0) stays no row.
    frame();
    assert(limit() == 255);
    state[0xac] = 1;
    frame();
    assert(limit() == 99);
    g_row0 = 0, g_on = true;
    frame();
    assert(limit() == 0);
    g_row0 = 99;
    assert(limit() == 255);
    g_on = false;
    frame();
    assert(limit() == 99);

    // What this is for: the game's own limit cuts a large stack, and moving one more onto it empties the source.
    copy(bag()[0], 7, 200), copy(bag()[1], 7, 1);
    commit(bag(), std::vector<Slot>(bag(), bag() + 60));
    assert(bag()[0].count == 99);
    bag()[0].count = 200;
    move(bag()[1], bag()[0], 1);
    assert(bag()[0].count == 99 && !bag()[1].count);

    // A save that comes with a large stack: seen in its first frame, in every place, also in Vanilla Mode and as a visitor.
    start(true);
    empty_all();
    for (const bool visitor : {false, true})
        for (Slot* s : {bag() + 125, slots(0x1401e00) + 3, slots(0x1402e40) + 1400, stage() + 31464, stage() + 5420,
                        slots(0x7d28d8 + 0x780 + 0x415 * 0x1e0 + 0x80) + 14}) {
            const bool own = s == bag() + 125;
            state[0xac] = 0;
            frame();
            state[0xac] = 1, state[0xb0] = visitor, g_visitor = visitor, g_on = true;
            copy(*s, 9, 255);
            frame();
            assert(limit() == (own && !visitor ? 99 : 255));   // only the own bag has free slots it may use, and not as a visitor
            assert(s->count == (own && !visitor ? 99 : 255));
            clear(*s);
            empty_all();
            frame(30);
            assert(limit() == 99);
        }
    state[0xb0] = 0, g_visitor = g_on = false;
    start(false);

    // Turned off: split into free slots of the same bag or box only, and the word's top bit stays with its slot.
    for (const Area& a : areas()) {
        empty_all();
        for (uint32_t i = 0; i < a.n; ++i) a.first[i].word = kKeep, copy(a.first[i], 20 + i, 50);
        g_on = true;
        frame();
        a.first[3].count = 255;
        clear(a.first[a.n - 1]);
        g_on = false;
        frame();
        assert(a.first[3].count == 156 && a.first[a.n - 1].count == 99 && a.first[a.n - 1].word == (kKeep | 23) && limit() == 255);
        // A screen that works on a copy (a held item): nothing is moved under it.
        clear(a.first[5]);
        game<uint8_t>(0x38439d8) = 1;
        frame(60);
        assert(!a.first[5].count && limit() == 255);
        game<uint8_t>(0x38439d8) = 0;
        frame(60);
        assert(a.first[5].count == 57 && a.first[3].count == 99 && limit() == 99);
    }

    // Link Play: the host's stacks are split as it opens; while it is open the switch does nothing.
    empty_all();
    g_on = true;
    frame();
    copy(bag()[0], 7, 200);
    state[0xb0] = 1;
    frame();
    assert(bag()[0].count == 99 && bag()[1].count == 99 && bag()[2].count == 2 && limit() == 99);
    state[0xb0] = 0;

    // A move to another town: its stage is set long before its boxes are read. A stack in them is seen once the load is over.
    empty_all();
    uint8_t loader[16] = {};
    const auto step = [&](uint32_t to) {
        std::memcpy(loader + layout::kStepState, &to, 4);
        Ctx c{};
        c.x[0] = reinterpret_cast<uint64_t>(loader);
        assert(g_loader(&c, 0, nullptr) == 0);
        frame();
    };
    for (const bool on : {false, true}) {
        g_on = on;
        frame(60);
        assert(limit() == (on ? 255 : 99));
        trip = 1;
        frame();
        assert(limit() == 255);
        state[layout::kStateStage] ^= 3;
        trip = 5;
        for (uint32_t s = 1; s < 0x20; ++s) step(s), assert(limit() == 255);
        for (uint32_t i = 40; i < 60; ++i) copy(stage()[i], 7, 200);   // read from the save file; the box has no free slot
        for (uint32_t s = 0x20; s < 0x26; ++s) step(s), assert(limit() == 255);
        step(0x26);
        frame(60);
        assert(limit() == 255 && stage()[40].count == 200 && stage()[59].count == 200);
        empty_all();
    }
    g_on = false;
    frame(60);
    assert(limit() == 99);

    // The only large stack, moved to a slot that the look has passed already: the limit stays until it is split.
    for (int after = 1; after < 30; ++after) {
        Slot *const from = stage() + 9055 + 60, *const to = stage() + 40;
        empty_all();
        for (uint32_t i = 0; i < 60; ++i) copy(from[i], 20 + i, 50);
        for (uint32_t i = 0; i < 20; ++i) copy(to[i], 20 + i, 50);
        from[3].count = 200;
        state[0xac] = 0;
        frame();
        state[0xac] = 1;
        frame(after);
        assert(limit() == 255);
        clear(to[2]);
        move(from[3], to[2], 200);
        for (int i = 0; i < 90; ++i) frame(), assert(limit() == 255 && to[2].count == 200);
        clear(to[5]), clear(to[6]);
        frame(60);
        assert(limit() == 99 && to[2].count == 99);
    }

    // Random play. The totals never change, with the switch on, off, and turned over in between.
    uint32_t seen_big = 0;
    for (int round = 0; round < 60; ++round) {
        empty_all();
        uint64_t ground[8] = {}, want[8] = {};
        for (const Area& a : areas())
            for (uint32_t i = 0; i < a.n; ++i)
                if (dice(8)) a.first[i].word = dice(2) ? kKeep : 0, copy(a.first[i], 1 + dice(7), 1 + dice(round % 2 ? 99 : 255));
        for (uint32_t w = 1; w < 8; ++w) want[w] = total(w, ground);
        state[0xac] = 0;   // a save is loaded
        frame();
        state[0xac] = 1;
        frame();
        for (int step = 0; step < 1500; ++step) {
            const std::vector<Area> all = areas();
            const Area a = all[dice(4)], b = all[dice(4)];
            Slot &from = a.first[dice(a.n)], &to = b.first[dice(b.n)];
            const bool can = (from.word & 0x1fff) && &from != &to && (!(to.word & 0x1fff) || same(from, to));
            switch (dice(7)) {
            case 0: g_on = dice(2); break;
            case 1: if (can) move(from, to, from.count); break;
            case 2: if (can) move(from, to, 1 + dice(from.count)); break;
            case 3: sort(a.first, a.n); break;
            case 4: commit(a.first, std::vector<Slot>(a.first, a.first + a.n)); break;
            case 5:   // 0x31ab6c, the drop: min(asked, count)
                if (from.word & 0x1fff) {
                    const uint32_t n = std::min<uint32_t>(1 + dice(255), from.count);
                    ground[from.word & 7] += n;
                    if (n == from.count) clear(from); else from.count = static_cast<uint8_t>(from.count - n);
                }
                break;
            default: {   // the pickup; its count is a u16
                const uint32_t w = 1 + dice(7);
                ground[w] = give(a.first, a.n, w, static_cast<uint32_t>(ground[w]));
            }
            }
            frame(dice(3) ? 1 : 30);
            assert(biggest() <= limit());
            for (uint32_t w = 1; w < 8; ++w) assert(total(w, ground) == want[w]);
            seen_big += biggest() > 99;
        }
    }
    assert(seen_big > 1000);
    return 0;
}
