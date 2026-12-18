// SPDX-License-Identifier: GPL-3.0-or-later
// Ported to the Switch (Ounce2NX mod hooks) from upstream game-layer's ui/pkp_options_mods.cpp (the Mods tab idea); changes marked "Switch port".
// In-game Options, the Mods tab (pkp_options_model.h): the mod switches and values of core/pkp_settings.h as rows of the game's
// Settings screen. Switch port: this is a new model, not a copy: upstream game-layer's tab edits Modtopia mods; here every row is a settings::Key.
//
// The row source is the table kDefs below: settings rows in Key order (bool: Off / On; whole numbers: a choice of 2..4 values or a
// slider; jump_momentum_strength: a slider in steps of 25 %), then action rows (buttons). A row may have a shown() predicate. The tab has
// 13 slots; when more rows are shown than fit, the first row is a "Page" slider (Use::Rows) and each page holds 12 rows.
// Values live in vals[] (one per def, all pages); the slots hold the page on screen. Changes reach the settings only when the screen
// commits (settings::set_*; mods.ini is written by the background thread), a discard drops them.
//
// Cheats (src/mods/pkp_cheats.h): action rows shown while Key::Cheats is on. A button's action runs on the game thread inside the
// screen's store hook, with that hook's Ctx; the cheats refuse by themselves during Link Play and at the title.
#include "ui/pkp_options_model.h"

#include <cstring>

#include "core/pkp_settings.h"
#include "mods/pkp_cheats.h"

namespace nxrt::games::pkp::options_detail {
namespace {

using settings::Key;

enum class Kind : uint8_t { Bool, Int, Percent, Action };

struct Def {
    const char* label;
    Kind kind;
    Key key;                      // Key::Count for an action
    bool (*shown)();              // null: always
    void (*action)(::Ctx*);       // Kind::Action
    const char* note;             // an action's description (a setting's is its row's note)
};

bool cheats_on() { return settings::get_bool(Key::Cheats); }
void do_add_coins(::Ctx* c) { cheats::add_coins(c); }
void do_refill_pp(::Ctx* c) { cheats::refill_pp(c); }
void do_refill_bag(::Ctx* c) { cheats::refill_bag(c, 99); }
void do_water_area(::Ctx*) {   // 0 (the game's own), 25, 50, 75, 100, then back to 0
    const int a = cheats::water_area();
    cheats::set_water_area(a >= 100 ? 0 : a + 25);
}

constexpr Def kDefs[] = {
    {"Jump momentum", Kind::Bool, Key::JumpMomentum, nullptr, nullptr, nullptr},
    {"Jump momentum strength", Kind::Percent, Key::JumpMomentumStrength, nullptr, nullptr, nullptr},
    {"Camera aim", Kind::Bool, Key::CameraAim, nullptr, nullptr, nullptr},
    {"Camera aim reach", Kind::Int, Key::CameraAimReach, nullptr, nullptr, nullptr},
    {"Inventory sort", Kind::Bool, Key::InventorySort, nullptr, nullptr, nullptr},
    {"Inventory auto-sort", Kind::Bool, Key::InventoryAutosort, nullptr, nullptr, nullptr},
    {"Box tabs", Kind::Bool, Key::BoxTabs, nullptr, nullptr, nullptr},
    {"Box tab pages", Kind::Int, Key::BoxTabPages, nullptr, nullptr, nullptr},
    {"Big box tabs", Kind::Int, Key::BigBoxTabs, nullptr, nullptr, nullptr},
    {"Crafting search", Kind::Bool, Key::CraftSearch, nullptr, nullptr, nullptr},
    {"Item editor", Kind::Bool, Key::ItemEditor, nullptr, nullptr, nullptr},
    {"Save now", Kind::Bool, Key::SaveNow, nullptr, nullptr, nullptr},
    {"Crafting range", Kind::Bool, Key::CraftRange, nullptr, nullptr, nullptr},
    {"Cheats", Kind::Bool, Key::Cheats, nullptr, nullptr, nullptr},
    // Link Play: interact everywhere is locked on (2026-12-17); no row, so it cannot be turned off.
    {"Skip building time (Y-Y)", Kind::Bool, Key::SkipBuild, nullptr, nullptr, nullptr},
    // Actions
    // Switch port (owner, 2026-12-16): no Save action here; the pause menu's Y Save (the game's own popup) does it.
    {"Add 1,000 coins", Kind::Action, Key::Count, &cheats_on, &do_add_coins,
     "Press to add 1,000 Life Coins (up to the game's limit). Single player only."},
    {"Refill PP", Kind::Action, Key::Count, &cheats_on, &do_refill_pp,
     "Press to refill ability PP to the highest value seen since the game started. Single player only."},
    {"Fill bag stacks to 99", Kind::Action, Key::Count, &cheats_on, &do_refill_bag,
     "Press to raise every item stack in the bag to 99. Empty slots stay empty. Single player only."},
    {"Water Gun area: next size", Kind::Action, Key::Count, &cheats_on, &do_water_area,
     "Press to step the Water Gun's area: the game's own, 25, 50, 75, 100 cells, then back. Resets when the game restarts."},
};
constexpr int kDefCount = static_cast<int>(sizeof kDefs / sizeof kDefs[0]);
constexpr int kPerPage = kDirtySlot - 1;   // with a Page row
constexpr int kSlotOfPage = 0;
constexpr const char* kChoose[2] = {"Press", "Press"};
constexpr const char* kOffOn[2] = {"Off", "On"};

const settings::Row& srow(const Def& d) { return settings::row(d.key); }
int ilo(const Def& d) { return static_cast<int>(srow(d).lo); }
int ihi(const Def& d) { return static_cast<int>(srow(d).hi); }
// Percent: positions 0..4 of 0.25.
constexpr double kPctUnit = 0.25;
int pct_hi(const Def& d) { return static_cast<int>((srow(d).hi - srow(d).lo) / kPctUnit + 0.5); }

int position_of(const Def& d, double v) {
    switch (d.kind) {
        case Kind::Bool: return v != 0.0 ? 1 : 0;
        case Kind::Int: { const int p = static_cast<int>(v + (v < 0 ? -0.5 : 0.5)) - ilo(d); return p < 0 ? 0 : p > ihi(d) - ilo(d) ? ihi(d) - ilo(d) : p; }
        case Kind::Percent: { const int p = static_cast<int>((v - srow(d).lo) / kPctUnit + 0.5); return p < 0 ? 0 : p > pct_hi(d) ? pct_hi(d) : p; }
        case Kind::Action: break;
    }
    return 0;
}

class ModsTab final : public TabModel {
public:
    constexpr ModsTab() = default;

