// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The Fan row of Extras: puts our small fan program (src/fan) on the SD card, starts it, and takes it away again.
#pragma once

#include <borealis.hpp>

namespace o2n::ui
{
brls::View* makeFanSetting();
} // namespace o2n::ui
