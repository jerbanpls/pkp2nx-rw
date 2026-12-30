// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_options_model.h; changes marked "Switch port".
// In-game Options: what a tab is to the screen (pkp_options.cpp). A tab is a TabModel: its rows (label, description, widget, value
// texts), their values while the screen is open (cur / orig, one per slot) and what happens when a row moves, the screen commits or it
// discards. pkp_options.cpp keeps only the slot state machine and the game's hooks and asks the model.
// Switch port: no heap, no guarded statics (game thread): fixed arrays, constant-initialised global models, no virtual destructor.
#pragma once
#include <cstddef>
#include <cstdint>

#include "core/pkp_game_version.h"
#include "nxrt/ctx.h"

namespace nxrt::games::pkp::options_detail {

constexpr int kSlots = 14;                // free option ids (0x25..0x32) the tabs share
constexpr int kDirtySlot = kSlots - 1;    // never shown: the game's dirty scan sees only the vector (see pkp_options.cpp)
// Rows a tab can show: the 14 slots less those the game keeps for itself (ids 0x26, 0x27, 0x2b and, on 3.0.0, 0x28; pkp_options.cpp).
constexpr int kMaxRows = kSlots - V300(4, 3);

// The hook's Ctx while the screen draws a row's text (set around value_text by pkp_options.cpp), else null: a model that names items
// reads the game's names with it. Game thread only.
inline ::Ctx* g_draw_ctx = nullptr;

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

    virtual int count() const = 0;   // rows shown, at most kMaxRows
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

// Two models shown as one tab: a's rows, then b's while b_on() (the item editor lives in the Cheats tab, not a
// tab of its own). The screen talks to the join's cur / orig; they are copied to and from the two models around every call.
// Both may have Rows rows (pick() goes to the model the row belongs to); b's rows follow a's.
class JoinTab final : public TabModel {
public:
    // Getters, not references: the join is constant-initialised (constinit) before the models' functions can be called.
    // b_on: b's rows are part of the tab. b_page: they are on the page on screen; its changes on another page are kept and committed.
    constexpr JoinTab(TabModel& (*a)(), TabModel& (*b)(), bool (*b_on)(), bool (*b_page)() = nullptr) : ga_(a), gb_(b), b_on_(b_on), b_page_(b_page) {}

    int count() const override { const int n = ga_().count() + (b_here() ? gb_().count() : 0); return n > kMaxRows ? kMaxRows : n; }
    Shape shape(int i) const override { return i < ga_().count() ? ga_().shape(i) : gb_().shape(i - ga_().count()); }
    const char* label(int i) const override { return i < ga_().count() ? ga_().label(i) : gb_().label(i - ga_().count()); }
    const char* desc(int i) const override { return i < ga_().count() ? ga_().desc(i) : gb_().desc(i - ga_().count()); }
    const char* value_text(int i, int pos, char* out, size_t n) const override {
        return i < ga_().count() ? ga_().value_text(i, pos, out, n) : gb_().value_text(i - ga_().count(), pos, out, n);
    }
    int def(int i) const override { return i < ga_().count() ? ga_().def(i) : gb_().def(i - ga_().count()); }

    void open(::Ctx* c) override { ga_().open(c); gb_().open(c); pull(); }
    void commit(::Ctx* c) override { push(); ga_().commit(c); if (b_on_()) gb_().commit(c); pull(); }
    void accept() override { push(); ga_().accept(); gb_().accept(); pull(); }
    void revert() override { push(); ga_().revert(); gb_().revert(); pull(); }
    void store() override { push(); ga_().store(); gb_().store(); }
    void press(::Ctx* c, int i, int pos) override {
        push();
        if (i < ga_().count()) ga_().press(c, i, pos); else gb_().press(c, i - ga_().count(), pos);
        pull();
    }
    void pick(int i, int pos) override {
        push();
        if (i < ga_().count()) ga_().pick(i, pos); else if (b_here()) gb_().pick(i - ga_().count(), pos);
        pull();
    }
    bool hidden_changes() const override { return ga_().hidden_changes() || (b_on_() && (gb_().hidden_changes() || (!b_here() && gb_().changed()))); }
    void shown(::Ctx* c) override { push(); ga_().shown(c); if (b_on_()) gb_().shown(c); pull(); }

private:
    bool b_here() const { return b_on_() && (!b_page_ || b_page_()); }
    void push() {   // the join's slots into the two models
        const int na = ga_().count();
        for (int i = 0; i < kSlots; ++i) {
            if (i < na) { ga_().cur[i] = cur[i]; ga_().orig[i] = orig[i]; }
            else if (b_here() || !b_on_()) { gb_().cur[i - na] = cur[i]; gb_().orig[i - na] = orig[i]; }
        }
    }
    void pull() {   // and back (a's row count may have changed)
        const int na = ga_().count(), nb = b_here() ? gb_().count() : 0;
        for (int i = 0; i < kSlots; ++i) {
            if (i < na) { cur[i] = ga_().cur[i]; orig[i] = ga_().orig[i]; }
            else if (i - na < nb) { cur[i] = gb_().cur[i - na]; orig[i] = gb_().orig[i - na]; }
            else cur[i] = orig[i] = 0;
        }
    }
    TabModel& (*ga_)();
    TabModel& (*gb_)();
    bool (*b_on_)();
    bool (*b_page_)();
};

TabModel& cheat_rows_tab();   // pkp_options_mods.cpp: the Cheats switch, the cheats it shows, the Item editor switch
TabModel& cheats_tab();       // pkp_options_items.cpp: the Cheats tab, cheat_rows_tab() joined with the item editor's stack rows
TabModel& testing_rows_tab(); // pkp_options_mods.cpp: the Testing switch and the features it shows
TabModel& testing_tab();      // pkp_options_items.cpp: the Testing tab, testing_rows_tab() joined with the item editor's add rows
TabModel& mods_tab();         // pkp_options_mods.cpp: the mod switches and values
TabModel& items_tab();        // pkp_options_items.cpp: a stack of the bag and its new count (item editor, Cheats tab)
TabModel& add_items_tab();    // pkp_options_items.cpp: a page of item numbers, the item and how many to add (Testing tab)
TabModel& achievements_tab(); // pkp_options_achievements.cpp: play time and goals
TabModel& item_finder_tab();  // pkp_options_item_finder.cpp: which boxes hold an item
TabModel& checklist_tab();    // pkp_options_checklist.cpp: what is left to do today
TabModel& missing_tab();      // pkp_missing.cpp: what the save still lacks, by name
void time_tab_base(uint64_t base);   // pkp_options_time.cpp: main's base, for its Link Play check
TabModel& time_tab();     // pkp_options_time.cpp: time travel (the game clock offset) and the game's events
// The Testing tab's "Time of day" (pkp_options_time.cpp): asks the time travel that puts the game at `hour`:00
// (pkp_time.h hour_offset), applied like the Time tab's at the next idle pause menu. Refuses at the title and in Link Play. True when a
// travel was asked or a waiting one changed.
bool time_of_day(::Ctx* c, int hour);
// Switch port (time travel): the console's time, read on the runtime's background thread (pkp_mods.cpp calls it about once a second).
void time_sample();
// Switch port: the Cheats tab's Item editor row as the screen shows it now (switched on there, even before the screen commits).
bool mods_item_editor_on();
// The Testing tab's switch as the screen shows it now.
bool testing_rows_last_page();   // that tab is on its last page, which it leaves to the add rows
bool mods_testing_on();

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
