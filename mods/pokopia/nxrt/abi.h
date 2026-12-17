// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port of nxrt/abi.h: the register accessors on the runtime's mod-hook context.
#pragma once
#include <cstdint>

#include "nxrt/ctx.h"

namespace nxrt {
inline uint64_t& reg(::Ctx* c, int n) { return c->x[n]; }
inline uint64_t& sp(::Ctx* c) { return c->x[31]; }
inline uint64_t& lr(::Ctx* c) { return c->x[30]; }
inline uint64_t& fp(::Ctx* c) { return c->x[29]; }
}  // namespace nxrt
