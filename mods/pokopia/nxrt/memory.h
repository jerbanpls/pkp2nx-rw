// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port of nxrt::mem::is_mapped: the runtime's readable check (safe on game threads).
#pragma once
#include <cstdint>

#include "nxrt/host.h"

namespace nxrt::mem {
inline bool is_mapped(uint64_t a, uint64_t n) { return g_host && g_host->readable(a, n); }
}  // namespace nxrt::mem
