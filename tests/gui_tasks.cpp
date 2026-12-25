// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// The desktop app's tasks and its list of save backups (src/gui/tasks.cpp, saves.cpp), with an
// engine that answers what the test says.
#include "../src/gui/engine.hpp"
#include "../src/gui/saves.hpp"
#include "../src/gui/tasks.hpp"

#include <cstdio>
#include <map>
#include <string>
#include <vector>

using namespace o2n::gui;

namespace
{
struct Started
{
    std::vector<std::string> args;
    Call call;
};
std::map<int, Started> g_open; // by job
int g_jobs = 0;
int g_bad  = 0;

void check(bool ok, const char* what)
{
    std::printf("%s %s\n", ok ? "OK" : "FAIL", what);
    g_bad += !ok;
}

// The job that runs a command, 0 for none.
int jobOf(const std::string& command)
{
    for (const auto& [job, one] : g_open)
        if (one.args[0] == command)
            return job;
    return 0;
}

// The command ends: with this result, or badly when that is empty.
void answer(const std::string& command, const std::string& result, const std::string& code = "bad")
{
    const auto it = g_open.find(jobOf(command));
    if (it == g_open.end())
        return check(false, ("runs: " + command).c_str());
    const Call call = it->second.call;
    g_open.erase(it);
    if (result.empty())
        call.onTrouble({code, "It failed.", ""});
    else
        call.onResult(json::parse(result).value());
    call.onEnd(!result.empty());
}

std::string card(const std::string& name, const std::string& more = "")
{
    return R"({"name":")" + name + R"(","bytes":10,"time":5,"place":"app","path":"/s/)" + name + "\"" + more + "}";
}
std::string here(const std::string& name) { return R"({"name":")" + name + R"(","bytes":10,"time":5})"; }

const Backup* find(const std::vector<Backup>& all, const std::string& name)
{
    for (const Backup& b : all)
        if (b.name == name)
            return &b;
    return nullptr;
}
bool isHere(const std::string& name)
{
    const auto all  = backups();
    const Backup* b = find(all, name);
    return b && b->here();
}

void listsOfBackups()
{
    listSaves();
    answer("saves", R"({"card":[)" + card("a.zip", R"(,"kept":true)") + "," + card("b.zip", R"(,"kept":true)") +
                        R"(],"here":[)" + here("a.zip") + "," + here("b.zip") + "]}");
    check(isHere("a.zip") && isHere("b.zip"), "both are on the card and here");

    deleteSaveHere("a.zip");
    answer("save-delete-here", R"({"here":[)" + here("b.zip") + R"(],"deleted":"a.zip"})");
    check(!isHere("a.zip"), "one deleted here is only on the card");
    check(isHere("b.zip"), "the other one is still here");

    deleteSaveHere("b.zip");
    answer("save-delete-here", "");
    check(!isHere("a.zip"), "nor does it come back when the next delete fails");
    listSaves();
    answer("saves", "");
    check(!isHere("a.zip"), "nor when the card cannot be read");

    // Another one had its name.
    listSaves();
    answer("saves", R"({"card":[)" + card("a.zip", R"(,"kept":true,"local":"a (2).zip")") + R"(],"here":[)" +
                        R"({"name":"a.zip","bytes":7,"time":5},)" + here("a (2).zip") + "]}");
    const auto all = backups();
    check(all.size() == 2, "one kept with a number is one backup");
    bool found = false;
    for (const Backup& b : all)
        found = found || (b.cardPath == "/s/a.zip" && b.hereAs == "a (2).zip");
    check(found, "and is known by its name here");

    // In both of the card's folders.
    listSaves();
    answer("saves", R"({"card":[)" + card("a.zip") + "," + card("a.zip") + R"(],"here":[)" + here("a.zip") + "]}");
    const auto twice = backups();
    check(twice.size() == 2 && twice[0].here() && twice[1].here(), "one here stands for both on the card");
    resetTasks();
}

const char* const BUILDS = R"({"job":{"state":"running","id":"1"}})";

void buildsOverAReset()
{
    refreshGame("g");
    answer("state", BUILDS);
    check(running("watch:g"), "a build that runs is followed");
    resetTasks();
    refreshGame("g");
    answer("state", BUILDS);
    check(running("watch:g"), "also after the checkout changed");
    resetTasks();
}

void stopWhileABuildStarts()
{
    buildShaders("g");
    stopShaders("g");
    check(running("shaders:g") && !jobOf("job-stop"), "what starts a build is not cut off");
    check(task("shaders:g").stopAsked, "but the wish is known");
    answer("shaders", R"({"started":true})");
    check(jobOf("job-stop") && running("watch:g"), "then the build itself is stopped");
    resetTasks();

    buildShaders("g");
    stopShaders("g");
    answer("shaders", "");
    check(jobOf("job-stop") != 0, "also when it was slow to start");
    resetTasks();

    buildShaders("g");
    answer("shaders", R"({"started":true})");
    check(!jobOf("job-stop"), "and not without the wish");
    resetTasks();
}
} // namespace

// ---- The engine ----

int o2n::gui::run(Program, const std::vector<std::string>& args, Call call)
{
    g_open[++g_jobs] = {args, std::move(call)};
    return g_jobs;
}
void o2n::gui::stop(int id)
{
    const auto it = g_open.find(id);
    if (it != g_open.end())
        answer(it->second.args[0], "", "killed");
}
void o2n::gui::abandonAll() { g_open.clear(); }
int o2n::gui::protocolMinor() { return 15; }
std::string o2n::gui::dataDir() { return "/data"; }
Settings& o2n::gui::settings()
{
    static Settings own;
    return own;
}

int main()
{
    listsOfBackups();
    buildsOverAReset();
    stopWhileABuildStarts();
    std::puts(g_bad ? "GUI_TASKS_FAIL" : "GUI_TASKS_PASS");
    return g_bad != 0;
}
