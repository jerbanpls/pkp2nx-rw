// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_options_items.cpp; changes marked "Switch port".
// In-game Options, the Items tab (pkp_options_model.h): the item editor's screen (pkp_item_edit.h, item_editor in mods.ini).
// "Item list" is Bag stacks or a page of item numbers to add (below). In Bag stacks, "Item" picks one of the bag's stacks, read when the
// screen opens; "New count" is the count that stack gets when the screen commits (0 = "Keep" changes nothing). A discard drops it like every other row. While the bag cannot be edited (the mod is off, Link Play, no
// save) the tab holds one read-only row that says why. Switch port: fixed buffers (no heap); the bag is read and written with the
// hook's Ctx; the Bag is about 8 KB, so it is a static.
#include "ui/pkp_options_model.h"
#include "ui/pkp_item_edit.h"

#include <cstddef>

namespace nxrt::games::pkp::options_detail {
namespace {

constexpr size_t kLabelLen = 72;

item_edit::Bag g_bag;                              // the bag when the screen opened
char g_labels[item_edit::kMaxStacks][kLabelLen];   // the Item row's text per stack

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

bool ready() { return g_bag.max_stack > 0; }   // the bag can be edited now (it may hold no stacks: Add item still works)
int max_item() { return g_bag.n > 1 ? static_cast<int>(g_bag.n) - 1 : 1; }   // a slider needs two positions
int max_count() { return g_bag.max_stack > 255 ? 255 : static_cast<int>(g_bag.max_stack); }

// Owner, 2026-12-20: "add any item". Row 0 is the list: position 0 "Bag stacks" (the stack editor: row 1 picks a stack, row 2 its new
// count), position p >= 1 a page of kPage item numbers (row 1 picks the item by name, row 2 how many to add). A slider has at most 256
// positions, so the numbers are paged. Three rows in every mode, so the Cheats tab (11 rows) still fits.
constexpr int kPage = 100;
int pages() { return static_cast<int>((item_edit::kAddIdMax + kPage - 1) / kPage); }
int add_id(int page, int pos) { return (page - 1) * kPage + pos; }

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

class ItemsTab final : public TabModel {
public:
    constexpr ItemsTab() = default;

    int count() const override { return ready() ? 3 : 1; }
    Shape shape(int i) const override {
        if (!ready()) return Shape{2, 0, 1, Use::ReadOnly};
        if (i == 0) return Shape{0, 0, pages(), Use::Rows};
        if (i == 1) return Shape{0, 0, cur[0] ? kPage - 1 : max_item(), Use::Value};
        return Shape{0, 0, max_count(), Use::Value};
    }
    const char* label(int i) const override {
        if (!ready()) return "Bag";
        return i == 0 ? "Item list" : i == 1 ? "Item" : cur[0] ? "Add count" : "New count";
    }
    const char* desc(int i) const override {
        if (!ready()) return g_bag.why && g_bag.why[0] ? g_bag.why : "The item editor is not available now.";
        if (i == 0)
            return "Move left or right: Bag stacks changes a stack's count; a page of item numbers adds an item to your bag. "
                   "Keep a backup of your save.";
        if (i == 1)
            return cur[0] ? "Move left or right to choose the item to add, by name. Numbers follow the game's own order."
                          : "Move left or right to choose a stack in your bag. The list is read when Settings opens.";
        return cur[0] ? "Move left or right for how many to add. They go into your bag when you leave Settings; None adds nothing."
                      : "Move left or right to set the stack's new count. It changes when you leave Settings; Keep changes nothing.";
    }
    const char* value_text(int i, int pos, char* out, size_t n) const override {
        if (!ready()) return "Unavailable";
        if (i == 0) {
            if (pos <= 0) return "Bag stacks";
            char* e = put_str(out, out + n, "Add: items ");
            e = put_int(e, static_cast<size_t>(out + n - e), add_id(pos, 0) < 1 ? 1 : add_id(pos, 0));
            e = put_str(e, out + n, "-");
            put_int(e, static_cast<size_t>(out + n - e), add_id(pos, kPage - 1));
            return out;
        }
        if (i == 1) {
            if (!cur[0]) return !g_bag.n ? "Bag is empty" : pos >= 0 && pos < static_cast<int>(g_bag.n) ? g_labels[pos] : "";
            return add_name(add_id(cur[0], pos), out, n);
        }
        if (pos == 0) return cur[0] ? "None" : "Keep";
        put_int(out, n, pos);
        return out;
    }
    int def(int) const override { return 0; }

    void open(::Ctx* c) override {
        g_bag.n = 0;
        g_bag.max_stack = 0;
        if (c) item_edit::read_bag(c, &g_bag, mods_item_editor_on());
        for (uint32_t i = 0; i < g_bag.n; ++i) build_label(g_bag.stacks[i], g_labels[i]);
        for (int i = 0; i < kSlots; ++i) cur[i] = orig[i] = 0;
    }
    // Switch port: the Mods tab's switch takes effect only when the screen commits; Item editor switched on there, or the reason gone,
    // shows the bag as soon as the player moves to this tab (a stack picked already is kept).
    void shown(::Ctx* c) override {
        if (!ready()) open(c);
    }
    void pick(int i, int pos) override {   // the list row moved: the other two start again
        if (i != 0 || !ready()) return;
        cur[0] = pos < 0 ? 0 : pos > pages() ? pages() : pos;
        cur[1] = cur[2] = 0;
    }
    void commit(::Ctx* c) override {
        if (!ready() || cur[2] <= 0) return;
        if (cur[0] > 0) {   // add an item
            const int id = add_id(cur[0], cur[1]);
            if (id >= 1 && item_edit::add_item(c, static_cast<uint32_t>(id), static_cast<uint32_t>(cur[2]))) {
                const int list = cur[0], item = cur[1];
                open(c);   // the bag again: the stacks list has the new stack
                cur[0] = orig[0] = list;
                cur[1] = orig[1] = item;
            }
            cur[2] = 0;   // the count row goes back to None (accept() copies it to orig)
            return;
        }
        if (cur[1] < 0 || cur[1] >= static_cast<int>(g_bag.n)) return;
        item_edit::set_count(c, g_bag.stacks[cur[1]], static_cast<uint32_t>(cur[2]));
        g_bag.stacks[cur[1]].count = static_cast<uint32_t>(cur[2]);   // the label shows the new count when the tab is shown again
        build_label(g_bag.stacks[cur[1]], g_labels[cur[1]]);
        cur[2] = 0;                                  // the count row goes back to "Keep" (accept() copies it to orig)
    }

private:
    // The item's name and number, for the Item row of an add page; the game's name lookup runs on the hook's Ctx (g_draw_ctx).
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
            e = put_str(e, last + sizeof last, " (");
            e = put_int(e, static_cast<size_t>(last + sizeof last - e), id);
            put_str(e, last + sizeof last, ")");
            last_id = id;
        }
        size_t k = 0;
        for (; last[k] && k + 1 < n; ++k) out[k] = last[k];
        out[k] = 0;
        return out;
    }
};

constinit ItemsTab g_items;
TabModel& items_model() { return g_items; }
constinit JoinTab g_cheats_tab(&cheat_rows_tab, &items_model, &mods_item_editor_on);

}  // namespace

TabModel& items_tab() { return g_items; }
TabModel& cheats_tab() { return g_cheats_tab; }

}  // namespace nxrt::games::pkp::options_detail
