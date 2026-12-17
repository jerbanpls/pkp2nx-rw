// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_key_guide.cpp; changes marked "Switch port".
// Game layer: our entries in the game's key guide (pkp_key_guide.h). Offsets in main of the 2.0.1a update.
#include "ui/pkp_key_guide.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_tables.h"

#include <atomic>

#include "nxrt/log.h"
#include "nxrt/memory.h"

namespace nxrt::games::pkp::key_guide {

namespace {

constexpr const char* kTag = "pkp";
constexpr uint64_t kFillSet = M(0xfc11c0);          // entry: (widget, set id): the widget takes a key guide set
constexpr uint64_t kLayoutGuides = M(0xfc0880);     // entry: (widget): places one part per entry
constexpr uint64_t kPartFilled = M(0xfc1d94);       // inline: a part has its icon and text (x19 part, x21 row, w20 text slot, [x29 + 0x38] widget)
constexpr uint64_t kSetIcon = M(0xb60b54);          // (part + 0x30, slot, action, 0, 0): a part's button icon
constexpr uint64_t kSetTable = V300(0x1218ull, 0x1048ull);          // data table: key guide sets, up to six key guide ids (u16) per row (record at [row + 8])
constexpr uint64_t kGuideTable = V300(0x1220ull, 0x1050ull);        // data table: key guides, {u16 action, ff, 00, u8 text, 7f, ..} per row
constexpr uint64_t kWidgetState = 0x90;          // i32: 1 or 2 while shown, 4 while it hides, 0 hidden
constexpr uint64_t kWidgetEntries = 0xb0, kWidgetCount = 0xb8, kEntrySize = 0x360;
constexpr uint32_t kIconSlot = 3;
constexpr int kMaxClients = 8;                   // Switch port: save now, craft search, room for more
constexpr int kMaxWidgets = 4;                   // one widget per player

using guest::ok;
using guest::rd;
using guest::wr;

struct Slot {
    Client client;   // Switch port: no click layout (no menu pointer)
};
// The set a widget took last, as seen by the fill hook. The widget's own set byte (+0xf0) and entry list (+0xb8) do not tell it: the
// game clears both a few milliseconds after the layout pass while the placed parts stay on screen with the state at 2, so a check on
// them lost the pause menu right after it opened (its Save prompt then took no pad button or click).
struct Taken {
    std::atomic<uint64_t> widget{0};
    std::atomic<uint32_t> set{0};
};
struct State {
    uint64_t base = 0;
    Slot slots[kMaxClients];
    std::atomic<int> count{0};
    Taken taken[kMaxWidgets];
};
State g;

// Switch port: the game's stack right below sp holds the hook's saved context, so a call that needs by-pointer arguments runs on the
// scratch stack (guest::scratch) instead of below the game's sp.
uint64_t call_sp(::Ctx* c) { return guest::scratch(c); }

void note_taken(uint64_t widget, uint32_t set) {
    for (Taken& t : g.taken) {
        if (t.widget.load(std::memory_order_acquire) != widget) continue;
        t.set.store(set, std::memory_order_release);
        return;
    }
    for (Taken& t : g.taken) {
        uint64_t free_slot = 0;
        if (!t.widget.compare_exchange_strong(free_slot, widget, std::memory_order_acq_rel)) continue;
        t.set.store(set, std::memory_order_release);
        return;
    }
}

int hook_fill_set(::Ctx* c, uint64_t, void*) {
    const uint64_t widget = c->x[0];
    const uint32_t set = static_cast<uint32_t>(c->x[1] & 0xff);
    note_taken(widget, set);
    const int n = g.count.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        if (g.slots[i].client.set_taken) g.slots[i].client.set_taken(c, widget, set);
    return 0;
}

int hook_layout_guides(::Ctx* c, uint64_t, void*) {
    const int n = g.count.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        if (g.slots[i].client.laying_out) g.slots[i].client.laying_out(c, c->x[0]);
    return 0;
}

void hook_part_filled(::Ctx* c, uint64_t, void*) {
    Part p;
    const uint64_t fp = c->x[29];
    p.widget = ok(fp + 0x38, 8) ? rd<uint64_t>(fp + 0x38) : 0;   // the layout pass's (0x7100ec54a0) x19: this part's widget
    p.part = c->x[19];
    p.slot = static_cast<uint32_t>(c->x[20]);
    p.row = c->x[21];
    const int n = g.count.load(std::memory_order_acquire);
    for (int i = 0; i < n; ++i)
        if (g.slots[i].client.part_filled) g.slots[i].client.part_filled(c, p);
}

// Switch port: the key guide installs first in the registry and its clients add themselves after it, so every hook is installed here
// whether a client exists yet or not; the handlers loop over the clients registered by then (none = nothing to do).
void install(const FeatureInstall& in) {
    g.base = in.base;
    in.hooks.add_entry(in.base + kFillSet, &hook_fill_set);   // the set taken, for shows() and set_taken
    in.hooks.add_entry(in.base + kLayoutGuides, &hook_layout_guides);
    in.hooks.add_inline(in.base + kPartFilled, &hook_part_filled);
}

void remove() {   // the registry has removed the hooks; the clients add themselves again at the next install
    for (Taken& t : g.taken) {
        t.widget.store(0, std::memory_order_relaxed);
        t.set.store(0, std::memory_order_relaxed);
    }
    g.count.store(0, std::memory_order_release);
}

}  // namespace

int add(const Client& c) {
    const int i = g.count.load(std::memory_order_relaxed);
    if (i >= kMaxClients) {   // the feature's key guide parts and clicks would silently do nothing
        NXLOG_E(kTag, "key guide: client '%s' not registered, all %d slots are taken (raise kMaxClients)", c.name, kMaxClients);
        return -1;
    }
    g.slots[i].client = c;
    g.count.store(i + 1, std::memory_order_release);
    return i;
}

uint64_t guide_row(::Ctx* c, uint32_t guide) { return tables::row(c, g.base, kGuideTable, guide); }

bool row_fields(uint64_t row, uint16_t* action, uint16_t* label) {
    const uint64_t rec = row && ok(row + 8, 8) ? rd<uint64_t>(row + 8) : 0;
    if (!rec || !ok(rec, 8)) return false;
    if (action) *action = rd<uint16_t>(rec + layout::kGuideAction);
    if (label) *label = layout::kGuideLabelWide ? rd<uint16_t>(rec + layout::kGuideLabel) : rd<uint8_t>(rec + layout::kGuideLabel);
    return true;
}

uint64_t set_ids(::Ctx* c, uint32_t set) {
    const uint64_t srow = tables::row(c, g.base, kSetTable, set);
    const uint64_t ids = srow ? rd<uint64_t>(srow + 8) : 0;
    return ids && ok(ids, 2 * kSetSlots) ? ids : 0;
}

int32_t state(uint64_t widget) { return widget && ok(widget + kWidgetState, 4) ? rd<int32_t>(widget + kWidgetState) : -1; }

bool shown(uint64_t widget) { return state(widget) - 1u < 2u; }

bool shows(uint64_t widget, uint32_t set) {
    if (!widget) return false;
    for (const Taken& t : g.taken)
        if (t.widget.load(std::memory_order_acquire) == widget) return t.set.load(std::memory_order_acquire) == set && shown(widget);
    return false;
}

void take_set(::Ctx* c, uint64_t widget, uint32_t set) { guest::call(c, g.base + kFillSet, widget, set); }

void set_icon(::Ctx* c, const Part& p, uint16_t action) {
    guest::call(c, g.base + kSetIcon, p.part + 0x30, kIconSlot, action, 0, 0, call_sp(c));
}

// Switch port: core/pkp_text.h's set_string copies the string below the game's sp (over the hook's saved context). Here the string is
// copied into the scratch stack above the call's sp (the call's own by-pointer arguments live there), at most 0xdf bytes.
void set_text(::Ctx* c, const Part& p, const char* utf8) {
    const uint64_t sp = guest::scratch(c, 0x100);
    char* buf = reinterpret_cast<char*>(sp + 0x10);
    size_t n = 0;
    while (utf8[n] && n < 0xdf) {
        buf[n] = utf8[n];
        ++n;
    }
    buf[n] = 0;
    guest::call(c, g.base + layout::kTextString, p.part, p.slot, layout::kStringText, reinterpret_cast<uint64_t>(buf), 0, sp);
}

uint64_t layout_of(::Ctx* c, const Part& p) {
    const uint64_t src = rd<uint64_t>(p.part + 0x38);
    return src ? guest::call(c, g.base + layout::kLayoutOf, src, 0, 0, 0, 0, call_sp(c)) : 0;
}

uint16_t Entries::id(uint64_t i) const { return rd<uint16_t>(data + i * kEntrySize); }
void Entries::set_id(uint64_t i, uint16_t guide) const { wr<uint16_t>(data + i * kEntrySize, guide); }
bool Entries::append(uint16_t guide) const {
    if (!widget || count >= kSetSlots) return false;
    wr<uint16_t>(data + count * kEntrySize, guide);
    wr<uint64_t>(widget + kWidgetCount, count + 1);
    return true;
}

bool Entries::remove(uint64_t i) const {
    if (!widget || i >= count) return false;
    for (uint64_t k = i; k + 1 < count; ++k) set_id(k, id(k + 1));
    wr<uint64_t>(widget + kWidgetCount, count - 1);
    return true;
}

bool entries(uint64_t widget, Entries* out) {
    if (!widget || !mem::is_mapped(widget + kWidgetEntries, 0x10)) return false;
    const uint64_t data = rd<uint64_t>(widget + kWidgetEntries), n = rd<uint64_t>(widget + kWidgetCount);
    if (!data || n == 0 || n > kSetSlots || !mem::is_mapped(data, n * kEntrySize)) return false;
    out->widget = widget;
    out->data = data;
    out->count = n;
    return true;
}

const Feature kKeyGuideFeature = {.name = "key_guide", .install = &install, .remove = &remove};

}  // namespace nxrt::games::pkp::key_guide
