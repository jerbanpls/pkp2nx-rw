// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_options.cpp; changes marked "Switch port".
// In-game Options: the mods' tabs ("Mods", "Cheats", "Time", "Testing") as tabs and rows of the game's own Settings screen. The values are the mods'
// settings (core/pkp_settings.h): the rows read and write them when the screen commits; mods.ini is saved by the background thread.
//
// How the game's Options screen works (main 3.0.0, static reading, as upstream game-layer's):
//  * Rows come from a data table of 51 records of 24 bytes (ids 0x25..0x32 are empty). A record names its tab, type, value count and text.
//  * The screen's value vector (ptr +0xa8, count +0xb0, 12-byte {id, cur, saved}) has one element per id and is filled when the screen opens.
//  * kOption (player, id, mode, item) reads (mode 1) or applies (2, 3) the value at item + 0x358; unknown ids do nothing.
//  * kValueNames (widget, value count - 1, id) names the values from a table that ends at id 0x24: a new choice row crashes without a hook.
//  * Text ids above 800 are skipped by the game's guards; text 0xa8 is a bare "show this string" entry in every language.
//
// 14 free ids for the rows of several tabs, so the ids are slots: only one tab shows at a time, and a tab change rewrites the slot records
// and swaps the slot values in the vector. Each tab is a model (pkp_options_model.h) that holds its values (cur / orig) and its rows;
// changes reach the settings only when the screen commits (kCommit), and a discard drops them.
// Switch port: dropped the PC tabs (Display, Graphics, Picture, Controls, Gameplay, Events, Time ...), key capture, controls.ini, the
// tab icons (our tabs show the Game tab's icon pair) and play-mode Settings. Strings go through the scratch stack (no heap, nothing
// written below the game's sp). Only the screens the game opens as "general options" for the first player get our tabs (the second
// player's and the online screens keep the game's rows only).
#include "ui/pkp_options.h"
#include "ui/pkp_achievements.h"
#include "ui/pkp_item_finder.h"
#include "ui/pkp_checklist.h"
#include "ui/pkp_missing.h"
#include "ui/pkp_options_model.h"
#include "core/pkp_guest.h"
#include "core/pkp_layout.h"
#include "core/pkp_settings.h"

#include <cstdint>
#include <cstring>

#include "nxrt/hooks.h"
#include "nxrt/log.h"
#include "nxrt/memory.h"

