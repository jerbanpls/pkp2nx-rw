// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_item_edit.cpp; changes marked "Switch port".
// Item editor: reads the bag's stacks and sets a stack's count. [pkp] item_editor (a mod the player opts in to: it gives items for free).
// The Items tab of the game's Settings screen is its only caller (Switch port: the Settings tab).
//
// What it relies on (main 2.0.1a; the slots are described in pkp_items.h):
//  * Offline the bag is 120 slots at save common + layout::kBagOffline; every slot holds the slot vtable. A bag whose slots do not is not
//    read at all, so a save that is not loaded, or another layout, shows no stacks instead of a guess.
//  * set_count writes only the count byte of a slot that already holds an item, the same 8-byte store the game's own sort does when it
//    merges stacks. add_item ("add any item") also fills empty slots the player has unlocked: the packed word's bits above the id (13..30,
//    per-item data, pkp_items.h) are copied from a stack of the same item when the bag has one, else left 0. Whether 0 is right for
//    every item is not known; a console test should add an item the bag does not hold and use it.
//  * The count stays within 1 and the game's max stack (layout::kMaxStack), the range the game's own stacking keeps.
//  * While an item is held the bag screen works on a temp copy (layout::kItemTempFlag) that it copies back over the bag; the Settings
//    screen is not the bag screen, but the flag is checked all the same.
//  * Link Play: online the bag is another array and moves go through the game's network requests, so nothing is read or written while
//    layout::kOnline is true (as the inventory sort).
#include "ui/pkp_item_edit.h"

#include <algorithm>
#include <cstddef>

#include "core/pkp_guest.h"
#include "core/pkp_items.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"
#include "nxrt/log.h"

