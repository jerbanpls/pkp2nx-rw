// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_options_items.cpp; changes marked "Switch port".
// In-game Options, the item editor's rows (pkp_options_model.h, pkp_item_edit.h), two models of one class:
//  * Stacks (the Cheats tab, under its Item editor switch): "Item" picks one of the bag's stacks, read when the screen opens; "New count"
//    is the count that stack gets when the screen commits (0 = "Keep" changes nothing).
//  * Add (the Testing tab, under its Testing features switch;: "add any item", in Testing until reports show it bug
//    free): "Item list" picks a page of item numbers, "Item" the item by name, "Add count" how many go into the bag when the screen
//    commits (0 = "None").
// A discard drops them like every other row. While the bag cannot be edited (the switch is off, Link Play, no save) a model holds one
// read-only row that says why. Switch port: fixed buffers (no heap); the bag is read and written with the hook's Ctx; a Bag is about
// 8 KB, so each is a static.
#include "ui/pkp_options_model.h"
#include "ui/pkp_item_edit.h"

#include <cstddef>

namespace nxrt::games::pkp::options_detail {
namespace {

constexpr size_t kLabelLen = 72;

// The stack's name without the game's markup tags (<...>), or "Item <id>", then " x<count>".
void build_label(const item_edit::Stack& s, char* out) {
    char* const end = out + kLabelLen;
    char* p = out;
    bool tag = false;
    for (const char* q = s.name; *q && p < end - 14; ++q) {
        if (*q == '<') tag = true;
        else if (*q == '>') tag = false;
        else if (!tag) *p++ = *q;
    }
    *p = 0;
    if (p == out) {
        p = put_str(p, end, "Item ");
        p = put_int(p, static_cast<size_t>(end - p), static_cast<int>(s.id));
    }
    p = put_str(p, end, " x");
    put_int(p, static_cast<size_t>(end - p), static_cast<int>(s.count));
}

// The add rows offer only real items: the ids with an item record and a name (item_edit::list_addable), read once
// when the add rows first open with the bag readable. In the developer's 3.0.0 game files about 3,900 of the 6,000 ids are; the others,
// which the Lite test showed as "(no name)" and add_item refused, are not offered. kPage of them per Item list position (a slider has at
// most 256 positions, so the list is paged).
constexpr int kPage = 100;
uint16_t g_add_ids[item_edit::kAddIdMax];
int g_add_n = 0;
int pages() { return g_add_n > 0 ? (g_add_n + kPage - 1) / kPage : 1; }
int page_len(int page) { const int left = g_add_n - page * kPage; return left < 0 ? 0 : left > kPage ? kPage : left; }
int add_id(int page, int pos) {   // 0: no item there
    const int k = page * kPage + pos;
    return page >= 0 && pos >= 0 && pos < kPage && k < g_add_n ? g_add_ids[k] : 0;
}
int at_least_1(int v) { return v < 1 ? 1 : v; }   // a slider needs two positions

// A name without the game's markup tags (<...>), at most max bytes, into out (0 ended). Returns the length.
size_t plain(const char* name, char* out, size_t max) {
    size_t n = 0;
    bool tag = false;
    for (const char* q = name; *q && n < max; ++q) {
        if (*q == '<') tag = true;
        else if (*q == '>') tag = false;
        else if (!tag) out[n++] = *q;
    }
    out[n] = 0;
    return n;
}

struct BagState {
    item_edit::Bag bag;                              // the bag when the screen opened (or the tab was shown)
    char labels[item_edit::kMaxStacks][kLabelLen];   // Stacks: the Item row's text per stack
};

class ItemsTab final : public TabModel {
public:
    enum class Mode : uint8_t { Stacks, Add };
    constexpr ItemsTab(Mode mode, BagState* st, bool (*on)()) : mode_(mode), st_(st), on_(on) {}

    int count() const override { return !ready() ? 1 : add() ? 3 : 2; }
    Shape shape(int i) const override {
        if (!ready()) return Shape{2, 0, 1, Use::ReadOnly};
        if (add()) {
            if (i == 0) return Shape{0, 0, at_least_1(pages() - 1), Use::Rows};
            if (i == 1) return Shape{0, 0, at_least_1(page_len(cur[0]) - 1), Use::Value};
            return Shape{0, 0, max_count(), Use::Value};
        }
        return i == 0 ? Shape{0, 0, max_item(), Use::Value} : Shape{0, 0, max_count(), Use::Value};
    }
    const char* label(int i) const override {
        if (!ready()) return add() ? "Add item" : "Bag";
        if (add()) return i == 0 ? "Item list" : i == 1 ? "Item to add" : "Add count";
        return i == 0 ? "Item" : "New count";
    }
    const char* desc(int i) const override {
        if (!ready()) return bag().why && bag().why[0] ? bag().why : "The item editor is not available now.";
        if (add()) {
            if (i == 0) return "Testing. Move left or right to pick a page of item numbers (the game's own order). Keep a backup of your save.";
            if (i == 1) return "Testing. Move left or right to choose the item to add, by name.";
            return "Testing. Move left or right to choose how many to add. They go into your bag when you leave Settings; None adds nothing.";
        }
        if (i == 0) return "Move left or right to choose a stack in your bag. The list is read when Settings opens.";
        return "Move left or right to set the stack's new count. It changes when you leave Settings; Keep changes nothing.";
    }
    const char* value_text(int i, int pos, char* out, size_t n) const override {
        if (!ready()) return "Unavailable";
        if (add()) {
            if (i == 0) {   // the item numbers the page holds
                const int len = page_len(pos);
                if (!len) return "-";
                char* e = put_str(out, out + n, "Items ");
                e = put_int(e, static_cast<size_t>(out + n - e), add_id(pos, 0));
                e = put_str(e, out + n, "-");
                put_int(e, static_cast<size_t>(out + n - e), add_id(pos, len - 1));
                return out;
            }
            if (i == 1) return add_name(add_id(cur[0], pos), out, n);
            if (pos == 0) return "None";
            put_int(out, n, pos);
            return out;
        }
        if (i == 0) return !bag().n ? "Bag is empty" : pos >= 0 && pos < static_cast<int>(bag().n) ? st_->labels[pos] : "";
        if (pos == 0) return "Keep";
        put_int(out, n, pos);
        return out;
    }
    int def(int) const override { return 0; }

