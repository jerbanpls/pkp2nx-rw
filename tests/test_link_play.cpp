// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The app installs and removes ldn_mitm on the SD card (src/settings/link_play.cpp).
//   c++ -std=c++17 -Isrc/settings -Iinclude tests/test_link_play.cpp src/settings/link_play.cpp codec.o -o t
//   ./t EMPTY_FOLDER FOLDER_WITH_EXEFS_NSP (from third_party/ldn_mitm/sdcard.zip)
#include "link_play.hpp"
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
namespace fs = std::filesystem;
static std::string root, programs;
extern "C" const char* o2n_ui_programs(void) { return programs.c_str(); }
extern "C" const char* o2n_ui_root(void) { return root.c_str(); }
extern "C" void o2n_ui_card_flush(void) {}
using namespace o2n::ui;
static void put(fs::path p, const char* s) { fs::create_directories(p.parent_path()); std::ofstream(p) << s; }
static std::string get(fs::path p) { std::ifstream f(p, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
int main(int, char** v)
{
    const std::string from = get(fs::path(v[2]) / "exefs.nsp"), own = "PFS0" + std::string(2000, 'x');
    root = std::string(v[1]) + "/pkp2nx"; programs = std::string(v[1]) + "/contents";
    const fs::path us = fs::path(programs) / "4200000000000010", part = us.string() + ".new", other = fs::path(programs) / "00FF0000636C6BFF";
    put(other / "exefs.nsp", "x"); put(other / "flags/boot2.flag", "");
    std::string kept;

    assert(linkPlayFits(0x010C03) && !linkPlayFits(0x010C02) && !linkPlayFits(0x010D00) && !linkPlayFits(0));
    assert(linkPlayState() == LinkPlay::Off && !removeLinkPlay().empty());
    assert(installLinkPlay(from, kept).empty() && kept.empty() && linkPlayState() == LinkPlay::Ours);
    assert(get(us / "exefs.nsp") == from && fs::exists(us / "toolbox.json") && !fs::exists(part));
    assert(removeLinkPlay().empty() && !fs::exists(us) && linkPlayState() == LinkPlay::Off);

    // another version: kept whole, twice under two names, and never deleted by us
    for (int i = 1; i <= 2; ++i)
    {
        fs::remove_all(us); put(us / "exefs.nsp", "another"); put(us / "flags/boot2.flag", ""); put(us / "own.txt", "mine");
        assert(linkPlayState() == LinkPlay::Another && !removeLinkPlay().empty() && fs::exists(us / "exefs.nsp"));
        assert(installLinkPlay(from, kept).empty() && linkPlayState() == LinkPlay::Ours);
        assert(kept == root + "/backup/ldn_mitm-" + std::to_string(i) && get(fs::path(kept) / "exefs.nsp") == "another");
        assert(get(fs::path(kept) / "own.txt") == "mine" && fs::exists(fs::path(kept) / "flags/boot2.flag"));
    }
    // what a cut-off install left behind does no harm
    fs::remove(us / "flags" / "boot2.flag"); assert(linkPlayState() == LinkPlay::NotStarted);
    fs::remove_all(us); put(part / "exefs.nsp", "half"); assert(linkPlayState() == LinkPlay::Off);
    assert(installLinkPlay(from, kept).empty() && linkPlayState() == LinkPlay::Ours && !fs::exists(part));
    // what is no program changes nothing
    for (const std::string& bad : {std::string(), std::string("PFS0"), std::string(5000, 'x'), "PFS0" + std::string(5 << 20, 'x')})
        assert(!installLinkPlay(bad, kept).empty() && linkPlayState() == LinkPlay::Ours && get(us / "exefs.nsp") == from);
    // a version that the player chose: from the folder for it, and removed like ours
    assert(linkPlayTested(from) && !linkPlayTested(own) && linkPlayFiles().empty());
    put(fs::path(linkPlayFolder()) / "b.nsp", own.c_str()); put(fs::path(linkPlayFolder()) / "a.nsp", "x"); put(fs::path(linkPlayFolder()) / "note.txt", "x");
    assert((linkPlayFiles() == std::vector<std::string>{"a.nsp", "b.nsp"}) && readLinkPlayFile(linkPlayFolder() + "/b.nsp") == own && readLinkPlayFile(linkPlayFolder() + "/none.nsp").empty());
    assert(installLinkPlay(own, kept).empty() && get(us / "exefs.nsp") == own && linkPlayState() == LinkPlay::Ours && removeLinkPlay().empty() && !fs::exists(us));
    assert(installLinkPlay(from, kept).empty());
    // a file of the player's own stays when ours goes
    put(us / "own.txt", "mine"); assert(removeLinkPlay().empty() && get(us / "own.txt") == "mine" && !fs::exists(us / "exefs.nsp"));
    // the card takes no writes: the version that is there still starts
    fs::remove_all(us); put(us / "exefs.nsp", "another"); put(us / "flags/boot2.flag", "");
    fs::permissions(programs, fs::perms::owner_read | fs::perms::owner_exec);
    assert(!installLinkPlay(from, kept).empty() && linkPlayState() == LinkPlay::Another && kept.empty());
    fs::permissions(programs, fs::perms::owner_all);
    assert(fs::exists(other / "exefs.nsp") && fs::exists(other / "flags/boot2.flag"));
    puts("LINK_PLAY_PASS");
}
