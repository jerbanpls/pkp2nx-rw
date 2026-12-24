// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "tasks.hpp"

#include <iterator>
#include <map>
#include <set>
#include <unordered_map>
#include <utility>

namespace o2n::gui
{
namespace
{

// What there is to know of a task besides what the pages see.
struct Entry
{
    Task task;
    int job                      = 0; // to stop it; 0: none
    unsigned long long local     = 0; // the run of a task without a job; 0: none
    bool again                   = false; // asked for while it ran: runs once more
};

// By key. An entry stays where it is until resetTasks, so pages may keep a reference for as long
// as they do not wait.
std::unordered_map<std::string, Entry> g_tasks;
unsigned long long g_finished = 0; // counts the runs that ended
unsigned long long g_locals   = 0; // and the local ones that began
// Another checkout: what still comes from the commands before is not for these tasks.
int g_epoch = 0;

// Shader builds that were watched, as "folder/id": each only once by itself.
std::set<std::string> g_watchedJobs;

std::map<int, std::function<void(const std::string&)>> g_listeners;
int g_lastListener = 0;

bool startsWith(const std::string& s, const std::string& prefix)
{
    return s.rfind(prefix, 0) == 0;
}

// A listener may add and remove others, itself too.
void notify(const std::string& key)
{
    std::vector<int> ids;
    for (const auto& listener : g_listeners)
        ids.push_back(listener.first);
    for (int id : ids)
    {
        const auto it = g_listeners.find(id);
        if (it == g_listeners.end())
            continue;
        const auto tell = it->second;
        tell(key);
    }
}

// The result of the run before stays until there is another: a page keeps what it shows.
Task& begin(const std::string& key, const std::string& text = "")
{
    Task& t = g_tasks[key].task;
    Task next;
    next.running  = true;
    next.text     = text;
    next.ran      = t.ran;
    next.ok       = t.ok;
    next.finished = t.finished;
    next.result   = std::move(t.result);
    t             = std::move(next);
    return t;
}

void finish(Task& t, bool ok)
{
    t.running  = false;
    t.ran      = true;
    t.ok       = ok;
    t.finished = ++g_finished;
}

using Runner = int (*)(const std::vector<std::string>&, Call);
using Then   = std::function<void(const Task&)>;

// A state asked for while it is read is read once more after that (`repeats`): what changed may
// not be in the answer that comes. Any other command is not started twice.
void start(const std::string& key, const std::vector<std::string>& args, const Then& then,
           Runner runner, bool repeats)
{
    if (running(key))
    {
        g_tasks[key].again |= repeats;
        return;
    }
    begin(key);

    const auto current = [epoch = g_epoch]() { return epoch == g_epoch; };
    Call call;
    call.onProgress = [key, current](const json::Value& m) {
        if (!current())
            return;
        Task& t = g_tasks[key].task;
        t.text  = m["text"].str();
        t.left  = m["left"].str();
        t.unit  = m["unit"].str();
        t.total = m["total"].num();
        t.done  = m["done"].num();
        notify(key);
    };
    call.onResult = [key, current](const json::Value& data) {
        if (current())
            g_tasks[key].task.result = data;
    };
    call.onTrouble = [key, current](const Trouble& trouble) {
        if (!current())
            return;
        // Whatever a command says that was stopped here, that is why it failed.
        Task& t   = g_tasks[key].task;
        t.trouble = t.stopAsked ? Trouble{"stopped", "Stopped.", ""} : trouble;
    };
    call.onEnd = [key, args, then, runner, repeats, current](bool ok) {
        if (!current())
            return;
        Entry& e = g_tasks[key];
        e.job    = 0;
        finish(e.task, ok);
        notify(key);
        if (then)
            then(g_tasks[key].task);
        // Looked up again: `then` may have reset all tasks.
        if (std::exchange(g_tasks[key].again, false))
            start(key, args, then, runner, repeats);
    };

    notify(key);
    const int job = runner(args, std::move(call));
    Entry& e      = g_tasks[key];
    if (!e.job && e.task.running) // it may have failed, and run again, before this
        e.job = job;
}

} // namespace

const Task& task(const std::string& key)
{
    return g_tasks[key].task;
}

bool running(const std::string& key)
{
    const auto it = g_tasks.find(key);
    return it != g_tasks.end() && it->second.task.running;
}

void startTask(const std::string& key, const std::vector<std::string>& args, Then then)
{
    start(key, args, then, run, false);
}

void startFetchTask(const std::string& key, const std::vector<std::string>& args, Then then)
{
    start(key, args, then, runFetch, false);
}

unsigned long long beginLocalTask(const std::string& key, const std::string& text)
{
    if (running(key))
        return 0;
    begin(key, text);
    const unsigned long long number = ++g_locals;
    g_tasks[key].local              = number;
    notify(key);
    return number;
}

bool endLocalTask(const std::string& key, unsigned long long number, const Trouble& trouble)
{
    const auto it = g_tasks.find(key);
    if (!number || it == g_tasks.end() || it->second.local != number)
        return false; // all was reset since
    it->second.local = 0;
    it->second.task.trouble = trouble;
    finish(it->second.task, trouble.code.empty());
    notify(key);
    return true;
}

void stopTask(const std::string& key)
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
    {"nup:", "Extracting a NUP", false},
    {"build-app", "The build of PKP2NX", false},
    {"pull-logs", "Fetching the logs", true},
    {"lsfg-preview", "Checking experimental LSFG", false},
    {"lsfg-install", "Installing experimental LSFG", true},
    {"send-logs", "Sending the logs", true},
    {"push-settings", "Copying the settings app", true},
    {"loading-screen", "Setting the loading screen", true},
    {"card", "The connection test", true},
    {"setup-python", "Setting up the extractor's Python", false},
    {"bundled", "Setting up this app's version", false},
    {"adopt-local", "Taking over the games' paths", false},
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

bool isCardTask(const std::string& key)
{
    const int work = workOf(key);
    return work >= 0 && WORK[work].onCard;
}

bool cardBusy()
{
    for (const auto& [key, entry] : g_tasks)
    {
        if (entry.task.running && isCardTask(key))
            return true;
    }
    return false;
}

bool anyRunning(const std::string& prefix)
{
    for (const auto& [key, entry] : g_tasks)
    {
        if (entry.task.running && startsWith(key, prefix))
            return true;
    }
    return false;
}

std::vector<std::string> runningWork()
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

void resetTasks()
{
    stopAll();
    ++g_epoch;
    g_tasks.clear();
    notify("");
}

TaskListener::TaskListener(std::function<void(const std::string& key)> f) : id(++g_lastListener)
{
    g_listeners.emplace(id, std::move(f));
}

TaskListener::~TaskListener()
{
    g_listeners.erase(id);
}

void refreshDoctor()
{
    start("doctor", {"doctor"}, {}, run, true);
}

const json::Value& doctorCheck(const std::string& id)
{
    const json::Value& checks = task("doctor").result["checks"];
    size_t i                  = 0;
    while (i < checks.size() && checks[i]["id"].str() != id)
        ++i;
    return checks[i];
}

void refreshGames()
{
    const auto readStates = [](const Task& t) {
        const json::Value& games = t.result["games"];
        for (size_t i = 0; i < games.size(); ++i)
        {
            // A profile with an error in it has no state.
            const std::string folder = games[i]["folder"].str();
            if (games[i]["error"].isNull() && !folder.empty())
                refreshGame(folder);
        }
    };
    start("games", {"games"}, readStates, run, true);
}

void refreshGame(const std::string& folder)
{
    // A shader build goes on without the app, so there may be one to follow.
    const auto findBuild = [folder](const Task& t) {
        const json::Value& job = t.result["job"];
        if (!t.ok || job["state"].str() != "running" || running("watch:" + folder))
            return;
        if (g_watchedJobs.insert(folder + "/" + job["id"].str()).second)
            watchShaders(folder);
    };
    start("state:" + folder, {"state", folder}, findBuild, run, true);
}

void watchShaders(const std::string& folder)
{
    const auto over = [folder](const Task&) { refreshGame(folder); };
    startTask("watch:" + folder, {"job-watch", folder}, over);
}

void buildShaders(const std::string& folder)
{
    const bool builds = task("state:" + folder).result["job"]["state"].str() == "running";
    if (builds)
    {
        watchShaders(folder);
        return;
    }
    const auto begun = [folder](const Task& t) {
        if (t.ok)
            watchShaders(folder);
    };
    startTask("shaders:" + folder, {"shaders", folder}, begun);
}

} // namespace o2n::gui
