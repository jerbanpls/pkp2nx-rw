// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "tasks.hpp"

#include <iterator>
#include <set>
#include <unordered_map>
#include <utility>

using namespace o2n;
using namespace o2n::gui;

namespace
{

// What there is to know of a task besides what the pages see.
struct Entry
{
    Task task;
    int job                      = 0; // to stop it; 0: none
    unsigned long long local     = 0; // the run of a LocalTask; 0: none
    bool again                   = false; // asked for while it ran: runs once more
};

// By key. An entry stays where it is until resetTasks, so pages may keep a reference for as long
// as they do not wait.
std::unordered_map<std::string, Entry> g_tasks;
unsigned long long g_finished = 0; // counts the runs that ended
unsigned long long g_locals   = 0; // and the local ones that began

// Shader builds that were watched, as "folder/id": each only once by itself.
std::set<std::string> g_watchedJobs;

Signal<std::string> g_changed;

bool startsWith(const std::string& s, const std::string& prefix)
{
    return s.rfind(prefix, 0) == 0;
}

// The result of the run before stays until there is another: a page keeps what it shows.
Task& begin(const std::string& key, const std::string& text = "")
{
    Task& t = g_tasks[key].task;
    Task next;
    next.running  = true;
    next.ran      = t.ran;
    next.ok       = t.ok;
    next.finished = t.finished;
    next.answered = t.answered;
    next.result   = std::move(t.result);
    next.progress.text = text;
    t                  = std::move(next);
    return t;
}

void finish(Task& t, bool ok)
{
    t.running  = false;
    t.ran      = true;
    t.ok       = ok;
    t.finished = ++g_finished;
    if (ok)
        t.answered = t.finished;
}

// A state asked for while it is read is read once more after that (`repeats`): what changed may
// not be in the answer that comes. Any other command is not started twice.
void start(const std::string& key, const std::vector<std::string>& args, const AfterTask& then,
           Program program, bool repeats)
{
    if (running(key))
    {
        g_tasks[key].again |= repeats;
        return;
    }
    begin(key);

    // None of these comes after a reset: the engine's side forgets the commands with it.
    Call call;
    call.onProgress = [key](const json::Value& m) {
        g_tasks[key].task.progress = {m["text"].str(), m["unit"].str(), m["left"].str(), m["done"].num(),
                                      m["total"].num()};
        g_changed.tell(key);
    };
    call.onResult  = [key](const json::Value& data) { g_tasks[key].task.result = data; };
    call.onTrouble = [key](const Trouble& trouble) {
        // Whatever a command says that was stopped here, that is why it failed.
        Task& t   = g_tasks[key].task;
        t.trouble = t.stopAsked ? Trouble{"stopped", "Stopped.", ""} : trouble;
    };
    call.onEnd = [key, args, then, program, repeats](bool ok) {
        Entry& e = g_tasks[key];
        e.job    = 0;
        finish(e.task, ok);
        g_changed.tell(key);
        if (then)
            then(g_tasks[key].task);
        // Looked up again: `then` may have reset all tasks.
        if (std::exchange(g_tasks[key].again, false))
            start(key, args, then, program, repeats);
    };

    g_changed.tell(key);
    const int job = run(program, args, std::move(call));
    Entry& e      = g_tasks[key];
    if (!e.job && e.task.running) // it may have failed, and run again, before this
        e.job = job;
}

// Follows a build to its end, and reads then what became of it.
void watchShaders(const std::string& folder)
{
    startTask("watch:" + folder, {"job-watch", folder}, [folder](const Task&) { refreshGame(folder); });
}

} // namespace

const Task& gui::task(const std::string& key)
{
    return g_tasks[key].task;
}

bool gui::running(const std::string& key)
{
    const auto it = g_tasks.find(key);
    return it != g_tasks.end() && it->second.task.running;
}

void gui::startTask(const std::string& key, const std::vector<std::string>& args, const AfterTask& then,
                    Program program)
{
    start(key, args, then, program, false);
}

LocalTask::LocalTask(const std::string& name, const std::string& text) : key(name)
{
    if (running(key))
        return;
    begin(key, text);
    run = g_tasks[key].local = ++g_locals;
    g_changed.tell(key);
}

bool LocalTask::end(const Trouble& trouble) const
{
    const auto it = g_tasks.find(key);
    if (!run || it == g_tasks.end() || it->second.local != run)
        return false; // all was reset since
    it->second.local = 0;
    it->second.task.trouble = trouble;
    finish(it->second.task, trouble.code.empty());
    g_changed.tell(key);
    return true;
}

void gui::stopTask(const std::string& key)
{
    const auto it = g_tasks.find(key);
    if (it == g_tasks.end() || !it->second.job)
        return;
    it->second.task.stopAsked = true;
    stop(it->second.job);
}

