// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The order of an install, and what a cut leaves:
//
//   1. the card's file is compared with its receipt          nothing has changed
//   2. what an earlier cut left is cleared away
//   3. contents go to placeholders, hashed on the way        placeholders, which nothing uses
//   4. a note names all contents, the old ones and the new
//   5. placeholders become contents, and are read back       contents that no title uses
//      a runtime of the console's own updater goes aside   the old title with its own runtime
//   6. the title's list is set and committed                 <- the old title until here, then the
//   7. the HOME Menu's record, when it is another               new one
//   8. other versions of this title leave the lists
//   9. contents in the note that no title uses go, then the note
//
// The next run begins with step 9 (tidy), so it ends what a cut left. The layouts are the ones
// Switchbrew describes under "NCA", "CNMT" and "NCM services"; PFS0 is the container of an NSP.

#include "install.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

extern "C" {
#include "o2n/codec.h"
#include "o2n/config.h"
#include "o2n/util.h"
#include "platform.h"
#include "titles.h"
}

#ifdef _WIN32
#include <io.h>
#define fsync _commit
#endif

using namespace o2n::install;

namespace
{

constexpr size_t BLOCK     = 1 << 20;
constexpr size_t MOST      = 16;       // contents of a title; ours has three
constexpr uint64_t ROOM    = 16 << 20; // to stay free on the place installed to
constexpr O2nPlace PLACES[] = {O2N_PLACE_SD, O2N_PLACE_INTERNAL};

const std::string COPY_AGAIN = "Copy the title again from the PC app.";

// Ends the install; the text is for the player.
struct Stop : std::runtime_error
{
    using std::runtime_error::runtime_error;
};
struct Cancelled
{
};

void require(bool good, const std::string& why)
{
    if (!good)
        throw Stop(why);
}

// A step that the console refused.
void done(uint32_t rc, const std::string& what)
{
    char code[16];
    std::snprintf(code, sizeof(code), "0x%x", rc);
    require(rc == 0, what + " (code " + code + ").");
}

bool operator==(const O2nContentId& a, const O2nContentId& b)
{
    return !std::memcmp(a.c, b.c, sizeof(a.c));
}

bool operator==(const O2nTitleKey& a, const O2nTitleKey& b)
{
    return a.id == b.id && a.version == b.version && a.type == b.type &&
           a.install_type == b.install_type;
}

bool isIn(const std::vector<O2nContentId>& ids, const O2nContentId& id)
{
    return std::any_of(ids.begin(), ids.end(), [&id](const O2nContentId& one) { return one == id; });
}

// ---- The file on the card ----

struct Closes
{
    void operator()(FILE* file) const { std::fclose(file); }
    void operator()(O2nStore* store) const { o2n_store_close(store); }
};
using File  = std::unique_ptr<FILE, Closes>;
using Store = std::unique_ptr<O2nStore, Closes>;

struct Content
{
    O2nContentId id;
    uint64_t at, size; // in the file
    bool meta;         // the one with the .cnmt
};

void readAt(FILE* file, uint64_t at, void* to, size_t size)
{
    require(!fseeko(file, static_cast<off_t>(at), SEEK_SET) && std::fread(to, 1, size, file) == size,
            "The title on the SD card cannot be read. " + COPY_AGAIN);
}

// "<32 hex digits>.nca" or "....cnmt.nca". Nothing else is in a title that the PC app packs.
bool contentName(const char* name, Content& content)
{
    for (size_t i = 0; i < 2 * sizeof(content.id.c); ++i)
    {
        const unsigned digit = o2n_hex_digit(name[i]); // 16 at the end of a short name
        if (digit > 15)
            return false;
        uint8_t& byte = content.id.c[i / 2];
        byte          = static_cast<uint8_t>(i % 2 ? byte | digit : digit << 4);
    }
    const char* const ending = name + 2 * sizeof(content.id.c);
    content.meta             = !std::strcmp(ending, ".cnmt.nca");
    return content.meta || !std::strcmp(ending, ".nca");
}

// The contents of a PFS0 of this size. Every number is checked against it: a table that lies about
// a place or a length is refused.
std::vector<Content> readContents(FILE* file, uint64_t whole)
{
    const std::string bad = "The title on the SD card is damaged. " + COPY_AGAIN;
    constexpr size_t HEAD = 16, ENTRY = 24, MOST_NAMES = 4096;
    uint8_t head[HEAD];
    require(whole > HEAD, bad);
    readAt(file, 0, head, HEAD);
    const size_t count = o2n_rd32(head + 4), names = o2n_rd32(head + 8);
    require(!std::memcmp(head, "PFS0", 4) && count >= 1 && count <= MOST && names >= 1 &&
                names <= MOST_NAMES,
            bad);
    const uint64_t start = HEAD + count * ENTRY + names;
    require(start < whole, bad);
    std::vector<uint8_t> table(start - HEAD);
    readAt(file, HEAD, table.data(), table.size());
    const char* const words = reinterpret_cast<const char*>(table.data() + count * ENTRY);
    require(words[names - 1] == 0, bad);

    std::vector<Content> found;
    for (size_t i = 0; i < count; ++i)
    {
        const uint8_t* const entry = table.data() + i * ENTRY;
        const uint64_t at = o2n_rd64(entry), size = o2n_rd64(entry + 8), room = whole - start;
        const size_t name = o2n_rd32(entry + 16);
        Content content{};
        require(name < names && size > 0 && size <= room && at <= room - size &&
                    contentName(words + name, content),
                bad);
        content.at   = start + at;
        content.size = size;
        for (const Content& other : found)
            require(!(other.id == content.id) &&
                        (content.at >= other.at + other.size || other.at >= content.at + content.size),
                    bad);
        found.push_back(content);
    }
    require(std::count_if(found.begin(), found.end(), [](const Content& c) { return c.meta; }) == 1,
            bad);
    return found;
}

std::string filePath(const Wanted& wanted)
{
    return wanted.root + "/install/" + wanted.name + ".nsp";
}

// The receipt, when it is one for this file and this title.
O2nReceipt readReceipt(const Wanted& wanted)
{
    O2nReceipt receipt;
    struct stat info{};
    const std::string path = wanted.root + "/install/" + wanted.name + O2N_RECEIPT_SUFFIX;
    require(o2n_receipt_load(&receipt, path.c_str()) && wanted.name + ".nsp" == receipt.file,
            "The title on the SD card was not copied to its end. " + COPY_AGAIN);
    require(receipt.title_id == wanted.id, "The title on the SD card is not the one of " +
                                               wanted.shown + ". " + COPY_AGAIN);
    require(!stat(filePath(wanted).c_str(), &info) && S_ISREG(info.st_mode) &&
                static_cast<uint64_t>(info.st_size) == receipt.size,
            "The title on the SD card is not complete. " + COPY_AGAIN);
    return receipt;
}

File openTitle(const Wanted& wanted)
{
    File file(std::fopen(filePath(wanted).c_str(), "rb"));
    require(file != nullptr, "The title on the SD card cannot be opened. " + COPY_AGAIN);
    return file;
}

// ---- What the console has ----

// One title in a list: a header of 8 bytes, the application's own of 16, then 24 bytes for each
// content, which begin with its ID.
constexpr size_t LIST_HEAD = 8, APPLICATION_HEAD = 16, LIST_ENTRY = 24;
using Listing = std::vector<uint8_t>;

std::vector<O2nContentId> idsOf(const Listing& listing)
{
    std::vector<O2nContentId> ids;
    if (listing.size() < LIST_HEAD)
        return ids;
    const size_t count = listing[2] | listing[3] << 8;
    size_t at          = LIST_HEAD + (listing[0] | listing[1] << 8);
    for (size_t i = 0; i < count && at + LIST_ENTRY <= listing.size(); ++i, at += LIST_ENTRY)
        std::memcpy(ids.emplace_back().c, listing.data() + at, sizeof(O2nContentId));
    return ids;
}

struct Installed
{
    O2nPlace place;
    O2nTitleKey key;
    std::vector<O2nContentId> ids;
};

class Console
{
  public:
    Console()
    {
        for (const O2nPlace place : PLACES)
        {
            O2nStore* store   = nullptr;
            const uint32_t rc = o2n_store_open(&store, place);
            stores[index(place)].reset(store);
            if (place == O2N_PLACE_SD)
                done(rc, "The console does not install to this SD card. Check in System Settings "
                         "that it works for games");
            else
                done(rc, "The console's list of games cannot be read");
        }
    }

