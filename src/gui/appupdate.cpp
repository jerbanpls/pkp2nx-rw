#include "appupdate.hpp"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <spawn.h>
#include <unistd.h>
extern char** environ;
#endif

namespace fs = std::filesystem;

namespace o2n::gui::appupdate
{
namespace
{
fs::path u8(const std::string& s)
{
#if defined(_WIN32) && defined(__cpp_char8_t)
    return fs::path(std::u8string(s.begin(), s.end()));
#else
    return fs::u8path(s);
#endif
}

#ifdef _WIN32
std::wstring wide(const std::string& s)
{
    if (s.empty()) {
        return {};
    }
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

// One argument as CommandLineToArgvW reads it back.
std::wstring quoted(const std::wstring& a)
{
    std::wstring out = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            slashes++;
            continue;
        }
        out.append(c == L'"' ? slashes * 2 + 1 : slashes, L'\\');
        slashes = 0;
        out += c;
    }
    out.append(slashes * 2, L'\\');
    return out + L"\"";
}
#endif
}

bool replaceAppImage(const std::string& file, const std::string& target, std::string& why)
{
    std::error_code ec;
    // A link to the AppImage: the file it names is the one replaced.
    fs::path t = fs::canonical(u8(target), ec);
    if (ec) {
        why = "cannot find " + target + " (" + ec.message() + ")";
        return false;
    }
    fs::path fresh = t, prev = t;
    fresh += ".new";
    prev += ".previous";
    fs::remove(fresh, ec);
    if (!fs::copy_file(u8(file), fresh, fs::copy_options::overwrite_existing, ec)) {
        why = "cannot write " + fresh.string() + " (" + ec.message() + ")";
        return false;
    }
    fs::permissions(fresh, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                               fs::perms::others_read | fs::perms::others_exec,
                    ec);
    if (ec) {
        why = "cannot make " + fresh.string() + " executable (" + ec.message() + ")";
        fs::remove(fresh, ec);
        return false;
    }
    fs::remove(prev, ec);
    // The old one is kept by a hard link where the drive allows it, else a copy.
    fs::create_hard_link(t, prev, ec);
    if (ec) {
        ec.clear();
        fs::copy_file(t, prev, fs::copy_options::overwrite_existing, ec);
    }
    if (ec) {
        why = "cannot keep the previous version as " + prev.string() + " (" + ec.message() + ")";
        std::error_code rm;
        fs::remove(fresh, rm);
        return false;
    }
    fs::rename(fresh, t, ec);
    if (ec) {
        why = "cannot replace " + t.string() + " (" + ec.message() + ")";
        std::error_code rm;
        fs::remove(fresh, rm);
        return false;
    }
    return true;
}

bool startDetached(const std::vector<std::string>& argv, std::string& why,
                   const std::vector<std::string>& drop)
{
    if (argv.empty()) {
        why = "nothing to start";
        return false;
    }
#ifdef _WIN32
    std::wstring cmd;
    for (const std::string& a : argv) {
        cmd += (cmd.empty() ? L"" : L" ") + quoted(wide(a));
    }
    std::wstring app = wide(argv[0]);
    STARTUPINFOW si = {};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi = {};
    DWORD flags = DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW |
                  CREATE_UNICODE_ENVIRONMENT;
    // Out of a job the app may be in, where Windows allows it.
    BOOL ok = CreateProcessW(app.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                             flags | CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &si, &pi);
    if (!ok) {
        ok = CreateProcessW(app.c_str(), cmd.data(), nullptr, nullptr, FALSE, flags, nullptr,
                            nullptr, &si, &pi);
    }
    if (!ok) {
        why = "could not start " + argv[0] + " (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    std::vector<char*> args;
    for (const std::string& a : argv) {
        args.push_back(const_cast<char*>(a.c_str()));
    }
    args.push_back(nullptr);
    std::vector<char*> env;
    for (char** e = environ; e && *e; ++e) {
        std::string entry = *e;
        std::string name  = entry.substr(0, entry.find('='));
        bool skip         = false;
        for (const std::string& d : drop) {
            skip = skip || name == d;
        }
        if (!skip) {
            env.push_back(*e);
        }
    }
    env.push_back(nullptr);
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    posix_spawnattr_t attr;
    posix_spawnattr_init(&attr);
#ifdef POSIX_SPAWN_SETSID
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
#else
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETPGROUP);
    posix_spawnattr_setpgroup(&attr, 0);
#endif
    pid_t pid = -1;
    int rc = posix_spawn(&pid, args[0], &fa, &attr, args.data(), env.data());
    posix_spawn_file_actions_destroy(&fa);
    posix_spawnattr_destroy(&attr);
    if (rc != 0) {
        why = "could not start " + argv[0] + ": " + std::strerror(rc);
        return false;
    }
    return true;
#endif
}
}
