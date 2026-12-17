// SPDX-License-Identifier: GPL-3.0-or-later
// Switch port: upstream game-layer's guest context (recomp's ::Ctx) is the runtime's mod-hook context. The game runs natively, so a
// "guest" address is a real address and the registers are the game's own (include/o2n/modhook.h).
#pragma once
#include "o2n/modhook.h"

using Ctx = O2nModCtx;
using V128 = O2nModV128;