    O2nStore* at(O2nPlace place) const { return stores[index(place)].get(); }

    // Every version of a title, in both places.
    std::vector<Installed> find(uint64_t title) const
    {
        std::vector<Installed> found;
        for (const O2nPlace place : PLACES)
        {
            O2nTitleKey keys[MOST];
            uint32_t count = 0;
            done(o2n_store_titles(at(place), title, keys, MOST, &count),
                 "The console's list of games cannot be read");
            for (uint32_t i = 0; i < count; ++i)
            {
                Listing listing(BLOCK / 16);
                size_t size = 0;
                done(o2n_store_get(at(place), &keys[i], listing.data(), listing.size(), &size),
                     "The console's list of games cannot be read");
                listing.resize(size);
                found.push_back({place, keys[i], idsOf(listing)});
            }
        }
        return found;
    }

    bool has(O2nPlace place, const O2nContentId& id) const
    {
        bool there = false;
        done(o2n_store_has(at(place), &id, &there), "The console's storage cannot be read");
        return there;
    }

    // Whether just these contents are what is installed, once, and on the HOME Menu.
    bool shows(const std::vector<Installed>& installed, const std::vector<Content>& contents) const
    {
        if (installed.size() != 1 || installed[0].ids.size() != contents.size())
            return false;
        const Installed& one = installed[0];
        for (const Content& content : contents)
            if (!isIn(one.ids, content.id) || !has(one.place, content.id))
                return false;
        return recordIs(recordOf(one.key.id), one.key, one.place);
    }