namespace nxrt::games::pkp {
namespace options_detail {
namespace {

constexpr const char* kTag = "options";
constexpr uint64_t kOpen = M(0x111fae8);         // Options screen, open (vtable +0x38)
constexpr uint64_t kOption = M(0xf7713c);        // option get/set
constexpr uint64_t kValueNames = M(0x1129780);   // choice widget: value names
constexpr uint64_t kRowDrawn = M(0x1124a74);     // inline, after the row's draw called its value widget (x19 = the row)
constexpr uint64_t kSliderText = M(0x1128c54);   // inline, in the slider's update after its number was drawn (x19 = the row, w20 = the value)
constexpr uint64_t kTextById = M(0xfb5100);      // (widget, slot, text id): sets the description
// The description chooser (3.0.0 0x112c9xx) never reads the record's text for ids 0x26 and 0x27 (the game's handy bag and graphics
// quality options): it sets their texts by value from these four calls, with the shown row's id in w21. Our slots 1 and 2 have those
// ids (rows 2 and 3 of every tab showed the handy bag and graphics texts; the log showed no call for them).
constexpr uint64_t kDescFixed[] = {M(0x112cc1c), M(0x112cc5c), M(0x112cc88), M(0x112ccec)};   // return addresses of those calls
constexpr uint64_t kStore = M(0x1125100);        // (screen, id, value, flag): a row's value changed
constexpr uint64_t kShownValue = M(0x1123c40);       // (screen, id): the value a drawn row shows
constexpr uint64_t kCommit = M(0x11227e0);       // (screen, commit): commit or revert the value vector
constexpr uint64_t kTabPrev = M(0x112773c), kTabNext = M(0x1127924);   // the screen's tab change
constexpr uint64_t kRebuildList = M(0x11205a0);  // (screen) row list for the current tab
constexpr uint64_t kRedraw = M(0x11208c0);       // (screen, 1, 1, 0) as the game's tab change calls it
constexpr uint64_t kCursor = M(0x1121c68);       // (screen, 1) as the game's tab change calls it
// The screen's row list widget: kListOf([screen + kListHolder], 0); its selected row is the int at + kListSel. kRedraw with first
// argument 0 skips its "back to the top" (it zeroes the list's +0x90 / +0x98 / +0xa0) and selects the row at [screen + kSavedSel]
// (3.0.0 0x11208c0..0x11209fc).
constexpr uint64_t kListOf = M(0xb69bdc);
constexpr uint64_t kListHolder = 0x80, kListSel = 0x98, kSavedSel = 0x368;
constexpr uint64_t kListCap = M(0x112c500);      // inline at the bl that sizes the tab list (w1 = capacity)
constexpr uint64_t kBarList = M(0x112ce14);      // inline in the tab bar build: the three tabs are in the list (x0/x22 = list, w24 = mode)
constexpr uint64_t kBarState = M(0x112ce3c);     // inline at the bl that picks the bar's layout for its tab count (x21 = bar, x9 = the table, w1 = the entry)
constexpr uint64_t kBarIcons = M(0x112cef0);     // inline before the bar's icons are set (x21 = bar)
constexpr uint64_t kBarTitle = M(0xfa9780);      // (bar, title byte): the title under the bar
constexpr uint64_t kBarTitleBuild = M(0x112cfc8), kBarTitleChange = M(0x112da34), kBarTitleChangeAlt = M(0x112dae4);   // its return addresses in the Options bar (x19 = the bar's holder)
constexpr uint64_t kSetIcon = M(0xb5efdc);       // (pane holder, slot, icon id, 0, 0): a picture pane shows that icon
constexpr uint64_t kPaneIndex = M(0xb54c84);     // the slot to pane lookup (with layout::kLayoutOf)
using layout::kChildOf;
using layout::kTables;
using layout::kLayoutOf;
using layout::kPaneKind;
using layout::kTextPane;
constexpr uint64_t kOptionTable = 0x10 + V300(0x910ull, 0x828ull), kRowId = 0x420, kItemValue = 0x358;
constexpr uint64_t kScreenState = 0x90;
constexpr uint64_t kVecPtr = 0xa8, kVecCount = 0xb0, kMode = 0x358, kCategory = 0x360, kGroup = 0x361, kTabIndex = 0x364, kDirty = V300(0x385ull, 0x383ull);
constexpr uint32_t kCustomText = 801;         // past the game's guards (1..800): text id 801 + slot is that slot's description
constexpr uint32_t kFirstValueSlot = 7;       // text slots of the value names
constexpr uint32_t kSliderSlot = 0x14, kLabelSlot = 4, kTitleSlot = 0x19;
constexpr uint32_t kPaneWidth = 0xf0;         // int16, text pane
constexpr int16_t kSliderTextWidth = 420;     // room for the longest value name above the slider
constexpr uint8_t kFirstId = 0x25;
// The game's row list shows option 0x2b (slot 6) only on a tab of its own (group 12; 3.0.0 0x1120768): on ours it never appears
// (V1, 2026-12-18: the Time tab's Time zone row sat there and was missing). That slot is the screen's dirty slot, never a row; a
// model's rows never use it. Slots 1 and 2 (ids 0x26 and 0x27) are the game's handy bag and graphics quality options: the screen
// takes their texts (kDescFixed) and the handy bag switch's shown value from the game's own settings, not from the value vector
// (the Cheats tab's Item editor switch, then row 2, stayed "Off" while on; issue #1). No row uses them either: a model's rows
// (kMaxRows) use the slots left, in order (row_of_slot / slot_of_row).
constexpr int kScreenDirty = 6;
// Slot 5 (id 0x2a) shows as a row, but the screen leaves it out of its value vector (3.0.0 0x1120210) and draws the game's own value
// for it (0x1123f18): its value lives in the model alone (hook_store, hook_shown_value). Lite, 2026-12-22: auto-sort never saved.
constexpr int kNoVector = 5;
// The game's own rows: their records, values and texts stay the game's. Slot 1 (id 0x26) is the handy bag switch, shown once the player
// has a handy bag. On 3.0.0 slots 2 and 3 (ids 0x27 and 0x28) are its Screen tab, Graphics and Lighting: our slots, older than that
// version, had taken both, so the tab had no rows and was left out.
constexpr bool kScreenTab = V300(true, false);
constexpr bool game_slot(int slot) { return slot == 1 || (kScreenTab && (slot == 2 || slot == 3)); }
constexpr bool screen_slot(int slot) { return game_slot(slot) || slot == 2 || slot == kScreenDirty; }
constexpr int row_of_slot(int slot) {
    if (slot < 0 || slot >= kSlots || screen_slot(slot)) return -1;
    int row = 0;
    for (int s = 0; s < slot; ++s) row += screen_slot(s) ? 0 : 1;
    return row;
}
constexpr int slot_of_row(int row) {
    for (int s = 0; s < kSlots; ++s)
        if (row_of_slot(s) == row) return s;
    return -1;
}
static_assert(row_of_slot(0) == 0 && row_of_slot(1) == -1 && row_of_slot(2) == -1 && row_of_slot(3) == (kScreenTab ? -1 : 1) &&
              row_of_slot(6) == -1 && row_of_slot(7) == (kScreenTab ? 3 : 4) && row_of_slot(kSlots - 1) == kMaxRows - 1);
static_assert(slot_of_row(kMaxRows - 1) == kSlots - 1 && slot_of_row(1) == (kScreenTab ? 4 : 3) && slot_of_row(kMaxRows) == -1);
constexpr uint8_t kNoGroup = 0xee;            // a slot not used by the current tab
constexpr uint8_t kFirstOrder = 40;           // after the game's own rows of the tab
constexpr uint8_t kCellClass = 0x49;
constexpr uint32_t kFirstCell = 0x62b;        // the bar's cell widgets, 16 of them
constexpr uint32_t kGameOn = 0x88, kGameOff = 0x87, kOnSlot = 5, kOffSlot = 6;   // the Game tab's icon pair (our cells show it)
// The game's own tabs, first in our list and in the game's order: Game, Camera, Screen (3.0.0 only), Sound. The bar gives them their
// titles and icons.
constexpr int kGameTabs = V300(4, 3);
constexpr int kMaxTabs = 16;

// ---- tabs ------------------------------------------------------------------------------------------------------------------------

struct Tab {
    const char* title;      // nullptr: the game's own title
    uint8_t group;          // record +0x12
    TabModel* model;        // nullptr: none of our rows
};

// Filled when the feature installs (the models are functions of their files). Groups 1..4 are the game's; 13 is its Notes: ours 14..19.
// Filled when the feature installs (the models are functions of their files). Groups 1..4 are the game's; 13 is its Notes: ours 14..20.
Tab g_tab_list[kMaxTabs];
int g_tabs = kGameTabs;

// ---- state -------------------------------------------------------------------------------------------------------------------------

struct State {
    uint64_t base = 0;
    uint64_t child = 0;
    bool active = false, bar_extended = false;
    int tab = 0;
    uint8_t* rec[kSlots] = {};
} g;
bool g_logged_records = false;

using guest::rd;
using guest::wr;
using guest::call;

// Switch port: a string for a widget's text slot, copied into the scratch stack above the call's sp (upstream game-layer
// writes below the game's sp, over the hook's saved context). At most 0x3df bytes.
void set_text(::Ctx* c, uint64_t widget, uint32_t slot, const char* s) {
    const uint64_t sp = guest::scratch(c, 0x400);
    char* buf = reinterpret_cast<char*>(sp + 0x10);
    size_t n = 0;
    while (s[n] && n < 0x3df) { buf[n] = s[n]; ++n; }
    buf[n] = 0;
    call(c, g.base + layout::kTextString, widget, slot, layout::kStringText, reinterpret_cast<uint64_t>(buf), 0, sp);
}

int row_slot(uint32_t id) { return id >= kFirstId && id < kFirstId + kSlots ? row_of_slot(static_cast<int>(id - kFirstId)) : -1; }
int row_count(int tab) { return g_tab_list[tab].model ? g_tab_list[tab].model->count() : 0; }
// The shown tab's model when the id is one of its rows, else nullptr; *row is the row.
TabModel* shown(uint32_t id, int* row) {
    *row = row_slot(id);
    return g.active && *row >= 0 && *row < row_count(g.tab) ? g_tab_list[g.tab].model : nullptr;
}

int g_no_values[kSlots];
const int* cur_of(int tab) { return g_tab_list[tab].model ? g_tab_list[tab].model->cur : g_no_values; }
const int* orig_of(int tab) { return g_tab_list[tab].model ? g_tab_list[tab].model->orig : g_no_values; }

bool no_vector_changed(const TabModel* m) {
    const int row = row_of_slot(kNoVector);
    return row < m->count() && m->cur[row] != m->orig[row];
}

// Changes the vector does not hold: every other tab's, and the shown tab's rows that are not on screen.
bool has_changes(int shown_tab) {
    for (int t = 0; t < g_tabs; ++t)
        if (const TabModel* m = g_tab_list[t].model)
            if (t == shown_tab ? m->hidden_changes() || no_vector_changed(m) : m->changed()) return true;
    return false;
}

int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void write_records(int tab) {
    const TabModel* m = g_tab_list[tab].model;
    for (int slot = 0; slot < kSlots; ++slot) {
        uint8_t* r = g.rec[slot];
        if (!r) continue;
        const int ri = row_of_slot(slot);
        const bool row = ri >= 0 && ri < row_count(tab);
        const Shape sh = row ? m->shape(ri) : Shape{};
        // The description's text id is 801 + the row (hook_text_by_id); the dirty slot's, 801 + 13, is not one of them.
        const uint16_t text = static_cast<uint16_t>(kCustomText + (ri >= 0 ? ri : kDirtySlot));
        std::memcpy(r, &text, 2);
        std::memcpy(r + 2, &text, 2);
        std::memset(r + 8, 1, 10);                   // shown in every screen mode
        r[0x13] = 2;                                 // general options: a slot stays in the value vector whatever the tab
        r[0x16] = 3;                                 // as every other row
        r[0x15] = static_cast<uint8_t>(kFirstOrder + slot);   // a nonzero order is what makes the row exist
        r[0x12] = row ? g_tab_list[tab].group : kNoGroup;
        r[4] = row && !sh.choices ? 2 : 1;
        r[6] = 1;                                    // the dirty scan skips rows with 0 here
        r[5] = r[7] = 0;
        if (!row) continue;
        r[5] = static_cast<uint8_t>(clampi(m->def(ri), sh.lo, sh.hi));
        r[6] = static_cast<uint8_t>(sh.hi);          // a choice: its value count - 1
        r[7] = static_cast<uint8_t>(sh.lo);
    }
}

template <class F> void each_slot_element(F&& f) {
    const uint64_t ptr = rd<uint64_t>(g.child + kVecPtr), n = rd<uint64_t>(g.child + kVecCount);
    for (uint64_t i = 0; i < n; ++i) {
        const uint64_t e = ptr + i * 12;
        const uint8_t id = rd<uint8_t>(e);
        if (id >= kFirstId && id < kFirstId + kSlots && !game_slot(id - kFirstId)) f(id - kFirstId, e);
    }
}

void vector_to_store() {
    TabModel* m = g_tab_list[g.tab].model;
    if (!m) return;
    each_slot_element([m](int slot, uint64_t e) { if (row_of_slot(slot) >= 0) m->cur[row_of_slot(slot)] = rd<int>(e + 4); });
    m->store();
}

// A change the vector does not show (another tab's) must still count when the game looks for changes, or leaving the screen would drop
// it: the last slot then holds an original value that no row has. Not one of the slots the screen keeps: they are the game's own rows or
// not in the vector. signal = false before the game commits or discards, which copies the original values into the rows.
void store_to_vector(bool signal = true) {
    const bool other_tabs = has_changes(g.tab);
    const int *cur = cur_of(g.tab), *orig = orig_of(g.tab);
    each_slot_element([other_tabs, signal, cur, orig](int slot, uint64_t e) {
        const int ri = row_of_slot(slot);
        wr<int>(e + 4, ri < 0 ? 0 : cur[ri]);
        wr<int>(e + 8, signal && other_tabs && slot == kSlots - 1 ? -1 : ri < 0 ? 0 : orig[ri]);
    });
    if (other_tabs) wr<uint8_t>(g.child + kDirty, 1);
}

// ---- hooks -------------------------------------------------------------------------------------------------------------------------

bool find_records(::Ctx* c) {
    const uint64_t mgr = rd<uint64_t>(g.base + kTables);
    uint64_t t = mgr ? rd<uint64_t>(mgr + kOptionTable) : 0;
    if (t) t = call(c, rd<uint64_t>(rd<uint64_t>(t) + 0x38), t);
    if (!t) return false;
    for (int s = 0; s < kSlots; ++s) {
        if (game_slot(s)) continue;
        const uint64_t entry = call(c, rd<uint64_t>(rd<uint64_t>(t) + 0x30), t, kFirstId + s);
        const uint64_t rec = entry ? rd<uint64_t>(entry + 8) : 0;
        if (!rec || !mem::is_mapped(rec, 24)) return false;
        g.rec[s] = reinterpret_cast<uint8_t*>(rec);
    }
    return true;
}

int hook_open(::Ctx* c, uint64_t, void*) {
    const uint64_t child = c->x[0];
    if (!g.rec[0] && !find_records(c)) {
        if (!g_logged_records) NXLOG_W(kTag, "the option records were not found, the mods' tabs stay hidden");
        g_logged_records = true;
        return 0;
    }
    g.active = rd<uint8_t>(child + kCategory) == 2 && rd<int>(child + kMode) != 9;
    if (!g.active) {                                 // the second player's screen and the online screens keep the game's rows only
        for (uint8_t* r : g.rec) if (r) r[0x12] = kNoGroup;
        return 0;
    }
    const bool returning = rd<uint8_t>(child + V300(0x388ull, 0x386ull)) != 0;   // back from Button Assignments: the changes so far stay
    g.child = child;
    g.tab = clampi(rd<int>(child + kTabIndex), 0, g_tabs - 1);
    wr<uint8_t>(child + kGroup, g_tab_list[g.tab].group);   // the game's table knows its own tabs only, with Screen third on 3.0.0
    if (!returning)
        for (int t = 0; t < g_tabs; ++t)
            if (g_tab_list[t].model) g_tab_list[t].model->open(c);
    write_records(g.tab);
    return 0;
}

int hook_option(::Ctx* c, uint64_t, void*) {
    const uint32_t id = c->x[1] & 0xff;
    if (!g.active || id < kFirstId || id >= kFirstId + kSlots || game_slot(static_cast<int>(id - kFirstId))) return 0;
    const int ri = row_of_slot(static_cast<int>(id - kFirstId));
    if (static_cast<uint32_t>(c->x[2]) == 1) wr<int>(c->x[3] + kItemValue, ri < 0 ? 0 : cur_of(g.tab)[ri]);
    return 1;                                        // mode 2 and 3: hook_commit applies every tab at once
}

int hook_shown_value(::Ctx* c, uint64_t, void*) {
    int row = -1;
    const TabModel* m = c->x[0] == g.child ? shown(c->x[1] & 0xff, &row) : nullptr;
    if (!m || slot_of_row(row) != kNoVector) return 0;
    c->x[0] = static_cast<uint32_t>(m->cur[row]);
    return 1;
}

int hook_commit(::Ctx* c, uint64_t, void*) {
    if (!g.active || c->x[0] != g.child) return 0;
    vector_to_store();
    // What leaving the screen did with the mods' rows: saved, thrown away, or neither (a redraw). The value rows (speeds, text
    // speed) log no store line of their own, so this line and the model's commit lines show where a changed value went.
    static int leave_logs = 0;
    if (leave_logs < 200 && ((c->x[1] & 1) || rd<int>(g.child + 0x354) != 0)) {
        ++leave_logs;
        NXLOG_I(kTag, "leave: %s (tab %d)", (c->x[1] & 1) ? "changes saved" : "changes discarded", g.tab);
    }
    if (c->x[1] & 1) {
        for (int t = 0; t < g_tabs; ++t)
            if (g_tab_list[t].model) g_tab_list[t].model->commit(c);
        for (int t = 0; t < g_tabs; ++t)
            if (g_tab_list[t].model) g_tab_list[t].model->accept();
    } else if (rd<int>(g.child + 0x354) != 0) {      // "discard" (the game's other call with 0 only redraws)
        for (int t = 0; t < g_tabs; ++t)
            if (g_tab_list[t].model) g_tab_list[t].model->revert();
    }
    store_to_vector(false);
    return 0;                                        // the game commits its own rows
}

// The list's selected row now (-1 if the list is not there).
int list_selection(::Ctx* c) {
    const uint64_t holder = rd<uint64_t>(g.child + kListHolder);
    const uint64_t list = holder ? call(c, g.base + kListOf, holder, 0) : 0;
    return list && mem::is_mapped(list + kListSel, 4) ? rd<int>(list + kListSel) : -1;
}

// Rewrites the slot records for the shown tab's rows and swaps its values into the vector; the game's row list is then built again.
// keep >= 0: the cursor stays on that row (clamped to the rows there are) instead of going back to the top.
void show_tab(::Ctx* c, int keep = -1) {
    write_records(g.tab);
    store_to_vector();
    call(c, g.base + kRebuildList, g.child);
    if (keep < 0) {
        call(c, g.base + kRedraw, g.child, 1, 1, 0);
        return;
    }
    const int n = row_count(g.tab);
    wr<int>(g.child + kSavedSel, keep < n ? keep : n > 0 ? n - 1 : 0);
    call(c, g.base + kRedraw, g.child, 0, 0, 0);
}

// some rows flickered or did not seem to switch. Every switch with rows under it, every Use now and every tab
// change logs one line (what moved, the rows before and after, the cursor), so a player's log shows what the screen did.
int g_store_logs = 0;
constexpr int kStoreLogMax = 400;   // per game start

int hook_store(::Ctx* c, uint64_t, void*) {
    int row = -1;
    TabModel* m = c->x[0] == g.child ? shown(c->x[1] & 0xff, &row) : nullptr;
    if (!m) return 0;
    const int pos = static_cast<int>(c->x[2]);
    const Use use = m->shape(row).use;
    if (use != Use::Value && g_store_logs < kStoreLogMax) {
        ++g_store_logs;
        NXLOG_I(kTag, "store: tab %d row %d \"%s\" %s to %d (rows %d, cursor %d)", g.tab, row, m->label(row),
                use == Use::Press ? "press" : use == Use::Rows ? "rows" : "read-only", pos, m->count(), list_selection(c));
    }
    switch (m->shape(row).use) {
        case Use::Value:
            if (slot_of_row(row) == kNoVector) {     // the game's store finds no element for it; its dirty scan sees the screen slots
                vector_to_store();
                m->cur[row] = pos;
                store_to_vector();
            }
            return 0;
        case Use::Press: {                           // the model acts now; the list is built again so the row shows the result
            const int at = list_selection(c);
            vector_to_store();
            m->press(c, row, pos);
            // The game keeps the widgets of a list whose rows are the same, so the row would not show its result: a first build
            // without the pressed row makes its widget new. the old first build (an empty list) made the
            // whole list flicker; now only that row is left out of it (the rows below it may move up for that one build).
            if (const int s = slot_of_row(row); s >= 0 && g.rec[s]) g.rec[s][0x12] = kNoGroup;
            call(c, g.base + kRebuildList, g.child);
            show_tab(c, at >= 0 ? at : row);
            call(c, g.base + kCursor, g.child, 1);
            if (m->changed()) wr<uint8_t>(g.child + kDirty, 1);
            return 1;
        }
        case Use::ReadOnly: return 1;
        case Use::Rows: {                            // the store's callers move the cursor next, as a tab change does last
            int row_after = -1;
            const int at = list_selection(c);
            vector_to_store();
            row_after = pick_keep(*m, row, pos);   // the moved row is found again by its label: a Page row may appear above it
            m->shown(c);   // a switch that shows the item editor's rows (Item editor, Testing features) reads the bag now
            if (g_store_logs < kStoreLogMax) {
                ++g_store_logs;
                NXLOG_I(kTag, "store: tab %d now %d rows, cursor to row %d (was at %d)", g.tab, m->count(), row_after, at);
            }
            // The game keeps the widgets of a list whose rows are the same, so they would not read the new values: an empty list
            // first makes the second build create them again. The cursor stays on the row it was on (going back
            // to the top after each press was not usable).
            for (uint8_t* r : g.rec) if (r) r[0x12] = kNoGroup;
            call(c, g.base + kRebuildList, g.child);
            show_tab(c, row_after >= 0 ? row_after : at >= 0 ? at : row);
            call(c, g.base + kCursor, g.child, 1);
            // The game marks the screen changed only when one of its widgets moves; a pick that changed values marks it here, so
            // leaving the screen commits them (Lite, 2026-12-16: an event press was lost on leaving).
            if (m->changed()) wr<uint8_t>(g.child + kDirty, 1);
            return 1;
        }
    }
    return 0;
}

int change_tab(::Ctx* c, int dir) {
    const uint64_t child = c->x[0];
    if (!g.active || child != g.child) return 0;
    if (rd<uint32_t>(child + kScreenState) - 1u > 1 || rd<int>(child + 0x350) != 0 || rd<uint8_t>(child + V300(0x387ull, 0x385ull)) != 0) {
        c->x[0] = 0;
        return 1;
    }
    vector_to_store();
    const int from = g.tab;
    g.tab = (g.tab + dir + g_tabs) % g_tabs;
    if (g_store_logs < kStoreLogMax) {
        ++g_store_logs;
        NXLOG_I(kTag, "tab %d -> %d (%s), %d rows", from, g.tab, g_tab_list[g.tab].title ? g_tab_list[g.tab].title : "game's", row_count(g.tab));
    }
    if (g_tab_list[g.tab].model) g_tab_list[g.tab].model->shown(c);   // Switch port: the Items tab reads the bag again
    wr<int>(child + kTabIndex, g.tab);
    wr<uint8_t>(child + kGroup, g_tab_list[g.tab].group);
    show_tab(c);
    call(c, g.base + kCursor, child, 1);
    c->x[0] = 1;
    return 1;
}
int hook_tab_prev(::Ctx* c, uint64_t, void*) { return change_tab(c, -1); }
int hook_tab_next(::Ctx* c, uint64_t, void*) { return change_tab(c, 1); }

void hook_list_cap(::Ctx* c, uint64_t, void*) { c->x[1] = static_cast<uint64_t>(g_tabs); }

void hook_bar_list(::Ctx* c, uint64_t, void*) {
    g.bar_extended = static_cast<uint32_t>(c->x[24]) != 9;
    wr<int>(c->x[0] + 0x78, g.bar_extended ? g_tabs : kGameTabs);   // the list's columns: L and R only move within a row of the grid
    if (!g.bar_extended) return;
    const uint64_t list = rd<uint64_t>(c->x[0] + 8);
    if (!list) return;
    for (uint64_t i = kGameTabs; i < static_cast<uint64_t>(g_tabs); ++i) {   // the list's {ptr, size, capacity} of {u64 (index << 32 | 0x2f), u32 0}
        const uint64_t size = rd<uint64_t>(list + 8);
        if (size == rd<uint64_t>(list + 0x10)) break;
        const uint64_t e = rd<uint64_t>(list) + size * 12;
        wr<uint64_t>(e, i << 32 | 0x2f);
        wr<uint32_t>(e + 8, 0);
        wr<uint64_t>(list + 8, size + 1);
    }
}

void hook_bar_state(::Ctx* c, uint64_t, void*) {
    if (!g.bar_extended) return;
    wr<uint8_t>(c->x[21] + 0xa4, static_cast<uint8_t>(g_tabs));
    c->x[1] = rd<uint32_t>(c->x[9] + (g_tabs - 1) * 4);   // the game masks this index to its own tabs; its 16 entries are 17 - the tab count
}

// The game sets the icons of its own cells after this; our cells get the Game tab's pair (Switch port: no icon art of our own).
void hook_bar_icons(::Ctx* c, uint64_t, void*) {
    if (!g.bar_extended) return;
    const uint64_t bar = c->x[21];
    const uint64_t sp = guest::scratch(c, 0x100);   // Switch port: the class buffer and the calls' stack are in the scratch stack
    const uint64_t cls = sp + 0x10;
    for (uint32_t i = kGameTabs; i < static_cast<uint32_t>(g_tabs); ++i) {
        wr<uint16_t>(cls, 0);
        const uint64_t cell = call(c, g.base + kChildOf, bar + 0x48, kFirstCell + i, cls, 0, 0, sp);
        if (!cell || rd<uint16_t>(cls) != kCellClass) continue;
        call(c, g.base + kSetIcon, cell + 0x30, kOnSlot, kGameOn, 0, 0, sp);
        call(c, g.base + kSetIcon, cell + 0x30, kOffSlot, kGameOff, 0, 0, sp);
    }
}

// The title function is shared by every screen with a tab bar, and the creature list reuses the bar's address after Options closed:
// only the Options bar's own calls are ours. Each of them has just stored the tab at x19 + 0xac.
int hook_bar_title(::Ctx* c, uint64_t, void*) {
    const uint64_t ret = c->x[30] - g.base;
    if (!g.bar_extended || (ret != kBarTitleBuild && ret != kBarTitleChange && ret != kBarTitleChangeAlt)) return 0;
    const int tab = rd<int>(c->x[19] + 0xac);
    if (tab < kGameTabs || tab >= g_tabs) return 0;
    set_text(c, c->x[0], kTitleSlot, g_tab_list[tab].title);
    return 1;
}

int hook_value_names(::Ctx* c, uint64_t, void*) {
    int row = -1;
    const TabModel* m = shown(c->x[2] & 0xff, &row);
    if (!m) return 0;
    char buf[64];
    for (int i = 0; i < m->shape(row).choices; ++i) set_text(c, c->x[0], kFirstValueSlot + i, m->value_text(row, i, buf, sizeof buf));
    return 1;
}

// The pane behind slot `slot` of a layout handler (a widget's [+0x68]): the game's own walk (see 0xa7abe0). 0 if there is none.
uint64_t slot_pane(::Ctx* c, uint64_t handler, uint32_t slot) {
    const uint64_t source = handler ? rd<uint64_t>(handler + 8) : 0;
    const uint64_t layout = source ? call(c, g.base + kLayoutOf, source) : 0;
    if (!layout || rd<uint16_t>(layout + 0x92) <= slot) return 0;
    const uint32_t index = static_cast<uint32_t>(call(c, g.base + kPaneIndex, handler, slot));
    const uint32_t count = static_cast<uint32_t>(call(c, rd<uint64_t>(rd<uint64_t>(layout + 0x10) + 0x20), layout + 0x10));
    uint64_t node = index < count ? rd<uint64_t>(layout + 0x20) : 0;
    for (uint32_t i = 0; node && i < index; ++i) node = rd<uint64_t>(node + 8);
    return rd<uint64_t>(node ? node + 0x10 : layout + 0x28);
}

uint64_t text_pane(::Ctx* c, uint64_t widget, uint32_t slot) {
    const uint64_t pane = slot_pane(c, rd<uint64_t>(widget + 0x68), slot);
    return pane && rd<uint8_t>(pane + kPaneKind) == kTextPane ? pane : 0;
}

void set_slider_text(::Ctx* c, uint64_t widget, const TabModel& model, int row, int pos) {
    // The number pane is too narrow for the longer captions (item names, "Page 1 of 2").
    if (const uint64_t pane = text_pane(c, widget, kSliderSlot))
        if (rd<int16_t>(pane + kPaneWidth) < kSliderTextWidth) wr<int16_t>(pane + kPaneWidth, kSliderTextWidth);
    char buf[64];
    g_draw_ctx = c;
    const char* text = model.value_text(row, pos, buf, sizeof buf);
    g_draw_ctx = nullptr;
    set_text(c, widget, kSliderSlot, text);
}

void hook_row_drawn(::Ctx* c, uint64_t, void*) {
    int row = -1;
    const TabModel* m = shown(rd<uint8_t>(c->x[19] + kRowId), &row);
    if (!m) return;
    set_text(c, c->x[19], kLabelSlot, m->label(row));
}

void hook_slider_text(::Ctx* c, uint64_t, void*) {
    int row = -1;
    const TabModel* m = shown(rd<uint8_t>(c->x[19] + kRowId), &row);
    if (!m || m->shape(row).choices) return;
    set_slider_text(c, c->x[19], *m, row, static_cast<int>(c->x[20]));
}

bool fixed_description_call(uint64_t ret) {
    for (uint64_t r : kDescFixed)
        if (ret == r) return true;
    return false;
}

int hook_text_by_id(::Ctx* c, uint64_t, void*) {
    const uint32_t id = c->x[2] & 0xffff;
    int row = -1;
    if (fixed_description_call(c->x[30] - g.base)) {
        if (!shown(static_cast<uint32_t>(c->x[21] & 0xff), &row)) return 0;   // the game's own tabs keep their texts
    } else {
        if (id < kCustomText || id >= kCustomText + kDirtySlot) return 0;
        row = static_cast<int>(id - kCustomText);
    }
    const TabModel* m = g.active && row < row_count(g.tab) ? g_tab_list[g.tab].model : nullptr;
    if (!m) return 1;
    set_text(c, c->x[0], static_cast<uint32_t>(c->x[1]), m->desc(row));
    return 1;
}

void install(const FeatureInstall& in) {
    const uint64_t base = in.base;
    g.base = base;
    // The player may hide the tabs with mods and cheats (Key::HideModTabs). The mods themselves run on as they are set.
    const bool all = !settings::get_bool(settings::Key::HideModTabs);
    g_tabs = 0;
    const auto tab = [](const Tab& t) { g_tab_list[g_tabs++] = t; };
    tab({nullptr, 1, nullptr});   // Game
    tab({nullptr, 2, nullptr});   // Camera
    if (kScreenTab) tab({nullptr, 4, nullptr});   // Screen
    tab({nullptr, 3, nullptr});   // Sound
    if (all) tab({"Mods", 14, &mods_tab()});
    if (all) tab({"Cheats", 15, &cheats_tab()});   // the cheats and the item editor (was the Items tab's group)
    tab({"Time", 16, &time_tab()});
    // new mods and cheats sit in a Testing tab, behind its own switch, until reports show them bug free.
    if (all) tab({"Testing", 17, &testing_tab()});
    if (all && achievements::on()) tab({"Achievements", 18, &achievements_tab()});
    if (all && item_finder::on()) tab({"Item Finder", 19, &item_finder_tab()});
    if (all && checklist::on()) tab({"Checklist", 19, &checklist_tab()});
    if (all && missing::on()) tab({"What's Missing", 20, &missing_tab()});
    time_tab_base(base);
    in.hooks.add_entry(base + kOpen, &hook_open);
    in.hooks.add_entry(base + kOption, &hook_option);
    in.hooks.add_entry(base + kValueNames, &hook_value_names);
    in.hooks.add_inline(base + kRowDrawn, &hook_row_drawn);
    in.hooks.add_inline(base + kSliderText, &hook_slider_text);
    in.hooks.add_entry(base + kTextById, &hook_text_by_id);
    in.hooks.add_entry(base + kShownValue, &hook_shown_value);
    in.hooks.add_entry(base + kCommit, &hook_commit);
    in.hooks.add_entry(base + kStore, &hook_store);
    in.hooks.add_entry(base + kTabPrev, &hook_tab_prev);
    in.hooks.add_entry(base + kTabNext, &hook_tab_next);
    in.hooks.add_inline(base + kListCap, &hook_list_cap);
    in.hooks.add_inline(base + kBarList, &hook_bar_list);
    in.hooks.add_inline(base + kBarState, &hook_bar_state);
    in.hooks.add_inline(base + kBarIcons, &hook_bar_icons);
    in.hooks.add_entry(base + kBarTitle, &hook_bar_title);
    NXLOG_I(kTag, "the mods' tabs in the game's Settings screen (%d tabs%s)", g_tabs, all ? "" : ", Mods, Cheats and Testing hidden");
}

}  // namespace
}  // namespace options_detail

const Feature kOptionsFeature = {.name = "options", .install = &options_detail::install};

}  // namespace nxrt::games::pkp
