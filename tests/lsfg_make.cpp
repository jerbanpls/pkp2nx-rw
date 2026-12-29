// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// src/settings/lsfg_make.cpp with a prepare() that writes what the scene asks for: which files are
// on the card afterwards, whatever goes wrong. Made-up files only.
#include "lsfg_make.hpp"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <sys/stat.h>

namespace fs = std::filesystem;
using namespace o2n::lsfg;

static unsigned fails;
static std::string scene;
#define CHECK(x)                                                                                    \
    do                                                                                              \
    {                                                                                               \
        if (!(x))                                                                                   \
        {                                                                                           \
            std::fprintf(stderr, "%d: %s [%s]\n", __LINE__, #x, scene.c_str());                     \
            ++fails;                                                                                \
        }                                                                                           \
    } while (0)

static std::function<Failure(const std::string&, Progress&)> engine;
static size_t dllBytes;

static void write(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path) << text;
}

static std::string read(const fs::path& path)
{
    std::ifstream file(path);
    return {std::istreambuf_iterator<char>(file), {}};
}

static void writeCache(const fs::path& dir, const std::string& text, int shaders = 3)
{
    for (int i = 0; i < shaders; i++)
        write(dir / ("0" + std::to_string(i) + ".dksh"), text);
    write(dir / "manifest.bin", text);
}

Failure o2n::lsfg::prepare(const std::vector<uint8_t>& dll, const std::string& into, Progress& progress,
                           const Say&, std::string&)
{
    dllBytes = dll.size();
    return engine(into, progress);
}

int main(int, char** argv)
{
    const fs::path card = argv[1];
    const fs::path dir = card / "lsfg", now = dir / "cache", fresh = dir / "cache.staging",
                   old = dir / "cache.prev", journal = dir / "cache.journal", dll = dir / "Lossless.dll",
                   shared = card / "config/Lossless.dll";
    std::string said;
    const auto begin = [&](const char* name) {
        scene = name;
        fs::remove_all(card);
        fs::create_directories(dir);
        write(dll, "a library");
        said.clear();
        dllBytes = 0;
        unsetenv("O2N_UI_MEMORY");
        unsetenv("O2N_UI_CARD_ROOM");
        engine = [](const std::string& into, Progress&) {
            writeCache(into, "new");
            return Failure::None;
        };
    };
    const auto run = [&] {
        Progress progress;
        return make({{dll.string(), shared.string()}, now.string()}, progress,
                    [&](const std::string& line) { said += line + "\n"; });
    };
    // Which files the runtime would find, and that nothing else is left.
    const auto stands = [&](const std::string& text) {
        CHECK(read(now / "manifest.bin") == text);
        CHECK(read(now / "02.dksh") == text);
        CHECK(!fs::exists(fresh));
        CHECK(!fs::exists(old));
        CHECK(!fs::exists(journal));
    };

    begin("first files");
    CHECK(run().good);
    stands("new");
    CHECK(dllBytes == 9);
    CHECK(said.find("least free memory") != std::string::npos);

    begin("new files for old ones");
    writeCache(now, "old", 4);
    CHECK(run().good);
    stands("new");
    CHECK(!fs::exists(now / "03.dksh"));

    begin("no DLL");
    fs::remove(dll);
    writeCache(now, "old");
    {
        const Outcome outcome = run();
        CHECK(!outcome.good);
        CHECK(outcome.title == "No Lossless.dll on the SD Card");
        CHECK(outcome.text.find(dir.string() + " ") != std::string::npos);
    }
    stands("old");
    CHECK(dllBytes == 0);

    begin("the DLL of other projects");
    fs::remove(dll);
    write(shared, "one more library");
    CHECK(run().good);
    CHECK(dllBytes == 16);

    begin("an empty DLL");
    write(dll, "");
    CHECK(run().title == "This Lossless.dll Does Not Work");
    CHECK(dllBytes == 0);

    begin("little memory");
    writeCache(now, "old");
    setenv("O2N_UI_MEMORY", "50", 1);
    CHECK(run().title == "Not Enough Memory");
    stands("old");
    CHECK(dllBytes == 0);

    begin("as much memory as the Album gives");
    setenv("O2N_UI_MEMORY", "200", 1);
    CHECK(run().good);
    stands("new");

    begin("a full card");
    writeCache(now, "old");
    setenv("O2N_UI_CARD_ROOM", "1000", 1);
    CHECK(run().title == "Couldn't Write the Files");
    stands("old");
    CHECK(dllBytes == 0);

    for (const Failure failure : {Failure::WrongFile, Failure::Shader, Failure::Memory, Failure::Write,
                                  Failure::ReadBack, Failure::Cancelled})
    {
        begin("it fails on the way");
        writeCache(now, "old");
        engine = [failure](const std::string& into, Progress&) {
            write(into + "/00.dksh", "half");
            return failure;
        };
        CHECK(!run().good);
        stands("old");
    }

    begin("closed at the last moment");
    writeCache(now, "old");
    engine = [](const std::string& into, Progress& progress) {
        writeCache(into, "new");
        progress.cancel = true;
        return Failure::None;
    };
    CHECK(run().title == "Canceled");
    stands("old");

    begin("no memory left while it works");
    writeCache(now, "old");
    engine = [](const std::string&, Progress&) -> Failure { throw std::bad_alloc(); };
    CHECK(run().title == "Not Enough Memory");
    stands("old");

    // Each state in which the power can go, and then a run that makes no new files: what was there
    // has to be back.
    const auto broken = [&](const char* name) {
        begin(name);
        engine = [](const std::string&, Progress&) { return Failure::Shader; };
        write(journal, "promoting\n");
    };
    broken("cut off before the swap");
    writeCache(now, "old");
    writeCache(fresh, "new");
    CHECK(!run().good);
    stands("old");

    broken("cut off in the middle of the swap");
    writeCache(old, "old");
    writeCache(fresh, "new");
    CHECK(!run().good);
    stands("old");

    broken("cut off after the swap");
    writeCache(old, "old");
    writeCache(now, "new");
    CHECK(!run().good);
    stands("new");

    broken("cut off in the PC app's copy");
    writeCache(old, "old");
    write(now / "00.dksh", "new");
    CHECK(!run().good);
    stands("old");

    begin("a card that takes nothing");
    writeCache(now, "old");
    engine = [](const std::string& into, Progress&) {
        std::error_code e;
        fs::create_directories(into, e);
        return e ? Failure::Write : Failure::None;
    };
    chmod(dir.c_str(), 0500);
    CHECK(run().title == "Couldn't Write the Files");
    chmod(dir.c_str(), 0700);
    CHECK(read(now / "manifest.bin") == "old");

    fs::remove_all(card);
    if (fails)
        return 1;
    std::puts("LSFG_MAKE_PASS");
}