    // No record reads as an empty one.
    static std::vector<O2nTitleRecord> recordOf(uint64_t title)
    {
        std::vector<O2nTitleRecord> entries(2 * MOST);
        uint32_t count = 0;
        if (o2n_record_list(title, entries.data(), static_cast<uint32_t>(entries.size()), &count))
            count = 0;
        entries.resize(count);
        return entries;
    }

    // Whether its one application is this one.
    static bool recordIs(const std::vector<O2nTitleRecord>& record, const O2nTitleKey& key,
                         O2nPlace place)
    {
        bool found = false;
        for (const O2nTitleRecord& entry : record)
        {
            if (entry.key.type != O2N_TITLE_APPLICATION)
                continue;
            if (!(entry.key == key) || entry.place != place)
                return false;
            found = true;
        }
        return found;
    }

  private:
    static size_t index(O2nPlace place) { return place == O2N_PLACE_SD ? 0 : 1; }

    Store stores[2];
};

// ---- The note and what it clears away ----

struct Noted
{
    O2nPlace place;
    O2nContentId id;
};

std::string notePath(const Wanted& wanted) { return wanted.root + "/install/unfinished.txt"; }

bool noteThere(const Wanted& wanted)
{
    struct stat info{};
    return !stat(notePath(wanted).c_str(), &info);
}

// A line that is not whole is skipped.
std::vector<Noted> readNote(const Wanted& wanted)
{
    std::vector<Noted> noted;
    File file(std::fopen(notePath(wanted).c_str(), "r"));
    char line[80];
    while (file && std::fgets(line, sizeof(line), file.get()))
    {
        Content content{};
        line[std::strcspn(line, "\r\n")] = 0;
        for (const O2nPlace place : PLACES)
            if (line[0] == '0' + place && line[1] == ' ' && contentName(line + 2, content))
                noted.push_back({place, content.id});
    }
    return noted;
}

void writeNote(const Wanted& wanted, const std::vector<Noted>& noted)
{
    const std::string path = notePath(wanted), fresh = path + ".new";
    std::string text = "# What the PKP2NX app was installing. It clears up by this list.\n";
    for (const Noted& one : noted)
    {
        text += std::string(1, static_cast<char>('0' + one.place)) + " ";
        for (const uint8_t byte : one.id.c)
            for (const int digit : {byte >> 4, byte & 15})
                text += "0123456789abcdef"[digit];
        text += ".nca\n";
    }
    File file(std::fopen(fresh.c_str(), "w"));
    bool good = file && std::fwrite(text.data(), 1, text.size(), file.get()) == text.size() &&
                !std::fflush(file.get()) && !fsync(fileno(file.get()));
    good = file && !std::fclose(file.release()) && good;
    std::remove(path.c_str()); // the card's file system does not rename over a file
    require(good && !std::rename(fresh.c_str(), path.c_str()),
            "The SD card cannot be written to. Check that it has room and is not locked.");
}

// Always the same IDs, so that a run finds what an earlier one left, and never another app's.
O2nContentId partName(size_t number)
{
    const std::string words = "PKP2NX title install " + std::to_string(number);
    uint8_t digest[32];
    o2n_sha256(words.data(), words.size(), digest);
    O2nContentId id;
    std::memcpy(id.c, digest, sizeof(id.c));
    return id;
}

// Clears away the placeholders, and the noted contents that no title uses.
void tidy(const Wanted& wanted, const Console& console)
{
    const std::string what = "The console could not clear up after the last install";
    for (const O2nPlace place : PLACES)
        for (size_t i = 0; i < MOST; ++i)
        {
            const O2nContentId part = partName(i);
            done(o2n_store_part_drop(console.at(place), &part), what);
        }
    if (!noteThere(wanted))
        return;
    // Lists first: a change that is only in memory would be gone after a power cut, and with it the
    // reason why a content is not used.
    for (const O2nPlace place : PLACES)
        done(o2n_store_commit(console.at(place)), what);
    for (const Noted& one : readNote(wanted))
    {
        bool unused = false;
        if (!console.has(one.place, one.id))
            continue;
        done(o2n_store_unused(console.at(one.place), &one.id, &unused), what);
        if (unused)
            done(o2n_store_drop(console.at(one.place), &one.id), what);
    }
    std::remove(notePath(wanted).c_str());
}

// ---- The install ----

// What the .cnmt says, checked, as an entry for the list.
struct Meta
{
    O2nTitleKey key{};
    Listing listing;
};

Meta readMeta(const Wanted& wanted, const Listing& cnmt, const std::vector<Content>& contents)
{
    constexpr size_t HEAD = 0x20, ENTRY = 0x38, INFO_AT = 0x20, TYPE_AT = 22;
    constexpr uint8_t PROGRAM = 1, CONTROL = 3, LAST_TYPE = 5;
    const std::string bad = "The title on the SD card is not one that the PC app packs. " + COPY_AGAIN;
    require(cnmt.size() >= HEAD + APPLICATION_HEAD, bad);
    const auto half = [&cnmt](size_t at) { return static_cast<size_t>(cnmt[at] | cnmt[at + 1] << 8); };
    const size_t count = half(0x10);
    require(o2n_rd64(cnmt.data()) == wanted.id,
            "The title on the SD card is not the one of " + wanted.shown + ". " + COPY_AGAIN);
    require(cnmt[0xc] == O2N_TITLE_APPLICATION && half(0xe) == APPLICATION_HEAD && half(0x12) == 0 &&
                count + 1 == contents.size() && cnmt.size() >= HEAD + APPLICATION_HEAD + count * ENTRY,
            bad);

    Meta meta;
    meta.key.id      = wanted.id;
    meta.key.version = o2n_rd32(cnmt.data() + 8);
    meta.key.type    = O2N_TITLE_APPLICATION;
    meta.listing     = {APPLICATION_HEAD, 0, static_cast<uint8_t>(count + 1), 0, 0, 0, cnmt[0x14], 0};
    meta.listing.insert(meta.listing.end(), cnmt.begin() + HEAD,
                        cnmt.begin() + HEAD + APPLICATION_HEAD);

    // The .cnmt's own content is not in it, and comes first.
    const auto own = std::find_if(contents.begin(), contents.end(),
                                  [](const Content& c) { return c.meta; });
    uint8_t entry[LIST_ENTRY] = {};
    std::memcpy(entry, own->id.c, sizeof(own->id.c));
    std::memcpy(entry + sizeof(own->id.c), &own->size, 5);
    meta.listing.insert(meta.listing.end(), entry, entry + sizeof(entry));

    unsigned types = 0;
    std::vector<O2nContentId> listed;
    for (size_t i = 0; i < count; ++i)
    {
        const uint8_t* const packed = cnmt.data() + HEAD + APPLICATION_HEAD + i * ENTRY;
        const uint8_t* const info   = packed + INFO_AT;
        O2nContentId id;
        uint64_t size = 0;
        std::memcpy(id.c, info, sizeof(id.c));
        std::memcpy(&size, info + sizeof(id.c), 5);
        const auto same = std::find_if(contents.begin(), contents.end(), [&](const Content& c) {
            return !c.meta && c.id == id && c.size == size;
        });
        require(same != contents.end() && !std::memcmp(packed, id.c, sizeof(id.c)) &&
                    !isIn(listed, id) && info[TYPE_AT] >= PROGRAM &&
                    info[TYPE_AT] <= LAST_TYPE,
                bad);
        types |= 1u << info[TYPE_AT];
        listed.push_back(id);
        meta.listing.insert(meta.listing.end(), info, info + LIST_ENTRY);
    }
    require(types & 1u << PROGRAM && types & 1u << CONTROL, bad);
    return meta;
}

class Installer
{
  public:
    Installer(const Wanted& of, Progress& to) : wanted(of), progress(to), buffer(BLOCK) {}

