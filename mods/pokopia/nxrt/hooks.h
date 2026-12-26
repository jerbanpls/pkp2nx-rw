// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port of nxrt's hook API (upstream game-layer runtime/include/nxrt/hooks.h) on the runtime's mod hooks (include/o2n/modhook.h).
// Hooks are installed at the game's start only (o2n_mods_install, the launcher thread) and stay; a feature that is switched off
// keeps its hooks and its handlers return 0. hook_remove therefore only marks a hook idle.
//   entry / mid: the handler returns 0 to go on, nonzero when it has done the work: the game's function returns at once with the
//                context's x0 / v0 (entry), or with the context's sp and x30 as the handler left them (mid).
//   call:        on a bl in the middle of a function: 0 lets the game make the call; nonzero leaves it out, and the game goes on after it
//                with the context's x0 / v0 as the answer.
//   inline:      the handler runs and the game goes on.
// The word at the address is the game's own: o2n_mods_install refuses any main but the 3.0.0 build first (pkp_mods.cpp).
#pragma once
#include <cstdint>

#include "nxrt/ctx.h"

namespace nxrt {

using SiteHookFn = int (*)(::Ctx* c, uint64_t addr, void* user);
using InlineHookFn = void (*)(::Ctx* c, uint64_t addr, void* user);

uint32_t hook_add_entry(uint64_t addr, SiteHookFn fn, void* user = nullptr);
uint32_t hook_add_mid(uint64_t addr, SiteHookFn fn, void* user = nullptr);
uint32_t hook_add_call(uint64_t addr, SiteHookFn fn, void* user = nullptr);
uint32_t hook_add_inline(uint64_t addr, InlineHookFn fn, void* user = nullptr);
bool hook_remove(uint32_t id);

}  // namespace nxrt
