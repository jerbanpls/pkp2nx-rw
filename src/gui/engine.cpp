// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "engine.hpp"

#include "desk.hpp"
#include "paths.hpp"
#include "proc.hpp"

#include <algorithm>
#include <atomic>
#include <borealis.hpp>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <optional>
#include <regex>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

using namespace o2n;
using namespace o2n::gui;

namespace
{

constexpr size_t kMaxLogLines = 3000;

#ifdef _WIN32
constexpr const char* kSystemPython[] = {"py", "-3"};
#else
constexpr const char* kSystemPython[] = {"python3"};
#endif

// The interpreter in the folder of a Python that comes with the app.
#ifdef _WIN32
constexpr const char* kOwnPython = "python.exe";
#else
constexpr const char* kOwnPython = "bin/python3";
#endif

// Where the system keeps what an app stores: the folder a variable names, else one in the user's
// home. The app has a folder of its own in there.
struct SystemFolder
{
    const char* variable;
    const char* inHome;
};
#ifdef _WIN32
constexpr SystemFolder kForSettings{"APPDATA", ""}, kForData{"LOCALAPPDATA", ""};
constexpr const char *kHome = "USERPROFILE", *kAppFolder = "Ounce2NX";
#elif defined(__APPLE__)
constexpr SystemFolder kForSettings{"", "/Library/Application Support"}, kForData = kForSettings;
constexpr const char *kHome = "HOME", *kAppFolder = "Ounce2NX";
#else
constexpr SystemFolder kForSettings{"XDG_CONFIG_HOME", "/.config"};
constexpr SystemFolder kForData{"XDG_DATA_HOME", "/.local/share"};
constexpr const char *kHome = "HOME", *kAppFolder = "ounce2nx";
#endif

// Where the version that comes with the app can be, seen from the folder above the program's.
constexpr const char* kPayloadPlaces[] = {
    "share/ounce2nx/payload",
#ifdef __APPLE__
    "Resources/share/ounce2nx/payload",
#endif
};

// A command that runs: its process, and the thread that reads what it says.
struct Job
{
    int id = 0;
    Process proc;
    std::thread worker;
    std::atomic<bool> stopAsked{false};
    std::atomic<bool> finished{false}; // the last thing its thread says

    void stop()
    {
        stopAsked = true;
        proc.stop();
    }
};

// All of this belongs to the UI thread.
std::deque<LogLine> g_log;
Settings g_settings;
json::Value g_hello; // of the checkout in use, null before the first command

std::mutex g_jobsMutex;
std::vector<std::shared_ptr<Job>> g_jobs; // those that ended go when the next one starts
int g_nextJobId = 1;
int g_generation = 0; // UI thread; abandonAll starts a new one, and older commands are not heard

// A variable of the app's environment; empty when it is not there.
std::string getEnv(const char* name)
{
#ifdef _WIN32
    const wchar_t* value = _wgetenv(std::wstring(name, name + std::strlen(name)).c_str());
    return value ? toUtf8(value) : "";
#else
    const char* value = std::getenv(name);
    return value ? value : "";
#endif
}

std::string joinArgs(const std::vector<std::string>& args)
{
    std::string out;
    for (size_t i = 0; i < args.size(); ++i)
    {
        if (i > 0)
            out.push_back(' ');
        out += args[i];
    }
    return out;
}

bool isRegularFile(const std::filesystem::path& p)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec);
}

std::filesystem::path exePath()
{
#ifdef _WIN32
    std::wstring buf(32768, L'\0');
    DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (n == 0 || n >= buf.size())
        return {};
    buf.resize(n);
    return std::filesystem::path(buf);
#elif defined(__APPLE__)
    std::string path(4096, '\0');
    uint32_t room = static_cast<uint32_t>(path.size());
    if (_NSGetExecutablePath(path.data(), &room) != 0)
        return {};
    return std::filesystem::path(path.c_str());
#else
    std::error_code unknown; // then the path is empty
    return std::filesystem::read_symlink("/proc/self/exe", unknown);
#endif
}