    Ending run()
    {
        noGameRuns();
        const O2nReceipt receipt = readReceipt(wanted);
        const File file          = openTitle(wanted);
        progress.total           = receipt.size * 3; // checked, copied, compared
        checkFile(file.get(), receipt);
        const std::vector<Content> contents = readContents(file.get(), receipt.size);

        console.emplace();
        tidy(wanted, *console);
        std::vector<Installed> before = console->find(wanted.id);
        // A title stays where it is: then its record and its save data need no change.
        place = before.empty() ? O2N_PLACE_SD : before[0].place;
        const std::vector<Content> missing = notWhole(contents);
        if (missing.empty() && console->shows(before, contents))
            return Ending::Same;

        copy(file.get(), missing);
        note(before, contents);
        keep(missing);
        const Meta meta = readMeta(wanted, cnmtOf(contents), contents);

        cancelPoint();
        noGameRuns();
        progress.stage = Stage::Finishing;
        cancelPoint();
        if (!isListed(before, contents))
            setAside();
        switched = true;
        replace(meta);
        record(meta.key);
        removeOthers(before, meta.key);
        tidy(wanted, *console);
        o2n_record_refresh(wanted.id); // only the picture; the player can do it in this app too
        return Ending::Installed;
    }

    // After a stop before the switch: as if nothing had been begun. What does not go now goes in
    // the next run.
    void undo()
    {
        try
        {
            if (console && !switched)
                tidy(wanted, *console);
        }
        catch (const Stop&)
        {
        }
    }

