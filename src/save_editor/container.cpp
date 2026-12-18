// Translated from PokoHex (berichan, GPL-3.0): PokoHex.Core/Save/SaveFile.cs,
// StageSave.cs and ScreenshotSave.cs (Read and Write), commit 2de36512.
#include "container.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <limits>

namespace o2n::save
{
namespace
{
uint32_t rd32(const uint8_t* p)
{
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

void wr32(uint8_t* p, uint32_t v)
{
    p[0] = uint8_t(v);
    p[1] = uint8_t(v >> 8);
    p[2] = uint8_t(v >> 16);
    p[3] = uint8_t(v >> 24);
}

bool has_kind_word(FileKind kind)
{
    // PokoHex checks +8 == 0x40001 for the common and photo saves, not the stage.
    return kind != FileKind::Stage;
}

constexpr size_t kChunk = 256 * 1024;
}

size_t header_size(FileKind kind)
{
    switch (kind) {
    case FileKind::Common:
        return 0x130;
    case FileKind::Stage:
        return 0x124;
    case FileKind::Screenshot:
        return 0x40;
    }
    return 0x130;
}

const char* kind_name(FileKind kind)
{
    switch (kind) {
    case FileKind::Common:
        return "common save";
    case FileKind::Stage:
        return "stage save";
    case FileKind::Screenshot:
        return "photo save";
    }
    return "save";
}

uint32_t peek_version(FileKind kind, const uint8_t* file, size_t size)
{
    if (!file || size < header_size(kind) || rd32(file) != kSaveMagic) {
        throw SaveError(std::string("This is not a ") + kind_name(kind) + " of the game.");
    }
    return rd32(file + 4);
}

std::vector<uint8_t> inflate_exact(const uint8_t* in, size_t in_size, size_t size, int wbits,
                                   const std::string& what)
{
    // One call with room for exactly `size` bytes: Z_STREAM_END only when
    // the stream ends there; a longer stream stops with the buffer full.
    if (in_size > std::numeric_limits<uInt>::max() || size > std::numeric_limits<uInt>::max()) {
        throw SaveError("The " + what + " is too large.");
    }
    std::vector<uint8_t> out(size);
    z_stream zs{};
    if (inflateInit2(&zs, wbits) != Z_OK) {
        throw SaveError("Could not start decompression.");
    }
    zs.next_in = const_cast<Bytef*>(in);
    zs.avail_in = uInt(in_size);
    zs.next_out = out.data();
    zs.avail_out = uInt(size);
    int rc = inflate(&zs, Z_FINISH);
    size_t produced = zs.total_out;
    inflateEnd(&zs);
    if (rc != Z_STREAM_END || produced != size) {
        throw SaveError("The " + what + " is damaged or has another layout.");
    }
    return out;
}

namespace
{
// CRC-32 and Adler-32 of the data, together: what edited() compares when no
// copy is kept.
uint64_t data_sum(const std::vector<uint8_t>& d)
{
    uLong crc = crc32(0L, Z_NULL, 0), ad = adler32(0L, Z_NULL, 0);
    for (size_t at = 0; at < d.size(); at += kChunk) {
        uInt n = uInt(std::min<size_t>(kChunk, d.size() - at));
        crc = crc32(crc, d.data() + at, n);
        ad = adler32(ad, d.data() + at, n);
    }
    return uint64_t(crc) << 32 | uint32_t(ad);
}

// Whether a zlib stream inflates to exactly `expect`, without a second
// buffer of its size.
bool inflates_to(const uint8_t* in, size_t in_size, const std::vector<uint8_t>& expect)
{
    if (in_size > std::numeric_limits<uInt>::max()) {
        return false;
    }
    z_stream zs{};
    if (inflateInit2(&zs, MAX_WBITS) != Z_OK) {
        return false;
    }
    std::vector<uint8_t> buf(kChunk);
    zs.next_in = const_cast<Bytef*>(in);
    zs.avail_in = uInt(in_size);
    size_t at = 0;
    int rc = Z_OK;
    bool same = true;
    while (same && rc == Z_OK) {
        zs.next_out = buf.data();
        zs.avail_out = uInt(buf.size());
        rc = inflate(&zs, Z_NO_FLUSH);
        size_t n = buf.size() - zs.avail_out;
        if (rc != Z_OK && rc != Z_STREAM_END) {
            same = false;
        } else if (n > expect.size() - at || std::memcmp(buf.data(), expect.data() + at, n) != 0) {
            same = false;
        } else if (rc == Z_OK && n == 0) {
            same = false; // no progress: the stream is cut short
        }
        at += n;
    }
    inflateEnd(&zs);
    return same && rc == Z_STREAM_END && at == expect.size();
}
}

Container Container::open(FileKind kind, const uint8_t* file, size_t size, size_t raw_size, bool keep_copy)
{
    const size_t head = header_size(kind);
    Container c;
    c.kind_ = kind;
    c.version_ = peek_version(kind, file, size);
    if (has_kind_word(kind) && rd32(file + 8) != 0x40001) {
        throw SaveError(std::string("This ") + kind_name(kind) + " version is not supported.");
    }
    uint32_t end = rd32(file + 0x10);
    if (end > uint32_t(std::numeric_limits<int32_t>::max()) || end <= head || end > size) {
        throw SaveError(std::string("The ") + kind_name(kind) + "'s compressed length is invalid.");
    }
    if (raw_size == 0) {
        throw SaveError(std::string("This ") + kind_name(kind) + " version is not supported.");
    }
    c.data_ = inflate_exact(file + head, end - head, raw_size, MAX_WBITS, kind_name(kind));
    c.original_.assign(file, file + size);
    c.keep_copy_ = keep_copy;
    if (keep_copy) {
        c.unchanged_ = c.data_;
    } else {
        c.sum_ = data_sum(c.data_);
    }
    return c;
}

bool Container::edited() const
{
    return keep_copy_ ? data_ != unchanged_ : data_sum(data_) != sum_;
}

std::vector<uint8_t> Container::write() const
{
    if (!edited()) {
        return original_;
    }
    const size_t head = header_size(kind_);
    std::vector<uint8_t> out(original_.begin(), original_.begin() + head);
    z_stream zs{};
    if (deflateInit2(&zs, Z_BEST_COMPRESSION, Z_DEFLATED, MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw SaveError("Could not start compression.");
    }
    size_t in_left = data_.size();
    zs.next_in = const_cast<Bytef*>(data_.data());
    int rc = Z_OK;
    while (rc != Z_STREAM_END) {
        if (zs.avail_in == 0 && in_left) {
            zs.avail_in = uInt(std::min<size_t>(in_left, kChunk));
            in_left -= zs.avail_in;
        }
        size_t at = out.size();
        out.resize(at + kChunk);
        zs.next_out = out.data() + at;
        zs.avail_out = uInt(kChunk);
        rc = deflate(&zs, in_left || zs.avail_in ? Z_NO_FLUSH : Z_FINISH);
        out.resize(out.size() - zs.avail_out);
        if (rc != Z_OK && rc != Z_STREAM_END && rc != Z_BUF_ERROR) {
            deflateEnd(&zs);
            throw SaveError("Compression failed.");
        }
    }
    deflateEnd(&zs);
    if (out.size() > size_t(std::numeric_limits<int32_t>::max())) {
        throw SaveError("The edited save is too large.");
    }
    wr32(out.data() + 0x10, uint32_t(out.size()));
    // At least as long as the original: the header records the active length.
    if (out.size() < original_.size()) {
        out.resize(original_.size(), 0);
    }
    // Read back what will be written.
    if (!inflates_to(out.data() + head, rd32(out.data() + 0x10) - head, data_) || std::memcmp(out.data(), original_.data(), 0x10) != 0 ||
        std::memcmp(out.data() + 0x14, original_.data() + 0x14, head - 0x14) != 0) {
        throw SaveError("The edited save did not read back the same. Nothing was written.");
    }
    return out;
}
}
