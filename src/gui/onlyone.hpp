// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

namespace o2n::gui
{
// One app at a time works with a data folder: two would write the same files on the PC and on the
// SD card. True when this one may go on. Otherwise it has told the player that PKP2NX is open.
// It waits a few seconds first, as the app an update closes may still be on its way out.
bool onlyOneOpen();
} // namespace o2n::gui