    // Whether the title may be the new one already.
    bool switched = false;

  private:
    const Wanted& wanted;
    Progress& progress;
    std::vector<uint8_t> buffer;
    std::optional<Console> console;
    O2nPlace place = O2N_PLACE_SD;

    O2nStore* store() const { return console->at(place); }

    void cancelPoint() const
    {
        if (progress.cancel)
            throw Cancelled();
    }

    // Also not a game in whose place this app was opened, when it is this one.
    void noGameRuns() const
    {
        const O2nUiApp app = o2n_ui_running_app();
        if (app.rc || !app.pid)
            return;
        require(app.self, "A game is still open. Close it on the HOME Menu, then try again.");
        require(app.tid != wanted.id,
                "This app was opened in place of " + wanted.shown +
                    ". Close it, open it from the Album instead, then try again.");
    }

    void checkFile(FILE* file, const O2nReceipt& receipt)
    {
        O2nSha256 state;
        uint8_t digest[32];
        o2n_sha256_init(&state);
        for (uint64_t at = 0; at < receipt.size;)
        {
            const size_t size = std::min<uint64_t>(BLOCK, receipt.size - at);
            cancelPoint();
            readAt(file, at, buffer.data(), size);
            o2n_sha256_update(&state, buffer.data(), size);
            progress.done += size;
            at += size;
        }
        o2n_sha256_final(&state, digest);
        require(!std::memcmp(digest, receipt.sha256, sizeof(digest)),
                "The title on the SD card is not the one that the PC app sent. " + COPY_AGAIN);
    }

    // Whether the console's copy of a content is what its name says.
    bool isWhole(const Content& content)
    {
        O2nSha256 state;
        uint8_t digest[32];
        uint64_t have = 0;
        if (o2n_store_size(store(), &content.id, &have) || have != content.size)
            return false;
        o2n_sha256_init(&state);
        for (uint64_t at = 0; at < content.size;)
        {
            const size_t size = std::min<uint64_t>(BLOCK, content.size - at);
            cancelPoint();
            if (o2n_store_read(store(), &content.id, at, buffer.data(), size))
                return false;
            o2n_sha256_update(&state, buffer.data(), size);
            progress.done += size;
            at += size;
        }
        o2n_sha256_final(&state, digest);
        return !std::memcmp(digest, content.id.c, sizeof(content.id.c));
    }

