// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Makes the frame generation files from the player's own Lossless.dll on the SD card, as the PC
// app does (tools/engine/engine_lsfg.py, scripts/o2n_lsfg_stage.py). lsfg_page.cpp draws it.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace o2n::lsfg
{

// Shared with the thread that does the work.
struct Progress
{
    std::atomic<unsigned> done{0}, total{0}; // shaders; the total is known once the file was read
    std::atomic_bool cancel{false};          // looked at after each shader
    std::atomic<uint64_t> leastMemory{UINT64_MAX};
};

// Notes how much memory is free now, when that is the least so far.
void watchMemory(Progress& progress);

struct Places
{
    std::vector<std::string> dlls; // where a Lossless.dll may be; the first that is there counts
    std::string cache;             // the folder that the runtime reads
};

struct Outcome
{
    bool good = false;
    std::string title, text; // for the player
};

// A line for the log.
using Say = std::function<void(const std::string&)>;

// Does all of it, on the thread that calls, which needs a stack of STACK bytes. Files that were
// there stay until the new ones are complete and were read back. A run that was cut off while
// they changed places is put right by the next one.
constexpr size_t STACK = 8u << 20;
Outcome make(const Places& places, Progress& progress, const Say& say);

// ---- The library's part (lsfg_engine.cpp; on the desktop a stand-in, lsfg_engine_desktop.cpp) ----

enum class Failure
{
    None,
    WrongFile, // no Lossless.dll, or a version that is not known
    Shader,
    Memory,
    Write,
    ReadBack,
    Cancelled,
};

// Makes the files from the DLL's content, writes them into the folder `into`, and compares them
// there with what was made. `detail` gets the library's word for what went wrong.
Failure prepare(const std::vector<uint8_t>& dll, const std::string& into, Progress& progress,
                const Say& say, std::string& detail);

} // namespace o2n::lsfg
