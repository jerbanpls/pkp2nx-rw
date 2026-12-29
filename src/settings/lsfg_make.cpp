// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "lsfg_make.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <new>

extern "C" {
#include "platform.h"
}

namespace fs = std::filesystem;
using namespace o2n::lsfg;

namespace
{

constexpr uint64_t MB       = 1u << 20;
constexpr uint64_t DLL_MOST = 256 * MB; // as DLL_MOST of tools/lsfg/options.hpp
// Beside the DLL itself. On a console all of it took about 18 MB, with the DLL. The rest is for peaks
// that watchMemory does not see: the compiler ends the app when it gets no memory.
constexpr uint64_t MEMORY_NEEDED = 64 * MB;
constexpr uint64_t ROOM_NEEDED   = 8 * MB; // on the card; the files are less than 1 MB

// The names that the PC app uses too (_paths in scripts/o2n_lsfg_stage.py): either one puts
// right what the other left.
struct Around
{
    explicit Around(const std::string& cache)
        : now(cache), fresh(cache + ".staging"), old(cache + ".prev"), journal(cache + ".journal") {}
    fs::path now, fresh, old, journal;
};

bool there(const fs::path& path)
{
    std::error_code e;
    return fs::exists(path, e);
}

// A file or a folder with all in it. remove_all alone leaves a file where it is on the console.
bool clear(const fs::path& path, const Say& say)
{
    std::error_code e;
    if (!fs::remove(path, e))
        fs::remove_all(path, e);
    if (!there(path))
        return true;
    say(path.string() + " could not be deleted: " + e.message());
    return false;
}

bool shift(const fs::path& from, const fs::path& to)
{
    std::error_code e;
    fs::rename(from, to, e);
    return !e;
}

// A manifest and the shaders 00, 01... without a gap, none of them empty.
bool complete(const fs::path& cache)
{
    const auto filled = [&cache](const char* name) {
        std::error_code e;
        const uintmax_t bytes = fs::file_size(cache / name, e);
        return !e && bytes > 0;
    };
    size_t entries = 0, shaders = 0;
    std::error_code e;
    for (fs::directory_iterator it(cache, e), end; !e && it != end; it.increment(e))
        entries += it->path().extension() == ".dksh";
    char name[16];
    while (std::snprintf(name, sizeof(name), "%02zu.dksh", shaders), shaders < 100 && filled(name))
        ++shaders;
    return shaders > 0 && shaders == entries && filled("manifest.bin");
}

// After a swap that was cut off: the new files when they are complete, else those from before.
void putRight(const Around& at, const Say& say)
{
    if (!there(at.journal))
        return;
    const bool keep = complete(at.now);
    say(keep ? "a swap was cut off: the new files stay" : "a swap was cut off: the old files come back");
    if (keep ? clear(at.old, say) : !there(at.old) || (clear(at.now, say) && shift(at.old, at.now)))
        clear(at.journal, say);
}

// The new files take the place of the old ones, or everything is as before.
bool swapIn(const Around& at, const Say& say)
{
    if (!there(at.now))
        return shift(at.fresh, at.now);
    std::FILE* const note = clear(at.old, say) ? std::fopen(at.journal.string().c_str(), "wb") : nullptr;
    if (!note)
        return false;
    std::fputs("promoting\n", note);
    std::fclose(note);
    o2n_ui_card_flush();
    bool good = shift(at.now, at.old);
    if (good && !shift(at.fresh, at.now))
    {
        good = false;
        if (!shift(at.old, at.now))
            return false; // the journal stays, for putRight
    }
    o2n_ui_card_flush();
    clear(at.old, say);
    clear(at.journal, say);
    return good;
}

std::string megabytes(uint64_t bytes)
{
    return std::to_string(bytes / MB) + " MB";
}

// The folder of this file as a player looks for it: without the name of the card.
std::string folderWords(const std::string& file)
{
    const size_t from = file.find(':');
    return file.substr(from == std::string::npos ? 0 : from + 1, file.rfind("/") - (from + 1));
}

Outcome no(const std::string& title, const std::string& text)
{
    return {false, title, text};
}

Outcome inWords(Failure failure)
{
    static const char* const KEPT = " Files you made before were not changed.";
    switch (failure)
    {
        case Failure::None:
            return {true, "The Files Are Ready",
                    "You can turn on Frame Generation (LSFG) now. The next start of the game uses it."};
        case Failure::WrongFile:
            return no("This Lossless.dll Does Not Work",
                      "The file is damaged, or from a version that PKP2NX does not know. Copy it again from "
                      "an up-to-date Lossless Scaling." + std::string(KEPT));
        case Failure::Memory:
            return no("Not Enough Memory",
                      "This needs more memory than the Album gives this app. Close it, hold R while you "
                      "start any game, and open PKP2NX in the homebrew menu that appears." + std::string(KEPT));
        case Failure::Write:
            return no("Couldn't Write the Files",
                      "Make some room on the SD card, then try again." + std::string(KEPT));
        case Failure::ReadBack:
            return no("The SD Card Returned Other Data",
                      "The new files did not come back the way they were written. Check the SD card, then "
                      "try again." + std::string(KEPT));
        case Failure::Cancelled:
            return no("Canceled", "No files were made." + std::string(KEPT));
        case Failure::Shader:
            break;
    }
    return no("Couldn't Make the Files",
              "One of the shaders did not work out. Please make the files with the PC app, and send us "
              "lsfg.log from the logs folder." + std::string(KEPT));
}

Failure work(const std::vector<std::string>& dlls, const Around& at, Progress& progress, const Say& say,
             std::string& detail, bool& missing)
{
    const auto dll = std::find_if(dlls.begin(), dlls.end(), [](const std::string& path) { return there(path); });
    missing        = dll == dlls.end();
    if (missing)
        return Failure::WrongFile;
    std::error_code e;
    const uint64_t bytes = fs::file_size(*dll, e);
    if (e || bytes == 0 || bytes > DLL_MOST)
    {
        detail = "its size";
        return Failure::WrongFile;
    }
    const uint64_t memory = o2n_ui_memory_room();
    say(*dll + ": " + std::to_string(bytes) + " bytes. Free memory: " + megabytes(memory));
    if (memory < bytes + MEMORY_NEEDED)
    {
        detail = "less than " + megabytes(bytes + MEMORY_NEEDED) + " free";
        return Failure::Memory;
    }
    if (o2n_ui_card_room() < ROOM_NEEDED)
    {
        detail = "the card is full";
        return Failure::Write;
    }

    std::vector<uint8_t> content(bytes);
    const std::unique_ptr<std::FILE, int (*)(std::FILE*)> file(std::fopen(dll->c_str(), "rb"), std::fclose);
    if (!file || std::fread(content.data(), 1, content.size(), file.get()) != content.size())
    {
        detail = "it cannot be read";
        return Failure::WrongFile;
    }
    if (!clear(at.fresh, say))
    {
        detail = "old " + at.fresh.string() + " stays";
        return Failure::Write;
    }
    const Failure failure = prepare(content, at.fresh.string(), progress, say, detail);
    if (failure != Failure::None)
        return failure;
    if (progress.cancel)
        return Failure::Cancelled;
    if (swapIn(at, say))
        return Failure::None;
    detail = "the folders could not change places";
    return Failure::Write;
}

} // namespace

