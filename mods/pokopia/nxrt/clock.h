// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port: the game clock offset of the runtime (include/o2n/modhook.h: clock_offset, set_clock_offset), wrapped like pad_buttons.
// The offset is the game's time minus the console's time, in seconds. Any thread.
#pragma once
#include <cstdint>

#include "nxrt/host.h"

namespace nxrt::clock {

inline bool available() { return g_host && g_host->clock_offset && g_host->set_clock_offset; }
inline int64_t offset() { return available() ? g_host->clock_offset() : 0; }
inline void set_offset(int64_t seconds) { if (available()) g_host->set_clock_offset(seconds); }
// The console's own time (posix seconds) from the runtime's unhooked clock read, 0 if not known.
inline int64_t console_now() { return g_host && g_host->console_time ? g_host->console_time() : 0; }
// Longer days (owner, 2026-12-20): the game clock's speed, percent of a normal day's length (100: normal). Starts from the game's time
// now, never jumps or goes back; 100 again keeps the time reached as the offset. False when the runtime has no live clock.
inline bool rate_available() { return g_host && g_host->set_clock_rate && g_host->clock_rate; }
inline uint32_t rate() { return rate_available() ? g_host->clock_rate() : 100; }
inline bool set_rate(uint32_t percent) { return rate_available() && g_host->set_clock_rate(percent); }

}  // namespace nxrt::clock