std::filesystem::path portableDataDir()
{
    static const std::filesystem::path cached = []() -> std::filesystem::path {
        std::string envDir = getEnv("O2N_DATA_DIR");
        if (!envDir.empty())
            return std::filesystem::absolute(fromUtf8(envDir)).lexically_normal();

        std::string dir = appDir();
        if (dir.empty())
            return {};
        std::filesystem::path ad = fromUtf8(dir);
        if (isRegularFile(ad / "portable.txt"))
            return ad / "data";
#ifdef __APPLE__
        std::filesystem::path bundle = ad.parent_path().parent_path();
        if (bundle.extension() == ".app" && isRegularFile(bundle.parent_path() / "portable.txt"))
            return bundle.parent_path() / "data";
#endif
        return {};
    }();
    return cached;
}

// The app's folder for one or the other; a portable app has both beside it.
std::filesystem::path appFolder(const SystemFolder& system)
{
    const std::filesystem::path beside = portableDataDir();
    if (!beside.empty())
        return beside;
    const std::string named = getEnv(system.variable);
    return fromUtf8(named.empty() ? getEnv(kHome) + system.inHome : named) / kAppFolder;
}

// What lies in a folder, as far as it can be read.
std::vector<std::filesystem::path> entries(const std::filesystem::path& folder)
{
    std::vector<std::filesystem::path> found;
    std::error_code ec; // a folder that is not there has nothing in it
    for (std::filesystem::directory_iterator at(folder, ec), end; !ec && at != end; at.increment(ec))
        found.push_back(at->path());
    return found;
}

// When a game was last set up in a checkout. Nothing without one.
std::optional<std::filesystem::file_time_type> gamesChanged(const std::filesystem::path& checkout)
{
    std::optional<std::filesystem::file_time_type> last;
    for (const auto& game : entries(checkout / "games"))
    {
        const auto config = game / "local.ini";
        std::error_code ec;
        const auto changed = std::filesystem::last_write_time(config, ec);
        if (!ec && isRegularFile(config))
            last = std::max(last.value_or(changed), changed);
    }
    return last;
}

// The checkout a folder lies in, looking a few folders up. Empty when it is in none.
std::string checkoutAround(std::filesystem::path folder)
{
    for (int up = 0; up < 5 && !folder.empty(); ++up)
    {
        const std::string here = toUtf8(folder);
        if (!enginePath(here).empty())
            return here;
        folder = folder.parent_path();
    }
    return {};
}

// Nothing when the file cannot be read, a null value when it is not JSON.
std::optional<json::Value> readJson(const std::filesystem::path& file)
{
    std::ifstream in(file);
    if (!in)
        return std::nullopt;
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return json::parse(text).value_or(json::Value{});
}

Payload readPayload()
{
    const std::string app = appDir();
    if (app.empty())
        return {};
    std::filesystem::path folder;
    for (const char* place : kPayloadPlaces)
    {
        folder = fromUtf8(app).parent_path() / place;
        if (isRegularFile(folder / "payload.json"))
            break;
        folder.clear();
    }
    if (folder.empty())
        return {};

    const json::Value about = readJson(folder / "payload.json").value_or(json::Value{});
    const std::string owner = about["owner"].str(), name = about["repo"].str();
    Payload own;
    own.dir    = toUtf8(folder);
    own.python = about["python"].str();
    own.commit = about["commit"].str();
    if (own.commit.size() != 40)
        own.commit.clear();
    if (!owner.empty() && !name.empty())
        own.repo = owner + "/" + name;
    if (!name.empty() && !own.commit.empty())
        own.checkout =
            toUtf8(fromUtf8(dataDir()) / "checkouts" / fromUtf8(name + "-" + own.commit.substr(0, 12)));
    return own;
}

