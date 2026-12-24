// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "pick.hpp"

#include "desk.hpp"
#include "paths.hpp"

#include <atomic>
#include <borealis.hpp>
#include <portable-file-dialogs.h>
#include <thread>

#ifdef _WIN32
#include <filesystem>
#include <windows.h>
#include <shellapi.h>
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace o2n::gui
{
namespace
{

std::atomic<bool> g_pickerOpen{false};

void askFallback(const std::string& title, const std::string& start,
                 std::function<void(const std::string&)> done)
{
    desk::ask(title, "", start, "Choose", [done](const std::string& raw) {
        if (done)
            done(typedPath(raw));
    });
}

// Where a dialog opens. Without a folder, a Linux dialog takes the one the app
// runs in, its own; Windows and macOS remember the last one.
std::string opensAt(const std::string& start)
{
#ifdef __linux__
    return start[0] == '/' ? start : typedPath("~/" + start);
#else
    return start;
#endif
}

template <typename Fn>
void runNative(std::function<void(const std::string&)> done, Fn&& fn)
{
    bool expected = false;
    if (!g_pickerOpen.compare_exchange_strong(expected, true))
        return;

    std::thread([done, fn = std::forward<Fn>(fn)]() mutable {
        std::string result = fn();
        g_pickerOpen.store(false);
        brls::sync([done, result]() {
            if (done)
                done(result);
        });
    }).detach();
}

} // namespace

bool pickersAvailable()
{
    static const bool avail = pfd::settings::available();
    return avail;
}

void pickFolder(const std::string& title, const std::string& start,
                std::function<void(const std::string&)> done)
{
    if (!pickersAvailable())
    {
        askFallback(title, start, std::move(done));
        return;
    }
    runNative(std::move(done), [title, at = opensAt(start)]() {
        return pfd::select_folder(title, at).result();
    });
}

void pickFile(const std::string& title, const std::string& start,
              const std::vector<std::string>& filters,
              std::function<void(const std::string&)> done)
{
    if (!pickersAvailable())
    {
        askFallback(title, start, std::move(done));
        return;
    }
    std::vector<std::string> combined = filters;
    combined.emplace_back("All files");
    combined.emplace_back("*");
    runNative(std::move(done), [title, at = opensAt(start), combined]() {
        auto picked = pfd::open_file(title, at, combined, pfd::opt::none).result();
        return picked.empty() ? std::string{} : picked.front();
    });
}

void pickSaveFile(const std::string& title, const std::string& start,
                  std::function<void(const std::string&)> done)
{
    if (!pickersAvailable())
    {
        askFallback(title, start, std::move(done));
        return;
    }
    runNative(std::move(done), [title, at = opensAt(start)]() {
        return pfd::save_file(title, at).result();
    });
}

void openFolder(const std::string& path)
{
#ifdef _WIN32
    std::wstring wpath = std::filesystem::u8path(path).wstring();
    ShellExecuteW(nullptr, L"open", wpath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    std::thread([path]() {
#ifdef __APPLE__
        const char* cmd = "open";
#else
        const char* cmd = "xdg-open";
#endif
        posix_spawn_file_actions_t actions;
        posix_spawn_file_actions_init(&actions);
        posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
        posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null", O_WRONLY, 0);
        posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);

        char* argv[] = {const_cast<char*>(cmd), const_cast<char*>(path.c_str()), nullptr};
        pid_t pid    = -1;
        if (posix_spawnp(&pid, cmd, &actions, nullptr, argv, environ) == 0 && pid > 0)
        {
            int status = 0;
            waitpid(pid, &status, 0);
        }
        posix_spawn_file_actions_destroy(&actions);
    }).detach();
#endif
}

} // namespace o2n::gui
