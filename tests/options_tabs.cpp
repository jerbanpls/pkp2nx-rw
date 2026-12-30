// The mods' tabs in the game's Settings screen (pkp_options.cpp) beside the game's own: the option ids each side owns, and that a change
// on one tab is still seen from every other tab. Includes the source to reach its state; the models and the game are faked. Build with
// -std=c++20 -Iinclude -Imods/pokopia; prints "options tabs passed".
#include "ui/pkp_options.cpp"

#include <cassert>
#include <cstdio>
#include <vector>

namespace nxrt {
const O2nModHost* g_host;
uint32_t hook_add_entry(uint64_t, SiteHookFn, void*) { return 0; }
uint32_t hook_add_inline(uint64_t, InlineHookFn, void*) { return 0; }
namespace games::pkp::guest {
uint64_t scratch_top() { return 0; }
}
}
extern "C" void pkp_native_call(Ctx* c, uint64_t, uint64_t) { c->x[0] = 0; }

namespace nxrt::games::pkp::options_detail {
namespace {
struct FakeTab final : TabModel {
    int rows;
    explicit FakeTab(int n) : rows(n) {}
    int count() const override { return rows; }
    Shape shape(int) const override { return Shape{0, 0, 9, Use::Value}; }
    const char* label(int) const override { return "row"; }
    const char* desc(int) const override { return "note"; }
    const char* value_text(int, int, char*, size_t) const override { return "value"; }
    int def(int) const override { return 0; }
    void open(::Ctx*) override {}
    void commit(::Ctx*) override {}
};
FakeTab full{kMaxRows}, small{3};
}  // namespace
TabModel& mods_tab() { return full; }
TabModel& cheats_tab() { return small; }
TabModel& time_tab() { return small; }
TabModel& testing_tab() { return small; }
TabModel& achievements_tab() { return small; }
TabModel& item_finder_tab() { return small; }
TabModel& checklist_tab() { return small; }
TabModel& missing_tab() { return small; }
void time_tab_base(uint64_t) {}

struct Element { uint32_t id; int now, before; };

// What the game's own look for changes does (3.0.0 0x1125100): any value that differs from its original one.
static bool game_sees_change(const std::vector<Element>& v) {
    for (const Element& e : v)
        if (e.now != e.before) return true;
    return false;
}

static int run() {
    g_tabs = 0;
    g_tab_list[g_tabs++] = {nullptr, 4, nullptr};   // a tab of the game's
    g_tab_list[g_tabs++] = {"Full", 14, &full};
    g_tab_list[g_tabs++] = {"Small", 15, &small};
    // The game's vector: every option id but the ones it leaves out (0x2a and 0x2b here).
    std::vector<Element> v;
    for (uint32_t id = kFirstId; id < kFirstId + kSlots; ++id)
        if (id != 0x2a && id != 0x2b) v.push_back({id, 0, 0});
    const auto at = [&](uint32_t id) -> Element& {
        for (Element& e : v) if (e.id == id) return e;
        assert(!"no such id");
        return v[0];
    };
    std::vector<uint8_t> child(0x400);
    const uint64_t ptr = reinterpret_cast<uint64_t>(v.data()), n = v.size();
    std::memcpy(child.data() + kVecPtr, &ptr, 8);
    std::memcpy(child.data() + kVecCount, &n, 8);
    g.child = reinterpret_cast<uint64_t>(child.data());
    g.active = true;

    // Handy bag, Graphics and Lighting are the game's: never a row, never written, whatever tab shows.
    for (uint32_t id : {0x26u, 0x27u, 0x28u}) {
        assert(row_slot(id) == -1 && game_slot(static_cast<int>(id - kFirstId)));
        at(id) = {id, 7, 7};
    }
    std::vector<uint8_t> recs(kSlots * 24);
    for (int s = 0; s < kSlots; ++s) g.rec[s] = game_slot(s) ? nullptr : recs.data() + s * 24;
    small.cur[1] = 5;                                // an unsaved change on the small tab
    for (g.tab = 0; g.tab < g_tabs; ++g.tab) {
        write_records(g.tab);
        store_to_vector();
        for (uint32_t id : {0x26u, 0x27u, 0x28u}) assert(at(id).now == 7 && at(id).before == 7);
        assert(game_sees_change(v));                 // from the game's tab and the full one too
        vector_to_store();
        for (int i = 0; i < kMaxRows; ++i) assert(full.cur[i] == 0);   // the signal is not a value
        // Before a commit or a discard the signal is gone: the game copies the original values into the rows.
        store_to_vector(false);
        for (const Element& e : v) assert(e.before >= 0);
    }
    small.cur[1] = 0;
    for (g.tab = 0; g.tab < g_tabs; ++g.tab) {
        store_to_vector();
        assert(!game_sees_change(v));                // nothing changed: leaving asks nothing
    }
    // Every row of a full tab has a slot of its own.
    bool used[kSlots] = {};
    for (int r = 0; r < kMaxRows; ++r) {
        const int s = slot_of_row(r);
        assert(s >= 0 && !used[s] && !screen_slot(s) && row_of_slot(s) == r);
        used[s] = true;
    }
    std::puts("options tabs passed");
    return 0;
}
}  // namespace nxrt::games::pkp::options_detail

int main() { return nxrt::games::pkp::options_detail::run(); }