// What the downloader noted about a checkout it made: owner, repo, commit, origin.
std::optional<json::Value> downloadNote(const std::string& repo)
{
    return repo.empty() ? std::nullopt : readJson(fromUtf8(repo) / ".o2n-source.json");
}

// The entry in settings().trusted that a downloaded checkout needs, for the version it has now.
// Empty for one that needs none.
std::string trustMark(const std::string& repo)
{
    const std::string commit = checkoutCommit(repo);
    return commit.empty() ? commit : repo + "|" + commit;
}

bool isQuietCommand(const std::vector<std::string>& args)
{
    if (args.empty())
        return false;
    const std::string& c = args[0];
    return c == "doctor" || c == "games" || c == "state" || c == "job-status" || c == "hello" ||
           c == "movies-check";
}

// Writes a line of a command to the log (UI thread only), under its command line.
void logLine(const Call& call, LogLevel level, const std::string& text)
{
    if (call.unlogged && !call.unlogged->empty())
        addLog(LogLevel::Command, std::exchange(*call.unlogged, {}));
    addLog(level, text);
}

// The app's side of a command, for the UI thread. The log gets everything; the callbacks nothing
// more once the views they are for are gone (abandonAll).
struct Listener
{
    Call call;
    const std::string checkout; // the one the command is for, "" for the download helper
    const int generation = g_generation;

    Listener(Call c, std::string repo) : call(std::move(c)), checkout(std::move(repo)) {}
    bool wanted() const { return generation == g_generation; }

    void log(LogLevel level, const std::string& text) const { logLine(call, level, text); }
    void tell(const Trouble& trouble) const
    {
        if (wanted() && call.onTrouble)
            call.onTrouble(trouble);
    }
    // A failure the app found itself. What to do about it is for the page, not for the log.
    void fail(const Trouble& trouble) const
    {
        log(LogLevel::Error, trouble.text);
        tell(trouble);
    }
    void end(bool ok) const
    {
        if (wanted() && call.onEnd)
            call.onEnd(ok);
    }

    // A message of the engine's.
    void hear(const std::string& type, const json::Value& m) const
    {
        if (type == "progress")
        {
            if (wanted() && call.onProgress)
                call.onProgress(m);
        }
        else if (type == "log")
        {
            log(m["level"].str() == "warn" ? LogLevel::Warn : LogLevel::Info, m["text"].str());
        }
        else if (type == "result")
        {
            if (wanted() && call.onResult)
                call.onResult(m["data"]);
        }
        else if (type == "error")
        {
            const Trouble trouble{m["code"].str(), m["text"].str(), m["fix"].str()};
            log(LogLevel::Error, trouble.text);
            if (!trouble.fix.empty())
                log(LogLevel::Fix, trouble.fix);
            tell(trouble);
        }
        else if (type == "hello")
        {
            // Another checkout may be chosen by now.
            if (m["engine"].str() == "o2n-engine" && checkout == g_settings.repo && wanted())
                g_hello = m;
        }
    }
};

// Reads a started command to its end (its own thread). True if it said how it went: with "end",
// or by a protocol this app does not know, which ends it.
bool follow(Job& job, const std::shared_ptr<const Listener>& app, bool& ok)
{
    bool greeted = false, ended = false;
    while (const auto line = job.proc.readLine())
    {
        if (line->empty())
            continue;
        json::Value message = json::parse(*line).value_or(json::Value{});
        if (message["t"].isNull())
        {
            // Not for the app: something Python printed, a traceback.
            brls::sync([app, text = redact(*line)]() { app->log(LogLevel::Warn, text); });
            continue;
        }
        const std::string type = message["t"].str();
        if (!greeted)
        {
            const std::string protocol = message["protocol"].str();
            if (type != "hello" || std::atoi(protocol.c_str()) != PROTOCOL_MAJOR)
            {
                job.proc.stop();
                const std::string text = "This checkout's engine speaks protocol " +
                                         (protocol.empty() ? "(none)" : protocol) + "; this app understands " +
                                         std::to_string(PROTOCOL_MAJOR) + ".x.";
                brls::sync([app, text]() {
                    app->fail({"protocol", text, "Use the app release that matches this checkout."});
                });
                ok = false;
                return true;
            }
            greeted = true;
        }
        if (type == "end")
        {
            ended = true;
            ok    = message["ok"].truthy();
        }
        else
        {
            brls::sync([app, type, message = std::move(message)]() { app->hear(type, message); });
        }
    }
    return ended;
}

