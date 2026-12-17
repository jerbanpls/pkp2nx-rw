// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port of nxrt's log macros: every level goes to the runtime log as "mods: <tag>: ...".
#pragma once
#include "nxrt/host.h"

#define NXLOG_(lv, tag, fmt, ...) \
    do { if (::nxrt::g_host) ::nxrt::g_host->log("%s%s: " fmt, lv, tag, ##__VA_ARGS__); } while (0)
#define NXLOG_E(tag, fmt, ...) NXLOG_("error: ", tag, fmt, ##__VA_ARGS__)
#define NXLOG_W(tag, fmt, ...) NXLOG_("warning: ", tag, fmt, ##__VA_ARGS__)
#define NXLOG_I(tag, fmt, ...) NXLOG_("", tag, fmt, ##__VA_ARGS__)
#define NXLOG_D(tag, fmt, ...) NXLOG_("", tag, fmt, ##__VA_ARGS__)

// Switch port: the runtime's log formatter has no %f. Print a float as "%ld.%02ld" with NXF2(x) (two arguments).
#define NXF2(x) static_cast<long>(x), (static_cast<long>(((x) < 0 ? -(x) : (x)) * 100.0) % 100)
