// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_options_items.cpp; changes marked "Switch port".
// In-game Options, the Items tab (pkp_options_model.h): the item editor's screen (pkp_item_edit.h, item_editor in mods.ini).
// "Item" picks one of the bag's stacks, read when the screen opens; "New count" is the count that stack gets when the screen commits
// (0 = "Keep" changes nothing). A discard drops it like every other row. While the bag cannot be edited (the mod is off, Link Play, no
// save) the tab holds one read-only row that says why. Switch port: fixed buffers (no heap); the bag is read and written with the
// hook's Ctx; the Bag is about 8 KB, so it is a static.
#include "ui/pkp_options_model.h"
#include "ui/pkp_item_edit.h"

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

bool ready() { return g_bag.n > 0; }
int max_item() { return g_bag.n > 1 ? static_cast<int>(g_bag.n) - 1 : 1; }   // a slider needs two positions
int max_count() { return g_bag.max_stack > 255 ? 255 : static_cast<int>(g_bag.max_stack); }

class ItemsTab final : public TabModel {
public:
    constexpr ItemsTab() = default;

    int count() const override { return ready() ? 2 : 1; }
    Shape shape(int i) const override {
        if (!ready()) return Shape{2, 0, 1, Use::ReadOnly};
        return i == 0 ? Shape{0, 0, max_item(), Use::Value} : Shape{0, 0, max_count(), Use::Value};
    }
    const char* label(int i) const override { return !ready() ? "Bag" : i == 0 ? "Item" : "New count"; }
    const char* desc(int i) const override {
        if (!ready()) return g_bag.why && g_bag.why[0] ? g_bag.why : "The item editor is not available now.";
        return i == 0 ? "Move left or right to choose a stack in your bag. The list is read when Settings opens."
                      : "Move left or right to set the stack's new count. It changes when you leave Settings; Keep changes nothing. "
                        "Keep a backup of your save.";
    }
    const char* value_text(int i, int pos, char* out, size_t n) const override {
        if (!ready()) return "Unavailable";
        if (i == 0) return pos >= 0 && pos < static_cast<int>(g_bag.n) ? g_labels[pos] : "";
        if (pos == 0) return "Keep";
        put_int(out, n, pos);
        return out;
    }
    int def(int) const override { return 0; }

    void open(::Ctx* c) override {
        g_bag.n = 0;
        if (c) item_edit::read_bag(c, &g_bag, mods_item_editor_on());
        for (uint32_t i = 0; i < g_bag.n; ++i) build_label(g_bag.stacks[i], g_labels[i]);
        for (int i = 0; i < kSlots; ++i) cur[i] = orig[i] = 0;
    }
    // Switch port: the Mods tab's switch takes effect only when the screen commits; Item editor switched on there, or the reason gone,
    // shows the bag as soon as the player moves to this tab (a stack picked already is kept).
    void shown(::Ctx* c) override {
        if (!ready()) open(c);
    }
    void commit(::Ctx* c) override {
        if (!ready() || cur[1] == 0 || cur[0] < 0 || cur[0] >= static_cast<int>(g_bag.n)) return;
        item_edit::set_count(c, g_bag.stacks[cur[0]], static_cast<uint32_t>(cur[1]));
        g_bag.stacks[cur[0]].count = static_cast<uint32_t>(cur[1]);   // the label shows the new count when the tab is shown again
        build_label(g_bag.stacks[cur[0]], g_labels[cur[0]]);
        cur[1] = 0;                                  // the count row goes back to "Keep" (accept() copies it to orig)
    }
};

constinit ItemsTab g_items;
TabModel& items_model() { return g_items; }
constinit JoinTab g_cheats_tab(&cheat_rows_tab, &items_model, &mods_item_editor_on);

}  // namespace

TabModel& items_tab() { return g_items; }
TabModel& cheats_tab() { return g_cheats_tab; }

}  // namespace nxrt::games::pkp::options_detail