void work(Job& job, const Command& command, const std::shared_ptr<const Listener>& app)
{
    const std::string why = job.proc.start(command);
    if (!why.empty())
    {
        brls::sync([app, why]() {
            app->log(LogLevel::Error, why);
            app->tell({"no_python", "Python could not be started (" + why + ").",
                       "Install Python 3.10 or newer, or set its path under Setup."});
            app->end(false);
        });
        return;
    }
    if (job.stopAsked) // while it started
        job.proc.stop();

    bool ok            = false;
    const bool said    = follow(job, app, ok);
    const int exitCode = job.proc.wait();
    const bool stopped = job.stopAsked;
    brls::sync([app, ok, said, stopped, exitCode]() {
        if (!said && stopped)
        {
            app->log(LogLevel::Info, "Stopped.");
            app->tell({"stopped", "Stopped.", ""});
        }
        else if (!said)
        {
            app->fail(
                {"engine_stopped",
                 "The engine stopped without an answer (exit " + std::to_string(exitCode) + ").",
                 "The Activity page shows what it printed."});
        }
        app->end(ok);
    });
}

int spawnJob(Command command, std::string checkout, Call call)
{
    auto app = std::make_shared<const Listener>(std::move(call), std::move(checkout));
    auto job = std::make_shared<Job>();
    {
        std::lock_guard<std::mutex> lock(g_jobsMutex);
        // The threads of commands that ended are joined here.
        const auto over = std::stable_partition(g_jobs.begin(), g_jobs.end(),
                                                [](const auto& j) { return !j->finished; });
        for (auto it = over; it != g_jobs.end(); ++it)
        {
            if ((*it)->worker.joinable())
                (*it)->worker.join();
        }
        g_jobs.erase(over, g_jobs.end());
        job->id = g_nextJobId++;
        g_jobs.push_back(job);
    }
    job->worker = std::thread([job, app, command = std::move(command)]() {
        work(*job, command, app);
        job->finished = true;
    });
    return job->id;
}

// The keys of desktop.ini in the order they are written; "trusted" can be there several times.
constexpr struct
{
    const char* key;
    std::string Settings::*value;
    bool asTyped = false; // blanks at its ends belong to it
} kSettings[] = {
    {"repo", &Settings::repo},
    {"python", &Settings::python},
    {"adopt_from", &Settings::adoptFrom},
    {"via", &Settings::via},
    {"card_folder", &Settings::cardFolder},
    {"host", &Settings::host},
    {"port", &Settings::port},
    {"user", &Settings::user, true},
    {"pass", &Settings::pass, true},
    {"keys", &Settings::keys},
    {"work", &Settings::work},
    {"output", &Settings::output},
    {"threads", &Settings::threads},
    {"memory", &Settings::memory},
    {"best_of_two", &Settings::bestOfTwo},
    {"look", &Settings::look},
    {"fix_pack", &Settings::fixPack},
    {"experimental", &Settings::experimental},
    {"test_builds", &Settings::testBuilds},
    {"saves_first", &Settings::savesFirst},
    {"auto_update", &Settings::autoUpdate},
    {"view", &Settings::view},
};

// A command that cannot even start.
int refuse(const Call& call, const Trouble& trouble, bool logged = true)
{
    if (logged)
        logLine(call, LogLevel::Error, trouble.text);
    if (call.onTrouble)
        call.onTrouble(trouble);
    if (call.onEnd)
        call.onEnd(false);
    return 0;
}