namespace
{
// The tasks that are work of their own: what is lost when the app closes or takes another
// checkout, in the order it is told. Those that use the console's card run one at a time.
struct Work
{
    const char* key; // with a : at the end it stands for one task a game
    const char* says;
    bool onCard;
};
constexpr Work WORK[] = {
    {"push:", "A copy to the console", true},
    {"pull:", "Fetching the modules", true},
    {"remove:", "Removing files from the console", true},
    {"remove-local:", "Removing files", false},
    {"nsp:", "A title build", false},
    {"movies:", "Re-encoding movies", false},
    {"shrink:", "Making a shader pack smaller", false},
    {"nup:", "Extracting a NUP", false},
    {"build-app", "The build of PKP2NX", false},
    {"app-update", "Downloading the update", false},
    {"saves", "Copying save backups", true},
    {"pull-logs", "Fetching the logs", true},
    {"lsfg-preview", "Checking experimental LSFG", false},
    {"lsfg-install", "Installing experimental LSFG", true},
    {"send-logs", "Sending the logs", true},
    {"push-settings", "Copying the settings app", true},
    {"loading-screen", "Setting the loading screen", true},
    {"mod-tabs", "Setting the in-game tabs", true},
    {"vanilla", "Setting Vanilla Mode", true},
    {"card", "The connection test", true},
    {"setup-python", "Setting up the extractor's Python", false},
    {"bundled", "Setting up this app's version", false},
    {"adopt-local", "Copying the games' paths", false},
};

// Which of them a task is: its index, or -1.
int workOf(const std::string& key)
{
    const std::string kind = key.substr(0, key.find(':') + 1); // empty without a :
    for (size_t i = 0; i < std::size(WORK); ++i)
        if (key == WORK[i].key || (!kind.empty() && kind == WORK[i].key))
            return static_cast<int>(i);
    return -1;
}
} // namespace

bool gui::isCardTask(const std::string& key)
{
    const int work = workOf(key);
    return work >= 0 && WORK[work].onCard;
}

bool gui::cardBusy()
{
    for (const auto& [key, entry] : g_tasks)
    {
        if (entry.task.running && isCardTask(key))
            return true;
    }
    return false;
}

bool gui::cardUsedSince(unsigned long long finished)
{
    for (const auto& [key, entry] : g_tasks)
        if (entry.task.finished > finished && isCardTask(key))
            return true;
    return false;
}

bool gui::anyRunning(const std::string& prefix)
{
    for (const auto& [key, entry] : g_tasks)
    {
        if (entry.task.running && startsWith(key, prefix))
            return true;
    }
    return false;
}

std::vector<std::string> gui::runningWork()
{
    std::set<int> found;
    for (const auto& [key, entry] : g_tasks)
        if (entry.task.running)
            found.insert(workOf(key));
    found.erase(-1);
    std::vector<std::string> says;
    for (int work : found)
        says.push_back(WORK[work].says);
    return says;
}

void gui::resetTasks()
{
    abandonAll();
    g_tasks.clear();
    g_watchedJobs.clear(); // a build that goes on is found again
    g_changed.tell("");
}

Signal<std::string>& gui::tasksChanged() { return g_changed; }

void gui::refreshDoctor() { start("doctor", {"doctor"}, {}, Program::Engine, true); }

const json::Value& gui::doctorCheck(const std::string& id)
{
    const json::Value& checks = task("doctor").result["checks"];
    size_t i                  = 0;
    while (i < checks.size() && checks[i]["id"].str() != id)
        ++i;
    return checks[i];
}

// The list, and then the state of each game in it.
void gui::refreshGames()
{
    const auto readStates = [](const Task& t) {
        // A copy: each start tells the listeners, and the list may be read again in between.
        const json::Value found = t.result["games"];
        for (const json::Value& game : found.list())
        {
            // A profile with an error in it has no state.
            const std::string folder = game["folder"].str();
            if (game["error"].isNull() && !folder.empty())
                refreshGame(folder);
        }
    };
    start("games", {"games"}, readStates, Program::Engine, true);
}

void gui::refreshAll()
{
    refreshDoctor();
    refreshGames();
}

void gui::refreshGame(const std::string& folder)
{
    // A shader build goes on without the app, so there may be one to follow.
    const auto findBuild = [folder](const Task& t) {
        const json::Value& job = t.result["job"];
        if (!t.ok || job["state"].str() != "running" || running("watch:" + folder))
            return;
        if (g_watchedJobs.insert(folder + "/" + job["id"].str()).second)
            watchShaders(folder);
    };
    start("state:" + folder, {"state", folder}, findBuild, Program::Engine, true);
}

void gui::stopShaders(const std::string& folder)
{
    // While it starts there is nothing to stop yet, and without the starter it would go on unseen:
    // buildShaders() comes back here then.
    if (const std::string start = "shaders:" + folder; running(start))
    {
        g_tasks[start].task.stopAsked = true;
        g_changed.tell(start);
        return;
    }
    startTask("stop:" + folder, {"job-stop", folder});
}

bool gui::buildingShaders() { return anyRunning("shaders:") || anyRunning("watch:"); }

void gui::buildShaders(const std::string& folder)
{
    // One that runs, as far as is known, is not started again.
    if (task("state:" + folder).result["job"]["state"].str() == "running")
        return watchShaders(folder);
    startTask("shaders:" + folder, {"shaders", folder}, [folder](const Task& t) {
        const bool stopIt = t.stopAsked;
        if (t.ok)
            watchShaders(folder);
        if (stopIt) // also after a failure: the build may only have been slow to start
            stopShaders(folder);
    });
}
