// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// PKP1.4.1 could put a small fan program on the SD card, which ran all the time, also in other games. It is gone since PKP1.4.1.1.
#pragma once

namespace o2n::ui
{
enum class OldFanProgram { NotThere, Removed, StillThere };

// Ends that program and takes it off the SD card. The console then has its own fan again.
OldFanProgram removeOldFanProgram();
} // namespace o2n::ui
