// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// src/settings/cloud_islands.cpp against the servers that test_cloud_islands.py runs.
//   ./cloud_islands EMPTY_FOLDER PORT GAME_PORT
#include "cloud_islands.hpp"
#undef NDEBUG
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
static std::string root;
extern "C" const char* o2n_ui_root(void) { return root.c_str(); }
extern "C" void o2n_ui_card_flush(void) {}
using namespace o2n::ui;
int main(int, char** v)
{
    root = v[1];
    const auto port = static_cast<uint16_t>(std::stoi(v[2])), game = static_cast<uint16_t>(std::stoi(v[3]));
    const uint8_t own[4] = {127, 0, 0, 9};
    const auto all = findIslandServers(own, port, game);
    // .1 is up to date, .2 is older, .3 is another web server, .4 sends no certificate, .5 never answers
    assert(all.size() == 2);
    const auto& now = all[0].address == "127.0.0.1" ? all[0] : all[1];
    const auto& old = all[0].address == "127.0.0.1" ? all[1] : all[0];
    assert(now.address == "127.0.0.1" && now.certificate.size() == 804 && now.islands);
    assert(old.address == "127.0.0.2" && old.certificate.empty() && !old.islands);
    assert(askIslandServer("127.0.0.7", port, game).address.empty());
    assert(askIslandServer("home", port, game).address.empty());

    assert(!hasIslandCertificate() && !keepIslandCertificate("<html>") && !hasIslandCertificate());
    assert(keepIslandCertificate(now.certificate) && hasIslandCertificate());
    assert(keepIslandCertificate(now.certificate)); // over the one that is there
    std::ifstream in(root + "/cloud_ca.der", std::ios::binary);
    assert((std::string{std::istreambuf_iterator<char>(in), {}} == now.certificate));
    assert(dropIslandCertificate() && !hasIslandCertificate() && std::filesystem::exists(root + "/cloud_ca.der.off"));
    assert(dropIslandCertificate());
}
