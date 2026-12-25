// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "proc.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <mutex>

#ifdef _WIN32
#include <filesystem>
#include <windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ; // no header has it everywhere
#endif

using namespace o2n::gui;

namespace
{

std::mutex g_spawnMutex;

#ifdef _WIN32

std::wstring toWide(const std::string& s)
{
    return std::filesystem::u8path(s).wstring();
}

// Windows' own words for an error, with its number.
std::string winErrorText(DWORD code)
{
    const std::string number = "error " + std::to_string(code);
    wchar_t words[1024]; // the call puts the end mark
    DWORD length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                                  code, 0, words, static_cast<DWORD>(std::size(words)), nullptr);
    while (length > 0 && std::wcschr(L"\r\n ", words[length - 1]))
        --length;
    if (length == 0)
        return number;
    return std::filesystem::path(std::wstring(words, length)).u8string() + " (" + number + ")";
}

std::wstring quoteArg(const std::wstring& arg)
{
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return arg;

    std::wstring out;
    out.push_back(L'"');
    size_t backslashes = 0;
    for (wchar_t c : arg)
    {
        if (c == L'\\')
        {
            ++backslashes;
        }
        else if (c == L'"')
        {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        }
        else
        {
            out.append(backslashes, L'\\');
            backslashes = 0;
            out.push_back(c);
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::vector<wchar_t> buildEnvBlock(const EnvList& overrides)
{
    std::vector<std::wstring> entries;
    wchar_t* raw = GetEnvironmentStringsW();
    if (raw)
    {
        for (wchar_t* p = raw; *p != L'\0'; p += std::wcslen(p) + 1)
            entries.emplace_back(p);
        FreeEnvironmentStringsW(raw);
    }

    for (const auto& [k, v] : overrides)
    {
        std::wstring wk = toWide(k);
        entries.erase(std::remove_if(entries.begin(), entries.end(),
                                     [&wk](const std::wstring& e) {
                                         return e.size() > wk.size() && e[wk.size()] == L'=' &&
                                                _wcsnicmp(e.c_str(), wk.c_str(), wk.size()) == 0;
                                     }),
                      entries.end());
        if (!v.empty())
            entries.push_back(wk + L'=' + toWide(v));
    }

    // Windows looks names up as in a sorted list, by this order.
    std::sort(entries.begin(), entries.end(), [](const std::wstring& a, const std::wstring& b) {
        return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_LESS_THAN;
    });

    std::vector<wchar_t> block;
    for (const auto& e : entries)
    {
        block.insert(block.end(), e.begin(), e.end());
        block.push_back(L'\0');
    }
    block.push_back(L'\0');
    return block;
}

#else

std::vector<std::string> buildEnv(const EnvList& overrides)
{
    std::vector<std::string> entries;
    if (environ)
    {
        for (char** p = environ; *p; ++p)
            entries.emplace_back(*p);
    }

    for (const auto& [k, v] : overrides)
    {
        std::string prefix = k + "=";
        entries.erase(std::remove_if(entries.begin(), entries.end(),
                                     [&prefix](const std::string& e) {
                                         return e.compare(0, prefix.size(), prefix) == 0;
                                     }),
                      entries.end());
        if (!v.empty())
            entries.push_back(prefix + v);
    }
    return entries;
}

// The list of C strings a spawn takes: pointers into `texts`, closed by a null.
std::vector<char*> pointerList(std::vector<std::string>& texts)
{
    std::vector<char*> list;
    list.reserve(texts.size() + 1);
    for (std::string& text : texts)
        list.push_back(text.data());
    list.push_back(nullptr);
    return list;
}

// Starts the program, its output and errors into `output`, nothing to read, in a process group
// of its own so that stop() reaches what it starts too. Gives the reason if it cannot.
std::string spawnProgram(const Command& command, int output, pid_t& child)
{
    posix_spawn_file_actions_t streams;
    posix_spawn_file_actions_init(&streams);
    posix_spawn_file_actions_addopen(&streams, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    for (const int stream : {STDOUT_FILENO, STDERR_FILENO})
        posix_spawn_file_actions_adddup2(&streams, output, stream);

    if (!command.folder.empty())
    {
#if defined(__APPLE__) || (defined(__GLIBC__) && (__GLIBC__ > 2 || __GLIBC_MINOR__ >= 29))
        posix_spawn_file_actions_addchdir_np(&streams, command.folder.c_str());
#else
        posix_spawn_file_actions_destroy(&streams);
        return "this system cannot start a program in another folder";
#endif
    }

    posix_spawnattr_t group;
    posix_spawnattr_init(&group);
    posix_spawnattr_setpgroup(&group, 0);
    posix_spawnattr_setflags(&group, POSIX_SPAWN_SETPGROUP);

    std::vector<std::string> words    = command.words;
    std::vector<std::string> settings = buildEnv(command.env);
    const std::vector<char*> args     = pointerList(words);
    const std::vector<char*> environment = pointerList(settings);
    const int failed =
        posix_spawnp(&child, args[0], &streams, &group, args.data(), environment.data());

    posix_spawnattr_destroy(&group);
    posix_spawn_file_actions_destroy(&streams);
    return failed ? "could not start " + command.words[0] + ": " + std::strerror(failed) : "";
}

#endif

} // namespace

Process::~Process()
{
#ifdef _WIN32
    stop();
    if (out)
        CloseHandle(static_cast<HANDLE>(out));
    if (process)
        CloseHandle(static_cast<HANDLE>(process));
    if (job)
        CloseHandle(static_cast<HANDLE>(job));
#else
    if (fd >= 0)
        close(fd);
    int p = pid.load();
    if (p > 0)
    {
        stop();
        int status = 0;
        waitpid(p, &status, 0);
    }
#endif
}

std::string Process::start(const Command& command)
{
    if (command.words.empty())
        return "nothing to start";

    // One at a time, or a program would inherit another's pipe.
    std::lock_guard<std::mutex> lock(g_spawnMutex);

#ifdef _WIN32
    HANDLE j = CreateJobObjectW(nullptr, nullptr);
    if (!j)
    {
        return "no process job: " + winErrorText(GetLastError());
    }

    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK;
    if (!SetInformationJobObject(j, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
    {
        const std::string why = "could not configure the process job: " + winErrorText(GetLastError());
        CloseHandle(j);
        return why;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength        = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE readPipe  = nullptr;
    HANDLE writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0))
    {
        const std::string why = "no pipe: " + winErrorText(GetLastError());
        CloseHandle(j);
        return why;
    }
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    HANDLE nulIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nulIn == INVALID_HANDLE_VALUE)
    {
        const std::string why = "could not open NUL: " + winErrorText(GetLastError());
        CloseHandle(readPipe);
        CloseHandle(writePipe);
        CloseHandle(j);
        return why;
    }

    std::wstring cmdline;
    for (size_t i = 0; i < command.words.size(); ++i)
    {
        if (i > 0)
            cmdline.push_back(L' ');
        cmdline += quoteArg(toWide(command.words[i]));
    }

    std::vector<wchar_t> envBlock = buildEnvBlock(command.env);
    std::wstring wcwd             = toWide(command.folder);

    STARTUPINFOW si{};
    si.cb         = sizeof(si);
    si.dwFlags    = STARTF_USESTDHANDLES;
    si.hStdInput  = nulIn;
    si.hStdOutput = writePipe;
    si.hStdError  = writePipe;

    PROCESS_INFORMATION pi{};
    DWORD flags = CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW | CREATE_SUSPENDED;
    BOOL ok     = CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, TRUE, flags,
                                 envBlock.data(), wcwd.empty() ? nullptr : wcwd.c_str(), &si, &pi);
    DWORD startCode = ok ? 0 : GetLastError();
    CloseHandle(nulIn);
    CloseHandle(writePipe);
    if (!ok)
    {
        const std::string why = "could not start " + command.words[0] + ": " + winErrorText(startCode);
        CloseHandle(readPipe);
        CloseHandle(j);
        return why;
    }

    if (!AssignProcessToJobObject(j, pi.hProcess))
    {
        const std::string why = "could not assign the process job: " + winErrorText(GetLastError());
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        CloseHandle(readPipe);
        CloseHandle(j);
        return why;
    }

    if (ResumeThread(pi.hThread) == static_cast<DWORD>(-1))
    {
        const std::string why = "could not resume the process: " + winErrorText(GetLastError());
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        CloseHandle(readPipe);
        CloseHandle(j);
        return why;
    }

    CloseHandle(pi.hThread);
    process = pi.hProcess;
    job     = j;
    out     = readPipe;
    return {};
#else
    int ends[2];
    if (pipe(ends) != 0)
        return std::string("no pipe: ") + std::strerror(errno);
    for (const int end : ends)
        fcntl(end, F_SETFD, FD_CLOEXEC);

    pid_t child           = -1;
    const std::string why = spawnProgram(command, ends[1], child);
    // Only the program writes into the pipe, so that its end shows here.
    close(ends[1]);
    if (!why.empty())
    {
        close(ends[0]);
        return why;
    }

    fd = ends[0];
    pid.store(static_cast<int>(child));
    return {};
#endif
}

// Waits for more output and adds it to `buf`. False at its end.
bool Process::readMore()
{
    char block[4096];
#ifdef _WIN32
    DWORD count = 0;
    if (!out || !ReadFile(static_cast<HANDLE>(out), block, sizeof(block), &count, nullptr))
        count = 0;
#else
    ssize_t count;
    do
        count = read(fd, block, sizeof(block));
    while (count < 0 && errno == EINTR);
    count = std::max<ssize_t>(count, 0);
#endif
    buf.append(block, static_cast<size_t>(count));
    return count > 0;
}

std::optional<std::string> Process::readLine()
{
    size_t seen = 0; // in `buf`, without a line's end
    size_t end;
    while ((end = buf.find('\n', seen)) == std::string::npos)
    {
        seen = buf.size();
        eof  = eof || !readMore();
        if (eof && buf.empty())
            return std::nullopt;
        if (eof) // what is left is a line without an end
            return std::exchange(buf, {});
    }
    std::string line(buf, 0, end);
#ifdef _WIN32
    if (!line.empty() && line.back() == '\r')
        line.pop_back();
#endif
    buf.erase(0, end + 1);
    return line;
}

int Process::wait()
{
#ifdef _WIN32
    if (!process)
        return -1;
    if (WaitForSingleObject(static_cast<HANDLE>(process), INFINITE) != WAIT_OBJECT_0)
        return -1;
    DWORD code = 0;
    if (!GetExitCodeProcess(static_cast<HANDLE>(process), &code))
        return -1;
    return static_cast<int>(code);
#else
    int p = pid.load();
    if (p <= 0)
        return -1;
    int status = 0;
    pid_t res  = -1;
    do
    {
        res = waitpid(p, &status, 0);
    } while (res < 0 && errno == EINTR);
    pid.store(-1);
    if (res < 0 || !WIFEXITED(status))
        return -1;
    return WEXITSTATUS(status);
#endif
}

void Process::stop()
{
#ifdef _WIN32
    if (process && job)
    {
        if (!TerminateJobObject(static_cast<HANDLE>(job), 1))
            TerminateProcess(static_cast<HANDLE>(process), 1);
    }
    else if (process)
    {
        TerminateProcess(static_cast<HANDLE>(process), 1);
    }
#else
    int p = pid.load();
    if (p > 0)
        kill(-p, SIGTERM);
#endif
}
