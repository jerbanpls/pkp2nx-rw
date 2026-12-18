// PokoHexNX: the container shared by the game's save files (G00/CMNDAT.BIN,
// STGDATnn.BIN, SCSHDAT.BIN): a header that starts with the magic
// 0x31227687, the file's layout version at +4 and the end of the compressed
// data at +0x10 (counted from the file's start), then one zlib stream that
// inflates to exactly the layout's size.
//
// Translated from PokoHex (berichan, GPL-3.0): PokoHex.Core/Save/SaveFile.cs,
// StageSave.cs and ScreenshotSave.cs (Read and Write), commit 2de36512.
#pragma once

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace o2n::save
{
constexpr uint32_t kSaveMagic = 0x31227687;

enum class FileKind { Common, Stage, Screenshot };

// A save file that cannot be read or written; what() is a sentence for the user.
struct SaveError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// The header size of each kind, and whether it has the word 0x40001 at +8.
size_t header_size(FileKind kind);
const char* kind_name(FileKind kind); // "common save", "stage save", "photo save"

// The layout version at +4 of a file of the game's save format; throws
// SaveError when it is not one.
uint32_t peek_version(FileKind kind, const uint8_t* file, size_t size);

class Container
{
  public:
    // Opens a file of `kind` whose data inflates to exactly raw_size bytes
    // (the size of its layout version; the caller finds it with
    // peek_version). Throws SaveError otherwise.
    // keep_copy false (the 138 MB stage): no second copy of the data is
    // kept; edited() then compares checksums of the data instead.
    static Container open(FileKind kind, const uint8_t* file, size_t size, size_t raw_size,
                          bool keep_copy = true);

    FileKind kind() const { return kind_; }
    uint32_t version() const { return version_; }
    // The inflated data, to read and change in place (its size is fixed).
    std::vector<uint8_t>& data() { return data_; }
    const std::vector<uint8_t>& data() const { return data_; }
    const std::vector<uint8_t>& original() const { return original_; }
    bool edited() const;

    // The file to write: the original bytes when nothing changed; else the
    // original header, the data compressed again (zlib, best compression),
    // +0x10 set to the new end, in a file at least as long as the original
    // (the rest zero). The result is inflated again and compared with the
    // data before it is returned. Throws SaveError.
    std::vector<uint8_t> write() const;

  private:
    FileKind kind_ = FileKind::Common;
    uint32_t version_ = 0;
    std::vector<uint8_t> original_;
    std::vector<uint8_t> data_;
    std::vector<uint8_t> unchanged_; // data_ as opened (keep_copy only)
    bool keep_copy_ = true;
    uint64_t sum_ = 0; // checksums of data_ as opened (no copy kept)
};

// zlib helpers the container uses, for the other save editor parts:
// inflate one zlib stream (wbits 15) or raw deflate (wbits -15) to exactly
// `size` bytes with nothing after the stream's end.
std::vector<uint8_t> inflate_exact(const uint8_t* in, size_t in_size, size_t size, int wbits,
                                   const std::string& what);
}