    int count() const override { return n_; }
    Shape shape(int i) const override {
        if (slot_def_[i] < 0) return Shape{0, 0, pages_ - 1, Use::Rows};
        const Def& d = kDefs[slot_def_[i]];
        switch (d.kind) {
            case Kind::Bool: return Shape{2, 0, 1, Use::Value};
            case Kind::Int: {
                const int n = ihi(d) - ilo(d) + 1;
                return n <= 4 ? Shape{static_cast<uint8_t>(n), 0, n - 1, Use::Value} : Shape{0, 0, n - 1 > 255 ? 255 : n - 1, Use::Value};
            }
            case Kind::Percent: return Shape{0, 0, pct_hi(d), Use::Value};
            case Kind::Action: return Shape{2, 0, 1, Use::Press};
        }
        return Shape{};
    }
    const char* label(int i) const override { return slot_def_[i] < 0 ? "Page" : kDefs[slot_def_[i]].label; }
    const char* desc(int i) const override {
        if (slot_def_[i] < 0) return "Which page of the mods' rows is shown. Changes on every page are kept until you leave this screen.";
        const Def& d = kDefs[slot_def_[i]];
        return d.kind == Kind::Action ? d.note : srow(d).note;
    }
    const char* value_text(int i, int pos, char* out, size_t n) const override {
        if (slot_def_[i] < 0) {
            char* e = put_str(out, out + n, "Page ");
            e = put_int(e, static_cast<size_t>(out + n - e), pos + 1);
            e = put_str(e, out + n, " of ");
            put_int(e, static_cast<size_t>(out + n - e), pages_);
            return out;
        }
        const Def& d = kDefs[slot_def_[i]];
        switch (d.kind) {
            case Kind::Bool: return kOffOn[pos ? 1 : 0];
            case Kind::Int: put_int(out, n, ilo(d) + pos); return out;
            case Kind::Percent: { char* e = put_int(out, n, pos * 25); put_str(e, out + n, "%"); return out; }
            case Kind::Action: return kChoose[0];
        }
        return "";
    }
    int def(int i) const override {
        if (slot_def_[i] < 0) return 0;
        const Def& d = kDefs[slot_def_[i]];
        return d.kind == Kind::Action ? 0 : position_of(d, srow(d).def);
    }

