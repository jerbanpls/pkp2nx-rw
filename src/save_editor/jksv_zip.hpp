// PokoHexNX: JKSV backup archives (ZIP files in sdmc:/JKSV/<game>/): read
// their entries without loading the archive, and write an edited copy as a
// NEW archive next to the source. The source is only read; the copy is
// written under a temporary name, read back and checked entry by entry, and
// only then given its final name. Nothing is ever overwritten.
#pragma once

#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "container.hpp" // SaveError

namespace o2n::save
{
struct ZipEntry {
    std::string name;
    uint16_t made_by = 0, needed = 0, flags = 0, method = 0, time = 0, date = 0;
    uint16_t int_attr = 0;
    uint32_t ext_attr = 0, crc = 0, comp = 0, size = 0, local = 0;
    uint64_t data = 0; // where its compressed bytes start
};

class ZipArchive
{
  public:
    // Reads the end record and the central directory only. Refuses
    // multi-disk, ZIP64, encrypted, symlink, unsafe or duplicate names, and
    // entries outside the archive. Throws SaveError.
    explicit ZipArchive(const std::string& path);
    ~ZipArchive();
    ZipArchive(const ZipArchive&) = delete;
    ZipArchive& operator=(const ZipArchive&) = delete;

    const std::vector<ZipEntry>& entries() const { return entries_; }
    uint64_t size() const { return size_; }
    // The entry whose name is `name` or ends with "/" + name; nullptr if none.
    const ZipEntry* find(const std::string& name) const;
    // An entry's data, inflated and checked against its CRC (at most `limit` bytes).
    std::vector<uint8_t> read(const ZipEntry& e, size_t limit) const;
    // Calls sink for each piece of an entry's stored (compressed) bytes.
    template <class F> void raw(const ZipEntry& e, F sink) const
    {
        std::vector<uint8_t> buf(64 * 1024);
        uint64_t at = e.data, left = e.comp;
        while (left) {
            size_t n = size_t(left < buf.size() ? left : buf.size());
            read_at(at, buf.data(), n);
            sink(buf.data(), n);
            at += n;
            left -= n;
        }
    }

    // n stored bytes of an entry from offset off within them.
    void raw_at(const ZipEntry& e, uint64_t off, uint8_t* out, size_t n) const
    {
        if (off > e.comp || n > e.comp - off) {
            throw SaveError("Could not read the backup.");
        }
        read_at(e.data + off, out, n);
    }

  private:
    void read_at(uint64_t off, uint8_t* out, size_t n) const;
    std::FILE* f_ = nullptr;
    uint64_t size_ = 0;
    std::vector<ZipEntry> entries_;
};

// Points where a test may stop a copy (tests only): "temp-written" after the
// temporary archive is complete, "before-rename" after it was checked.
extern void (*jksv_fault_hook)(const char* point);

// Writes an edited copy of the backup at `source`: every entry the same and
// in the same order, its stored bytes copied unchanged, except the entries
// named in `replace` (matched as ZipArchive::find), whose new data is
// deflated with a new CRC. The copy is "<source without .zip>-pokohexnx-N.zip"
// with the first free N, in the same folder. Returns its path. Throws
// SaveError and then leaves no file of its own behind.
// The path write_edited_copy would use now: "<source without .zip>-pokohexnx-N.zip"
// with the first free N (throws SaveError past 999).
std::string next_copy_path(const std::string& source);

std::string write_edited_copy(const std::string& source,
                              const std::map<std::string, std::vector<uint8_t>>& replace);
}
