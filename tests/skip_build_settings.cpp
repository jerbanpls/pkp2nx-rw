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
        tab.pick(0, 1);
        int i = 0;
        while (i < tab.count() && std::strcmp(tab.label(i), "Skip building time (Y-Y)")) ++i;
        assert(i < tab.count() && tab.shape(i).choices == 2 && tab.def(i) == 0);
        assert(std::strstr(tab.desc(i), "Buggy") && std::strstr(tab.desc(i), "crashes"));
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
}
