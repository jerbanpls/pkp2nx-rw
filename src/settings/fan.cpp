// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "fan.hpp"

#include "games.hpp"
#include "o2n/config.h"
#include "o2n/fan.h"
#include "platform.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

namespace fs = std::filesystem;

namespace
{
// The console starts what stands here (Atmosphere): a folder for each program, named by its ID.
fs::path programs() { return fs::path(o2n_ui_fan_programs()); }
} // namespace

bool o2n::ui::otherFanTool()
{
    std::error_code e;
    return fs::exists(programs() / "00FF0000B378D640" / "exefs.nsp", e);
}

void o2n::ui::retireFanProgram()
{
    const fs::path ours = programs() / "00FF0000504B4650";
    std::error_code e;
    if (!fs::exists(ours, e))
        return;
    std::ifstream in(ours / "fan.ini", std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    in.close();
    // "Quiet" let the chip get warmer than the console does by itself: it is the console's own now. A file that program could not
    // read meant Balanced.
    uint32_t choice = text.find("quiet") != std::string::npos ? O2N_FAN_CONSOLE : O2N_FAN_BALANCED;
    for (uint32_t i = O2N_FAN_BALANCED; i < O2N_FAN_CHOICES; ++i)
        if (text.find(o2n_setting_word(O2N_WORDS_FAN, static_cast<int>(i))) != std::string::npos)
            choice = i;
    if (fs::exists(ours / "exefs.nsp", e))
        for (const Game& game : games())
        {
            O2nConfig cfg{};
            const std::string file = game.settingsPath();
            // Without a choice carried over the program stays, and the next start of the app tries again.
            if (!o2n_config_load(&cfg, file.c_str()))
                return;
            cfg.fan = choice;
            if (!o2n_config_save(&cfg, file.c_str()))
                return;
        }
    o2n_ui_fan_stop();
    fs::remove(ours / "flags" / "boot2.flag", e); // first: without it nothing starts any more
    // Our folder alone, and only the files that we put there.
    for (const char* name : {"flags", "exefs.nsp", "fan.ini"})
        fs::remove(ours / name, e);
    fs::remove(ours, e);
}
