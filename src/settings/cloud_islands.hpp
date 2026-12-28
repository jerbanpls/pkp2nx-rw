// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Cloud Islands need the player's own island server (pkp2nx-cloud-server) on the home network. The app finds
// it, takes its public certificate, and remembers its address in the game's settings (cloud_host); the
// runtime leads the game there. Nothing outside the home network is asked.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace o2n::ui
{
struct IslandServer
{
    std::string address;     // "192.0.2.10"; empty: nothing answered there
    std::string certificate; // DER; empty: a server that is too old to hand it out
    bool islands = false;    // the port that the game itself uses answers, too
};

constexpr uint16_t SERVER_PORT = 8080; // for the certificate and the time
constexpr uint16_t ISLAND_PORT = 443;

// Asks one address. `port` and `game` differ from the above only in tests.
IslandServer askIslandServer(const std::string& address, uint16_t port = SERVER_PORT, uint16_t game = ISLAND_PORT);

// All servers among the 254 addresses around this one, the console's own. Takes some seconds.
std::vector<IslandServer> findIslandServers(const uint8_t own[4], uint16_t port = SERVER_PORT, uint16_t game = ISLAND_PORT);

// The certificate on the SD card.
bool hasIslandCertificate();
bool keepIslandCertificate(const std::string& certificate);
// It is renamed, not deleted; without it the game is as if there were no server.
bool dropIslandCertificate();
} // namespace o2n::ui
