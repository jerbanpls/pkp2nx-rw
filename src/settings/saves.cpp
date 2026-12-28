// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "saves_work.hpp"

extern "C" {
#include "o2n/remove.h"
}

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <dirent.h>
#include <map>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

using namespace o2n;
using namespace o2n::saves;

namespace
{

constexpr char ZIP[] = ".zip", HALF[] = ".zip.new"; // a backup, and one that is not finished
constexpr char BEFORE[] = "before a restore";
constexpr char ASKED[] = "/backup-wanted.txt"; // engine_saves.py writes it
constexpr uint64_t SPARE = 8u << 20; // left free on the card

bool endsWith(const std::string& text, const std::string& end)
{
    return text.size() >= end.size() && !text.compare(text.size() - end.size(), end.size(), end);
}

// The names in a folder, without the dot entries. Throws when it cannot be read to its end: a
// file that is missed would be missing in the backup.
std::vector<std::string> namesIn(const std::string& path)
{
    struct Close
    {
        void operator()(DIR* d) const { closedir(d); }
    };
    const std::unique_ptr<DIR, Close> open(opendir(path.c_str()));
    if (!open)
        throw SaveError("cannot open a folder");
    std::vector<std::string> names;
    for (;;)
    {
        errno                 = 0;
        const dirent* const e = readdir(open.get());
        if (!e)
            break;
        if (std::strcmp(e->d_name, ".") && std::strcmp(e->d_name, ".."))
            names.emplace_back(e->d_name);
    }
    if (errno && errno != ENOENT) // the console's end of a folder
        throw SaveError("cannot read a folder to its end");
    std::sort(names.begin(), names.end());
    return names;
}

// The top of the card, where JKSV has its folder.
std::string cardOf(const Place& place) { return place.root.substr(0, place.root.rfind("/switch/")); }

void addFiles(const OpenSave& save, const std::string& below, std::vector<File>& files)
{
    for (const std::string& name : namesIn(save.path(below)))
    {
        const std::string file = below + name;
        struct stat info;
        if (file == STAGE)
            continue;
        if (stat(save.path(file).c_str(), &info))
            throw SaveError("cannot look at " + file);
        if (S_ISDIR(info.st_mode))
            addFiles(save, file + "/", files);
        else
            files.push_back({file, static_cast<uint64_t>(info.st_size)});
    }
}

std::string stamp(std::time_t when)
{
    char text[32] = "";
    if (const std::tm* t = std::localtime(&when))
        std::strftime(text, sizeof text, "%Y-%m-%d_%H-%M-%S", t);
    return text;
}

// A path that is free, "<player> - 2026-12-25_20-15-00.zip". The PC app reads the date from it and
// numbers a name that is taken in the same way.
std::string freeName(const Place& place, const O2nUiPlayer& player, bool before)
{
    const std::string stem = place.folder() + "/" + saves::nameInFiles(player) + " - " +
                             (before ? BEFORE + std::string(" - ") : "") +
                             stamp(std::time(nullptr));
    std::string path = stem + ZIP;
    for (int n = 2; isThere(path); ++n)
        path = stem + " (" + std::to_string(n) + ")" + ZIP;
    return path;
}

// What an earlier backup left when it was cut off. Only names that a finished one never has.
void removeHalves(const Place& place)
{
    for (const std::string& name : namesIn(place.folder()))
        if (endsWith(name, HALF) || (endsWith(name, ".zip.tmp") && name.find("-pokohexnx-") != std::string::npos))
            std::remove((place.folder() + "/" + name).c_str());
}

void pack(save::ZipWriter& zip, const OpenSave& save, const File& file, const save::ZipEntry& like)
{
    std::vector<uint8_t> piece(PIECE);
    save::ZipEntry entry = like;
    entry.name           = file.name;
    const FilePtr in     = openFile(save.path(file.name), "rb");
    uint64_t left        = file.size;
    // The game's files are compressed already: more effort would only take longer.
    zip.begin(entry, 1);
    while (const size_t n = std::fread(piece.data(), 1, piece.size(), in.get()))
    {
        if (n > left)
            break;
        zip.add(piece.data(), n);
        left -= n;
    }
    if (left || std::ferror(in.get()))
        throw SaveError("cannot read " + file.name);
    zip.end();
}

void addFrom(std::vector<Backup>& all, const std::string& folder, bool ours)
{
    std::vector<std::string> names;
    try
    {
        names = namesIn(folder);
    }
    catch (const SaveError&) // no such folder: no backups
    {
    }
    for (const std::string& name : names)
    {
        struct stat info;
        const std::string path = folder + "/" + name;
        if (name[0] == '.' || !endsWith(name, ZIP) || stat(path.c_str(), &info) || S_ISDIR(info.st_mode))
            continue;
        Backup b;
        b.path = path;
        b.name = name;
        b.when = madeAt(name, info.st_mtime);
        b.kind = name.find("-pokohexnx-") != std::string::npos ? Kind::Edited
                 : !ours                                       ? Kind::Jksv
                 : name.find(std::string(" - ") + BEFORE + " - ") != std::string::npos
                     ? Kind::BeforeRestore
                     : Kind::Yours;
        if (ours && name.find(" - ") != std::string::npos)
            b.player = name.substr(0, name.find(" - "));
        all.push_back(b);
    }
}

} // namespace

