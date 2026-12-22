// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "tasks.hpp"

#include "engine.hpp"

#include <map>
#include <set>
#include <unordered_map>

namespace o2n::gui
{
namespace
{

int g_epoch                         = 0;
unsigned long long g_finishSeq      = 0;
unsigned long long g_localSeq       = 0;
int g_nextListenerId                = 0;

std::unordered_map<std::string, Task> g_tasks;
std::unordered_map<std::string, int> g_jobIds;
std::unordered_map<std::string, unsigned long long> g_localRuns;
std::set<std::string> g_pendingReruns;
std::set<std::string> g_watchedJobs;
std::map<int, std::function<void(const std::string&)>> g_listeners;

bool startsWith(const std::string& s, const char* prefix)
{
    return s.rfind(prefix, 0) == 0;
}

void notify(const std::string& key)
{
    std::vector<int> ids;
    ids.reserve(g_listeners.size());
    for (const auto& [id, _] : g_listeners)
        ids.push_back(id);

    for (int id : ids)
    {
        auto it = g_listeners.find(id);
        if (it == g_listeners.end())
            continue;
        auto cb = it->second;
        if (cb)
            cb(key);
    }
}

void resetRunFields(Task& t)
{
    t.running   = true;
    t.stopAsked = false;
    t.done      = 0.0;
    t.total     = 0.0;
    t.unit.clear();
    t.text.clear();
    t.left.clear();
    t.code.clear();
    t.error.clear();
    t.fix.clear();
}

void startEngineTask(const std::string& key, const std::vector<std::string>& args,
                     std::function<void(const Task&)> then, bool fetch, bool rerunnable)
{
    if (running(key))
    {
        if (rerunnable)
            g_pendingReruns.insert(key);
        return;
    }

    int epoch = g_epoch;
    Task& t   = g_tasks[key];
    resetRunFields(t);

    Call call;
    call.progress = [key, epoch](const json::Value& line) {
        if (epoch != g_epoch)
            return;
        Task& entry = g_tasks[key];
        entry.done  = line["done"].num(0.0);
        entry.total = line["total"].num(0.0);
        entry.unit  = line["unit"].str();
        entry.text  = line["text"].str();
        entry.left  = line["left"].str();
        notify(key);
    };
    call.result = [key, epoch](const json::Value& data) {
        if (epoch != g_epoch)
            return;
        g_tasks[key].result = data;
    };
    call.error = [key, epoch](const std::string& code, const std::string& text,
                              const std::string& fix) {
        if (epoch != g_epoch)
            return;
        Task& entry = g_tasks[key];
        if (entry.stopAsked)
        {
            entry.code  = "stopped";
            entry.error = "Stopped.";
            entry.fix.clear();
        }
        else
        {
            entry.code  = code;
            entry.error = text;
            entry.fix   = fix;
        }
    };
    call.done = [key, args, then, fetch, rerunnable, epoch](bool ok) {
        if (epoch != g_epoch)
            return;
        Task& entry    = g_tasks[key];
        entry.running  = false;
        entry.ran      = true;
        entry.ok       = ok;
        entry.finished = ++g_finishSeq;
        g_jobIds.erase(key);
        notify(key);
        if (then)
            then(entry);
        if (rerunnable && g_pendingReruns.erase(key) > 0)
            startEngineTask(key, args, then, fetch, true);
    };

    notify(key);
    int id = fetch ? runFetch(args, std::move(call)) : run(args, std::move(call));
    if (g_jobIds.find(key) == g_jobIds.end() && g_tasks[key].running)
        g_jobIds[key] = id;
}

} // namespace

const Task& task(const std::string& key)
{
    return g_tasks[key];
}

bool running(const std::string& key)
{
    auto it = g_tasks.find(key);
    return it != g_tasks.end() && it->second.running;
}

void startTask(const std::string& key, const std::vector<std::string>& args,
               std::function<void(const Task&)> then)
{
    startEngineTask(key, args, std::move(then), false, false);
}

void startFetchTask(const std::string& key, const std::vector<std::string>& args,
                    std::function<void(const Task&)> then)
{
    startEngineTask(key, args, std::move(then), true, false);
}

unsigned long long beginLocalTask(const std::string& key, const std::string& text)
{
    if (running(key))
        return 0;
    Task& t = g_tasks[key];
    resetRunFields(t);
    t.text = text;
    unsigned long long token = ++g_localSeq;
    g_localRuns[key]         = token;
    notify(key);
    return token;
}

bool endLocalTask(const std::string& key, unsigned long long runToken, const std::string& code,
                  const std::string& error, const std::string& fix)
{
    auto it = g_localRuns.find(key);
    if (it == g_localRuns.end() || it->second != runToken)
        return false;
    g_localRuns.erase(it);

    Task& t    = g_tasks[key];
    t.running  = false;
    t.ran      = true;
    t.ok       = code.empty();
    t.code     = code;
    t.error    = error;
    t.fix      = fix;
    t.finished = ++g_finishSeq;
    notify(key);
    return true;
}

void stopTask(const std::string& key)
{
    auto it = g_jobIds.find(key);
    if (it == g_jobIds.end())
        return;
    g_tasks[key].stopAsked = true;
    stop(it->second);
}

bool isCardTask(const std::string& key)
{
    return key == "card" || key == "pull-logs" || key == "send-logs" || key == "push-settings" ||
           key == "lsfg-install" || startsWith(key, "push:") || startsWith(key, "pull:") ||
           startsWith(key, "remove:");
}

bool cardBusy()
{
    for (const auto& [k, t] : g_tasks)
    {
        if (t.running && isCardTask(k))
            return true;
    }
    return false;
}

bool anyRunning(const std::string& prefix)
{
    for (const auto& [k, t] : g_tasks)
    {
        if (t.running && startsWith(k, prefix.c_str()))
            return true;
    }
    return false;
}

std::vector<std::string> runningWork()
{
    struct Entry
    {
        const char* prefix;
        const char* label;
    };
    static constexpr Entry kTable[] = {
        {"push:", "A copy to the console"},
        {"pull:", "Fetching the modules"},
        {"remove:", "Removing files from the console"},
        {"remove-local:", "Removing files"},
        {"nsp:", "A title build"},
        {"movies:", "Re-encoding movies"},
        {"nup:", "Extracting a NUP"},
        {"build-app", "The build of PKP2NX"},
        {"pull-logs", "Fetching the logs"},
        {"lsfg-preview", "Checking experimental LSFG"},
        {"lsfg-install", "Installing experimental LSFG"},
        {"send-logs", "Sending the logs"},
        {"push-settings", "Copying the settings app"},
        {"card", "The connection test"},
        {"setup-python", "Setting up the extractor's Python"},
        {"bundled", "Setting up this app's version"},
        {"adopt-local", "Taking over the games' paths"},
    };

    std::vector<std::string> out;
    for (const auto& entry : kTable)
    {
        if (anyRunning(entry.prefix))
            out.emplace_back(entry.label);
    }
    return out;
}

void resetTasks()
{
    stopAll();
    ++g_epoch;
    g_tasks.clear();
    g_jobIds.clear();
    g_localRuns.clear();
    g_pendingReruns.clear();
    notify("");
}

TaskListener::TaskListener(std::function<void(const std::string& key)> f)
    : id(++g_nextListenerId)
{
    g_listeners[id] = std::move(f);
}

TaskListener::~TaskListener()
{
    g_listeners.erase(id);
}

void refreshDoctor()
{
    startEngineTask("doctor", {"doctor"}, {}, false, true);
}

void refreshGames()
{
    startEngineTask(
        "games", {"games"},
        [](const Task& t) {
            const auto& list = t.result["games"];
            for (size_t i = 0; i < list.size(); ++i)
            {
                std::string folder = list[i]["folder"].str();
                if (!folder.empty() && list[i]["error"].isNull())
                    refreshGame(folder);
            }
        },
        false, true);
}

void refreshGame(const std::string& folder)
{
    startEngineTask(
        "state:" + folder, {"state", folder},
        [folder](const Task& t) {
            if (!t.ok)
                return;
            const auto& job = t.result["job"];
            std::string jid = job["job_id"].str();
            if (job["state"].str() == "running" && !running("watch:" + folder))
            {
                if (g_watchedJobs.insert(folder + "/" + jid).second)
                    watchShaders(folder);
            }
        },
        false, true);
}

void watchShaders(const std::string& folder)
{
    startTask("watch:" + folder, {"job-watch", folder},
              [folder](const Task&) { refreshGame(folder); });
}

void buildShaders(const std::string& folder)
{
    if (task("state:" + folder).result["job"]["state"].str() == "running")
    {
        watchShaders(folder);
        return;
    }
    startTask("shaders:" + folder, {"shaders", folder}, [folder](const Task& t) {
        if (t.ok)
            watchShaders(folder);
    });
}

} // namespace o2n::gui