// Isolated: neither the environment nor the folder it starts in can add modules.
void addScript(std::vector<std::string>& cmd, const std::string& script)
{
    cmd.insert(cmd.end(), {"-I", "-X", "utf8", script});
}

// Calls f for each command that still runs.
template <typename F>
void eachRunning(F f)
{
    std::lock_guard<std::mutex> lock(g_jobsMutex);
    for (const auto& job : g_jobs)
    {
        if (!job->finished)
            f(*job);
    }
}

} // namespace

Settings& gui::settings()
{
    return g_settings;
}

std::string gui::appDir()
{
    auto p = exePath();
    return p.empty() ? std::string{} : toUtf8(p.parent_path());
}

std::string gui::settingsFile()
{
    return toUtf8(appFolder(kForSettings) / "desktop.ini");
}

std::string gui::dataDir()
{
    return toUtf8(appFolder(kForData));
}

Settings gui::readSettings()
{
    Settings found;
    std::ifstream in(fromUtf8(settingsFile()));
    for (std::string line; std::getline(in, line);)
    {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const size_t eq = line.find('=');
        if (eq == std::string::npos || trimmed(line)[0] == '#')
            continue;
        const std::string key   = trimmed(line.substr(0, eq));
        const std::string typed = line.substr(line.compare(eq, 2, "= ") == 0 ? eq + 2 : eq + 1);
        const std::string value = trimmed(typed);
        if (key == "trusted" && !value.empty())
            found.trusted.push_back(value);
        for (const auto& known : kSettings)
        {
            if (key == known.key)
                found.*known.value = known.asTyped ? typed : value;
        }
    }
    return found;
}

namespace
{

// Written beside the old file, which stays as it is if that fails. Why it did, or nothing.
std::string writeSettings()
{
    const auto file = fromUtf8(settingsFile());
    auto fresh      = file;
    fresh += ".tmp";

    std::error_code failed;
    std::filesystem::create_directories(file.parent_path(), failed); // seen when it is written
    std::ofstream out(fresh, std::ios::trunc);
    if (!out)
        return "cannot write " + toUtf8(fresh);
    out << "# Ounce2NX desktop app settings. The keyset's path only, never keys.\n";
    for (const auto& known : kSettings)
        out << known.key << " = " << g_settings.*known.value << "\n";
    for (const auto& checkout : g_settings.trusted)
        out << "trusted = " << checkout << "\n";
    out.close();
    if (!out)
    {
        std::filesystem::remove(fresh, failed);
        return "cannot write " + toUtf8(fresh);
    }
    std::filesystem::rename(fresh, file, failed);
    if (!failed)
        return {};
    const std::string why = "cannot write " + toUtf8(file) + ": " + failed.message();
    std::filesystem::remove(fresh, failed);
    return why;
}

} // namespace

void gui::saveSettings()
{
    static bool told      = false;
    const std::string why = writeSettings();
    if (why.empty())
        return;
    addLog(LogLevel::Error, "The app's settings were not saved: " + why);
    if (std::exchange(told, true))
        return;
    brls::sync([why]() {
        desk::alert("Settings Not Saved",
                    "What you change in the app works until you close it, then it is lost: " + why +
                        ". Make room on that drive, or let the app write to that folder.");
    });
}

// Of those the app downloaded, but for one, which may be named by another path.
std::string gui::newestCheckoutWithGames(const std::string& exclude)
{
    const auto excluded   = fromUtf8(exclude);
    const auto isExcluded = [&excluded](const std::filesystem::path& checkout) {
        std::error_code missing; // then they are not the same
        return checkout.lexically_normal() == excluded.lexically_normal() ||
               std::filesystem::equivalent(checkout, excluded, missing);
    };

    std::string newest;
    std::optional<std::filesystem::file_time_type> last;
    for (const auto& checkout : entries(fromUtf8(dataDir()) / "checkouts"))
    {
        const auto changed = isExcluded(checkout) ? std::nullopt : gamesChanged(checkout);
        if (changed && (!last || *changed > *last))
        {
            last   = changed;
            newest = toUtf8(checkout);
        }
    }
    return newest;
}