    std::vector<Content> notWhole(const std::vector<Content>& contents)
    {
        std::vector<Content> missing;
        for (const Content& content : contents)
            if (!console->has(place, content.id) || !isWhole(content))
                missing.push_back(content);
        return missing;
    }

    void copy(FILE* file, const std::vector<Content>& missing)
    {
        uint64_t needed = ROOM, room = 0;
        for (const Content& content : missing)
            needed += content.size;
        done(o2n_store_free_bytes(store(), &room), "The free space cannot be read");
        require(room >= needed, std::string("There is not enough free space ") +
                                    (place == O2N_PLACE_SD ? "on the SD card" : "in the system memory") +
                                    ". It needs " +
                                    std::to_string((needed + 999999) / 1000000) + " MB.");
        progress.stage = Stage::Copying;
        for (size_t i = 0; i < missing.size(); ++i)
            copyOne(file, missing[i], partName(i));
    }

    void copyOne(FILE* file, const Content& content, const O2nContentId& part)
    {
        const std::string what = "The console could not write the title";
        O2nSha256 state;
        uint8_t digest[32];
        o2n_sha256_init(&state);
        done(o2n_store_part_make(store(), &part, &content.id, content.size), what);
        for (uint64_t at = 0; at < content.size;)
        {
            const size_t size = std::min<uint64_t>(BLOCK, content.size - at);
            cancelPoint();
            readAt(file, content.at + at, buffer.data(), size);
            o2n_sha256_update(&state, buffer.data(), size);
            done(o2n_store_part_write(store(), &part, at, buffer.data(), size), what);
            progress.done += size;
            at += size;
        }
        o2n_sha256_final(&state, digest);
        require(!std::memcmp(digest, content.id.c, sizeof(content.id.c)),
                "The title on the SD card is damaged. " + COPY_AGAIN);
    }

    void note(const std::vector<Installed>& before, const std::vector<Content>& contents)
    {
        std::vector<Noted> noted;
        for (const Installed& one : before)
            for (const O2nContentId& id : one.ids)
                noted.push_back({one.place, id});
        for (const Content& content : contents)
            noted.push_back({place, content.id});
        writeNote(wanted, noted);
    }

    void keep(const std::vector<Content>& missing)
    {
        progress.stage = Stage::Comparing;
        for (size_t i = 0; i < missing.size(); ++i)
        {
            const Content& content  = missing[i];
            const O2nContentId part = partName(i);
            cancelPoint();
            if (console->has(place, content.id)) // damaged, so the title does not start as it is
                done(o2n_store_drop(store(), &content.id), "A damaged file could not be replaced");
            done(o2n_store_part_keep(store(), &part, &content.id),
                 "The console could not store the title");
            require(isWhole(content), "The console did not store the title correctly. The SD card "
                                      "may be failing: check it on a computer.");
        }
    }

    Listing cnmtOf(const std::vector<Content>& contents) const
    {
        constexpr uint32_t FS = 2, OTHER_ID = 4527, FIRST_BAD = 4501, LAST_BAD = 4599;
        const auto own = std::find_if(contents.begin(), contents.end(),
                                      [](const Content& c) { return c.meta; });
        Listing cnmt(BLOCK / 16);
        size_t size       = 0;
        const uint32_t rc = o2n_store_read_cnmt(store(), &own->id, wanted.id, cnmt.data(),
                                                cnmt.size(), &size);
        const uint32_t why = rc >> 9 & 0x1fff;
        // The content is whole, so what the console minds is who signed it.
        require((rc & 0x1ff) != FS || why == OTHER_ID || why < FIRST_BAD || why > LAST_BAD,
                "The console refuses titles that it did not sign itself. Add signature patches that "
                "fit your system version, restart the console, then try again.");
        done(rc, "The console could not open the title");
        cnmt.resize(size);
        return cnmt;
    }

    // From the old title to the new one.
    void replace(const Meta& meta)
    {
        const std::string what = "The console could not change its list of games";
        done(o2n_store_set(store(), &meta.key, meta.listing.data(), meta.listing.size()), what);
        done(o2n_store_commit(store()), what);
    }

    static bool isListed(const std::vector<Installed>& before, const std::vector<Content>& contents)
    {
        return before.size() == 1 && before[0].ids.size() == contents.size() &&
               std::all_of(contents.begin(), contents.end(),
                           [&](const Content& content) { return isIn(before[0].ids, content.id); });
    }

