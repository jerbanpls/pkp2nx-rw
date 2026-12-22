// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "engine.hpp"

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

struct Job
{
    int id = 0;
    Process proc;
    std::thread worker;
    std::atomic<bool> finished{false};
    std::atomic<bool> stopAsked{false};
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

void reapFinishedLocked()
{
    for (auto it = g_jobs.begin(); it != g_jobs.end();)
    {
        if ((*it)->finished.load())
        {
            if ((*it)->worker.joinable())
                (*it)->worker.join();
            it = g_jobs.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

// Writes a line of a command to the log (UI thread only). A background query keeps its command
// line in call.header; it is logged only once there is something to show under it.
void logLine(const Call& call, LogLevel level, const std::string& text)
{
    if (call.header && !call.header->empty())
    {
        std::string commandLine;
        commandLine.swap(*call.header);
        addLog(LogLevel::Command, commandLine);
    }
    addLog(level, text);
}

int spawnJob(std::vector<std::string> cmd, EnvList env, std::string cwd, Call call)
{
    int gen = g_generation.load();
    auto job = std::make_shared<Job>();
    int id = 0;

    {
        std::lock_guard<std::mutex> lock(g_jobsMutex);
        reapFinishedLocked();
        id      = g_nextJobId++;
        job->id = id;
        g_jobs.push_back(job);
    }

    job->worker = std::thread([job, cmd = std::move(cmd), env = std::move(env), cwd = std::move(cwd),
                               call = std::move(call), gen]() mutable {
        std::string startErr;
        if (!job->proc.start(cmd, env, startErr, cwd))
        {
            brls::sync([call, startErr, gen]() {
                logLine(call, LogLevel::Error, startErr);
                if (gen == g_generation.load())
                {
                    if (call.error)
                        call.error("no_python", "Python could not be started (" + startErr + ").",
                                   "Install Python 3.10 or newer, or set its path under Setup.");
                    if (call.done)
                        call.done(false);
                }
            });
            job->finished.store(true);
            return;
        }

        if (job->stopAsked.load())
            job->proc.stop();

        bool sawHello = false;
        bool refused  = false;
        bool ended    = false;
        bool ok       = false;
        std::string line;

        while (job->proc.readLine(line))
        {
            if (line.empty())
                continue;

            json::Value v;
            std::string perr;
            if (!json::parse(line, v, &perr) || v["t"].isNull())
            {
                std::string redacted = redact(line);
                brls::sync([call, redacted]() { logLine(call, LogLevel::Warn, redacted); });
                continue;
            }

            std::string type = v["t"].str();
            if (!sawHello)
            {
                sawHello          = true;
                std::string proto = v["protocol"].str();
                if (type != "hello" || std::atoi(proto.c_str()) != PROTOCOL_MAJOR)
                {
                    refused = true;
                    job->proc.stop();
                    std::string msg = "This checkout's engine speaks protocol " +
                                      (proto.empty() ? std::string("(none)") : proto) +
                                      "; this app understands " + std::to_string(PROTOCOL_MAJOR) +
                                      ".x.";
                    brls::sync([call, msg, gen]() {
                        logLine(call, LogLevel::Error, msg);
                        if (gen == g_generation.load() && call.error)
                            call.error("protocol", msg,
                                       "Use the app release that matches this checkout.");
                    });
                    break;
                }
            }

            if (type == "end")
            {
                ended = true;
                ok    = v["ok"].truthy();
                continue;
            }

            brls::sync([call, v, type, gen]() {
                if (type == "log")
                {
                    LogLevel lvl =
                        (v["level"].str() == "warn") ? LogLevel::Warn : LogLevel::Info;
                    logLine(call, lvl, v["text"].str());
                }
                else if (type == "hello")
                {
                    if (v["engine"].str() == "o2n-engine" && call.repo == g_settings.repo)
                        g_hello = v;
                }
                else if (type == "error")
                {
                    std::string code = v["code"].str();
                    std::string text = v["text"].str();
                    std::string fix  = v["fix"].str();
                    logLine(call, LogLevel::Error, text);
                    if (!fix.empty())
                        logLine(call, LogLevel::Fix, fix);
                    if (gen == g_generation.load() && call.error)
                        call.error(code, text, fix);
                }
                else if (type == "progress")
                {
                    if (gen == g_generation.load() && call.progress)
                        call.progress(v);
                }
                else if (type == "result")
                {
                    if (gen == g_generation.load() && call.result)
                        call.result(v["data"]);
                }
            });
        }

        int exitCode = job->proc.wait();
        bool stopped = job->stopAsked.load();
        brls::sync([call, ended, refused, ok, stopped, exitCode, gen]() {
            if (!ended && !refused && stopped)
            {
                logLine(call, LogLevel::Info, "Stopped.");
                if (gen == g_generation.load() && call.error)
                    call.error("stopped", "Stopped.", "");
            }
            else if (!ended && !refused)
            {
                std::string msg =
                    "The engine stopped without an answer (exit " + std::to_string(exitCode) + ").";
                logLine(call, LogLevel::Error, msg);
                if (gen == g_generation.load() && call.error)
                    call.error("engine_stopped", msg, "The Activity page shows what it printed.");
            }
            if (gen == g_generation.load() && call.done)
                call.done(ended && ok);
        });

        job->finished.store(true);
    });

    return id;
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
    if (!in)
        return;

    std::string line;
    while (std::getline(in, line))
    {
        std::string t = trim(line);
        if (t.empty() || t[0] == '#')
            continue;
        size_t eq = t.find('=');
        if (eq == std::string::npos)
            continue;
        std::string k = trim(t.substr(0, eq));
        std::string v = trim(t.substr(eq + 1));

        if (k == "repo")
            g_settings.repo = v;
        else if (k == "python")
            g_settings.python = v;
        else if (k == "via")
            g_settings.via = v;
        else if (k == "host")
            g_settings.host = v;
        else if (k == "port")
            g_settings.port = v;
        else if (k == "user")
            g_settings.user = v;
        else if (k == "pass")
            g_settings.pass = v;
        else if (k == "keys")
            g_settings.keys = v;
        else if (k == "work")
            g_settings.work = v;
        else if (k == "output")
            g_settings.output = v;
        else if (k == "threads")
            g_settings.threads = v;
        else if (k == "memory")
            g_settings.memory = v;
        else if (k == "best_of_two")
            g_settings.bestOfTwo = v;
        else if (k == "fix_pack")
            g_settings.fixPack = v;
        else if (k == "experimental")
            g_settings.experimental = v;
        else if (k == "test_builds")
            g_settings.testBuilds = v;
        else if (k == "auto_update")
            g_settings.autoUpdate = v;
        else if (k == "trusted" && !v.empty())
            g_settings.trusted.push_back(v);
    }
}

bool saveSettings(std::string* error)
{
    std::filesystem::path finalPath = fromUtf8(settingsFile());
    std::error_code ec;
    std::filesystem::create_directories(finalPath.parent_path(), ec);
    std::filesystem::path tmpPath = finalPath;
    tmpPath += ".tmp";

    {
        std::ofstream out(tmpPath, std::ios::trunc);
        if (!out)
        {
            if (error)
                *error = "cannot write " + toUtf8(tmpPath);
            return false;
        }
        out << "# Ounce2NX desktop app settings. The keyset's path only, never keys.\n";
        out << "repo = " << g_settings.repo << "\n";
        out << "python = " << g_settings.python << "\n";
        out << "via = " << g_settings.via << "\n";
        out << "host = " << g_settings.host << "\n";
        out << "port = " << g_settings.port << "\n";
        out << "user = " << g_settings.user << "\n";
        out << "pass = " << g_settings.pass << "\n";
        out << "keys = " << g_settings.keys << "\n";
        out << "work = " << g_settings.work << "\n";
        out << "output = " << g_settings.output << "\n";
        out << "threads = " << g_settings.threads << "\n";
        out << "memory = " << g_settings.memory << "\n";
        out << "best_of_two = " << g_settings.bestOfTwo << "\n";
        out << "fix_pack = " << g_settings.fixPack << "\n";
        out << "experimental = " << g_settings.experimental << "\n";
        out << "test_builds = " << g_settings.testBuilds << "\n";
        out << "auto_update = " << g_settings.autoUpdate << "\n";
        for (const auto& entry : g_settings.trusted)
            out << "trusted = " << entry << "\n";
        out.close();
        if (out.fail())
        {
            std::filesystem::remove(tmpPath, ec);
            if (error)
                *error = "cannot write " + toUtf8(tmpPath);
            return false;
        }
    }

    std::filesystem::rename(tmpPath, finalPath, ec);
    if (ec)
    {
        if (error)
            *error = "cannot write " + toUtf8(finalPath) + ": " + ec.message();
        return false;
    }
    return true;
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
    if (!g_settings.python.empty())
        return {g_settings.python};
#ifdef _WIN32
    return {"py", "-3"};
#else
    return {"python3"};
#endif
}

std::string payloadDir()
{
    std::string ad = appDir();
    if (ad.empty())
        return {};
    std::filesystem::path parent = fromUtf8(ad).parent_path();
    std::filesystem::path p1     = parent / "share/ounce2nx/payload";
    if (isRegularFile(p1 / "payload.json"))
        return toUtf8(p1);
#ifdef __APPLE__
    std::filesystem::path p2 = parent / "Resources/share/ounce2nx/payload";
    if (isRegularFile(p2 / "payload.json"))
        return toUtf8(p2);
#endif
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
    std::string c    = payloadCommit();
    std::string repo = payloadJson()["repo"].str();
    if (c.empty() || repo.empty())
        return {};
    return toUtf8(fromUtf8(dataDir()) / "checkouts" / fromUtf8(repo + "-" + c.substr(0, 12)));
}

bool checkoutHasRuntime(const std::string& repo)
{
    return !repo.empty() && isRegularFile(fromUtf8(repo) / "build/pkp2nx-game.nso");
}

bool bundledToolsReady()
{
    std::string pc = payloadCheckout();
    if (!checkoutHasRuntime(pc))
        return false;
    if (!isRegularFile(fromUtf8(pc) / "build/PKP2NX.nro"))
        return false;
    if (!isRegularFile(fromUtf8(pc) / "build/PKP2NX-Rescue.nro"))
        return false;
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
    // The app asks these by itself: with no checkout chosen yet that is no news for the log.
    bool quiet    = isQuietCommand(args);
    bool unlogged = quiet && g_settings.repo.empty();

    std::string summary = joinArgs(args);
    if (quiet)
        call.header = std::make_shared<std::string>(summary);
    else
        addLog(LogLevel::Command, summary);

    std::string eng = enginePath(g_settings.repo);
    if (eng.empty())
    {
        std::string code = g_settings.repo.empty() ? "no_repo" : "repo_gone";
        std::string text =
            g_settings.repo.empty()
                ? "No Ounce2NX checkout is chosen."
                : g_settings.repo +
                      " is no longer an Ounce2NX checkout (it has no tools/engine/o2n_engine.py).";
        std::string fix = g_settings.repo.empty()
                              ? "Choose its folder under Setup."
                              : "Choose its folder again under Setup, or another one.";
        if (!unlogged)
            logLine(call, LogLevel::Error, text);
        if (call.error)
            call.error(code, text, fix);
        if (call.done)
            call.done(false);
        return 0;
    }

    if (!checkoutTrusted(g_settings.repo))
    {
        std::string text = "This checkout was downloaded from " + checkoutSource(g_settings.repo) +
                           " and is not confirmed yet.";
        if (!unlogged)
            logLine(call, LogLevel::Error, text);
        if (call.error)
            call.error("untrusted", text, "Confirm it under Setup before its code runs.");
        if (call.done)
            call.done(false);
        return 0;
    }

    std::vector<std::string> cmd = pythonCommand();
    cmd.emplace_back("-I");
    cmd.emplace_back("-X");
    cmd.emplace_back("utf8");
    cmd.push_back(eng);
    if (!g_settings.via.empty())
    {
        cmd.emplace_back("--via");
        cmd.push_back(g_settings.via);
    }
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

    std::string fetcher = fetcherPath();
    if (fetcher.empty())
    {
        std::string text = "The download helper is missing (engine/o2n_fetch.py next to the app).";
        addLog(LogLevel::Error, text);
        if (call.error)
            call.error("no_fetcher", text, "Install the app again.");
        if (call.done)
            call.done(false);
        return 0;
    }

    std::vector<std::string> cmd;
    if (!args.empty() && args[0] == "bundled" && !payloadDir().empty())
    {
#ifdef _WIN32
        cmd.push_back(toUtf8(fromUtf8(payloadDir()) / "python/python.exe"));
#else
        cmd.push_back(toUtf8(fromUtf8(payloadDir()) / "python/bin/python3"));
#endif
    }
    else
    {
        cmd = pythonCommand();
    }
    cmd.emplace_back("-I");
    cmd.emplace_back("-X");
    cmd.emplace_back("utf8");
    cmd.push_back(fetcher);
    cmd.insert(cmd.end(), args.begin(), args.end());

    std::error_code ec;
    std::string dd = dataDir();
    std::filesystem::create_directories(fromUtf8(dd), ec);
    std::string cwd = ec ? std::string{} : dd;

    return spawnJob(std::move(cmd), {}, std::move(cwd), std::move(call));
}

void stop(int id)
{
    std::lock_guard<std::mutex> lock(g_jobsMutex);
    for (auto& j : g_jobs)
    {
        if (j->id == id && !j->finished.load())
        {
            j->stopAsked.store(true);
            j->proc.stop();
            break;
        }
    }
}

int running()
{
    std::lock_guard<std::mutex> lock(g_jobsMutex);
    int count = 0;
    for (auto& j : g_jobs)
    {
        if (!j->finished.load())
            ++count;
    }
    return count;
}

void stopAll()
{
    std::lock_guard<std::mutex> lock(g_jobsMutex);
    for (auto& j : g_jobs)
    {
        if (!j->finished.load())
        {
            j->stopAsked.store(true);
            j->proc.stop();
        }
    }
}

void forgetViews()
{
    g_generation.fetch_add(1);
}

void shutdown()
{
    forgetViews();
    stopAll();
    std::vector<std::shared_ptr<Job>> copy;
    {
        std::lock_guard<std::mutex> lock(g_jobsMutex);
        copy = std::move(g_jobs);
        g_jobs.clear();
    }
    for (auto& j : copy)
    {
        if (j->worker.joinable())
            j->worker.join();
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

int protocolMinor()
{
    std::string p = g_hello["protocol"].str();
    size_t dot    = p.find('.');
    if (dot == std::string::npos)
        return -1;
    return std::atoi(p.c_str() + dot + 1);
}

const std::deque<LogLine>& logLines()
{
    return g_log;
}

void addLog(LogLevel level, const std::string& text)
{
    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &now);
#else
    localtime_r(&now, &tmBuf);
#endif
    char stamp[16];
    std::strftime(stamp, sizeof(stamp), "%H:%M:%S", &tmBuf);

    g_log.push_back({level, redact(text), stamp});
    while (g_log.size() > kMaxLogLines)
        g_log.pop_front();

    if (g_logListener)
        g_logListener();
}

void clearLog()
{
    g_log.clear();
    if (g_logListener)
        g_logListener();
}

void setLogListener(std::function<void()> listener)
{
    g_logListener = std::move(listener);
}

std::string redact(const std::string& text)
{
    static const std::regex kIp(R"(\b\d{1,3}(?:\.\d{1,3}){3}\b)");
    static const std::regex kSerial(R"(\bXA[A-Z]\d{8,}\b)");
    static const std::regex kTid(R"(\b(?:0x)?0100[0-9A-Fa-f]{12}\b)");
    std::string out = std::regex_replace(text, kIp, "<ip>");
    out             = std::regex_replace(out, kSerial, "<serial>");
    out             = std::regex_replace(out, kTid, "<tid>");
    return out;
}

} // namespace o2n::gui
