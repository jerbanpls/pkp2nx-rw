// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// PKP1.4.1 had the fan setting as a small program that ran all the time, in other games too. Since 1.4.2 the runtime does it, only
// while the game runs (o2n/fan.h).
#pragma once

namespace o2n::ui
{
// Moves the choice of 1.4.1 into the games' settings, and takes that program off the console.
void retireFanProgram();
// NX-FanControl is installed: it and our setting would work against each other.
bool otherFanTool();
} // namespace o2n::ui