std::string gui::checkoutCommit(const std::string& repo)
{
    const auto note = downloadNote(repo);
    if (!note)
        return {};
    const std::string commit = (*note)["commit"].str();
    return commit.empty() ? "?" : commit;
}

std::string gui::checkoutSource(const std::string& repo)
{
    const auto note = downloadNote(repo);
    if (!note)
        return {};
    const std::string commit = (*note)["commit"].str();
    if (commit.empty())
        return "an unknown place (the note about its download is damaged)";
    const auto named = [&note](const char* key) {
        const std::string value = (*note)[key].str();
        return value.empty() ? "?" : value;
    };
    return named("owner") + "/" + named("repo") + " at " + commit.substr(0, 12);
}

std::string gui::checkoutOrigin(const std::string& repo)
{
    const auto note = downloadNote(repo);
    return note ? (*note)["origin"].str() : "";
}

bool gui::checkoutTrusted(const std::string& repo)
{
    const std::string mark = trustMark(repo);
    const auto& given      = g_settings.trusted;
    return mark.empty() || std::find(given.begin(), given.end(), mark) != given.end();
}

// For the version it has now; one confirmed before does not count any more.
void gui::trustCheckout(const std::string& repo)
{
    if (checkoutTrusted(repo))
        return;
    std::vector<std::string> kept;
    for (const std::string& mark : g_settings.trusted)
    {
        if (mark.rfind(repo + "|", 0) != 0)
            kept.push_back(mark);
    }
    kept.push_back(trustMark(repo));
    g_settings.trusted = std::move(kept);
    saveSettings();
}

std::string gui::enginePath(const std::string& repo)
{
    if (repo.empty())
        return {};
    auto p = fromUtf8(repo) / "tools/engine/o2n_engine.py";
    return isRegularFile(p) ? toUtf8(p) : std::string{};
}

// The checkout this app was built in or is started from. One that brings its own version along
// does not look for any.
std::string gui::findRepo()
{
    if (!payload().dir.empty())
        return {};
    const std::string here = checkoutAround(fromUtf8(appDir()));
    std::error_code gone; // the folder it was started in: then the path is empty
    return here.empty() ? checkoutAround(std::filesystem::current_path(gone)) : here;
}

std::vector<std::string> gui::pythonCommand()
{
    // The one named under Setup, else the system's.
    if (g_settings.python.empty())
        return {std::begin(kSystemPython), std::end(kSystemPython)};
    return {g_settings.python};
}

const Payload& gui::payload()
{
    static const Payload own = readPayload();
    return own;
}

bool gui::checkoutHasRuntime(const std::string& repo)
{
    return !repo.empty() && isRegularFile(fromUtf8(repo) / "build/pkp2nx-game.nso");
}

// Whether the version that comes with the app is unpacked whole: nothing has to be downloaded or
// built then. The record of its tools names every file that has to be there.
bool gui::bundledToolsReady()
{
    const std::string& python = payload().python;
    const auto checkout       = fromUtf8(payload().checkout);
    const auto record         = readJson(checkout / "external/toolkit.json").value_or(json::Value{});
    const auto& files         = record["files"].members();
    return !python.empty() && !files.empty() &&
           std::all_of(files.begin(), files.end(), [&](const auto& file) {
               return isRegularFile(checkout / fromUtf8(file.first));
           }) &&
           isRegularFile(fromUtf8(dataDir()) / "python" / fromUtf8(python) / kOwnPython);
}

std::string gui::ffmpegProgram()
{
#ifdef _WIN32
    const char* exe = "ffmpeg.exe";
#else
    const char* exe = "ffmpeg";
#endif
    if (!g_settings.repo.empty())
    {
        auto p = fromUtf8(g_settings.repo) / "external/bin/ffmpeg" / exe;
        if (isRegularFile(p))
            return toUtf8(p);
    }
    return exe;
}

