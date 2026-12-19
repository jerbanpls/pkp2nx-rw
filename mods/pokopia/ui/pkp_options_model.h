// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_options_model.h; changes marked "Switch port".
// In-game Options: what a tab is to the screen (pkp_options.cpp). A tab is a TabModel: its rows (label, description, widget, value
// texts), their values while the screen is open (cur / orig, one per slot) and what happens when a row moves, the screen commits or it
// discards. pkp_options.cpp keeps only the slot state machine and the game's hooks and asks the model.
// Switch port: no heap, no guarded statics (game thread): fixed arrays, constant-initialised global models, no virtual destructor.
#pragma once
#include <cstddef>
#include <cstdint>

#include "nxrt/ctx.h"

namespace nxrt::games::pkp::options_detail {

constexpr int kSlots = 14;                // free option ids (0x25..0x32) the tabs share
constexpr int kDirtySlot = kSlots - 1;    // never shown: the game's dirty scan sees only the vector (see pkp_options.cpp)

// What happens when a row's value moves (the game's store).
enum class Use : uint8_t {
    Value,      // the game stores it; it takes effect when the screen commits
    Press,      // a button: press() acts at once; the game's store is skipped
    ReadOnly,   // shows a value; the game's store is skipped, nothing changes
    Rows,       // moving it changes the tab's own rows (pick()): the screen rebuilds the list
};

// The game's widget for a row: a choice of 2..4 named values, or a slider over lo..hi (0..255; the record holds bytes).
struct Shape {
    uint8_t choices = 0;   // 2..4: a choice; 0: a slider
    int lo = 0, hi = 0;    // a choice: 0..choices-1
    Use use = Use::Value;
};

class TabModel {
public:
    int cur[kSlots] = {}, orig[kSlots] = {};   // the positions: cur as the screen shows them, orig as in force (a slot per row)

    virtual int count() const = 0;   // rows shown, at most kDirtySlot
    virtual Shape shape(int i) const = 0;
    virtual const char* label(int i) const = 0;
    virtual const char* desc(int i) const = 0;
    // A slider's text at a position, or a choice's value name (pos 0..choices-1). Writes to out (n bytes) or returns a literal / a
    // string the tab owns.
    virtual const char* value_text(int i, int pos, char* out, size_t n) const = 0;
    virtual int def(int i) const = 0;   // the record's default position

    virtual void open(::Ctx* c) = 0;       // the screen opened: cur = orig = the values in force
    virtual void commit(::Ctx* c) = 0;     // the screen commits: the changed rows take effect
    virtual void accept() { for (int i = 0; i < kSlots; ++i) orig[i] = cur[i]; }   // after every tab's commit
    virtual void revert() { for (int i = 0; i < kSlots; ++i) cur[i] = orig[i]; }   // the screen discards
    virtual void store() {}                                       // cur holds what the screen shows: take it in (before a rebuild)
    virtual void press(::Ctx*, int, int) {}                       // Use::Press: row i was pressed
    virtual void pick(int, int) {}                                // Use::Rows: row i moved to pos; the rows may change
    // Changes the vector does not show while this tab is the one on screen (rows of the tab that are not on screen now).
    virtual bool hidden_changes() const { return false; }
    // Switch port: the player moved to this tab (L / R), before its rows are written; open() ran when the screen opened.
    virtual void shown(::Ctx*) {}

    virtual bool changed() const {
        for (int i = 0; i < count(); ++i)
            if (cur[i] != orig[i]) return true;
        return hidden_changes();
    }
};

// Moves row i to pos (pick()) and returns the row the same row has afterwards, found by its label, or -1 if it is gone. Rows may come
// or go (a Page row appears once there are more rows than slots), so an index kept across pick() can land on another row.
inline int pick_keep(TabModel& m, int i, int pos) {
    char label[64];
    size_t k = 0;
    for (const char* s = m.label(i); s && *s && k < sizeof label - 1; ++s) label[k++] = *s;
    label[k] = 0;
    m.pick(i, pos);
    for (int r = 0; r < m.count(); ++r) {
        const char* s = m.label(r);
        size_t j = 0;
        while (s && s[j] && label[j] && s[j] == label[j]) ++j;
        if (s && s[j] == label[j] && label[j] == 0) return r;
    }
    return -1;
}

TabModel& mods_tab();     // pkp_options_mods.cpp: the mod switches and values (and, TODO, the cheats' actions)
TabModel& items_tab();    // pkp_options_items.cpp: a stack of the bag and its new count (item editor)
void time_tab_base(uint64_t base);   // pkp_options_time.cpp: main's base, for its Link Play check
TabModel& time_tab();     // pkp_options_time.cpp: time travel (the game clock offset) and the game's events
// Switch port (time travel): the console's time, read on the runtime's background thread (pkp_mods.cpp calls it about once a second).
void time_sample();
// Switch port: the Mods tab's Item editor row as the screen shows it now (switched on there, even before the screen commits).
bool mods_item_editor_on();

// Tiny text helper (no snprintf on game threads): writes the decimal v at out (n bytes), returns the end (at the 0).
inline char* put_int(char* out, size_t n, int v) {
    char tmp[12];
    int k = 0;
    unsigned u = v < 0 ? 0u - static_cast<unsigned>(v) : static_cast<unsigned>(v);
    do { tmp[k++] = static_cast<char>('0' + u % 10); u /= 10; } while (u && k < 11);
    char* p = out;
    char* const end = out + n - 1;
    if (v < 0 && p < end) *p++ = '-';
    while (k && p < end) *p++ = tmp[--k];
    *p = 0;
    return p;
}
inline char* put_str(char* out, char* end, const char* s) {
    while (*s && out < end - 1) *out++ = *s++;
    *out = 0;
    return out;
}

}  // namespace nxrt::games::pkp::options_detail
