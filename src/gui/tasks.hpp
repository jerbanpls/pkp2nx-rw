// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include "engine.hpp"
#include "json.hpp"
#include "signal.hpp"

#include <functional>
#include <string>
#include <vector>

namespace o2n::gui
{

// How far a task is, as it says itself.
struct Progress
{
    std::string text; // what it does now
    std::string unit; // of the two numbers: "bytes", "files"
    std::string left; // the time, in words
    double done = 0, total = 0;

    float share() const { return total > 0 ? static_cast<float>(done / total) : -1.0f; } // -1: not known
};

// One piece of work the pages watch: an engine command, a download, or a step of the app's own.
struct Task
{
    // Where it stands.
    bool running = false;
    bool stopAsked = false;
    Progress progress;
    // How it ended, once it ran.
    bool ran                    = false;
    bool ok                     = false;
    unsigned long long finished = 0;
    unsigned long long answered = 0; // `finished` of the run that gave the result: the last that went well
    Trouble trouble; // when not ok
    json::Value result;
};

// ---- Asking about a task (its key names it) ----

const Task& task(const std::string& key); // good to keep until resetTasks
bool running(const std::string& key);
bool anyRunning(const std::string& prefix); // of the tasks whose key begins so
std::vector<std::string> runningWork(); // in words: what closing the app would cut off
bool isCardTask(const std::string& key); // it uses the console's card, which takes one at a time
bool cardUsedSince(unsigned long long finished); // whether a task used the card after that run (Task::finished)
bool cardBusy();

// ---- Starting and ending ----

// `then` comes when it has ended, well or not. A task that runs is not started twice.
using AfterTask = std::function<void(const Task&)>;
void startTask(const std::string& key, const std::vector<std::string>& args, const AfterTask& then = {},
               Program program = Program::Engine);
void stopTask(const std::string& key);
// Another checkout: ends and forgets all of them.
void resetTasks();

// Work the app does itself, as a task that starts with this object and runs until end().
class LocalTask
{
  public:
    LocalTask(const std::string& key, const std::string& text);
    explicit operator bool() const { return run != 0; } // false: a task of that key ran already
    // It went well unless there is a trouble. False when all tasks were reset since, so that
    // nobody waits for this one.
    bool end(const Trouble& trouble = {}) const;

  private:
    std::string key;
    unsigned long long run = 0;
};

// Told the key of a task that changed; an empty one when all did.
using TaskListener = Signal<std::string>::Ear;
Signal<std::string>& tasksChanged();

// ---- What the pages ask of the engine ----

void refreshDoctor(); // what this computer has and lacks
// One of the doctor's checks; an empty value when it told of none like that.
const json::Value& doctorCheck(const std::string& id);
void refreshGames();
void refreshAll(); // both
void refreshGame(const std::string& folder); // and follows a shader build that runs
void buildShaders(const std::string& folder);
// The build runs on its own, so stopping the task that follows it would not stop it.
void stopShaders(const std::string& folder);
bool buildingShaders(); // for any game; the build and its end are looked for in the work folder

} // namespace o2n::gui
