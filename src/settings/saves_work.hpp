// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// What saves.cpp (lists, backing up) and saves_restore.cpp share.
#pragma once

#include "../save_editor/jksv_zip.hpp"
#include "saves.hpp"

#include <memory>

namespace o2n::saves
{

using save::SaveError; // what() is for the log; the pages show an Answer

// Not enough room, on the card or in the save.
struct NoRoom : SaveError
{
    using SaveError::SaveError;
};

// What every backup of the game has.
constexpr const char* NEEDED[] = {"G00/CMNDAT.BIN", "S00/SYDAT.BIN"};
// The folder in the save where a restore gets the new files ready. It is no part of the save.
constexpr char STAGE[] = ".pkp2nx-restore";

// The open save. Closing it takes back what was not committed.
class OpenSave
{
  public:
    OpenSave(const Place& place, const O2nUiPlayer& player, bool write);
    ~OpenSave() { o2n_ui_save_close(); }
    OpenSave(const OpenSave&)            = delete;
    OpenSave& operator=(const OpenSave&) = delete;

    std::string path(const std::string& name) const { return std::string(is.path) + "/" + name; }
    uint64_t room() const { return is.room; }
    uint64_t journal() const { return is.journal; }
    void commit() const;

  private:
    O2nUiSave is;
};

struct File
{
    std::string name; // from the top of the save, as G00/CMNDAT.BIN
    uint64_t size = 0;
};
// All files of the save but the ones in STAGE, by name. Throws when a folder cannot be read whole.
std::vector<File> filesIn(const OpenSave& save);

// A file of the save as it stands in an archive.
struct Item
{
    std::string name;
    const save::ZipEntry* entry;
};
// Every entry, for a backup that is known to be ours.
std::vector<Item> allIn(const save::ZipArchive& zip);
// Throws unless the file at `path` is this entry to the byte, and the entry itself is whole.
void expectSame(const std::string& path, const save::ZipArchive& zip, const save::ZipEntry& entry);
// Throws unless the save has these files, with these bytes, and no others.
void expectSame(const OpenSave& save, const save::ZipArchive* zip, const std::vector<Item>& items);

struct CloseFile
{
    void operator()(std::FILE* f) const { std::fclose(f); }
};
using FilePtr = std::unique_ptr<std::FILE, CloseFile>;
constexpr size_t PIECE = 256 * 1024;
// Without a buffer of the C library: all goes in large pieces. Throws when it cannot be opened.
FilePtr openFile(const std::string& path, const char* mode);
void closeWritten(FilePtr file); // throws when not everything was written
bool isThere(const std::string& path);
void makeFolder(const std::string& path);
std::string code(const char* what, uint32_t rc);

// A checked backup of this save on the card; its path. `before`: made for a restore, so also when
// there is little in the save, and "" when there is nothing.
std::string makeBackup(const Place& place, const O2nUiPlayer& player, bool before);

void logFailure(const Place& place, const char* step, const std::exception& e);

Answer closeGameFirst();

} // namespace o2n::saves