std::string gui::helperFile(const std::string& name)
{
    const std::string app = appDir();
    if (app.empty())
        return {};
    const std::filesystem::path beside = fromUtf8(app);
    for (const auto& folder : {
             beside / "engine",
#ifdef __APPLE__
             beside.parent_path() / "Resources/engine",
#endif
         })
    {
        if (isRegularFile(folder / fromUtf8(name)))
            return toUtf8(folder / fromUtf8(name));
    }
    return {};
}

namespace
{
// Why the chosen checkout may not run, if so.
std::optional<Trouble> refusal(const std::string& repo)
{
    if (repo.empty())
        return Trouble{"no_repo", "No PKP2NX checkout is chosen.", "Choose its folder under Setup."};
    if (enginePath(repo).empty())
        return Trouble{"repo_gone",
                       repo + " is no longer a PKP2NX checkout (it has no tools/engine/o2n_engine.py).",
                       "Choose its folder again under Setup, or another one."};
    if (!checkoutTrusted(repo))
        return Trouble{"untrusted",
                       "This checkout was downloaded from " + checkoutSource(repo) +
                           " and is not confirmed yet.",
                       "Confirm it under Setup before its code runs."};
    return std::nullopt;
}

// The settings the engine takes from its environment. What is not set there is left to it, and so
// to the environment the app itself was started with.
EnvList engineEnvironment()
{
    // A portable app works in its own folder, if nothing else is said anywhere.
    const auto folder = [](const char* name, const std::string& chosen, const char* beside) {
        const auto own = portableDataDir();
        return !chosen.empty() || own.empty() || !getEnv(name).empty() ? chosen : toUtf8(own / beside);
    };
    const auto flag   = [](const std::string& value) { return value == "on" ? "1" : ""; };
    const Settings& s = g_settings;
    EnvList all       = {
        {"O2N_KEYS", s.keys},
        {"O2N_WORK", folder("O2N_WORK", s.work, "work")},
        {"O2N_OUTPUT", folder("O2N_OUTPUT", s.output, "output")},
        {"O2N_SHADER_JOBS", s.threads},
        {"O2N_SHADER_MEM_GIB", s.memory},
        {"O2N_SHADER_BEST_OF_TWO", flag(s.bestOfTwo)},
        {"O2N_SHADER_FIX_PACK", flag(s.fixPack)},
        {"O2N_FTP_HOST", s.host},
        {"O2N_FTP_PORT", s.port},
        {"O2N_FTP_USER", s.user},
        {"O2N_FTP_PASS", s.pass},
    };
    all.erase(std::remove_if(all.begin(), all.end(), [](const auto& v) { return v.second.empty(); }),
              all.end());
    return all;
}

int runEngine(const std::vector<std::string>& args, Call call)
{
    const std::string& repo = g_settings.repo;
    const bool quiet        = isQuietCommand(args);
    if (quiet)
        call.unlogged = std::make_shared<std::string>(joinArgs(args));
    else
        addLog(LogLevel::Command, joinArgs(args));

    // What the app asks by itself fails too on a first start, with nothing chosen: no news for
    // the log.
    if (const auto trouble = refusal(repo))
        return refuse(call, *trouble, !quiet || !repo.empty());

    std::vector<std::string> cmd = pythonCommand();
    addScript(cmd, enginePath(repo));
    if (!g_settings.via.empty())
        cmd.insert(cmd.end(), {"--via", g_settings.via});
    cmd.insert(cmd.end(), args.begin(), args.end());

    return spawnJob({std::move(cmd), engineEnvironment(), repo}, repo, std::move(call));
}

int runFetcher(const std::vector<std::string>& args, Call call)
{
    addLog(LogLevel::Command, "download: " + joinArgs(args));
    const std::string fetcher = helperFile("o2n_fetch.py");
    if (fetcher.empty())
    {
        return refuse(call, {"no_fetcher",
                             "The download helper is missing (engine/o2n_fetch.py next to the app).",
                             "Install the app again."});
    }

    // The app's own version is set up with the Python that comes with it: there may be no other.
    std::vector<std::string> cmd = pythonCommand();
    if (!payload().dir.empty() && !args.empty() && args[0] == "bundled")
        cmd = {toUtf8(fromUtf8(payload().dir) / "python" / kOwnPython)};
    addScript(cmd, fetcher);
    cmd.insert(cmd.end(), args.begin(), args.end());

    std::string folder = dataDir();
    std::error_code failed;
    std::filesystem::create_directories(fromUtf8(folder), failed);
    if (failed)
        folder.clear();
    return spawnJob({std::move(cmd), {}, std::move(folder)}, {}, std::move(call));
}
} // namespace

