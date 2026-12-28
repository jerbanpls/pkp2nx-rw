// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Putting a backup back. The save is a file system with a journal (platform_switch_saves.c): what
// is written counts from the next commit on, all of it at one moment, and a power cut leaves what
// the last commit had. A journal is smaller than a save can be, so writing over the old files
// would take several commits, and a cut between two of them would leave a mixture. So:
//
//   1. The backup is checked, and the present save is backed up to the card.
//   2. The new files are written into a folder of their own in the save, STAGE, with as many
//      commits as the journal asks for. After each of them the old save is there, whole.
//   3. They are read back and compared with the backup.
//   4. One last commit takes the old files away and moves the new ones to their places. That
//      changes only names, which the smallest journal has room for. Before it the save is the old
//      one, after it the new one, and STAGE tells which: it goes with that same commit.
//   5. The save is compared with the backup. If it is not the same, the backup of step 1 goes back
//      in the same way.
//
// A note on the card says that a restore is going on, for the next start after a cut.

#include "saves_work.hpp"

#include <algorithm>
#include <cinttypes>
#include <cstring>
#include <memory>
#include <set>
#include <unistd.h>
#include <zlib.h>

using namespace o2n;
using namespace o2n::saves;

namespace
{

constexpr uint64_t BLOCK = 16 * 1024;  // the save's files take whole ones
constexpr uint64_t SPARE = 2u << 20;   // for its own tables

struct NotTheGame : SaveError
{
    using SaveError::SaveError;
};

std::string fileName(const std::string& path) { return path.substr(path.rfind('/') + 1); }

// ---- The backup to restore ----

// Its files, by the names they have in the save. An archive may have them in a folder, and JKSV
// adds a file of its own.
std::vector<Item> itemsOf(const save::ZipArchive& zip)
{
    const save::ZipEntry* const common = zip.find(NEEDED[0]);
    const save::ZipEntry* const system = zip.find(NEEDED[1]);
    if (!common || !system)
        throw NotTheGame("no save of the game in it");
    const std::string top = common->name.substr(0, common->name.size() - std::strlen(NEEDED[0]));
    if (system->name != top + NEEDED[1])
        throw NotTheGame("the files are in different folders");

    std::vector<Item> items;
    for (const save::ZipEntry& entry : zip.entries())
    {
        if (entry.name.back() == '/' || fileName(entry.name) == ".nx_save_meta.bin")
            continue;
        if (entry.name.compare(0, top.size(), top))
            throw NotTheGame("there is more than a save in it");
        const std::string name = entry.name.substr(top.size());
        if (name.compare(0, sizeof STAGE, STAGE + std::string("/")))
            items.push_back({name, &entry});
    }
    return items;
}

// The save version in this entry, a common save, all of which is read.
uint32_t versionIn(const save::ZipArchive& zip, const save::ZipEntry& common)
{
    std::vector<uint8_t> head;
    zip.stream(common, [&](const uint8_t* data, size_t size) {
        const size_t most = save::header_size(save::FileKind::Common) - head.size();
        head.insert(head.end(), data, data + std::min(size, most));
    });
    return save::peek_version(save::FileKind::Common, head.data(), head.size());
}

// Every byte of it, before anything is changed. `game`: also that it is a save of the game.
void checkWhole(const save::ZipArchive& zip, const std::vector<Item>& items, bool game)
{
    for (const Item& item : items)
        if (game && item.name == NEEDED[0])
            versionIn(zip, *item.entry);
        else
            zip.stream(*item.entry, [](const uint8_t*, size_t) {});
}

// ---- Writing into the save ----

// Whether there was one to remove.
bool removeStage(const OpenSave& save)
{
    const std::string stage = save.path(STAGE);
    if (!isThere(stage))
        return false;
    for (size_t i = 0; isThere(stage + "/" + std::to_string(i)); ++i)
        if (std::remove((stage + "/" + std::to_string(i)).c_str()))
            throw SaveError("cannot remove an unfinished file");
    if (rmdir(stage.c_str()))
        throw SaveError("cannot remove the unfinished files");
    save.commit();
    return true;
}

bool hasAlready(const OpenSave& save, const Item& item)
{
    const FilePtr file(std::fopen(save.path(item.name).c_str(), "rb"));
    if (!file)
        return false;
    std::vector<uint8_t> piece(PIECE);
    uLong sum     = crc32(0L, Z_NULL, 0);
    uint64_t size = 0;
    while (const size_t n = std::fread(piece.data(), 1, piece.size(), file.get()))
    {
        sum = crc32(sum, piece.data(), static_cast<uInt>(n));
        size += n;
    }
    // One that cannot be read is written anew.
    return !std::ferror(file.get()) && size == item.entry->size && sum == item.entry->crc;
}

// Writes files and commits before the journal is full. Half of it is left for the save's tables
// and for the blocks that are begun.
class Stager
{
  public:
    explicit Stager(const OpenSave& to) : save(to), most(std::max<uint64_t>(to.journal() / 2, PIECE)) {}

