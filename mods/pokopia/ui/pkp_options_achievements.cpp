// SPDX-License-Identifier: GPL-3.0-or-later
// In-game Options, the Achievements tab (pkp_options_model.h): the play time and the goals (pkp_achievements.h), a page at a time. Every row
// but the page is read-only: its state on the left, nothing on the right (as the Time tab's Game clock).
#include "ui/pkp_achievements.h"
#include "ui/pkp_options_model.h"

namespace nxrt::games::pkp::options_detail {
namespace {

using achievements::State;
constexpr int kFirst = 2;                      // after Page and Play Time
constexpr int kPerPage = kMaxRows - kFirst;

class AchievementsTab final : public TabModel {
public:
    constexpr AchievementsTab() = default;

    int count() const override {
        const int left = achievements::count() - page_ * kPerPage;
        return kFirst + (left < kPerPage ? left : kPerPage);
    }
    Shape shape(int i) const override { return i == 0 ? Shape{0, 0, pages() - 1, Use::Rows} : Shape{2, 0, 1, Use::ReadOnly}; }
    const char* label(int i) const override { return i == 0 ? "Page" : i == 1 ? "Play Time" : achievements::goal(goal_of(i)).title; }
    const char* desc(int i) const override {
        static char note[160];
        char* const end = note + sizeof note;
        if (i == 1) return "How long this save has been played, as the game counts it.";
        if (i == 0) {
            int earned = 0;
            for (int k = 0; k < achievements::count(); ++k) earned += achievements::state(k) == State::Earned;
            char* e = put_int(note, sizeof note, earned);
            e = put_str(e, end, " of ");
            e = put_int(e, static_cast<size_t>(end - e), achievements::count());
            put_str(e, end, " earned. Goals wait while a cheat is on. Move left or right to see the other pages.");
            return note;
        }
        const char* const text = achievements::goal(goal_of(i)).text;
        if (achievements::state(goal_of(i)) != State::NotCounted) return text;
        put_str(put_str(note, end, text), end, " A cheat reached this one, so it does not count for this save.");
        return note;
    }
    const char* value_text(int i, int pos, char* out, size_t n) const override {
        char* const end = out + n;
        if (i == 0) {
            char* e = put_int(put_str(out, end, "Page "), 12, pos + 1);
            put_int(put_str(e, end, " of "), 12, pages());
            return out;
        }
        if (pos) return "";
        if (i == 1) {
            uint32_t s = 0;
            if (!achievements::play_time(&s)) return "Not in Your World";
            char* e = put_int(out, n, static_cast<int>(s / 3600));
            e = put_str(e, end, " h ");
            put_str(put_int(e, static_cast<size_t>(end - e), static_cast<int>(s / 60 % 60)), end, " min");
            return out;
        }
        const int g = goal_of(i);
        if (achievements::state(g) == State::Earned) return "Earned";
        if (achievements::state(g) == State::NotCounted) return "Not Counted";
        char* e = put_str(put_int(out, n, static_cast<int>(achievements::progress(g))), end, " of ");
        put_int(e, static_cast<size_t>(end - e), static_cast<int>(achievements::goal(g).target));
        return out;
    }
    int def(int) const override { return 0; }

    void open(::Ctx*) override { pick(0, 0); }
    void commit(::Ctx*) override {}
    void pick(int, int pos) override {
        page_ = pos < 0 ? 0 : pos >= pages() ? pages() - 1 : pos;
        cur[0] = orig[0] = page_;
    }

private:
    static int pages() { return (achievements::count() + kPerPage - 1) / kPerPage; }
    int goal_of(int row) const { return page_ * kPerPage + row - kFirst; }

    int page_ = 0;
};

constinit AchievementsTab g_achievements;

}  // namespace

TabModel& achievements_tab() { return g_achievements; }

}  // namespace nxrt::games::pkp::options_detail
