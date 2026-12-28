// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "link_play.hpp"

#include "platform.h"

extern "C" {
#include "o2n/codec.h"
}

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace fs = std::filesystem;

namespace
{
// SHA-256 of exefs.nsp in the author's nightly build of 2026-12-27
constexpr const char* PROGRAM_SHA = "1a7bb57e1afe995ea0ad32ac72411ef73bc1387ff4ccf9e6dcbb6fb20530e83e";
// Beside the program, so that the app removes only what it installed.
constexpr const char* MARK = "installed-by-pkp2nx.txt";
constexpr const char* TOOLBOX = "{\n    \"name\": \"ldn_mitm\",\n    \"tid\": \"4200000000000010\",\n    \"requires_reboot\": true\n}\n";
constexpr size_t LARGEST = 4 * 1024 * 1024;
constexpr uint32_t TESTED[] = {0x010C03}; // Atmosphere 1.12.3

fs::path folder()
{
    return fs::path(o2n_ui_programs()) / "4200000000000010";
}

bool read(const fs::path& file, std::string& data)
{
    std::ifstream in(file, std::ios::binary);
    data.assign(std::istreambuf_iterator<char>(in), {});
    return in.good() || in.eof();
}

} // namespace

bool o2n::ui::linkPlayTested(const std::string& data)
{
    uint8_t digest[32];
    o2n_sha256(data.data(), data.size(), digest);
    std::string words;
    for (const uint8_t byte : digest)
        for (const int half : {byte >> 4, byte & 15})
            words += "0123456789abcdef"[half];
    return words == PROGRAM_SHA;
}

namespace
{

bool write(const fs::path& file, const std::string& data)
{
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
        out.close();
        if (!out)
            return false;
    }
    o2n_ui_card_flush();
    std::string back;
    return read(file, back) && back == data;
}

// The first free name, so that no older copy is lost.
fs::path keepAt()
{
    const fs::path all = fs::path(o2n_ui_root()) / "backup";
    std::error_code e;
    fs::create_directories(all, e);
    for (int i = 1;; ++i)
    {
        const fs::path at = all / ("ldn_mitm-" + std::to_string(i));
        if (!fs::exists(at, e))
            return at;
    }
}
} // namespace

bool o2n::ui::linkPlayFits(uint32_t atmosphere)
{
    for (const uint32_t tested : TESTED)
        if (tested == atmosphere)
            return true;
    return false;
}

o2n::ui::LinkPlay o2n::ui::linkPlayState()
{
    std::error_code e;
    if (!fs::exists(folder() / "exefs.nsp", e))
        return LinkPlay::Off;
    if (!fs::exists(folder() / "flags" / "boot2.flag", e))
        return LinkPlay::NotStarted;
    return fs::exists(folder() / MARK, e) ? LinkPlay::Ours : LinkPlay::Another;
}

std::string o2n::ui::linkPlayFolder()
{
    return (fs::path(o2n_ui_root()) / "ldn_mitm").string();
}

std::vector<std::string> o2n::ui::linkPlayFiles()
{
    std::vector<std::string> names;
    std::error_code e;
    fs::create_directories(linkPlayFolder(), e);
    for (fs::directory_iterator at(linkPlayFolder(), e), end; !e && at != end; at.increment(e))
        if (at->path().extension() == ".nsp")
            names.push_back(at->path().filename().string());
    std::sort(names.begin(), names.end());
    return names;
}

std::string o2n::ui::readLinkPlayFile(const std::string& path)
{
    const fs::path file = path;
    std::error_code e;
    const auto size = fs::file_size(file, e);
    std::string program;
    if (e || size > LARGEST || !read(file, program))
        program.clear();
    return program;
}

std::string o2n::ui::installLinkPlay(const std::string& program, std::string& kept)
{
    kept.clear();
    if (program.size() < 1024 || program.size() > LARGEST || program.compare(0, 4, "PFS0") != 0)
        return "This is not an ldn_mitm program file. Nothing was changed.";

    const fs::path to = folder(), part = to.string() + ".new";
    std::error_code e;
    // Complete beside the old one first: until the last step the console starts what it started before.
    fs::remove_all(part, e);
    fs::create_directories(part / "flags", e);
    if (e || !write(part / "exefs.nsp", program) || !write(part / "toolbox.json", TOOLBOX) ||
        !write(part / MARK, linkPlayTested(program) ? "tested version\n" : "own version\n") || !write(part / "flags" / "boot2.flag", ""))
    {
        fs::remove_all(part, e);
        return "Could not write to the SD card. Nothing was changed.";
    }
    if (fs::exists(to, e))
    {
        const fs::path old = keepAt();
        fs::rename(to, old, e);
        if (e)
        {
            fs::remove_all(part, e);
            return "Could not back up the version that is there. Nothing was changed.";
        }
        kept = old.string();
    }
    fs::rename(part, to, e);
    if (e)
    {
        std::error_code again;
        if (!kept.empty())
            fs::rename(kept, to, again);
        fs::remove_all(part, again);
        kept.clear();
        return "Could not write to the SD card. Nothing was changed.";
    }
    o2n_ui_card_flush();
    return {};
}

std::string o2n::ui::removeLinkPlay()
{
    if (linkPlayState() != LinkPlay::Ours)
        return "PKP2NX did not install this version, so it stays.";
    std::error_code e;
    fs::remove(folder() / "flags" / "boot2.flag", e); // first: without it nothing starts any more
    for (const char* name : {"flags", "exefs.nsp", "toolbox.json", MARK})
        fs::remove(folder() / name, e);
    fs::remove(folder(), e);
    o2n_ui_card_flush();
    return linkPlayState() == LinkPlay::Off ? "" : "Could not delete it from the SD card.";
}
