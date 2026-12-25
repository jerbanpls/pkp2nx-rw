// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Plays a list of button presses and takes pictures, for screenshots and tests of both apps on a
// PC. The steps are explained in script.cpp; the console build has none of it.
#pragma once

namespace o2n::ui::script
{
// Reads the file named by O2N_UI_SCRIPT, if there is one, and plays it from the main loop.
void start();
}
