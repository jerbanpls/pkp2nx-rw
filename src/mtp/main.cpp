// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// o2n-mtp.exe: files on a console's SD card over USB (MTP) on Windows, one
// operation per start, for scripts/card_winmtp.py. Answers are lines of JSON on
// stdout; what went wrong is a sentence on stderr. The exit statuses are in wpd.hpp.
#include "wpd.hpp"

#include <cstdio>
#include <iostream>

namespace {

const char USAGE[] =
    "usage: o2n-mtp --version\n"
    "       o2n-mtp storages\n"
    "       o2n-mtp list|stat|mkdirs|rm|rmdir <device> <storage> <path>\n"
    "       o2n-mtp get <device> <storage> <path> <local file>\n"
    "       o2n-mtp put <device> <storage> <path> <local file> [--offset <n>] [--length <n>]\n"
    "       o2n-mtp rename <device> <storage> <path> <new name>";

// --- answers ---

// One JSON object.
class Answer {
public:
    Answer &text(const char *key, const std::wstring &value)
    {
        std::string quoted = "\"";
        for (const char c : utf8(value)) {
            char escaped[8] = {c, 0};
            if (c == '"' || c == '\\')
                std::snprintf(escaped, sizeof escaped, "\\%c", c);
            else if (static_cast<unsigned char>(c) < ' ')
                std::snprintf(escaped, sizeof escaped, "\\u%04x", c);
            quoted += escaped;
        }
        return raw(key, quoted + '"');
    }
    Answer &yes(const char *key, bool value) { return raw(key, value ? "true" : "false"); }
    Answer &number(const char *key, ULONGLONG value) { return raw(key, std::to_string(value)); }
    Answer &nothing(const char *key) { return raw(key, "null"); }

    std::string line() const { return "{" + m_fields + "}\n"; }

private:
    Answer &raw(const char *key, const std::string &value)
    {
        m_fields += (m_fields.empty() ? "\"" : ",\"") + std::string(key) + "\":" + value;
        return *this;
    }
    std::string m_fields;
};

Answer &describe(Answer &answer, const Entry &entry)
{
    if (!entry.folder && !entry.size)
        throw Failure("the device does not say how big " + utf8(entry.name) + " is");
    return answer.text("name", entry.name)
        .yes("is_dir", entry.folder)
        .number("size", entry.folder ? 0 : *entry.size);
}

// --- arguments ---

void mustBeName(const std::wstring &name)
{
    if (name.empty() || name == L"." || name == L".." || name.find_first_of(L"\\/") != name.npos)
        throw Failure("not a name for a file: " + utf8(name));
}

// "switch/pkp2nx/game.nsp"; a slash in front is allowed, and "" is the storage.
Path pathOf(const std::wstring &text)
{
    Path path;
    size_t at = text.rfind(L'/', 0) == 0 ? 1 : 0;
    while (at < text.size()) {
        const size_t slash = std::min(text.find(L'/', at), text.size());
        path.push_back(text.substr(at, slash - at));
        mustBeName(path.back());
        at = slash + 1;
    }
    return path;
}

ULONGLONG numberOf(const std::wstring &text)
{
    ULONGLONG number = 0;
    bool good = !text.empty();
    for (const wchar_t c : text) {
        const unsigned digit = c - L'0';
        good = good && digit < 10 && number <= (MAXULONGLONG - digit) / 10;
        number = number * 10 + digit;
    }
    if (!good)
        throw Failure("not a number of bytes: " + utf8(text));
    return number;
}

// --- operations ---

// What an operation works on. `more` are the arguments after the path.
struct Job {
    Device &device;
    const Entry storage;
    const Path path;
    const std::wstring shown;
    const std::vector<std::wstring> more;