int gui::run(Program program, const std::vector<std::string>& args, Call call)
{
    return program == Program::Engine ? runEngine(args, std::move(call)) : runFetcher(args, std::move(call));
}

void gui::stop(int id)
{
    eachRunning([id](Job& job) {
        if (job.id == id)
            job.stop();
    });
}

int gui::running()
{
    int count = 0;
    eachRunning([&count](Job&) { ++count; });
    return count;
}

void gui::abandonAll()
{
    ++g_generation;
    eachRunning([](Job& job) { job.stop(); });
    g_hello = {};
}

void gui::shutdown()
{
    abandonAll();
    // Joined without the lock, as a thread may need it to end.
    std::vector<std::shared_ptr<Job>> jobs;
    {
        std::lock_guard<std::mutex> lock(g_jobsMutex);
        jobs.swap(g_jobs);
    }
    for (const auto& job : jobs)
    {
        if (job->worker.joinable())
            job->worker.join();
    }
}

const json::Value& gui::hello()
{
    return g_hello;
}

// -1 while the engine has not said it.
int gui::protocolMinor()
{
    const std::string protocol = g_hello["protocol"].str();
    const size_t dot           = protocol.find('.');
    return dot == std::string::npos ? -1 : std::atoi(protocol.c_str() + dot + 1);
}

std::string gui::redact(const std::string& text)
{
    // What names a person's console or game, and what stands there instead.
    struct Private
    {
        std::regex found;
        const char* instead;
    };
    static const Private kPrivate[] = {
        {std::regex(R"(\b\d{1,3}(?:\.\d{1,3}){3}\b)"), "<ip>"},
        {std::regex(R"(\bXA[A-Z]\d{8,}\b)"), "<serial>"},
        {std::regex(R"(\b(?:0x)?0100[0-9A-Fa-f]{12}\b)"), "<tid>"},
    };
    std::string clean = text;
    for (const auto& kind : kPrivate)
        clean = std::regex_replace(clean, kind.found, kind.instead);
    static const std::string home = getEnv(kHome);
    return withoutHome(clean, home);
}

namespace
{
// The local time of day, as the Activity page shows it.
std::string clockNow()
{
    const std::time_t seconds = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &seconds);
#else
    localtime_r(&seconds, &local);
#endif
    char text[16];
    std::strftime(text, sizeof(text), "%H:%M:%S", &local);
    return text;
}

Signal<> g_logChanged;
} // namespace

// Kept redacted, the newest kMaxLogLines of them.
void gui::addLog(LogLevel level, const std::string& text)
{
    const std::string when = clockNow();
    g_log.push_back({level, redact(text), when});
    if (g_log.size() > kMaxLogLines)
        g_log.erase(g_log.begin(), g_log.end() - kMaxLogLines);
    g_logChanged.tell();
}

void gui::clearLog()
{
    g_log.clear();
    g_logChanged.tell();
}

Signal<>& gui::logChanged() { return g_logChanged; }

const std::deque<LogLine>& gui::logLines() { return g_log; }