    // The updater's runtime would run in place of the new title's. It is kept in updates/.
    void setAside() const
    {
        struct stat info{};
        if (wanted.runtime.empty() || stat(wanted.runtime.c_str(), &info))
            return;
        const std::string folder = wanted.root + "/updates";
        mkdir(folder.c_str(), 0777);
        std::string kept;
        for (int n = 0; kept.empty() || !stat(kept.c_str(), &info); ++n)
            kept = folder + "/runtime-before-install-" + std::to_string(n);
        require(!std::rename(wanted.runtime.c_str(), kept.c_str()),
                "The runtime of the last update on this console could not be put aside. Check that the "
                "SD card has room and is not locked.");
    }

    // Mostly there is nothing to do: a title packed again has the key of the one before.
    void record(const O2nTitleKey& key) const
    {
        const std::string what = "The console could not change the HOME Menu";
        std::vector<O2nTitleRecord> entries = Console::recordOf(wanted.id);
        if (Console::recordIs(entries, key, place))
            return;
        // What belongs to the title but is not the application itself stays.
        entries.erase(std::remove_if(entries.begin(), entries.end(), [](const O2nTitleRecord& entry) {
                          return entry.key.type == O2N_TITLE_APPLICATION;
                      }), entries.end());
        O2nTitleRecord own{};
        own.key   = key;
        own.place = place;
        entries.insert(entries.begin(), own);
        const auto count = static_cast<uint32_t>(entries.size());
        done(o2n_record_push(wanted.id, entries.data(), count), what);
        if (Console::recordIs(Console::recordOf(wanted.id), key, place))
            return;
        // It was added to the old entries. Only then is the record made anew.
        done(o2n_record_delete(wanted.id), what);
        done(o2n_record_push(wanted.id, entries.data(), count), what);
        require(Console::recordIs(Console::recordOf(wanted.id), key, place), what + ".");
    }

    void removeOthers(const std::vector<Installed>& before, const O2nTitleKey& key) const
    {
        for (const Installed& one : before)
        {
            if (one.key == key && one.place == place)
                continue;
            const std::string what = "The version from before could not be removed";
            done(o2n_store_remove(console->at(one.place), &one.key), what);
            done(o2n_store_commit(console->at(one.place)), what);
        }
    }
};

} // namespace

Look o2n::install::look(const Wanted& wanted)
{
    Look found;
    struct stat info{};
    const auto there = [&](const std::string& ending) {
        return !stat((wanted.root + "/install/" + wanted.name + ending).c_str(), &info);
    };
    const bool receipt = there(O2N_RECEIPT_SUFFIX);
    if (!receipt && !there(".nsp"))
        return found;
    if (!receipt)
        return {Offer::NoReceipt, "The title on the SD card was copied by an older PC app. To install "
                                  "it here, copy it again from the PC app.", ""};
    try
    {
        const O2nReceipt says               = readReceipt(wanted);
        const File file                     = openTitle(wanted);
        const std::vector<Content> contents = readContents(file.get(), says.size);
        found.version                       = says.version;
        found.offer                         = Offer::Ready;
        if (noteThere(wanted))
            return found;
        try
        {
            const Console console;
            if (console.shows(console.find(wanted.id), contents))
                found.offer = Offer::Same;
        }
        catch (const Stop&)
        {
            // Not known then; run() says what is wrong.
        }
    }
    catch (const Stop& stop)
    {
        found.offer = Offer::Refused;
        found.why   = stop.what();
    }
    return found;
}

Outcome o2n::install::run(const Wanted& wanted, Progress& progress)
{
    Installer installer(wanted, progress);
    try
    {
        if (installer.run() == Ending::Same)
            return {Ending::Same, wanted.shown + " is already installed",
                    "Its files were checked and are in order. There is nothing to do."};
        return {Ending::Installed, wanted.shown + " is on the HOME Menu",
                "Press the HOME Button and start it there. Your save was not changed."};
    }
    catch (const Cancelled&)
    {
        installer.undo();
        return {Ending::Cancelled, "Canceled", "Nothing was changed."};
    }
    catch (const Stop& stop)
    {
        installer.undo();
        return {Ending::Failed, wanted.shown + " was not installed",
                std::string(stop.what()) + (installer.switched
                                                ? "\n\nThe last step did not finish. Your save was not "
                                                  "changed. Start the install again to complete it."
                                                : "\n\nNothing was changed.")};
    }
}
