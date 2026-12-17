// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port of nxrt::dispatch_call: the game's function at fn runs natively on the current thread, with x0..x8 and q0..q7 from c
// (pkp_native_call.s); x0, x1 and q0..q3 come back into c. With sp nonzero it runs with that stack pointer (a scratch stack from
// guest::scratch, whose bytes above sp hold the call's by-pointer arguments); with 0 on the current stack. c's x[31] is not used.
#pragma once
#include <cstdint>

#include "nxrt/ctx.h"

extern "C" void pkp_native_call(Ctx* c, uint64_t fn, uint64_t sp);

namespace nxrt {
inline void dispatch_call(Ctx* c, uint64_t fn, uint64_t sp = 0) { pkp_native_call(c, fn, sp); }
}  // namespace nxrt
