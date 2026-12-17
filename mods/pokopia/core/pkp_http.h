// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port: a non-blocking HTTP/1.1 client to the home server (cloud_host:cloud_time_port, island time) that runs on the game thread, one step
// per game frame, through the GAME'S OWN nn::socket functions (resolved by name with O2nModHost::sdk_symbol). It never opens a bsd
// session of its own (round 22: a second client replaced the game's registration and broke its sockets).
// One request at a time; a request gives up after 3 s with an error callback. Call from the game thread only.
#pragma once
#include <cstdint>

namespace nxrt::games::pkp::http {

// ok false: nothing was stored or read (the log line says which step failed). now: the server's unix seconds; offset: the island
// offset in seconds (may be negative); version: bumped by every PUT.
using IslandTimeCb = void (*)(bool ok, int64_t now, int64_t offset, uint32_t version, void* user);

// Starts GET /pkp/island-time. False when another request is running or the game's socket functions are not found.
bool get_island_time(IslandTimeCb cb, void* user);
// Starts PUT /pkp/island-time {"offset":N}; ok only when the server answers with the same offset.
bool put_island_time(int64_t offset, IslandTimeCb cb, void* user);

}  // namespace nxrt::games::pkp::http
