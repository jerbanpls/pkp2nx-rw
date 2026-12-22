// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include "json.hpp"

#include <functional>
#include <string>
#include <vector>

namespace o2n::gui
{

// One piece of work the pages watch: an engine command, a download, or a step of the app's own.
struct Task
{
    // Where it stands.
    bool running   = false;
    bool stopAsked = false;
    // How it ended, once it ran.
    bool ran                    = false;
    bool ok                     = false;
    unsigned long long finished = 0;
    std::string code;
    std::string error;
    std::string fix;
    json::Value result;
    // How far it is.
    double done  = 0.0;
    double total = 0.0;
    std::string unit;
    std::string text;
    std::string left;
};

// ---- Asking about a task (its key names it) ----

const Task& task(const std::string& key);
bool running(const std::string& key);
bool anyRunning(const std::string& prefix);
std::vector<std::string> runningWork();
bool isCardTask(const std::string& key);
bool cardBusy();

// ---- Starting and ending ----

void startTask(const std::string& key, const std::vector<std::string>& args,
               std::function<void(const Task&)> then = {});
void startFetchTask(const std::string& key, const std::vector<std::string>& args,
                    std::function<void(const Task&)> then = {});
// Work the app does itself: begin gives the number that end asks for.
unsigned long long beginLocalTask(const std::string& key, const std::string& text);
bool endLocalTask(const std::string& key, unsigned long long run, const std::string& code = "",
                  const std::string& error = "", const std::string& fix = "");
void stopTask(const std::string& key);
void resetTasks();

// Calls f with a task's key when it changes, for as long as this object lives.
class TaskListener
{
  public:
    explicit TaskListener(std::function<void(const std::string& key)> f);
    TaskListener(const TaskListener&)            = delete;
    TaskListener& operator=(const TaskListener&) = delete;
    ~TaskListener();

  private:
    int id;
};

// ---- What the pages ask of the engine ----

void refreshDoctor();
void refreshGames();
void refreshGame(const std::string& folder);
void watchShaders(const std::string& folder);
void buildShaders(const std::string& folder);

} // namespace o2n::gui
