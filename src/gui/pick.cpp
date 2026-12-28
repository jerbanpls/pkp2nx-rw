// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "pick.hpp"

#include "desk.hpp"
#include "paths.hpp"

#include <atomic>
#include <borealis.hpp>
#include <thread>

#ifdef _WIN32
#include <filesystem>
#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>
#else
#include <portable-file-dialogs.h>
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

std::atomic<bool> g_open{false}; // one dialog at a time; its thread clears it

#ifdef _WIN32

template <class T>
struct Held // a COM object, given back at the end
{
    T* it = nullptr;
    Held() = default;
    Held(const Held&)            = delete;
    Held& operator=(const Held&) = delete;
    ~Held()
    {
        if (it)
            it->Release();
    }
    T* operator->() const { return it; }
};

// Shows Windows' own dialog. Its thread must be a single-threaded apartment: in any other the
// add-ons that cloud drives put in there can hang it when it closes. portable-file-dialogs uses
// one of the other kind, so it is not used here.
std::string dialog(Pick what, const std::string& title, const std::string& start,
                   const std::vector<std::string>& kinds, HWND over)
{
    namespace fs = std::filesystem;
    Held<IFileDialog> box;
    if (FAILED(CoCreateInstance(what == Pick::SaveAs ? CLSID_FileSaveDialog : CLSID_FileOpenDialog, nullptr,
                                CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&box.it))))
        return {};
    FILEOPENDIALOGOPTIONS options = 0;
    box->GetOptions(&options);
    options |= FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR;
    box->SetOptions(what == Pick::Folder ? options | FOS_PICKFOLDERS : options);
    box->SetTitle(fs::u8path(title).c_str());

    std::error_code none;
    const fs::path at = fs::u8path(start).make_preferred();
    const bool folder = fs::is_directory(at, none);
    const fs::path dir = folder ? at : at.parent_path();
    Held<IShellItem> opensAt;
    if (!dir.empty() && SUCCEEDED(SHCreateItemFromParsingName(dir.c_str(), nullptr, IID_PPV_ARGS(&opensAt.it))))
        box->SetDefaultFolder(opensAt.it); // Windows prefers the one used last
    if (what != Pick::Folder && !folder && at.has_filename())
        box->SetFileName(at.filename().c_str());

    if (what != Pick::Folder)
    {
        std::vector<std::wstring> words;
        for (const std::string& kind : kinds)
            words.push_back(fs::u8path(kind).wstring());
        std::vector<COMDLG_FILTERSPEC> filters;
        for (size_t i = 0; i + 1 < words.size(); i += 2)
            filters.push_back({words[i].c_str(), words[i + 1].c_str()});
        box->SetFileTypes(static_cast<UINT>(filters.size()), filters.data());
    }

    Held<IShellItem> chosen;
    PWSTR path = nullptr;
    if (FAILED(box->Show(over)) || FAILED(box->GetResult(&chosen.it)) ||
        FAILED(chosen->GetDisplayName(SIGDN_FILESYSPATH, &path)))
        return {}; // cancelled, or a place that is no folder of a drive
    const std::string result = fs::path(path).u8string();
    CoTaskMemFree(path);
    return result;
}

std::string choice(Pick what, const std::string& title, const std::string& start,
                   const std::vector<std::string>& kinds, HWND over)
{
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE)))
        return {};
    const std::string result = dialog(what, title, start, kinds, over);
    CoUninitialize();
    return result;
}

#else

// Where a dialog opens. Without a folder, a Linux dialog takes the one the app runs in, its own.
// macOS remembers the last one, and must do so: its "choose file" and "choose folder" show nothing
// at all when they get a place that is not there (a keyset not chosen yet). Only a new file has a
// name to start with.
std::string opensAt(Pick what, const std::string& start)
{
#ifdef __APPLE__
    return what == Pick::SaveAs ? start : "";
#else
    (void)what;
    return start[0] == '/' ? start : typedPath("~/" + start);
#endif
}

// Asks the dialog program and waits for the answer.
std::string choice(Pick what, const std::string& title, const std::string& from,
                   const std::vector<std::string>& kinds)
{
    const std::string start = opensAt(what, from);
    if (what == Pick::Folder)
        return pfd::select_folder(title, start).result();
    if (what == Pick::SaveAs)
        return pfd::save_file(title, start).result();
    const auto files = pfd::open_file(title, start, kinds, pfd::opt::none).result();
    return files.empty() ? "" : files[0];
}

#endif

} // namespace

bool gui::pickersAvailable()
{
#ifdef _WIN32
    return true;
#else
    static const bool there = pfd::settings::available(); // looks for the dialog programs once
    return there;
#endif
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
    for (const char* any : {"All Files", "*"})
        kinds.push_back(any);
#ifdef _WIN32
    const HWND over = GetActiveWindow(); // it lies on the app's window, which waits for it
#endif
    std::thread([=]() {
#ifdef _WIN32
        const std::string path = choice(what, title, start, kinds, over);
#else
        const std::string path = choice(what, title, start, kinds);
#endif
        g_open = false;
        brls::sync([done, path]() { done(path); });
    }).detach();
}

void gui::openFolder(const std::string& path)
{
#ifdef _WIN32
    std::wstring wpath = std::filesystem::u8path(path).wstring();
    // Above 32 it worked.
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", wpath.c_str(), nullptr, nullptr,
                                                SW_SHOWNORMAL)) <= 32)
        desk::alert("Windows Could Not Open It", path);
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
