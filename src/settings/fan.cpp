// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "fan.hpp"

#include "platform.h"

#include <filesystem>
#include <system_error>

namespace fs = std::filesystem;

o2n::ui::OldFanProgram o2n::ui::removeOldFanProgram()
{
    // The console starts what stands here (Atmosphere): a folder for each program, named by its ID.
    const fs::path ours = fs::path(o2n_ui_fan_programs()) / "00FF0000504B4650";
    std::error_code e;
    if (!fs::exists(ours, e))
        return OldFanProgram::NotThere;
    o2n_ui_fan_stop();
    fs::remove(ours / "flags" / "boot2.flag", e); // first: without it nothing starts any more
    // Our folder alone, and only the files that we put there.
    for (const char* name : {"flags", "exefs.nsp", "fan.ini"})
        fs::remove(ours / name, e);
    fs::remove(ours, e);
    return fs::exists(ours / "exefs.nsp", e) ? OldFanProgram::StillThere : OldFanProgram::Removed;
}
