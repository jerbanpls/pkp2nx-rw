// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <atomic>
#include <string>
#include <utility>
#include <vector>

namespace o2n::gui
{
// Names and values added to a started program's environment.
using EnvList = std::vector<std::pair<std::string, std::string>>;

// A started program whose output is read line by line, with everything it starts in turn.
class Process
{
  public:
    Process() = default;
    ~Process();
    Process(const Process&)            = delete;
    Process& operator=(const Process&) = delete;

    bool start(const std::vector<std::string>& argv, const EnvList& env, std::string& error,
               const std::string& cwd = "");
    // False at the end of the output.
    bool readLine(std::string& line);
    // May be called from another thread than the reading one.
    void stop();
    // The exit code, after the output's end.
    int wait();

  private:
    bool readMore();

#ifdef _WIN32
    void* out     = nullptr; // the read end of its output
    void* process = nullptr;
    void* job     = nullptr; // holds its children too
#else
    int fd = -1; // the read end of its output
    std::atomic<int> pid{-1};
#endif
    // Read but not given out yet, and whether the output ended.
    bool eof = false;
    std::string buf;
};

} // namespace o2n::gui
