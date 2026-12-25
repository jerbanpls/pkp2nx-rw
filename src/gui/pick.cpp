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
extern char** environ; // no header has it everywhere
#endif

using namespace o2n;
using namespace o2n::gui;

namespace
{

std::atomic<bool> g_open{false}; // a dialog is on the screen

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

// Asks the dialog program and waits for the answer.
std::string choice(Pick what, const std::string& title, const std::string& start,
                   const std::vector<std::string>& kinds)
{
    if (what == Pick::Folder)
        return pfd::select_folder(title, start).result();
    if (what == Pick::SaveAs)
        return pfd::save_file(title, start).result();
    const auto files = pfd::open_file(title, start, kinds, pfd::opt::none).result();
    return files.empty() ? "" : files[0];
}

} // namespace

bool gui::pickersAvailable()
{
    static const bool there = pfd::settings::available(); // it looks for programs: only once
    return there;
}

void gui::pick(Pick what, const std::string& title, const std::string& start,
               std::function<void(const std::string&)> done, std::vector<std::string> kinds)
{
    if (!pickersAvailable())
    {
        desk::ask(title, start, "Choose", [done](const std::string& typed) { done(typedPath(typed)); });
        return;
    }
    if (g_open.exchange(true))
        return;
    for (const char* any : {"All files", "*"})
        kinds.push_back(any);
    std::thread([=]() {
        const std::string path = choice(what, title, opensAt(start), kinds);
        g_open                 = false;
        brls::sync([done, path]() { done(path); });
    }).detach();
}

void gui::openFolder(const std::string& path)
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
