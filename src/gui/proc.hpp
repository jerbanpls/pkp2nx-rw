// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <atomic>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace o2n::gui
{
// Names and values. An empty value takes the variable away; the last of equal names counts.
using EnvList = std::vector<std::pair<std::string, std::string>>;

// What to start, and how.
struct Command
{
    std::vector<std::string> words; // the program, then what it is given
    EnvList env        = {};        // changes to the app's own environment
    std::string folder = {};        // to start it in; empty: where the app is
};

// A started program whose output is read line by line, with everything it starts in turn.
class Process
{
  public:
    Process() = default;
    Process(Process&&) = delete; // nor a copy: it owns what it started
    ~Process();

    std::string start(const Command& command); // why it could not, or nothing
    // Without its end. Nothing at the end of the output.
    std::optional<std::string> readLine();
    // May be called from another thread than the reading one.
    void stop();
    // The exit code, after the output's end.
    int wait();

  private:
    bool readMore();

#ifdef _WIN32
    // Windows' handles: the read end of its output, itself, and what holds its children too.
    void *out = nullptr, *process = nullptr, *job = nullptr;
#else
    int fd = -1; // the read end of its output
    std::atomic<int> pid{-1};
#endif
    // Read but not given out yet, and whether the output ended.
    bool eof = false;
    std::string buf;
};

} // namespace o2n::gui
