// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "fan.hpp"

#include "../fan/curve.h"
#include "kit.hpp"
#include "platform.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

using namespace o2n::ui;
namespace fs = std::filesystem;

namespace
{

// The console starts what stands here (Atmosphere): a folder for each program, named by its ID.
fs::path programs() { return fs::path(o2n_ui_fan_programs()); }
fs::path ours() { return programs() / "00FF0000504B4650"; }
// NX-FanControl: two programs for one fan would work against each other.
bool otherTool()
{
    std::error_code e;
    return fs::exists(programs() / "00FF0000B378D640" / "exefs.nsp", e);
}

std::string readAll(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

bool writeAll(const fs::path& file, const std::string& bytes)
{
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << bytes;
    out.close();
    return out.good();
}

// 0: the console's own; else one of fan_words, from 1 on.
int chosen()
{
    std::error_code e;
    return fs::exists(ours() / "exefs.nsp", e) ? 1 + fan_choice(readAll(ours() / "fan.ini").c_str()) : 0;
}

// Our folder alone, and only the files that we put there.
bool removeOurs()
{
    std::error_code e;
    fs::remove(ours() / "flags" / "boot2.flag", e); // first: without it nothing starts any more
    for (const char* name : {"flags", "exefs.nsp", "fan.ini"})
        fs::remove(ours() / name, e);
    fs::remove(ours(), e);
    return !fs::exists(ours() / "exefs.nsp", e);
}

bool install(int choice)
{
    const std::string program = readAll(BRLS_ASSET("fan/exefs.nsp"));
    std::error_code e;
    fs::create_directories(ours() / "flags", e);
    return !program.empty() && writeAll(ours() / "exefs.nsp", program) &&
           writeAll(ours() / "fan.ini", std::string("fan = ") + fan_words[choice - 1] + "\n") &&
           writeAll(ours() / "flags" / "boot2.flag", "");
}

// Puts the choice in place. What went wrong, or nothing.
std::string choose(int choice)
{
    if (choice && otherTool())
        return "NX-FanControl is installed on this console. Remove it first: two fan programs would work against each other.";
    o2n_ui_fan_stop();
    if (!choice)
        return removeOurs() ? "" : "The fan program could not be removed from the SD card.";
    if (!install(choice))
    {
        removeOurs();
        return "The fan program could not be written to the SD card. Is it full?";
    }
    if (o2n_ui_fan_start())
        return "The fan program is on the SD card, but it did not start. Restart the console to use it.";
    return "";
}

class FanSetting : public Setting, brls::RepeatingTask
{
  public:
    explicit FanSetting(brls::SelectorCell* cell) : Setting(cell), brls::RepeatingTask(1000)
    {
        // An update of the app can bring a newer fan program.
        if (const int now = chosen(); now && readAll(ours() / "exefs.nsp") != readAll(BRLS_ASSET("fan/exefs.nsp")))
            choose(now);
        cell->init("Fan", {"Console Default", "Quiet", "Balanced", "Cool"}, chosen(), [this, cell](int choice) {
            if (choice < 0 || choice > FAN_CHOICES || choice == chosen())
                return;
            const std::string wrong = choose(choice);
            if (!wrong.empty())
                alert("Fan", wrong);
            cell->setSelection(chosen(), true);
            run();
        });
        run();
        start();
    }
    ~FanSetting() override { stop(); }

    void run() override
    {
        std::string now;
        const O2nUiFan fan = o2n_ui_fan_now();
        if (!fan.rc)
        {
            char line[64];
            std::snprintf(line, sizeof line, "Now: chip %.0f °C, fan %.0f%%. ", double(fan.celsius), double(fan.level * 100));
            now = line;
        }
        say(now + (chosen() ? "It works all the time, in other games too, until you choose Console Default. Cool is the "
                              "loudest. The console still protects itself from heat"
                            : "A small program of ours can set the fan speed, in other games too. Console Default leaves the "
                              "fan to the console"));
    }
};

} // namespace

brls::View* o2n::ui::makeFanSetting() { return new FanSetting(new brls::SelectorCell()); }