    void write(const std::string& path, const save::ZipArchive& zip, const save::ZipEntry& entry)
    {
        FilePtr file = openFile(path, "wb");
        fresh += BLOCK;
        zip.stream(entry, [&](const uint8_t* data, size_t size) {
            if (fresh + size > most)
            {
                closeWritten(std::move(file)); // no file may be open in a commit
                save.commit();
                fresh = BLOCK;
                file  = openFile(path, "ab");
            }
            if (std::fwrite(data, 1, size, file.get()) != size)
                throw SaveError("cannot write into the save");
            fresh += size;
        });
        closeWritten(std::move(file));
    }

  private:
    const OpenSave& save;
    const uint64_t most;
    uint64_t fresh = 0; // written since the last commit
};

void makeParents(const OpenSave& save, const std::string& name)
{
    for (size_t at = name.find('/'); at != std::string::npos; at = name.find('/', at + 1))
        makeFolder(save.path(name.substr(0, at)));
}

// Steps 2 to 4. `switching` is true from the last commit on: only then the save may be the new
// one when this throws.
void putIn(const Place& place, const O2nUiPlayer& player, const save::ZipArchive* zip,
           const std::vector<Item>& items, bool& switching)
{
    auto save = std::make_unique<OpenSave>(place, player, true);
    const auto again = [&] {
        save.reset(); // only one can be open
        save = std::make_unique<OpenSave>(place, player, true);
    };
    if (removeStage(*save))
        again(); // it has more room now

    std::vector<Item> changed;
    uint64_t need = SPARE;
    for (const Item& item : items)
        if (!hasAlready(*save, item))
        {
            changed.push_back(item);
            need += (item.entry->size / BLOCK + 2) * BLOCK;
        }
    if (save->room() < need)
    {
        const uint64_t more = need - save->room();
        save.reset();
        if (const uint32_t rc = o2n_ui_save_grow(place.title, &player, more))
            throw NoRoom(code("the save cannot grow:", rc));
        again();
        if (save->room() < need)
            throw NoRoom("the save did not grow enough");
        place.log("the save got " + std::to_string(more) + " bytes more room");
    }

    const auto staged = [&](size_t i) { return save->path(STAGE) + "/" + std::to_string(i); };
    makeFolder(save->path(STAGE));
    Stager stager(*save);
    for (size_t i = 0; i < changed.size(); ++i)
        stager.write(staged(i), *zip, *changed[i].entry);
    save->commit();
    for (size_t i = 0; i < changed.size(); ++i)
        expectSame(staged(i), *zip, *changed[i].entry);

    // What the backup does not have, and what is about to be replaced. An empty folder may stay.
    std::set<std::string> keep;
    for (const Item& item : items)
        keep.insert(item.name);
    for (const Item& item : changed)
        keep.erase(item.name);
    for (const File& file : filesIn(*save))
        if (!keep.count(file.name) && std::remove(save->path(file.name).c_str()))
            throw SaveError("cannot remove " + file.name);
    for (size_t i = 0; i < changed.size(); ++i)
    {
        makeParents(*save, changed[i].name);
        if (std::rename(staged(i).c_str(), save->path(changed[i].name).c_str()))
            throw SaveError("cannot move " + changed[i].name);
    }
    if (rmdir(save->path(STAGE).c_str()))
        throw SaveError("cannot remove the empty folder");
    switching = true;
    save->commit();
}

// ---- The note on the card ----

std::string notePath(const Place& place) { return place.folder() + "/restore-unfinished.txt"; }

// The new note is whole before the old one goes, and readNote takes either.
void writeNote(const Place& place, const CutOff& note)
{
    const std::string path = notePath(place), half = path + ".new";
    char text[2048];
    const int size =
        std::snprintf(text, sizeof text, "%016" PRIx64 " %016" PRIx64 " %d\n%s\n%s\nend\n",
                      note.player.id[0], note.player.id[1], note.repair ? 1 : 0, note.player.name,
                      note.backup.c_str());
    if (size < 0 || static_cast<size_t>(size) >= sizeof text)
        throw SaveError("the note is too long");
    FilePtr file = openFile(half, "wb");
    if (std::fwrite(text, 1, static_cast<size_t>(size), file.get()) != static_cast<size_t>(size))
        throw SaveError("cannot write the note");
    closeWritten(std::move(file));
    o2n_ui_card_flush();
    std::remove(path.c_str());
    if (std::rename(half.c_str(), path.c_str()))
        throw SaveError("cannot name the note");
    o2n_ui_card_flush();
}

void removeNote(const Place& place)
{
    std::remove((notePath(place) + ".new").c_str());
    std::remove(notePath(place).c_str());
    o2n_ui_card_flush();
}

bool readNote(const std::string& path, CutOff& note)
{
    const FilePtr file(std::fopen(path.c_str(), "rb"));
    if (!file)
        return false;
    char text[2048] = "";
    std::string all(text, std::fread(text, 1, sizeof text, file.get()));
    std::vector<std::string> lines;
    for (size_t at = 0, end; (end = all.find('\n', at)) != std::string::npos; at = end + 1)
        lines.push_back(all.substr(at, end - at));
    int repair = 0;
    if (lines.size() != 4 || lines[3] != "end" ||
        std::sscanf(lines[0].c_str(), "%" SCNx64 " %" SCNx64 " %d", &note.player.id[0],
                    &note.player.id[1], &repair) != 3)
        return false;
    std::snprintf(note.player.name, sizeof note.player.name, "%s", lines[1].c_str());
    note.backup = lines[2];
    note.repair = repair != 0;
    return true;
}

bool findNote(const Place& place, CutOff& note)
{
    return readNote(notePath(place), note) || readNote(notePath(place) + ".new", note);
}

bool hasSave(const Place& place, const O2nUiPlayer& player, bool* listed = nullptr)
{
    const std::vector<O2nUiPlayer> have = players(place, listed);
    return std::any_of(have.begin(), have.end(), [&](const O2nUiPlayer& p) {
        return !std::memcmp(p.id, player.id, sizeof p.id);
    });
}

// ---- After a step that failed ----

bool stageIsThere(const Place& place, const O2nUiPlayer& player)
{
    return isThere(OpenSave(place, player, false).path(STAGE));
}

// The save is the old one: takes the unfinished files away. If that does not work the note stays,
// and the next start of the page does it. `earlier`: a save that still has to be put right, or null.
void tidyUp(const Place& place, const O2nUiPlayer& player, const CutOff* earlier = nullptr)
{
    try
    {
        removeStage(OpenSave(place, player, true));
        if (earlier)
            writeNote(place, *earlier);
        else
            removeNote(place);
    }
    catch (const std::exception& e)
    {
        logFailure(place, "tidying up", e);
    }
}

// Whether the present save is what the backup has.
bool isRestored(const Place& place, const O2nUiPlayer& player, const save::ZipArchive* zip,
                const std::vector<Item>& items)
{
    try
    {
        expectSame(OpenSave(place, player, false), zip, items);
        return true;
    }
    catch (const std::exception& e)
    {
        logFailure(place, "comparing", e);
        return false;
    }
}

Answer broken(const std::string& safety)
{
    return {false, "Your Save Needs Attention",
            "The restore went wrong, and your earlier save couldn't be put back yet. It is safe on "
            "the SD card. Don't start the game. Restart the Switch and open this page again: it "
            "will offer to put this backup back.\n\n" + fileName(safety)};
}

// The save is neither the old one nor the new one: the old one comes back from its backup.
Answer putBack(const Place& place, const O2nUiPlayer& player, const std::string& safety)
{
    try
    {
        CutOff note;
        note.backup = safety;
        note.player = player;
        note.repair = true;
        std::unique_ptr<save::ZipArchive> zip;
        std::vector<Item> items;
        if (!safety.empty()) // else the save was empty
        {
            writeNote(place, note);
            zip = std::make_unique<save::ZipArchive>(safety);
            items = allIn(*zip);
        }
        bool switching = false;
        putIn(place, player, zip.get(), items, switching);
        if (!isRestored(place, player, zip.get(), items))
            return broken(safety);
    }
    catch (const std::exception& e)
    {
        logFailure(place, "putting back", e);
        return broken(safety);
    }
    removeNote(place);
    return {false, "Backup Not Restored",
            "The restore went wrong, so your earlier save was put back and checked. You can play "
            "as before. Restart the Switch before you try again."};
}

Answer notRestored(const std::string& why)
{
    return {false, "Backup Not Restored", why + " Your save is the same as before."};
}

Answer restoreIt(const Place& place, const std::string& backup, const O2nUiPlayer& player,
                 bool repair, const Tell& tell)
{
    if (gameRuns(place))
        return closeGameFirst();

    tell("Checking the backup.");
    std::unique_ptr<save::ZipArchive> zip;
    std::vector<Item> items;
    try
    {
        zip   = std::make_unique<save::ZipArchive>(backup);
        items = repair ? allIn(*zip) : itemsOf(*zip); // ours, made of whatever there was
        checkWhole(*zip, items, !repair);
    }
    catch (const NotTheGame& e)
    {
        logFailure(place, "restore", e);
        return notRestored("This file isn't a backup of this game's save.");
    }
    catch (const std::exception& e)
    {
        logFailure(place, "restore", e);
        return notRestored("This backup is damaged. Choose another one.");
    }

    if (!hasSave(place, player))
        return {false, "No Save to Restore To",
                "This player has no save yet. Start the game once with this player, close it, and "
                "then restore the backup."};

    tell("Backing up your current save first.");
    std::string safety;
    try
    {
        safety = makeBackup(place, player, true);
    }
    catch (const std::exception& e)
    {
        logFailure(place, "restore, backup before", e);
        if (repair && dynamic_cast<const NoRoom*>(&e)) // it may have been played on since
            return {false, "Your Save Needs Attention",
                    "The save that is there now is backed up first, and the SD card is too full for "
                    "that. Nothing was changed. Free up some space, then open this page again."};
        // A save that a restore left wrong may not even be readable.
        if (!repair)
            return notRestored(dynamic_cast<const NoRoom*>(&e)
                                   ? "Your current save is always backed up first, and the SD card "
                                     "is too full for that. Free up some space, then try again."
                                   : "Your current save is always backed up first, and that didn't "
                                     "work. Restart the Switch and try again.");
    }
    // Then the save there is now is the wrong one: it is not what goes back if this fails, too.
    if (repair)
        safety = backup;

    tell("Restoring the backup. Keep this app open.");
    bool switching = false;
    CutOff earlier;
    const bool brokenBefore = !repair && findNote(place, earlier) && earlier.repair;
    try
    {
        CutOff note;
        note.backup = backup;
        note.player = player;
        note.repair = repair;
        writeNote(place, note);
        putIn(place, player, zip.get(), items, switching);
    }
    catch (const std::exception& e)
    {
        logFailure(place, "restore", e);
        try
        {
            switching = switching && !stageIsThere(place, player);
        }
        catch (const std::exception& unknown)
        {
            logFailure(place, "restore", unknown);
            return {false, "The Restore Stopped",
                    "Restart the Switch and open this page again before you play. It will tell you "
                    "what to do. Your earlier save is also in this backup:\n\n" + fileName(safety)};
        }
        if (!switching)
        {
            if (repair)
                return broken(backup); // and the note stays
            tidyUp(place, player, brokenBefore ? &earlier : nullptr);
            return notRestored(dynamic_cast<const NoRoom*>(&e)
                                   ? "The Switch's own memory is too full for it. Free up some space "
                                     "there, then try again."
                                   : "Something went wrong while it was copied.");
        }
    }

    tell("Checking your restored save.");
    if (!isRestored(place, player, zip.get(), items))
        return putBack(place, player, safety);
    removeNote(place);
    place.log("restored");
    return {true, "Backup Restored",
            "Your save was replaced and checked." +
                (safety.empty() || safety == backup
                     ? std::string()
                     : " The save you had before is in the list as \"Before a restore\".")};
}

} // namespace