std::string saves::nameInFiles(const O2nUiPlayer& player)
{
    char who[64];
    o2n_title_file_name(player.name, "Player", who, sizeof who);
    if (player.name[0] && std::string(who) == player.name)
        return who;
    // Letters went missing, maybe all of them: with a part of the account's number two players
    // still have two names.
    char tag[8];
    const uint64_t id = player.id[0] ^ player.id[1];
    std::snprintf(tag, sizeof tag, " %04x", static_cast<unsigned>((id ^ id >> 16 ^ id >> 32 ^ id >> 48) & 0xffff));
    return who + std::string(tag);
}

void saves::logFailure(const Place& place, const char* step, const std::exception& e)
{
    // Not the names of files on the card: players' names are in them.
    const std::string text = e.what();
    place.log(std::string(step) + ": " + text.substr(0, text.find(cardOf(place))));
}

// ---- Files ----

std::string saves::code(const char* what, uint32_t rc)
{
    char text[64];
    std::snprintf(text, sizeof text, "%s 0x%x", what, static_cast<unsigned>(rc));
    return text;
}

bool saves::isThere(const std::string& path)
{
    struct stat info;
    return stat(path.c_str(), &info) == 0;
}

void saves::makeFolder(const std::string& path)
{
#ifdef _WIN32
    const bool made = !_mkdir(path.c_str());
#else
    const bool made = !mkdir(path.c_str(), 0777);
#endif
    if (!made && !isThere(path))
        throw SaveError("cannot make a folder");
}

FilePtr saves::openFile(const std::string& path, const char* mode)
{
    FilePtr file(std::fopen(path.c_str(), mode));
    if (!file)
        throw SaveError(std::string("cannot open a file: ") + std::strerror(errno));
    std::setvbuf(file.get(), nullptr, _IONBF, 0);
    return file;
}

void saves::closeWritten(FilePtr file)
{
    const bool written = !std::fflush(file.get()) && !std::ferror(file.get());
    if (std::fclose(file.release()) || !written)
        throw SaveError("cannot finish a file");
}

OpenSave::OpenSave(const Place& place, const O2nUiPlayer& player, bool write)
    : is(o2n_ui_save_open(place.title, &player, write))
{
    if (is.rc)
        throw SaveError(code("cannot open the save:", is.rc));
}

void OpenSave::commit() const
{
    if (const uint32_t rc = o2n_ui_save_commit())
        throw SaveError(code("cannot commit:", rc));
}

std::vector<File> saves::filesIn(const OpenSave& save)
{
    std::vector<File> files;
    addFiles(save, "", files);
    return files;
}

std::vector<Item> saves::allIn(const save::ZipArchive& zip)
{
    std::vector<Item> items;
    for (const save::ZipEntry& entry : zip.entries())
        items.push_back({entry.name, &entry});
    return items;
}

void saves::expectSame(const std::string& path, const save::ZipArchive& zip,
                       const save::ZipEntry& entry)
{
    const FilePtr file = openFile(path, "rb");
    std::vector<uint8_t> piece(PIECE);
    zip.stream(entry, [&](const uint8_t* want, size_t size) {
        while (size)
        {
            const size_t n = std::min(size, piece.size());
            if (std::fread(piece.data(), 1, n, file.get()) != n || std::memcmp(piece.data(), want, n))
                throw SaveError(entry.name + " is not the same");
            want += n;
            size -= n;
        }
    });
    if (std::fread(piece.data(), 1, 1, file.get()) != 0)
        throw SaveError(entry.name + " is longer");
}