namespace nxrt::games::pkp {
namespace {

constexpr const char* kTag = "pkp";

using guest::call;
using guest::ok;
using guest::rd;
using guest::wr;

struct State {
    uint64_t base = 0;
} g;

// The bag's slots when it can be edited now, else 0 with the reason in *why.
uint64_t bag_slots(::Ctx* c, const char** why, bool on = false) {
    if (!on && !settings::get_bool(settings::Key::ItemEditor)) return *why = "Turn on Item editor in the Cheats tab first.", 0;
    // Switch port: refused in any Link Play session (kIsOnline: host or visitor), not only as a visitor (kOnline).
    if ((call(c, g.base + layout::kIsOnline, 0) & 1) || (call(c, g.base + layout::kOnline, 0) & 1)) return *why = "Not during Link Play.", 0;
    const uint64_t save = rd<uint64_t>(g.base + layout::kSaveRoot);
    const uint64_t arr = save ? save + layout::kSaveCommon + layout::kBagOffline : 0;
    if (!arr || !ok(arr, layout::kBagSlots * items::kSlotSize)) return *why = "Load your save first.", 0;
    if (rd<uint8_t>(g.base + layout::kItemTempFlag)) return *why = "Put down the item you are holding first.", 0;
    for (uint32_t i = 0; i < layout::kBagSlots; ++i)
        if (rd<uint64_t>(arr + i * items::kSlotSize) != g.base + layout::kItemSlotVtable) return *why = "Load your save first.", 0;
    return arr;
}

uint32_t max_stack(::Ctx* c) { return std::min<uint32_t>(static_cast<uint32_t>(call(c, g.base + layout::kMaxStack, 0) & 0xffff), 0xff); }

void install(const FeatureInstall& in) {
    g.base = in.base;
    // Switch port: the switch is read live (bag_slots), so the Settings tab takes effect at once.
    NXLOG_I(kTag, "item editor: %s at start ([pkp] item_editor, read live)", settings::get_bool(settings::Key::ItemEditor) ? "on" : "off");
}

// Switch port: an item's name into a fixed buffer (items::name builds a std::string). Same lookup, cut at len - 1 bytes.
void name_into(::Ctx* c, uint32_t id, char* out, size_t len) {
    out[0] = 0;
    const uint64_t rec = id ? items::record(c, g.base, id) : 0;
    const uint16_t nid = rec && ok(rec + layout::kItemNameId, 2) ? rd<uint16_t>(rec + layout::kItemNameId) : 0;
    if (!nid || nid > layout::kNameIdMax) return;
    const uint64_t p = call(c, g.base + layout::kNameOf, nid, 0);
    size_t n = 0;
    for (uint64_t a = p; p && n + 1 < len && ok(a, 1); ++a) {
        const char ch = rd<char>(a);
        if (!ch) break;
        out[n++] = ch;
    }
    out[n] = 0;
}

}  // namespace

namespace item_edit {

void read_bag(::Ctx* c, Bag* b, bool on) {
    b->n = 0;
    b->max_stack = 0;
    b->why = "";
    const uint64_t arr = bag_slots(c, &b->why, on);
    if (!arr) {
        NXLOG_I(kTag, "item editor: the bag is not read (%s)", b->why);   // Switch port
        return;
    }
    const uint32_t mx = max_stack(c);
    if (!mx) {
        b->why = "Load your save first.";
        return;
    }
    b->max_stack = mx;
    for (uint32_t i = 0; i < layout::kBagSlots && b->n < kMaxStacks; ++i) {
        const uint64_t p = rd<uint64_t>(arr + i * items::kSlotSize + items::kSlotPayload);
        if (!items::id_of(p) || !items::count_of(p)) continue;
        Stack& s = b->stacks[b->n++];
        s.slot = i;
        s.id = items::id_of(p);
        s.count = items::count_of(p);
        name_into(c, s.id, s.name, sizeof s.name);
        if (!s.name[0]) {   // Switch port: the Items tab shows "Item <id>" for these; the log says why (name id 0 or out of range)
            const uint64_t rec = items::record(c, g.base, s.id);
            NXLOG_I(kTag, "item editor: item 0x%x has no name (record 0x%llx, name id %u)", s.id, static_cast<unsigned long long>(rec),
                    rec && ok(rec + layout::kItemNameId, 2) ? rd<uint16_t>(rec + layout::kItemNameId) : 0u);
        }
    }
    if (!b->n) b->why = "Your bag is empty.";
    NXLOG_I(kTag, "item editor: bag read, %u stack(s), max stack %u", b->n, b->max_stack);   // Switch port
}

bool set_count(::Ctx* c, const Stack& s, uint32_t count) {
    const char* why = "";
    const uint64_t arr = bag_slots(c, &why);
    if (!arr || s.slot >= layout::kBagSlots || count < 1 || count > max_stack(c)) {
        NXLOG_W(kTag, "item editor: slot %u not changed (%s)", s.slot, arr ? "out of range" : why);
        return false;
    }
    const uint64_t at = arr + s.slot * items::kSlotSize + items::kSlotPayload;
    const uint64_t p = rd<uint64_t>(at);
    if (items::id_of(p) != s.id || !items::count_of(p)) {   // the bag changed since it was read
        NXLOG_W(kTag, "item editor: slot %u no longer holds item 0x%x, not changed", s.slot, s.id);
        return false;
    }
    wr<uint64_t>(at, items::with_count(p, count));
    NXLOG_I(kTag, "item editor: slot %u item 0x%x count %u -> %u", s.slot, s.id, items::count_of(p), count);
    return true;
}

void name_of(::Ctx* c, uint32_t id, char* out, size_t len) { name_into(c, id, out, len); }

bool is_recipe(::Ctx* c, uint32_t id) {
    const uint64_t rec = id ? items::record(c, g.base, id) : 0;
    uint8_t kind = 0;
    return rec && guest::read(rec + layout::kItemUseKind, kind) && kind == layout::kItemUseRecipe;
}

uint32_t list_addable(::Ctx* c, uint16_t* out, uint32_t max) {
    uint32_t n = 0;
    char nm[8];
    for (uint32_t id = 1; id <= kAddIdMax && n < max; ++id) {
        name_into(c, id, nm, sizeof nm);
        if (nm[0]) out[n++] = static_cast<uint16_t>(id);
    }
    NXLOG_I(kTag, "item editor: %u of ids 1..%u have an item record and a name (the add list)", n, kAddIdMax);
    return n;
}

uint32_t add_item(::Ctx* c, uint32_t id, uint32_t count, bool on) {
    const char* why = "";
    const uint64_t arr = bag_slots(c, &why, on || settings::get_bool(settings::Key::Testing));
    const uint32_t mx = arr ? max_stack(c) : 0;
    if (!arr || !mx || id < 1 || id > kAddIdMax || count < 1) {
        NXLOG_W(kTag, "item editor: add item 0x%x x%u refused (%s)", id, count, arr ? "out of range" : why);
        return 0;
    }
    char nm[8];
    name_into(c, id, nm, sizeof nm);
    if (!nm[0]) {   // no record or no name: not an item to hand out
        NXLOG_W(kTag, "item editor: add item 0x%x refused, no item record or name", id);
        return 0;
    }
    if (count > mx * layout::kBagSlots) count = mx * layout::kBagSlots;
    const uint32_t open = items::bag_open_slots(c, g.base);
    uint32_t left = count;
    uint64_t templ = 0;   // the packed word of a stack of this item, when there is one
    for (uint32_t i = 0; i < layout::kBagSlots && left; ++i) {   // top up the stacks of this item
        const uint64_t at = arr + i * items::kSlotSize + items::kSlotPayload;
        const uint64_t p = rd<uint64_t>(at);
        if (items::id_of(p) != id || !items::count_of(p)) continue;
        if (!templ) templ = p;
        const uint32_t have = items::count_of(p);
        if (have >= mx) continue;
        const uint32_t put = std::min(mx - have, left);
        wr<uint64_t>(at, items::with_count(p, have + put));
        left -= put;
    }
    for (uint32_t i = 0; i < open && left; ++i) {   // then the empty slots the player has unlocked, first first
        const uint64_t at = arr + i * items::kSlotSize + items::kSlotPayload;
        const uint64_t p = rd<uint64_t>(at);
        if (items::id_of(p) || items::count_of(p)) continue;
        const uint32_t put = std::min(mx, left);
        const uint64_t word = templ ? items::moved_of(templ) : id;
        wr<uint64_t>(at, items::moved_into(p, items::with_count(word, put)));
        left -= put;
    }
    NXLOG_I(kTag, "item editor: add item 0x%x x%u -> %u added%s (%u of %u slots unlocked)", id, count, count - left,
            left ? ", the bag is full" : "", open, layout::kBagSlots);
    return count - left;
}

}  // namespace item_edit

const Feature kItemEditFeature = {.name = "item_edit", .install = &install};

}  // namespace nxrt::games::pkp