    void open(::Ctx*) override {
        for (int d = 0; d < kDefCount; ++d) vals_[d] = orig_v_[d] = current(d);
        page_ = 0;
        layout();
    }
    void commit(::Ctx*) override {
        store();
        for (int d = 0; d < kDefCount; ++d) {
            if (kDefs[d].kind == Kind::Action || vals_[d] == orig_v_[d]) continue;
            apply(kDefs[d], vals_[d]);
        }
    }
    void accept() override {
        for (int d = 0; d < kDefCount; ++d) orig_v_[d] = vals_[d];
        for (int i = 0; i < kSlots; ++i) orig[i] = cur[i];
    }
    void revert() override {
        for (int d = 0; d < kDefCount; ++d) vals_[d] = orig_v_[d];
        load();
    }
    void store() override {   // the slots' values into vals_
        for (int i = 0; i < n_; ++i)
            if (slot_def_[i] >= 0) vals_[slot_def_[i]] = cur[i];
    }
    void press(::Ctx* c, int i, int) override {
        cur[i] = orig[i] = 0;
        if (slot_def_[i] >= 0 && kDefs[slot_def_[i]].action) kDefs[slot_def_[i]].action(c);
    }
    void pick(int i, int pos) override {   // the Page row moved (the screen has stored the slots: store() ran)
        if (slot_def_[i] >= 0) return;
        page_ = pos < 0 ? 0 : pos >= pages_ ? pages_ - 1 : pos;
        layout();
    }
    bool hidden_changes() const override {   // rows not on the page on screen
        for (int d = 0; d < kDefCount; ++d) {
            bool on_screen = false;
            for (int i = 0; i < n_; ++i) on_screen = on_screen || slot_def_[i] == d;
            if (!on_screen && kDefs[d].kind != Kind::Action && vals_[d] != orig_v_[d]) return true;
        }
        return false;
    }
    bool changed() const override {
        for (int d = 0; d < kDefCount; ++d)
            if (kDefs[d].kind != Kind::Action && vals_[d] != orig_v_[d]) return true;
        return false;
    }
    // Switch port: a switch as the screen shows it (the slots on screen first, then vals_), so another tab can follow it before commit.
    bool pending_bool(settings::Key key) const {
        for (int d = 0; d < kDefCount; ++d) {
            if (kDefs[d].kind != Kind::Bool || kDefs[d].key != key) continue;
            for (int i = 0; i < n_; ++i)
                if (slot_def_[i] == d) return cur[i] != 0;
            return vals_[d] != 0;
        }
        return settings::get_bool(key);
    }

private:
    static int current(int d) {
        const Def& def = kDefs[d];
        return def.kind == Kind::Action ? 0 : position_of(def, settings::get_double(def.key));
    }
    static void apply(const Def& d, int pos) {
        switch (d.kind) {
            case Kind::Bool: settings::set_bool(d.key, pos != 0); break;
            case Kind::Int: settings::set_int(d.key, ilo(d) + pos); break;
            case Kind::Percent: settings::set_double(d.key, srow(d).lo + pos * kPctUnit); break;
            case Kind::Action: break;
        }
    }
    // The rows shown now, in def order, split into pages; the slots of the current page, loaded from vals_.
    void layout() {
        int vis[kDefCount], nv = 0;
        for (int d = 0; d < kDefCount; ++d)
            if (!kDefs[d].shown || kDefs[d].shown()) vis[nv++] = d;
        const bool paged = nv > kDirtySlot;
        pages_ = paged ? (nv + kPerPage - 1) / kPerPage : 1;
        if (page_ >= pages_) page_ = pages_ - 1;
        n_ = 0;
        if (paged) slot_def_[n_++] = -1;
        const int first = paged ? page_ * kPerPage : 0, last = paged ? first + kPerPage : nv;
        for (int k = first; k < last && k < nv; ++k) slot_def_[n_++] = vis[k];
        for (int i = n_; i < kSlots; ++i) slot_def_[i] = -2;
        load();
    }
    void load() {
        for (int i = 0; i < kSlots; ++i) {
            if (i >= n_) { cur[i] = orig[i] = 0; continue; }
            if (slot_def_[i] < 0) { cur[i] = orig[i] = page_; continue; }
            cur[i] = vals_[slot_def_[i]];
            orig[i] = orig_v_[slot_def_[i]];
        }
    }

    int vals_[kDefCount] = {}, orig_v_[kDefCount] = {};
    int slot_def_[kSlots] = {-2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2, -2};   // def of a slot; -1 the Page row
    int n_ = 0, pages_ = 1, page_ = 0;
};

constinit ModsTab g_mods;

}  // namespace

TabModel& mods_tab() { return g_mods; }

bool mods_item_editor_on() { return g_mods.pending_bool(settings::Key::ItemEditor); }

}  // namespace nxrt::games::pkp::options_detail
