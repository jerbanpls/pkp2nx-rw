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

}  // namespace nxrt::clock
