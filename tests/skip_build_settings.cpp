// Exercise the real Mods tab and mods.ini with a new empty test directory.
// Build with -std=c++20 -Iinclude -Imods/pokopia and the two sources
// mods/pokopia/{pkp_settings.cpp,ui/pkp_options_mods.cpp}.
#include "core/pkp_settings.h"
#include "mods/pkp_cheats.h"
#include "nxrt/host.h"
#include "ui/pkp_options_model.h"
#include <cassert>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace nxrt {
const O2nModHost* g_host = nullptr;
}
namespace nxrt::games::pkp::cheats {
bool add_coins(Ctx*) { return false; }
bool refill_pp(Ctx*) { return false; }
bool refill_bag(Ctx*, int) { return false; }
int water_area() { return 0; }
void set_water_area(int) {}
}

int main(int argc, char** argv) {
    using namespace nxrt::games::pkp;
    using settings::Key;
    if (argc != 2 || !std::filesystem::create_directory(argv[1])) return 2;
    settings::load(argv[1]);
    assert(!settings::get_bool(Key::SkipBuild));
    std::ofstream(std::filesystem::path(argv[1]) / "mods.ini") << "craft_range = on\n";
    settings::load(argv[1]);
    assert(settings::get_bool(Key::CraftRange) && !settings::get_bool(Key::SkipBuild));
    const auto& row = settings::row(Key::SkipBuild);
    assert(row.opt_in && !std::strcmp(row.name, "skip_build"));
    auto& tab = options_detail::mods_tab();
    for (int value : {1, 0}) {
        tab.open(nullptr);
        if (!std::strcmp(tab.label(0), "Page")) tab.pick(0, tab.shape(0).hi);   // the last page
        int i = 0;
        while (i < tab.count() && std::strcmp(tab.label(i), "Skip building time (Y-Y)")) ++i;
        assert(i < tab.count() && tab.shape(i).choices == 2 && tab.def(i) == 0);
        assert(std::strstr(tab.desc(i), "Buggy") && std::strstr(tab.desc(i), "crash"));
        tab.cur[i] = value;
        tab.revert();
        assert(tab.cur[i] != value);
        tab.cur[i] = value;
        tab.commit(nullptr);
        tab.accept();
        assert(settings::get_bool(Key::SkipBuild) == value);
        assert(settings::save());
        settings::load(argv[1]);
        assert(settings::get_bool(Key::SkipBuild) == value && settings::get_bool(Key::CraftRange));
    }

    // 2026-12-18 menu pass: a switch other rows need shows or hides them at once; action rows say Left / Right, then their result.
    auto find = [&](const char* label) {   // turns to the page that holds it (the Page row, when there is one, is row 0)
        const bool paged = !std::strcmp(tab.label(0), "Page");
        const int pages = paged ? tab.shape(0).hi + 1 : 1;
        for (int p = 0; p < pages; ++p) {
            if (paged) { tab.store(); tab.pick(0, p); }
            for (int k = 0; k < tab.count(); ++k)
                if (!std::strcmp(tab.label(k), label)) return k;
        }
        return -1;
    };
    auto value = [&](int k) {
        static char b[64];
        return std::string(tab.value_text(k, tab.cur[k], b, sizeof b));
    };
    tab.open(nullptr);
    assert(find("Box tab pages") < 0 && find("Cheat: Add 1,000 coins") < 0);          // Box tabs and Cheats are off by default
    assert(find("Jump momentum strength") >= 0);                              // Jump momentum is on by default
    const int box = find("Box tabs"), cheat = find("Cheats");
    assert(tab.shape(box).use == options_detail::Use::Rows && tab.shape(cheat).use == options_detail::Use::Rows);
    tab.cur[box] = 1;
    tab.store();
    tab.pick(box, 1);
    assert(find("Box tab pages") >= 0 && find("Big box tabs") >= 0 && tab.changed());
    int c = find("Cheats");
    tab.cur[c] = 1;
    tab.store();
    tab.pick(c, 1);
    {   // the cursor stays on the switch, on or off, for every parent switch: pick_keep() (what the screen uses) names its new row
        const char* parents[] = {"Cheats", "Box tabs", "Jump momentum", "Camera aim"};
        for (const char* name : parents)
            for (int v : {0, 1, 0, 1}) {
                const int at = find(name);
                assert(at >= 0);
                tab.cur[at] = v;
                tab.store();
                const int after = options_detail::pick_keep(tab, at, v);
                assert(after >= 0 && !std::strcmp(tab.label(after), name));
            }
        // Cheats on adds rows past the 13 slots: a Page row appears at the top and the old index no longer names Cheats.
        tab.revert();
        tab.open(nullptr);
        int at = find("Cheats");
        tab.cur[at] = 1;
        tab.store();
        const int after = options_detail::pick_keep(tab, at, 1);
        assert(after >= 0 && !std::strcmp(tab.label(after), "Cheats"));
        assert(after != at);   // an index kept across the rebuild would have been wrong
        c = find("Cheats");
        tab.cur[c] = 1; tab.store(); tab.pick(c, 1);
    }
    const int water = find("Cheat: Water Gun area"), coins = find("Cheat: Add 1,000 coins");   // same page
    assert(coins >= 0 && water >= 0 && tab.shape(coins).use == options_detail::Use::Press);
    assert(value(coins) == "Left / Right" && value(water) == "Game's own");
    assert(std::strstr(tab.desc(coins), "Left or right"));
    tab.press(nullptr, coins, 1);
    assert(value(coins) == "No change");                                     // the fake cheat changes nothing
    {   // every cheat action row has a label and a note of its own, and the Cheats note explains them
        int shown_actions = 0;
        for (int p = 0; p < (std::strcmp(tab.label(0), "Page") ? 1 : tab.shape(0).hi + 1); ++p) {
            if (!std::strcmp(tab.label(0), "Page")) { tab.store(); tab.pick(0, p); }
            for (int k = 0; k < tab.count(); ++k)
                if (tab.shape(k).use == options_detail::Use::Press) {
                    ++shown_actions;
                    assert(std::strstr(tab.label(k), "Cheat: ") == tab.label(k));
                    assert(tab.desc(k) && std::strlen(tab.desc(k)) > 20 && std::strlen(tab.desc(k)) < 160);
                }
        }
        assert(shown_actions == 4);
        assert(std::strstr(settings::row(Key::Cheats).note, "at once") && std::strstr(settings::row(Key::Cheats).note, "no + to save"));
    }
    tab.revert();                                                             // B: the switches go back, the rows hide again
    assert(find("Cheat: Add 1,000 coins") < 0 && find("Box tab pages") < 0 && !tab.changed());
}