    void open(::Ctx* c) override {
        st_->bag.n = 0;
        st_->bag.max_stack = 0;
        if (c) item_edit::read_bag(c, &st_->bag, on_());
        if (add() && c && st_->bag.max_stack && !g_add_n) g_add_n = static_cast<int>(item_edit::list_addable(c, g_add_ids, item_edit::kAddIdMax));
        if (add() && st_->bag.max_stack && !g_add_n) { st_->bag.max_stack = 0; st_->bag.why = "No items to add were found."; }
        if (!add())
            for (uint32_t i = 0; i < st_->bag.n; ++i) build_label(st_->bag.stacks[i], st_->labels[i]);
        for (int i = 0; i < kSlots; ++i) cur[i] = orig[i] = 0;
    }
    // Switch port: a switch takes effect only when the screen commits; switched on (on this tab or another), or the reason gone, the
    // bag is read as soon as its rows are shown (a row picked already is kept).
    void shown(::Ctx* c) override {
        if (!ready()) open(c);
    }
    void pick(int i, int pos) override {   // Add: the list row moved; the item row starts again
        if (!add() || i != 0 || !ready()) return;
        cur[0] = pos < 0 ? 0 : pos > pages() - 1 ? pages() - 1 : pos;   // a position past the last page (one page: hi is 1) stays on it
        cur[1] = 0;
    }
    void commit(::Ctx* c) override {
        if (!ready()) return;
        const int count_row = add() ? 2 : 1;
        if (cur[count_row] <= 0) return;
        if (add()) {
            const int id = add_id(cur[0], cur[1]);
            if (id >= 1) item_edit::add_item(c, static_cast<uint32_t>(id), static_cast<uint32_t>(cur[2]), on_());
            cur[2] = 0;   // the count row goes back to None (accept() copies it to orig); the list and item stay
            return;
        }
        if (cur[0] < 0 || cur[0] >= static_cast<int>(st_->bag.n)) return;
        item_edit::set_count(c, st_->bag.stacks[cur[0]], static_cast<uint32_t>(cur[1]));
        st_->bag.stacks[cur[0]].count = static_cast<uint32_t>(cur[1]);   // the label shows the new count when the tab is shown again
        build_label(st_->bag.stacks[cur[0]], st_->labels[cur[0]]);
        cur[1] = 0;                                  // the count row goes back to "Keep" (accept() copies it to orig)
    }

private:
    bool add() const { return mode_ == Mode::Add; }
    const item_edit::Bag& bag() const { return st_->bag; }
    bool ready() const { return st_->bag.max_stack > 0; }   // the bag can be edited now (it may hold no stacks: Add still works)
    int max_item() const { return bag().n > 1 ? static_cast<int>(bag().n) - 1 : 1; }   // a slider needs two positions
    int max_count() const { return bag().max_stack > 255 ? 255 : static_cast<int>(bag().max_stack); }

    // The item's name and number, and "recipe" for a recipe (it has the name of what it makes), for the Item row of an add page; the
    // game's lookups run on the hook's Ctx (g_draw_ctx).
    static const char* add_name(int id, char* out, size_t n) {
        if (id < 1 || id > static_cast<int>(item_edit::kAddIdMax)) return "-";
        static int last_id = -1;
        static char last[kLabelLen];
        if (id != last_id || !last[0]) {
            char raw[item_edit::kNameLen];
            raw[0] = 0;
            if (g_draw_ctx) item_edit::name_of(g_draw_ctx, static_cast<uint32_t>(id), raw, sizeof raw);
            else return "Item";
            char* e = last + plain(raw, last, 38);
            if (e == last) e = put_str(e, last + sizeof last, "(no name)");
            e = put_str(e, last + sizeof last, item_edit::is_recipe(g_draw_ctx, static_cast<uint32_t>(id)) ? " (recipe " : " (");
            e = put_int(e, static_cast<size_t>(last + sizeof last - e), id);
            put_str(e, last + sizeof last, ")");
            last_id = id;
        }
        size_t k = 0;
        for (; last[k] && k + 1 < n; ++k) out[k] = last[k];
        out[k] = 0;
        return out;
    }

    Mode mode_;
    BagState* st_;
    bool (*on_)();
};

BagState g_stacks_state, g_add_state;
constinit ItemsTab g_items(ItemsTab::Mode::Stacks, &g_stacks_state, &mods_item_editor_on);
constinit ItemsTab g_add_items(ItemsTab::Mode::Add, &g_add_state, &mods_testing_on);
TabModel& items_model() { return g_items; }
TabModel& add_items_model() { return g_add_items; }
constinit JoinTab g_cheats_tab(&cheat_rows_tab, &items_model, &mods_item_editor_on);
constinit JoinTab g_testing_tab(&testing_rows_tab, &add_items_model, &mods_testing_on, &testing_rows_last_page);

}  // namespace

TabModel& items_tab() { return g_items; }
TabModel& add_items_tab() { return g_add_items; }
TabModel& cheats_tab() { return g_cheats_tab; }
TabModel& testing_tab() { return g_testing_tab; }

}  // namespace nxrt::games::pkp::options_detail