uint32_t saves::versionOf(const std::string& backup)
{
    try
    {
        const save::ZipArchive zip(backup);
        const save::ZipEntry* const common = zip.find(NEEDED[0]);
        return common ? versionIn(zip, *common) : 0;
    }
    catch (const SaveError&)
    {
        return 0; // restore says what is wrong with it
    }
}

Answer saves::restore(const Place& place, const std::string& backup, const O2nUiPlayer& player,
                      const Tell& tell)
{
    return restoreIt(place, backup, player, false, tell);
}

Answer saves::erase(const Place& place, const std::string& backup)
{
    CutOff cut;
    if (findNote(place, cut) && cut.backup == backup)
        return {false, "This Backup Is Still Needed",
                "A restore from it was cut off. Open the Saves page again and finish that first."};
    std::remove(backup.c_str());
    o2n_ui_card_flush();
    place.log(isThere(backup) ? "a backup could not be deleted" : "a backup was deleted");
    if (isThere(backup))
        return {false, "Backup Not Deleted",
                "The SD card didn't let go of the file. Restart the Switch and try again."};
    return {true, "Backup Deleted", fileName(backup)};
}

CutOff saves::lookForCutOff(const Place& place)
{
    CutOff cut;
    if (!findNote(place, cut))
        return {};
    if (gameRuns(place))
        return {}; // asked again next time
    place.log("a restore was cut off");
    try
    {
        bool listed = false;
        if (!hasSave(place, cut.player, &listed)) // deleted since: there is nothing left to finish
        {
            if (!listed)
                return {}; // not known: the note stays for the next time
            place.log("its save is gone");
            removeNote(place);
            return {};
        }
        cut.is = CutOff::Is::Open;
        if (cut.repair)
        {
            std::unique_ptr<const save::ZipArchive> zip;
            try
            {
                zip = std::make_unique<const save::ZipArchive>(cut.backup);
            }
            catch (const SaveError& e)
            {
                // Nothing can be finished from it, and the note would keep every other restore back.
                logFailure(place, "the backup for the repair", e);
                removeNote(place);
                cut.is   = CutOff::Is::Over;
                cut.text = "Your save isn't right: a restore went wrong, and the backup of your earlier "
                           "save can't be read. Restore another backup from the list.\n\n" + fileName(cut.backup);
                return cut;
            }
            if (isRestored(place, cut.player, zip.get(), allIn(*zip))) // only the note was left
            {
                removeNote(place);
                cut.is   = CutOff::Is::Over;
                cut.text = "This app was closed while your earlier save was put back, but that was "
                           "finished. Your save was checked.";
                return cut;
            }
        }
        if (cut.repair)
        {
            cut.text = "Your save isn't right: a restore went wrong and was cut off. Your earlier "
                       "save is safe in a backup. Put it back now?";
            return cut;
        }
        if (stageIsThere(place, cut.player))
        {
            cut.text = "The last restore was cut off before it was finished. Your save is still the "
                       "one from before. Finish the restore now?";
            return cut;
        }
        // It either had not begun, or was all done but for the note.
        bool done = false;
        if (isThere(cut.backup))
        {
            const save::ZipArchive zip(cut.backup);
            done = isRestored(place, cut.player, &zip, itemsOf(zip));
        }
        removeNote(place);
        cut.is   = CutOff::Is::Over;
        cut.text = done ? "This app was closed during the last restore, but the restore was finished. "
                          "Your save was checked."
                        : "This app was closed during the last restore. Your save is complete. If it "
                          "isn't the one you want, restore the backup again.";
        return cut;
    }
    catch (const std::exception& e)
    {
        logFailure(place, "cut-off restore", e);
        return {}; // the note stays for the next time
    }
}

Answer saves::finish(const Place& place, const CutOff& cut, const Tell& tell)
{
    return restoreIt(place, cut.backup, cut.player, cut.repair, tell);
}

Answer saves::drop(const Place& place, const CutOff& cut)
{
    if (gameRuns(place))
        return closeGameFirst();
    tidyUp(place, cut.player);
    if (isThere(notePath(place)))
        return {false, "Not Finished Yet",
                "The unfinished files couldn't be removed. Restart the Switch and open this page again."};
    return {true, "Your Save Was Kept", "Nothing was restored."};
}