    Entry target() const
    {
        if (const auto entry = device.find(storage, path))
            return *entry;
        throw Failure("not on the device: " + utf8(shown), Exit::NotThere);
    }
    Entry parent() const
    {
        const auto folder = device.find(storage, Path(path.begin(), path.end() - 1));
        if (folder && folder->folder)
            return *folder;
        throw Failure("the folder is not on the device: " + utf8(shown), Exit::NotThere);
    }
};

void list(const Job &job)
{
    // A folder that is not there is an empty one to the caller.
    const auto folder = job.device.find(job.storage, job.path);
    if (folder && folder->folder)
        job.device.each(*folder, [](const Entry &entry) {
            Answer answer;
            std::cout << describe(answer, entry).line();
            return true;
        });
}

void stat(const Job &job)
{
    Answer answer;
    const auto entry = job.device.find(job.storage, job.path);
    answer.yes("exists", entry.has_value());
    if (entry)
        describe(answer, *entry);
    else
        answer.yes("is_dir", false).nothing("size");
    std::cout << answer.line();
}

void mkdirs(const Job &job)
{
    Entry at = job.storage;
    for (const std::wstring &name : job.path) {
        const auto next = job.device.find(at, name);
        if (next && !next->folder)
            throw Failure("a file has the name of the folder: " + utf8(name));
        at = next ? *next : job.device.makeFolder(at, name);
    }
}

void removeFile(const Job &job)
{
    const Entry entry = job.target();
    if (entry.folder)
        throw Failure("a folder, not a file: " + utf8(job.shown), Exit::NotThere);
    job.device.remove(entry);
}

void removeFolder(const Job &job)
{
    const Entry entry = job.target();
    if (!entry.folder)
        throw Failure("a file, not a folder: " + utf8(job.shown), Exit::NotThere);
    job.device.each(entry, [&job](const Entry &) -> bool {
        throw Failure("the folder is not empty: " + utf8(job.shown), Exit::NotThere);
    });
    job.device.remove(entry);
}

void get(const Job &job)
{
    const Entry entry = job.target();
    if (entry.folder)
        throw Failure("a folder, not a file: " + utf8(job.shown));
    job.device.download(entry, job.more[0]);
}

void put(const Job &job)
{
    ULONGLONG offset = 0;
    std::optional<ULONGLONG> length;
    for (size_t i = 1; i < job.more.size(); i += 2)
        (job.more[i] == L"--offset" ? offset : length.emplace()) = numberOf(job.more[i + 1]);
    // Four lines a second at the most. Whoever reads them may be gone: no error.
    ULONGLONG told = GetTickCount64();
    job.device.upload(job.more[0], offset, length, job.parent(), job.path.back(), [&told](ULONGLONG sent) {
        if (GetTickCount64() - told < 250)
            return;
        told = GetTickCount64();
        Answer answer;
        std::cout << answer.number("sent", sent).line() << std::flush;
    });
}

void rename(const Job &job)
{
    const std::wstring &name = job.more[0];
    mustBeName(name);
    const Entry parent = job.parent();
    const auto entry = job.device.find(parent, job.path.back());
    if (!entry)
        throw Failure("not on the device: " + utf8(job.shown), Exit::NotThere);
    // The same entry is no hindrance: only capital letters change then.
    const auto other = job.device.find(parent, name);
    if (other && other->id != entry->id)
        throw Failure("the device already has " + utf8(name));
    job.device.rename(*entry, name);
}

const struct Operation {
    const wchar_t *name;
    void (*run)(const Job &);
    size_t more;    // arguments after the path
    bool writes;
    bool onStorage; // may be done with the storage itself
} OPERATIONS[] = {
    {L"list", list, 0, false, true},        {L"stat", stat, 0, false, true},
    {L"get", get, 1, false, true},          {L"mkdirs", mkdirs, 0, true, true},
    {L"rm", removeFile, 0, true, false},    {L"rmdir", removeFolder, 0, true, false},
    {L"put", put, 1, true, false},          {L"rename", rename, 1, true, false},
};

// --length and --offset, each at most once, with a number.
bool putOptions(const std::vector<std::wstring> &more)
{
    const auto isOption = [&more](size_t i) { return more[i] == L"--offset" || more[i] == L"--length"; };
    if (more.size() == 3)
        return isOption(1);
    return more.size() == 5 && isOption(1) && isOption(3) && more[1] != more[3];
}

// Which storages there are, and which of them has our folder on it.
void storages()
{
    std::string answers;
    std::optional<Failure> failure;
    for (const Found &found : portableDevices()) {
        try {
            Device device(found.id, false);
            if (!device.mayBeOnUsb())
                continue;
            device.eachStorage([&](const Entry &storage) {
                const auto apps = device.find(storage, L"switch");
                std::wstring root;
                // Its name today, and until PKP1.2-pre3.
                for (const wchar_t *name : {L"pkp2nx", L"ounce2nx"}) {
                    const auto folder = apps && root.empty() ? device.find(*apps, name) : std::nullopt;
                    if (folder && folder->folder)
                        root = name;
                }
                Answer answer;
                answers += answer.text("device_id", found.id)
                               .text("device_name", found.name)
                               .text("storage_id", storage.id)
                               .text("storage_name", storage.name)
                               .yes("has_switch", apps && apps->folder)
                               .yes("has_root", !root.empty())
                               .text("root", root)
                               .line();
            });
        } catch (const Failure &e) {
            // Another device, a phone that is locked for example, must not be in the
            // way of the console. "Not allowed" says most if nothing else is there.
            if (!failure || e.exit == Exit::NotAllowed)
                failure.emplace(e);
        }
    }
    if (answers.empty() && failure)
        throw *failure;
    std::cout << answers;
}

// The caller holds the other end of stdin. It closes when the caller is stopped,
// and a transfer has to be called off then: a console whose transfer just breaks
// off keeps the file's name taken.
DWORD WINAPI watchCaller(void *)
{
    char byte;
    DWORD got = 0;
    while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), &byte, 1, &got, nullptr) && got) {
    }
    // A driver that hangs must not hold the call that calls it off, nor this program.
    if (const HANDLE stop = CreateThread(nullptr, 0, [](void *) -> DWORD { stopTransfer(); return 0; },
                                         nullptr, 0, nullptr))
        CloseHandle(stop);
    Sleep(10000);
    TerminateProcess(GetCurrentProcess(), static_cast<UINT>(Exit::Failed));
    return 0;
}

