// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "../src/settings/mods_file.hpp"

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

using namespace o2n::ui;

static std::string text(const std::filesystem::path& p)
{
    std::ifstream in(p);
    return {std::istreambuf_iterator<char>(in), {}};
}

int main(int argc, char** argv)
{
    assert(argc == 2);
    const std::string dir = argv[1];
    const auto file       = std::filesystem::path(dir) / "mods.ini";
    assert(!modSwitch(dir, "hide_mod_tabs") && modSwitch(dir, "save_now", true));   // no file: the fallback
    assert(setModSwitch(dir, "hide_mod_tabs", true) && text(file) == "hide_mod_tabs = on\n");
    std::ofstream(file) << "# mods\ntesting_other = on\ntesting = off\n  hide_mod_tabs=on\r\nwalk_speed = 125\nhide_mod_tabs = 1";
    assert(modSwitch(dir, "hide_mod_tabs") && !modSwitch(dir, "testing") && modSwitch(dir, "testing_other"));
    assert(setModSwitch(dir, "hide_mod_tabs", false));   // one line of it is left, the others stay
    assert(text(file) == "# mods\ntesting_other = on\ntesting = off\nhide_mod_tabs = off\nwalk_speed = 125\n");
    assert(!modSwitch(dir, "hide_mod_tabs", true));
    std::ofstream(file) << "craft_range = on";           // no line end: the new line still stands alone
    assert(setModSwitch(dir, "hide_mod_tabs", true) && text(file) == "craft_range = on\nhide_mod_tabs = on\n");
    assert(setModSwitch(dir, "vanilla", true) && text(file) == "craft_range = on\nhide_mod_tabs = on\nvanilla = on\n");
    std::filesystem::remove(file);
    std::ofstream(file.string() + ".new") << "testing = true\n";   // a save cut before its last step
    assert(modSwitch(dir, "testing"));
    assert(!setModSwitch(dir + "/missing", "hide_mod_tabs", true));
    std::puts("MODS_FILE_PASS");
}
