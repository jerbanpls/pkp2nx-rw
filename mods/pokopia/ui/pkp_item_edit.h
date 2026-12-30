// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_item_edit.h; changes marked "Switch port".
// Item editor (pkp_item_edit.cpp): the count of a stack in the bag, changed from the Items tab of the Settings tab.
// [pkp] item_editor, off by default.
// Switch port: no heap (std::string / std::vector are gone): the caller owns a Bag, which is about 8 KB: keep it static, not on a stack.
#pragma once
#include <cstddef>
#include <cstdint>

#include "core/pkp_feature.h"
#include "core/pkp_layout.h"

namespace nxrt::games::pkp {

extern const Feature kItemEditFeature;   // no hooks: the Settings tab calls item_edit below

namespace item_edit {

constexpr uint32_t kMaxStacks = 120;   // the bag's slots
constexpr uint32_t kNameLen = 48;      // bytes, with the end 0 (a longer name is cut)

struct Stack {
    uint32_t slot;            // its bag slot
    uint32_t id;              // the item
    uint32_t count;
    char name[kNameLen];      // UTF-8, in the game's language; empty when the item has none
};

struct Bag {
    Stack stacks[kMaxStacks];    // the bag's stacks in slot order
    uint32_t n = 0;              // how many of stacks are filled; 0 when the bag cannot be edited now
    uint32_t max_stack = 0;      // the game's max stack (at most 255: a slot's count is a byte)
    const char* why = "";        // n is 0: the reason, for the player (a literal)
};

// Fills *out with the bag as it is now. The game thread (it calls into the game). Reads [pkp] item_editor live; Switch port: `on`
// true reads it as on (the Settings screen's Mods tab shows it switched on, which takes effect when the screen commits, before the
// Items tab commits).
void read_bag(::Ctx* c, Bag* out, bool on = false);

// Sets the stack's count (1..max stack). False, and nothing written, when the bag cannot be edited now (including a Link Play
// session) or the slot no longer holds that item. The game thread.
bool set_count(::Ctx* c, const Stack& s, uint32_t count);

// "add any item". The ids the Items tab offers: 1..kAddIdMax (the game's item history covers ids below
// layout::kItemHistoryMax). An id with no item record or no name is refused by add_item, so a gap in the numbers is harmless.
constexpr uint32_t kAddIdMax = layout::kItemHistoryMax - 1;

// The item's name (the game's language, may hold markup tags) into out; empty when the item has none. The game thread.
void name_of(::Ctx* c, uint32_t id, char* out, size_t len);
// A name without the game's markup tags (<...>), at most max bytes, into out (0 ended). Returns the length. Of a word with its reading,
// <word:reading> (Japanese), the word stays.
inline size_t plain(const char* name, char* out, size_t max) {
    size_t n = 0;
    bool tag = false, word = false;
    for (const char* q = name; *q && n < max; ++q) {
        if (*q == '<') {
            const char* e = q + 1;
            while (*e && *e != ':' && *e != '>') ++e;
            word = *e == ':' && q[1] != '$';
            tag = !word;
        } else if (*q == '>') tag = word = false;
        else if (word && *q == ':') tag = true;
        else if (!tag) out[n++] = *q;
    }
    out[n] = 0;
    return n;
}
// The item is a recipe, which has the same name as what it makes. The game thread.
bool is_recipe(::Ctx* c, uint32_t id);

// The ids the add rows offer ("offer only real items"): 1..kAddIdMax with an item record and a name in the game's
// language, in id order, into out (at most max). Returns how many. The game thread (one name lookup per id).
uint32_t list_addable(::Ctx* c, uint16_t* out, uint32_t max);

// Puts `count` of item `id` into the bag: first tops up stacks of that item to the game's max stack, then fills empty slots (a new
// stack copies the packed word of an existing stack of the item, else it is the id alone). Returns how many were added (0: nothing
// written: not editable now, Link Play, an unknown item, or no room). A Testing tab row: it follows the Testing
// switch (read live; `on` true reads it as on, as the Settings screen shows it), not Item editor. The game thread.
uint32_t add_item(::Ctx* c, uint32_t id, uint32_t count, bool on = false);

}  // namespace item_edit
}  // namespace nxrt::games::pkp