void o2n::lsfg::watchMemory(Progress& progress)
{
    const uint64_t now = o2n_ui_memory_room();
    uint64_t least     = progress.leastMemory;
    while (now < least && !progress.leastMemory.compare_exchange_weak(least, now))
    {
    }
}

Outcome o2n::lsfg::make(const Places& places, Progress& progress, const Say& say)
{
    const auto begun = std::chrono::steady_clock::now();
    const Around at(places.cache);
    std::string detail;
    bool missing = false;
    Failure failure;
    putRight(at, say);
    try
    {
        failure = work(places.dlls, at, progress, say, detail, missing);
    }
    catch (const std::bad_alloc&)
    {
        detail  = "bad_alloc";
        failure = Failure::Memory;
    }
    if (missing)
    {
        say("no Lossless.dll");
        return no("No Lossless.dll on the SD Card",
                  "Copy Lossless.dll from your own Lossless Scaling to the folder " +
                      folderWords(places.dlls.front()) + " on the SD card, then try again.");
    }
    if (failure != Failure::None)
        clear(at.fresh, say);
    const std::chrono::duration<double> took = std::chrono::steady_clock::now() - begun;
    char numbers[96];
    std::snprintf(numbers, sizeof(numbers), "%u shaders, %.1f seconds, least free memory %llu MB",
                  progress.done.load(), took.count(),
                  static_cast<unsigned long long>(std::min(progress.leastMemory.load(), o2n_ui_memory_room()) / MB));
    const Outcome outcome = inWords(failure);
    say(outcome.title + (detail.empty() ? "" : " (" + detail + ")") + ": " + numbers);
    return outcome;
}
