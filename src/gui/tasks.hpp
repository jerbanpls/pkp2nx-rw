// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include "json.hpp"

#include <functional>
#include <string>
#include <vector>

namespace o2n::gui
{

struct Task
{
    bool running                = false;
    bool ran                    = false;
    bool ok                     = false;
    unsigned long long finished = 0;
    double done                 = 0.0;
    double total                = 0.0;
    std::string unit;
    std::string text;
    std::string left;
    bool stopAsked = false;
    std::string code;
    std::string error;
    std::string fix;
    json::Value result;
};

const Task& task(const std::string& key);
bool running(const std::string& key);
void startTask(const std::string& key, const std::vector<std::string>& args,
               std::function<void(const Task&)> then = {});
void startFetchTask(const std::string& key, const std::vector<std::string>& args,
                    std::function<void(const Task&)> then = {});
unsigned long long beginLocalTask(const std::string& key, const std::string& text);
bool endLocalTask(const std::string& key, unsigned long long run, const std::string& code = "",
                  const std::string& error = "", const std::string& fix = "");
void stopTask(const std::string& key);
bool cardBusy();
std::vector<std::string> runningWork();
bool anyRunning(const std::string& prefix);
bool isCardTask(const std::string& key);
void resetTasks();

class TaskListener
{
  public:
    explicit TaskListener(std::function<void(const std::string& key)> f);
    ~TaskListener();
    TaskListener(const TaskListener&)            = delete;
    TaskListener& operator=(const TaskListener&) = delete;

  private:
    int id;
};

void refreshDoctor();
void refreshGames();
void refreshGame(const std::string& folder);
void buildShaders(const std::string& folder);
void watchShaders(const std::string& folder);

} // namespace o2n::gui
