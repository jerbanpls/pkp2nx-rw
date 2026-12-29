// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// prepare() of lsfg_make.hpp for the desktop build, which has no shader compiler: takes a little
// while and writes made-up files. O2N_UI_LSFG names what goes wrong, by the number of a Failure.

#include "lsfg_make.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <thread>

o2n::lsfg::Failure o2n::lsfg::prepare(const std::vector<uint8_t>&, const std::string& into, Progress& progress,
                                      const Say& say, std::string& detail)
{
    const char* const wrong = std::getenv("O2N_UI_LSFG");
    const auto failure      = static_cast<Failure>(wrong ? std::atoi(wrong) : 0);
    if (failure == Failure::WrongFile)
        return failure;
    std::error_code e;
    std::filesystem::create_directories(into, e);
    progress.total = 25;
    for (unsigned i = 0; i < progress.total; i++)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        char name[24];
        std::snprintf(name, sizeof(name), "/%02u.dksh", i);
        std::ofstream(into + name) << "made up";
        say("shader " + std::to_string(++progress.done));
        if (progress.cancel)
            return Failure::Cancelled;
    }
    std::ofstream(into + "/manifest.bin") << "made up";
    if (failure != Failure::None)
        detail = "asked for";
    return failure;
}
