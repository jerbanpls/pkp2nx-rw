// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "engine.hpp"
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
#include <regex>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace o2n::gui
{
namespace
{

constexpr size_t kMaxLogLines = 3000;

#ifdef _WIN32
constexpr const char* kSystemPython[] = {"py", "-3"};
#else
constexpr const char* kSystemPython[] = {"python3"};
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
    std::atomic<bool> finished{false};

    void stop()
    {
        stopAsked = true;
        proc.stop();
    }
};

Settings g_settings;
json::Value g_hello;
std::deque<LogLine> g_log;
std::function<void()> g_logListener;

std::mutex g_jobsMutex;
std::vector<std::shared_ptr<Job>> g_jobs;
int g_nextJobId = 1;
std::atomic<int> g_generation{0};

std::filesystem::path fromUtf8(const std::string& s)
{
#if defined(_WIN32) && defined(__cpp_char8_t)
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
#else
    return std::filesystem::u8path(s);
#endif
}

std::string toUtf8(const std::filesystem::path& p)
{
    auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

std::string getEnv(const char* name)
{
#ifdef _WIN32
    std::wstring wname(name, name + std::strlen(name));
    const wchar_t* val = _wgetenv(wname.c_str());
    if (!val || !val[0])
        return {};
    auto u = std::filesystem::path(val).u8string();
    return std::string(u.begin(), u.end());
#else
    const char* val = std::getenv(name);
    return (val && val[0]) ? std::string(val) : std::string{};
#endif
}

std::string trim(const std::string& s)
{
    auto ws = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    size_t a = 0;
    while (a < s.size() && ws(static_cast<unsigned char>(s[a])))
        ++a;
    size_t b = s.size();
    while (b > a && ws(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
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
    char buf[4096];
    uint32_t sz = sizeof(buf);
    if (_NSGetExecutablePath(buf, &sz) != 0)
        return {};
    return std::filesystem::path(buf);
#else
    std::error_code ec;
    auto p = std::filesystem::read_symlink("/proc/self/exe", ec);
    return ec ? std::filesystem::path{} : p;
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

const json::Value& payloadJson()
{
    static const json::Value cached = []() {
        json::Value v;
        std::string dir = payloadDir();
        if (dir.empty())
            return v;
        std::ifstream in(fromUtf8(dir) / "payload.json");
        if (!in)
            return v;
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (!json::parse(text, v))
            return json::Value{};
        return v;
    }();
    return cached;
}

bool isQuietCommand(const std::vector<std::string>& args)
{
    if (args.empty())
        return false;
    const std::string& c = args[0];
    return c == "doctor" || c == "games" || c == "state" || c == "job-status" || c == "hello" ||
           c == "movies-check";
}

// Writes a line of a command to the log (UI thread only). A background query keeps its command
// line in call.header; it is logged only once there is something to show under it.
void logLine(const Call& call, LogLevel level, const std::string& text)
{
    if (call.header && !call.header->empty())
        addLog(LogLevel::Command, std::exchange(*call.header, {}));
    addLog(level, text);
}

// The app's side of a command, for the UI thread. The log gets everything; the callbacks nothing
// more once the views they are for are gone (forgetViews).
struct Listener
{
    Call call;
    const int generation = g_generation;

    explicit Listener(Call c) : call(std::move(c)) {}
    bool wanted() const { return generation == g_generation; }

    void log(LogLevel level, const std::string& text) const { logLine(call, level, text); }
    void tell(const std::string& code, const std::string& text, const std::string& fix) const
    {
        if (wanted() && call.error)
            call.error(code, text, fix);
    }
    // A failure the app found itself. What to do about it is for the page, not for the log.
    void fail(const std::string& code, const std::string& text, const std::string& fix) const
    {
        log(LogLevel::Error, text);
        tell(code, text, fix);
    }
    void done(bool ok) const
    {
        if (wanted() && call.done)
            call.done(ok);
    }

    // A message of the engine's.
    void hear(const std::string& type, const json::Value& m) const
    {
        if (type == "progress")
        {
            if (wanted() && call.progress)
                call.progress(m);
        }
        else if (type == "log")
        {
            log(m["level"].str() == "warn" ? LogLevel::Warn : LogLevel::Info, m["text"].str());
        }
        else if (type == "result")
        {
            if (wanted() && call.result)
                call.result(m["data"]);
        }
        else if (type == "error")
        {
            const std::string text = m["text"].str(), fix = m["fix"].str();
            log(LogLevel::Error, text);
            if (!fix.empty())
                log(LogLevel::Fix, fix);
            tell(m["code"].str(), text, fix);
        }
        else if (type == "hello")
        {
            // The fetcher says hello too, and another checkout may be chosen by now.
            if (m["engine"].str() == "o2n-engine" && call.repo == g_settings.repo)
                g_hello = m;
        }
    }
};

// Reads a started command to its end (its own thread). True if it said how it went: with "end",
// or by a protocol this app does not know, which ends it.
bool follow(Job& job, const std::shared_ptr<const Listener>& app, bool& ok)
{
    bool greeted = false, ended = false;
    for (std::string line; job.proc.readLine(line);)
    {
        if (line.empty())
            continue;
        json::Value message;
        if (!json::parse(line, message) || message["t"].isNull())
        {
            // Not for the app: something Python printed, a traceback.
            brls::sync([app, text = redact(line)]() { app->log(LogLevel::Warn, text); });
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
                                         (protocol.empty() ? "(none)" : protocol) +
                                         "; this app understands " +
                                         std::to_string(PROTOCOL_MAJOR) + ".x.";
                brls::sync([app, text]() {
                    app->fail("protocol", text, "Use the app release that matches this checkout.");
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

void work(Job& job, const std::vector<std::string>& cmd, const EnvList& env, const std::string& cwd,
          const std::shared_ptr<const Listener>& app)
{
    std::string why;
    if (!job.proc.start(cmd, env, why, cwd))
    {
        brls::sync([app, why]() {
            app->log(LogLevel::Error, why);
            app->tell("no_python", "Python could not be started (" + why + ").",
                      "Install Python 3.10 or newer, or set its path under Setup.");
            app->done(false);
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
            app->tell("stopped", "Stopped.", "");
        }
        else if (!said)
        {
            app->fail("engine_stopped",
                      "The engine stopped without an answer (exit " + std::to_string(exitCode) + ").",
                      "The Activity page shows what it printed.");
        }
        app->done(ok);
    });
}

int spawnJob(std::vector<std::string> cmd, EnvList env, std::string cwd, Call call)
{
    auto app = std::make_shared<const Listener>(std::move(call));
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
    job->worker = std::thread(
        [job, app, cmd = std::move(cmd), env = std::move(env), cwd = std::move(cwd)]() {
            work(*job, cmd, env, cwd, app);
            job->finished = true;
        });
    return job->id;
}

// The keys of desktop.ini in the order they are written; "trusted" can be there several times.
constexpr struct
{
    const char* key;
    std::string Settings::*value;
} kSettings[] = {
    {"repo", &Settings::repo},
    {"python", &Settings::python},
    {"via", &Settings::via},
    {"host", &Settings::host},
    {"port", &Settings::port},
    {"user", &Settings::user},
    {"pass", &Settings::pass},
    {"keys", &Settings::keys},
    {"work", &Settings::work},
    {"output", &Settings::output},
    {"threads", &Settings::threads},
    {"memory", &Settings::memory},
    {"best_of_two", &Settings::bestOfTwo},
    {"fix_pack", &Settings::fixPack},
    {"experimental", &Settings::experimental},
    {"test_builds", &Settings::testBuilds},
    {"auto_update", &Settings::autoUpdate},
    {"view", &Settings::view},
};

// A command that cannot even start.
int refuse(const Call& call, const std::string& code, const std::string& text, const std::string& fix,
           bool logged = true)
{
    if (logged)
        logLine(call, LogLevel::Error, text);
    if (call.error)
        call.error(code, text, fix);
    if (call.done)
        call.done(false);
    return 0;
}

// Isolated: neither the environment nor the folder it starts in can add modules.
void addScript(std::vector<std::string>& cmd, const std::string& script)
{
    cmd.insert(cmd.end(), {"-I", "-X", "utf8", script});
}

} // namespace

Settings& settings()
{
    return g_settings;
}

std::string appDir()
{
    auto p = exePath();
    return p.empty() ? std::string{} : toUtf8(p.parent_path());
}

std::string settingsFile()
{
    auto port = portableDataDir();
    if (!port.empty())
        return toUtf8(port / "desktop.ini");
#ifdef _WIN32
    std::string base = getEnv("APPDATA");
    if (base.empty())
        base = getEnv("USERPROFILE");
    return toUtf8(fromUtf8(base) / "Ounce2NX" / "desktop.ini");
#elif defined(__APPLE__)
    return toUtf8(fromUtf8(getEnv("HOME")) / "Library/Application Support/Ounce2NX/desktop.ini");
#else
    std::string base = getEnv("XDG_CONFIG_HOME");
    if (base.empty())
        base = getEnv("HOME") + "/.config";
    return toUtf8(fromUtf8(base) / "ounce2nx/desktop.ini");
#endif
}

std::string dataDir()
{
    auto port = portableDataDir();
    if (!port.empty())
        return toUtf8(port);
#ifdef _WIN32
    std::string base = getEnv("LOCALAPPDATA");
    if (base.empty())
        base = getEnv("USERPROFILE");
    return toUtf8(fromUtf8(base) / "Ounce2NX");
#elif defined(__APPLE__)
    return toUtf8(fromUtf8(getEnv("HOME")) / "Library/Application Support/Ounce2NX");
#else
    std::string base = getEnv("XDG_DATA_HOME");
    if (base.empty())
        base = getEnv("HOME") + "/.local/share";
    return toUtf8(fromUtf8(base) / "ounce2nx");
#endif
}

void loadSettings()
{
    g_settings = Settings{};
    std::ifstream in(fromUtf8(settingsFile()));
    for (std::string line; std::getline(in, line);)
    {
        line            = trim(line);
        const size_t eq = line.find('=');
        if (eq == std::string::npos || line[0] == '#')
            continue;
        const std::string key = trim(line.substr(0, eq)), value = trim(line.substr(eq + 1));
        if (key == "trusted" && !value.empty())
            g_settings.trusted.push_back(value);
        for (const auto& known : kSettings)
        {
            if (key == known.key)
                g_settings.*known.value = value;
        }
    }
}

// Written beside the old file, which stays as it is if that fails.
bool saveSettings(std::string* error)
{
    const auto file = fromUtf8(settingsFile());
    auto fresh      = file;
    fresh += ".tmp";
    const auto failed = [error](const std::string& why) {
        if (error)
            *error = "cannot write " + why;
        return false;
    };

    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(fresh, std::ios::trunc);
    if (!out)
        return failed(toUtf8(fresh));
    out << "# Ounce2NX desktop app settings. The keyset's path only, never keys.\n";
    for (const auto& known : kSettings)
        out << known.key << " = " << g_settings.*known.value << "\n";
    for (const auto& checkout : g_settings.trusted)
        out << "trusted = " << checkout << "\n";
    out.close();
    if (!out)
    {
        std::filesystem::remove(fresh, ec);
        return failed(toUtf8(fresh));
    }
    std::filesystem::rename(fresh, file, ec);
    return ec ? failed(toUtf8(file) + ": " + ec.message()) : true;
}

std::string newestCheckoutWithGames(const std::string& exclude)
{
    std::filesystem::path checkouts = fromUtf8(dataDir()) / "checkouts";
    std::error_code ec;
    if (!std::filesystem::is_directory(checkouts, ec))
        return {};

    std::filesystem::path exclPath = exclude.empty() ? std::filesystem::path{} : fromUtf8(exclude);
    std::filesystem::path exclNorm = exclPath.lexically_normal();

    bool found = false;
    std::filesystem::file_time_type newest{};
    std::string best;

    std::filesystem::directory_iterator coIt(checkouts, ec), end;
    for (; !ec && coIt != end; coIt.increment(ec))
    {
        const auto& co = *coIt;
        std::error_code dec;
        if (!co.is_directory(dec))
            continue;
        if (!exclude.empty())
        {
            if (co.path().lexically_normal() == exclNorm)
                continue;
            std::error_code eec;
            if (std::filesystem::equivalent(co.path(), exclPath, eec) && !eec)
                continue;
        }
        std::filesystem::path gamesDir = co.path() / "games";
        if (!std::filesystem::is_directory(gamesDir, dec))
            continue;
        std::filesystem::directory_iterator gmIt(gamesDir, dec);
        for (; !dec && gmIt != end; gmIt.increment(dec))
        {
            std::filesystem::path ini = gmIt->path() / "local.ini";
            if (!isRegularFile(ini))
                continue;
            std::error_code tec;
            auto wt = std::filesystem::last_write_time(ini, tec);
            if (tec)
                continue;
            if (!found || wt > newest)
            {
                found  = true;
                newest = wt;
                best   = toUtf8(co.path());
            }
        }
    }
    return best;
}

std::string checkoutSource(const std::string& repo, std::string* commit)
{
    if (repo.empty())
        return {};
    std::ifstream in(fromUtf8(repo) / ".o2n-source.json");
    if (!in)
        return {};
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    json::Value v;
    if (!json::parse(text, v) || v["commit"].str().empty())
    {
        if (commit)
            *commit = "?";
        return "an unknown source";
    }
    std::string full = v["commit"].str();
    if (commit)
        *commit = full;
    std::string owner = v["owner"].str();
    std::string name  = v["repo"].str();
    return (owner.empty() ? "?" : owner) + "/" + (name.empty() ? "?" : name) + " at " +
           full.substr(0, 12);
}

std::string checkoutOrigin(const std::string& repo)
{
    if (repo.empty())
        return {};
    std::ifstream in(fromUtf8(repo) / ".o2n-source.json");
    if (!in)
        return {};
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    json::Value v;
    if (!json::parse(text, v))
        return {};
    return v["origin"].str();
}

bool checkoutTrusted(const std::string& repo)
{
    std::string commit;
    if (checkoutSource(repo, &commit).empty())
        return true;
    std::string token = repo + "|" + commit;
    return std::find(g_settings.trusted.begin(), g_settings.trusted.end(), token) !=
           g_settings.trusted.end();
}

void trustCheckout(const std::string& repo)
{
    std::string commit;
    if (checkoutSource(repo, &commit).empty())
        return;
    std::string token = repo + "|" + commit;
    if (std::find(g_settings.trusted.begin(), g_settings.trusted.end(), token) !=
        g_settings.trusted.end())
    {
        return;
    }
    std::string prefix = repo + "|";
    g_settings.trusted.erase(
        std::remove_if(g_settings.trusted.begin(), g_settings.trusted.end(),
                       [&prefix](const std::string& s) {
                           return s.compare(0, prefix.size(), prefix) == 0;
                       }),
        g_settings.trusted.end());
    g_settings.trusted.push_back(token);
    saveSettings();
}

std::string enginePath(const std::string& repo)
{
    if (repo.empty())
        return {};
    auto p = fromUtf8(repo) / "tools/engine/o2n_engine.py";
    return isRegularFile(p) ? toUtf8(p) : std::string{};
}

std::string findRepo()
{
    if (!payloadDir().empty())
        return {};

    auto searchUp = [](std::filesystem::path p) -> std::string {
        for (int i = 0; i < 5 && !p.empty(); ++i)
        {
            std::string s = toUtf8(p);
            if (!enginePath(s).empty())
                return s;
            auto parent = p.parent_path();
            if (parent == p)
                break;
            p = parent;
        }
        return {};
    };

    std::string ad = appDir();
    if (!ad.empty())
    {
        std::string found = searchUp(fromUtf8(ad));
        if (!found.empty())
            return found;
    }
    std::error_code ec;
    auto cwd = std::filesystem::current_path(ec);
    if (!ec)
        return searchUp(cwd);
    return {};
}

std::vector<std::string> pythonCommand()
{
    // The one named under Setup, else the system's.
    if (g_settings.python.empty())
        return {std::begin(kSystemPython), std::end(kSystemPython)};
    return {g_settings.python};
}

std::string payloadDir()
{
    const std::string app = appDir();
    if (app.empty())
        return {};
    const std::filesystem::path above = fromUtf8(app).parent_path();
    for (const char* place : kPayloadPlaces)
    {
        const std::filesystem::path candidate = above / place;
        if (isRegularFile(candidate / "payload.json"))
            return toUtf8(candidate);
    }
    return {};
}

std::string payloadRepo()
{
    const auto& j     = payloadJson();
    std::string owner = j["owner"].str();
    std::string repo  = j["repo"].str();
    if (owner.empty() || repo.empty())
        return {};
    return owner + "/" + repo;
}

std::string payloadCommit()
{
    std::string c = payloadJson()["commit"].str();
    return c.size() == 40 ? c : std::string{};
}

std::string payloadCheckout()
{
    const std::string commit = payloadCommit();
    const std::string name   = payloadJson()["repo"].str();
    if (name.empty() || commit.empty())
        return {};
    // One folder for each version that came with the app.
    const std::string folder = name + "-" + commit.substr(0, 12);
    return toUtf8(fromUtf8(dataDir()) / "checkouts" / fromUtf8(folder));
}

bool checkoutHasRuntime(const std::string& repo)
{
    return !repo.empty() && isRegularFile(fromUtf8(repo) / "build/pkp2nx-game.nso");
}

bool bundledToolsReady()
{
    // All that was installed has to be there still; the record of it names the files.
    const std::filesystem::path pc = fromUtf8(payloadCheckout());
    std::ifstream in(pc / "external/toolkit.json");
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    json::Value record;
    if (!json::parse(text, record) || record["files"].o.empty())
        return false;
    for (const auto& file : record["files"].o)
    {
        if (!isRegularFile(pc / fromUtf8(file.first)))
            return false;
    }
    std::string pyDir = payloadJson()["python"].str();
    if (pyDir.empty())
        return false;
#ifdef _WIN32
    const char* pyExe = "python.exe";
#else
    const char* pyExe = "bin/python3";
#endif
    return isRegularFile(fromUtf8(dataDir()) / "python" / fromUtf8(pyDir) / pyExe);
}

std::string ffmpegProgram()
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

std::string fetcherPath()
{
    std::string ad = appDir();
    if (ad.empty())
        return {};
    std::filesystem::path p1 = fromUtf8(ad) / "engine/o2n_fetch.py";
    if (isRegularFile(p1))
        return toUtf8(p1);
#ifdef __APPLE__
    std::filesystem::path p2 = fromUtf8(ad).parent_path() / "Resources/engine/o2n_fetch.py";
    if (isRegularFile(p2))
        return toUtf8(p2);
#endif
    return {};
}

int run(const std::vector<std::string>& args, Call call)
{
    const std::string& repo = g_settings.repo;
    const bool quiet        = isQuietCommand(args);
    if (quiet)
        call.header = std::make_shared<std::string>(joinArgs(args));
    else
        addLog(LogLevel::Command, joinArgs(args));

    const std::string engine = enginePath(repo);
    if (repo.empty())
    {
        // What the app asks by itself fails too on a first start: no news for the log.
        return refuse(call, "no_repo", "No Ounce2NX checkout is chosen.",
                      "Choose its folder under Setup.", !quiet);
    }
    if (engine.empty())
    {
        return refuse(call, "repo_gone",
                      repo + " is no longer an Ounce2NX checkout (it has no "
                             "tools/engine/o2n_engine.py).",
                      "Choose its folder again under Setup, or another one.");
    }
    if (!checkoutTrusted(repo))
    {
        return refuse(call, "untrusted",
                      "This checkout was downloaded from " + checkoutSource(repo) +
                          " and is not confirmed yet.",
                      "Confirm it under Setup before its code runs.");
    }

    std::vector<std::string> cmd = pythonCommand();
    addScript(cmd, engine);
    if (!g_settings.via.empty())
        cmd.insert(cmd.end(), {"--via", g_settings.via});
    cmd.insert(cmd.end(), args.begin(), args.end());

    EnvList env;
    auto pushIf = [&](const char* k, const std::string& v) {
        if (!v.empty())
            env.emplace_back(k, v);
    };
    pushIf("O2N_KEYS", g_settings.keys);
    auto portDir = portableDataDir();
    if (!g_settings.work.empty())
        env.emplace_back("O2N_WORK", g_settings.work);
    else if (!portDir.empty() && getEnv("O2N_WORK").empty())
        env.emplace_back("O2N_WORK", toUtf8(portDir / "work"));

    if (!g_settings.output.empty())
        env.emplace_back("O2N_OUTPUT", g_settings.output);
    else if (!portDir.empty() && getEnv("O2N_OUTPUT").empty())
        env.emplace_back("O2N_OUTPUT", toUtf8(portDir / "output"));

    pushIf("O2N_SHADER_JOBS", g_settings.threads);
    pushIf("O2N_SHADER_MEM_GIB", g_settings.memory);
    if (g_settings.bestOfTwo == "on")
        env.emplace_back("O2N_SHADER_BEST_OF_TWO", "1");
    if (g_settings.fixPack == "on")
        env.emplace_back("O2N_SHADER_FIX_PACK", "1");
    pushIf("O2N_FTP_HOST", g_settings.host);
    pushIf("O2N_FTP_PORT", g_settings.port);
    pushIf("O2N_FTP_USER", g_settings.user);
    pushIf("O2N_FTP_PASS", g_settings.pass);

    call.repo = g_settings.repo;
    return spawnJob(std::move(cmd), std::move(env), g_settings.repo, std::move(call));
}

int runFetch(const std::vector<std::string>& args, Call call)
{
    addLog(LogLevel::Command, "download: " + joinArgs(args));
    const std::string fetcher = fetcherPath();
    if (fetcher.empty())
    {
        return refuse(call, "no_fetcher",
                      "The download helper is missing (engine/o2n_fetch.py next to the app).",
                      "Install the app again.");
    }

    // The app's own version is set up with the Python that comes with it: there may be no other.
    std::vector<std::string> cmd = pythonCommand();
    const std::string payload    = payloadDir();
    if (!payload.empty() && !args.empty() && args[0] == "bundled")
    {
#ifdef _WIN32
        const char* python = "python/python.exe";
#else
        const char* python = "python/bin/python3";
#endif
        cmd = {toUtf8(fromUtf8(payload) / python)};
    }
    addScript(cmd, fetcher);
    cmd.insert(cmd.end(), args.begin(), args.end());

    std::string folder = dataDir();
    std::error_code ec;
    std::filesystem::create_directories(fromUtf8(folder), ec);
    if (ec)
        folder.clear();
    return spawnJob(std::move(cmd), {}, std::move(folder), std::move(call));
}

namespace
{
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

void stop(int id)
{
    eachRunning([id](Job& job) {
        if (job.id == id)
            job.stop();
    });
}

int running()
{
    int count = 0;
    eachRunning([&count](Job&) { ++count; });
    return count;
}

void stopAll()
{
    eachRunning([](Job& job) { job.stop(); });
}

void forgetViews()
{
    g_generation.fetch_add(1);
}

void shutdown()
{
    forgetViews();
    stopAll();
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

const json::Value& hello()
{
    return g_hello;
}

void forgetHello()
{
    g_hello = json::Value{};
}

// -1 while the engine has not said it.
int protocolMinor()
{
    const std::string protocol = g_hello["protocol"].str();
    const size_t dot           = protocol.find('.');
    return dot == std::string::npos ? -1 : std::atoi(protocol.c_str() + dot + 1);
}

std::string redact(const std::string& text)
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
#ifdef _WIN32
    static const std::string home = getEnv("USERPROFILE");
#else
    static const std::string home = getEnv("HOME");
#endif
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

void logChanged()
{
    if (g_logListener)
        g_logListener();
}
} // namespace

// Kept redacted, the newest kMaxLogLines of them.
void addLog(LogLevel level, const std::string& text)
{
    const std::string when = clockNow();
    g_log.push_back({level, redact(text), when});
    if (g_log.size() > kMaxLogLines)
        g_log.erase(g_log.begin(), g_log.end() - kMaxLogLines);
    logChanged();
}

void clearLog()
{
    g_log.clear();
    logChanged();
}

void setLogListener(std::function<void()> listener) { g_logListener = std::move(listener); }

const std::deque<LogLine>& logLines() { return g_log; }


} // namespace o2n::gui