struct Com {
    Com()
    {
        if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
            throw Failure("Windows could not start COM");
    }
    ~Com() { CoUninitialize(); }
};

void run(const std::vector<std::wstring> &args)
{
    const std::wstring name = args.empty() ? L"" : args[0];
    if (args.size() == 1 && name == L"--version") {
        std::cout << "o2n-mtp 3\n";
        return;
    }
    if (args.size() == 1 && name == L"storages") {
        const Com com;
        storages();
        return;
    }
    for (const Operation &operation : OPERATIONS) {
        if (name != operation.name || args.size() < 4)
            continue;
        const std::vector<std::wstring> more(args.begin() + 4, args.end());
        if (more.size() != operation.more && !(operation.run == put && putOptions(more)))
            break;
        const Path path = pathOf(args[3]);
        if (path.empty() && !operation.onStorage)
            throw Failure("the storage itself cannot be changed");
        for (size_t i = 2; i < more.size(); i += 2)
            numberOf(more[i]);  // before anything is opened
        const Com com;
        Device device(args[1], operation.writes);
        operation.run({device, device.storage(args[2]), path, args[3], more});
        return;
    }
    throw Failure(USAGE);
}

} // namespace

int wmain(int count, wchar_t **words)
{
    Exit exit = Exit::Failed;
    if (GetFileType(GetStdHandle(STD_INPUT_HANDLE)) == FILE_TYPE_PIPE)
        if (const HANDLE watch = CreateThread(nullptr, 0, watchCaller, nullptr, 0, nullptr))
            CloseHandle(watch);
    try {
        run({words + 1, words + count});
        exit = Exit::Done;
    } catch (const Failure &e) {
        std::cerr << "o2n-mtp: " << e.what() << '\n';
        exit = e.exit;
    } catch (const std::exception &e) {
        std::cerr << "o2n-mtp: " << e.what() << '\n';
    }
    return static_cast<int>(exit);
}
