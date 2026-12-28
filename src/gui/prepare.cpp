// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "prepare.hpp"

#include "game_state.hpp"

#include <borealis.hpp>
#include <map>
#include <string>

using namespace o2n;
using namespace o2n::gui;

namespace
{

// The step each game is at, by folder. A game that is not here is not being prepared.
std::map<std::string, std::string> g_at;

bool stepRuns(const std::string& folder, const std::string& step)
{
    return running(stepTask(folder, step));
}

// No step runs any more, or was started: the pages look at the game again.
void end(const std::string& folder)
{
    g_at.erase(folder);
    tasksChanged().tell("state:" + folder);
}

// Starts what comes after the step that just ended, or ends: all is done, the step did not get
// done, or it needs something that only the user can give.
void goOn(const std::string& folder)
{
    const auto at = g_at.find(folder);
    // A state that is read again now tells the rest; so does the end of a step that runs.
    if (at == g_at.end() || stateTask(folder).running || (!at->second.empty() && stepRuns(folder, at->second)))
        return;

    const GameState g(folder);
    const std::string next = nextStep(g);
    const json::Value* step = g.step(next);
    if (next == at->second || (step && (*step)["needs"].size() > 0) || dumpChanging(folder))
        return end(folder);
    if (next == "nsp")
    {
        buildTitle(folder);
    }
    else if (next == "shaders")
    {
        buildPack(folder);
    }
    else if (next == "movies" && g.all["movies"]["status"].str() == "unknown")
    {
        // The check tells whether there is anything to do; it stays at the step before.
        checkMovies(g);
        if (!running("movies-check:" + folder))
            end(folder);
        return;
    }
    else if (next == "movies" && moviesWait(g).empty())
    {
        encodeMovies(folder);
    }
    else
    {
        return end(folder);
    }
    at->second = next;
}

void watch()
{
    static const TaskListener ear = tasksChanged().listen([](const std::string& key) {
        if (key.empty())
            return g_at.clear(); // another checkout
        const std::string folder = folderOf(key);
        const auto at            = g_at.find(folder);
        if (at == g_at.end() || task(key).running)
            return;
        // A build that did not start is told by its task alone.
        if (key == "shaders:" + folder && !task(key).ok)
            end(folder);
        // After the frame: what is asked for again is running by then.
        else if (key == "state:" + folder)
            brls::sync([folder]() { goOn(folder); });
    });
}

} // namespace

std::string gui::stepTask(const std::string& folder, const std::string& step)
{
    if (step == "nsp")
        return "nsp:" + folder;
    if (step == "shaders")
        return latest({"watch:" + folder, "shaders:" + folder});
    return latest({"movies:" + folder, "movies-check:" + folder});
}

void gui::prepare(const std::string& folder)
{
    watch();
    if (!g_at.try_emplace(folder).second)
        return;
    forgetMovieChecks(); // asked for by hand: one that was stopped or failed runs again
    goOn(folder);
}

bool gui::preparing(const std::string& folder) { return g_at.count(folder) > 0; }

void gui::stopPreparing(const std::string& folder)
{
    g_at.erase(folder);
    for (const char* step : {"nsp", "shaders", "movies"})
    {
        const std::string key = stepTask(folder, step);
        if (!running(key))
            continue;
        if (key == "watch:" + folder || key == "shaders:" + folder)
            stopShaders(folder);
        else
            stopTask(key);
    }
}
