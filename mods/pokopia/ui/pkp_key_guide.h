// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_key_guide.h; changes marked "Switch port".
// Game layer: our entries in the game's key guide (pkp_key_guide.cpp). Clients (the title's Quit Game, the pause menu's Save, the crafting search) say what to do when the widget takes a set,
// lays its entries out and fills a part. This module owns the widget's hooks, its layout facts and the writes into a part (icon, text).
// Switch port: no click routing; the hooks are installed whatever clients exist (the key guide installs first, its clients after it).
//
// The widget (one per player, manager [0x3483fb8], ctor 0x7100ec4958): 0x7100ec5de0 (widget, set) gives it a key guide set, a row of the
// data table +0x1048 holding up to six key guide ids (u16, 1..399). Each id is a row of the table +0x1050: {u16 action, ff, 00, u8 text,
// 7f, ..} (the action picks the button icon, the text byte an entry of the key guide text bank). Its layout pass 0x7100ec54a0 (widget)
// places one instance of the key guide part (layout 881468973) per entry (+0xb0 entries of 0x360 bytes, +0xb8 count; six part slots) and
// fills each through 0x7100ec6800, whose end (inline 0x7100ec69b4) is where a client edits the part.
#pragma once
#include <cstdint>

#include "nxrt/abi.h"
#include "core/pkp_feature.h"

namespace nxrt::games::pkp::key_guide {

constexpr int kSetSlots = 6;   // key guide ids per set, entries the widget lays out

// A part the widget has just filled (x19 the part, w20 its text slot, x21 its key guide's table row; the widget is the layout pass's x19,
// saved at [x29 + 0x38]).
struct Part {
    uint64_t widget = 0;   // 0 when the frame cannot be read
    uint64_t part = 0;
    uint32_t slot = 0;
    uint64_t row = 0;
};

// What one feature shows in the key guide. The hooks run on the guest thread that drives the widget; a callback observes or edits the
// widget's data and never ends the game's function. Callbacks run in the order the clients were added (the registry's order).
struct Client {
    const char* name;
    void (*set_taken)(::Ctx* c, uint64_t widget, uint32_t set) = nullptr;   // entry 0x7100ec5de0
    void (*laying_out)(::Ctx* c, uint64_t widget) = nullptr;               // entry 0x7100ec54a0, before the parts are placed
    void (*part_filled)(::Ctx* c, const Part& p) = nullptr;                // a part has its icon and text
    // Switch port: the PC menu pointer's click (click, click_note, set_click_layout) is dropped: there is no mouse.
};

// A client, at its feature's install (Switch port: after the key guide's own install, which hooks at once). Returns its id.
int add(const Client& c);
// ---- for the callbacks (guest thread, on the hooked call's context) ----
uint64_t guide_row(::Ctx* c, uint32_t guide);    // a key guide's table row (Part::row is one), 0 if none
bool row_fields(uint64_t row, uint16_t* action, uint16_t* label);   // a row's input action and label (either may be null); false if unreadable
uint64_t set_ids(::Ctx* c, uint32_t set);        // where a set's kSetSlots u16 key guide ids are, 0 if not readable
int32_t state(uint64_t widget);                  // the widget's state (1 or 2 while on screen), -1 if not readable
bool shown(uint64_t widget);                     // the widget is on screen (state 1 or 2)
bool shows(uint64_t widget, uint32_t set);       // ... and the set it took last is `set` (any thread)
void take_set(::Ctx* c, uint64_t widget, uint32_t set);   // the widget takes the set again (0x7100ec5de0; the hooks run for it)
void set_icon(::Ctx* c, const Part& p, uint16_t action);  // the part's button icon: the button of that action
void set_text(::Ctx* c, const Part& p, const char* utf8); // the part's text
uint64_t layout_of(::Ctx* c, const Part& p);              // the part's layout (kept for a client that wants it)

// The entries the widget lays out (the set's ids as it took them; a client may change an id before the layout pass places them).
struct Entries {
    uint64_t widget = 0, data = 0, count = 0;
    uint16_t id(uint64_t i) const;
    void set_id(uint64_t i, uint16_t guide) const;
    bool append(uint16_t guide) const;   // one more part at the end; false when all six are used
    bool remove(uint64_t i) const;       // entry i dropped, the later ids shifted down, the count one less; false when out of range
};
bool entries(uint64_t widget, Entries* out);   // false when they cannot be read

// A feature of the registry. Switch port: installs first and hooks at once (its clients register after it), whatever clients there are.
extern const Feature kKeyGuideFeature;

}  // namespace nxrt::games::pkp::key_guide