void saves::expectSame(const OpenSave& save, const save::ZipArchive* zip,
                       const std::vector<Item>& items)
{
    std::map<std::string, uint64_t> have;
    for (const File& file : filesIn(save))
        have[file.name] = file.size;
    if (have.size() != items.size())
        throw SaveError("the save has " + std::to_string(have.size()) + " files, not " +
                        std::to_string(items.size()));
    for (const Item& item : items)
    {
        const auto file = have.find(item.name);
        if (file == have.end() || file->second != item.entry->size)
            throw SaveError(item.name + " is missing or has another size");
        expectSame(save.path(item.name), *zip, *item.entry);
    }
}

// ---- Backing up ----

std::string saves::makeBackup(const Place& place, const O2nUiPlayer& player, bool before)
{
    makeFolder(place.folder());
    removeHalves(place);

    const OpenSave save(place, player, false);
    const std::vector<File> files = filesIn(save);
    if (before && files.empty())
        return "";
    uint64_t bytes = SPARE;
    for (const File& file : files)
        bytes += file.size + file.size / 1000 + 1024; // if nothing gets smaller
    if (o2n_ui_card_room() < bytes)
        throw NoRoom("the card needs " + std::to_string(bytes) + " free bytes");

    save::ZipEntry like;
    const std::time_t now = std::time(nullptr);
    if (const std::tm* t = std::localtime(&now))
    {
        like.time = static_cast<uint16_t>(t->tm_hour << 11 | t->tm_min << 5 | t->tm_sec / 2);
        like.date = static_cast<uint16_t>(std::max(0, t->tm_year - 80) << 9 | (t->tm_mon + 1) << 5 |
                                          t->tm_mday);
    }

    const std::string path = freeName(place, player, before);
    const std::string half = path.substr(0, path.size() - std::strlen(ZIP)) + HALF;
    try
    {
        save::ZipWriter zip(half);
        for (const File& file : files)
            pack(zip, save, file, like);
        zip.finish();
        {
            // Read back from the card, against the save read once more. Closed again before the
            // rename: the console renames no file that is open.
            const save::ZipArchive written(half);
            expectSame(save, &written, allIn(written));
        }
        o2n_ui_card_flush();
        if (isThere(path) || std::rename(half.c_str(), path.c_str()))
            throw SaveError("cannot name the backup");
    }
    catch (...)
    {
        std::remove(half.c_str());
        throw;
    }
    o2n_ui_card_flush();
    return path;
}

Answer saves::closeGameFirst()
{
    return {false, "The Game Is Still Open",
            "Close the game first, then try again. Nothing was changed."};
}

Answer saves::backUp(const Place& place, const O2nUiPlayer& player, const Tell& tell)
{
    if (gameRuns(place))
        return closeGameFirst();
    tell("Copying your save and checking the copy.");
    try
    {
        bool begun = true;
        {
            const OpenSave save(place, player, false);
            for (const char* name : NEEDED)
                begun = begun && isThere(save.path(name));
        }
        if (!begun)
            return {false, "Nothing to Back Up Yet",
                    "This player hasn't saved in the game. Play until the game has saved once, "
                    "then come back."};
        const std::string path = makeBackup(place, player, false);
        place.log("backup made");
        return {true, "Backup Finished",
                "Your save was copied to the SD card, and the copy was checked.\n\n" +
                    path.substr(path.rfind('/') + 1),
                path};
    }
    catch (const NoRoom& e)
    {
        logFailure(place, "backup", e);
        return {false, "Not Enough Space",
                "The SD card is too full for a backup. Free up some space, then try again. Your "
                "save and your other backups weren't changed."};
    }
    catch (const std::exception& e)
    {
        logFailure(place, "backup", e);
        return {false, "Backup Not Made",
                "Your save couldn't be copied to the SD card. Your save and your other backups "
                "weren't changed. Restart the Switch and try again. If it stops again, check the "
                "SD card."};
    }
}

// ---- Asked for by the PC ----

bool saves::asked(const Place& place) { return isThere(place.folder() + ASKED); }

void saves::forgetAsked(const Place& place)
{
    std::remove((place.folder() + ASKED).c_str());
    o2n_ui_card_flush();
}

// ---- What there is ----

