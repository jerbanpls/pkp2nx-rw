// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include <atomic>
#include <string>
#include <utility>
#include <vector>

namespace o2n::gui
{
using EnvList = std::vector<std::pair<std::string, std::string>>;

class Process
{
  public:
    Process() = default;
    Process(const Process&)            = delete;
    Process& operator=(const Process&) = delete;
    ~Process();

    bool start(const std::vector<std::string>& argv, const EnvList& env, std::string& error,
               const std::string& cwd = "");
    bool readLine(std::string& line);
    int wait();
    void stop();

  private:
    std::string buf;
    bool eof = false;
#ifdef _WIN32
    void* process = nullptr;
    void* job     = nullptr;
    void* out     = nullptr;
#else
    std::atomic<int> pid{-1};
    int fd = -1;
#endif
};

} // namespace o2n::gui