std::vector<O2nUiPlayer> saves::players(const Place& place, bool* listed)
{
    std::vector<O2nUiPlayer> all(8); // as many accounts as a console can have
    uint32_t count = 0;
    const uint32_t rc =
        o2n_ui_save_players(place.title, all.data(), static_cast<uint32_t>(all.size()), &count);
    if (listed)
        *listed = !rc;
    if (rc)
        place.log(code("cannot list the saves:", rc));
    all.resize(count);
    return all;
}

bool saves::gameRuns(const Place& place)
{
    const O2nUiApp app = o2n_ui_running_app();
    return !app.rc && app.pid && app.tid == place.title && !app.self;
}

std::time_t saves::madeAt(const std::string& name, std::time_t otherwise)
{
    // The last date counts: a player's name may look like one too.
    constexpr char SHAPE[] = "0000-00-00_00-00";
    constexpr size_t LONG  = sizeof SHAPE - 1;
    const auto fits        = [&](size_t at, const char* shape) {
        for (size_t i = 0; shape[i]; ++i)
        {
            const char c = at + i < name.size() ? name[at + i] : '\0';
            if (shape[i] == '0' ? c < '0' || c > '9' : c != shape[i] && !(shape[i] == '_' && c == ' '))
                return false;
        }
        return true;
    };
    size_t found = std::string::npos;
    for (size_t at = 0; at + LONG <= name.size(); ++at)
        if (fits(at, SHAPE))
        {
            found = at;
            at += LONG - 1;
        }
    if (found == std::string::npos)
        return otherwise;
    const auto number = [&](size_t at, size_t digits) { return std::stoi(name.substr(found + at, digits)); };
    std::tm t{};
    t.tm_year  = number(0, 4) - 1900;
    t.tm_mon   = number(5, 2) - 1;
    t.tm_mday  = number(8, 2);
    t.tm_hour  = number(11, 2);
    t.tm_min   = number(14, 2);
    t.tm_sec   = fits(found + LONG, "-00") ? number(17, 2) : 0;
    t.tm_isdst = -1;
    const std::time_t when = std::mktime(&t);
    return when == static_cast<std::time_t>(-1) ? otherwise : when;
}

std::string saves::inWords(std::time_t when, std::time_t now)
{
    std::tm then{}, today{};
    if (const std::tm* t = std::localtime(&when))
        then = *t;
    if (const std::tm* t = std::localtime(&now))
        today = *t;
    std::tm before  = today;
    before.tm_mday -= 1;
    before.tm_isdst = -1;
    std::mktime(&before);
    const auto sameDay = [&then](const std::tm& day) {
        return then.tm_year == day.tm_year && then.tm_yday == day.tm_yday;
    };

    char clock[16], date[48];
    std::snprintf(clock, sizeof clock, "%d:%02d %s", (then.tm_hour + 11) % 12 + 1, then.tm_min % 60,
                  then.tm_hour < 12 ? "AM" : "PM");
    const char* const MONTHS[] = {"January", "February", "March",     "April",   "May",      "June",
                                  "July",    "August",   "September", "October", "November", "December"};
    const int end = std::snprintf(date, sizeof date, "%s %d", MONTHS[then.tm_mon % 12], then.tm_mday);
    if (then.tm_year != today.tm_year)
        std::snprintf(date + end, sizeof date - end, ", %d", then.tm_year + 1900);
    return std::string(sameDay(today) ? "Today" : sameDay(before) ? "Yesterday" : date) + ", " + clock;
}

std::vector<Backup> saves::list(const Place& place)
{
    std::vector<Backup> all;
    addFrom(all, place.folder(), true);

    // JKSV names a game's folder as the game.
    const std::string card = cardOf(place);
    std::vector<std::string> theirs;
    try
    {
        theirs = namesIn(card + "/JKSV");
    }
    catch (const SaveError&) // no JKSV on this card
    {
    }
    for (const std::string& game : theirs)
    {
        std::string lower = game;
        for (char& c : lower)
            c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
        if (lower.find("pokopia") != std::string::npos)
            addFrom(all, card + "/JKSV/" + game, false);
    }
    std::sort(all.begin(), all.end(), [](const Backup& a, const Backup& b) {
        if (a.when != b.when)
            return a.when > b.when;
        // An edited copy has the date of its original in its name, and is newer.
        const bool edited = a.kind == Kind::Edited, other = b.kind == Kind::Edited;
        return edited != other ? edited : a.name > b.name;
    });
    return all;
}
