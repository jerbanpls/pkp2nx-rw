#include "save_reader.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <set>
#include <zlib.h>

namespace o2n::save {

namespace {

constexpr uint32_t kCmndatMagic = 0x31227687u;
constexpr uint32_t kCmndatKind = 0x40001u;
constexpr size_t kCmndatHeader = 0x130u;
constexpr uint64_t kMaxArchiveBytes = 1ull << 30;  // never loaded, only bounds offsets
constexpr size_t kMaxDirectoryBytes = 4u << 20;
constexpr size_t kMaxEntryBytes = 16u << 20;      // the one entry read: CMNDAT.BIN

struct LayoutSpec {
    uint32_t save_id;
    const char *label;
    uint32_t decoded_bytes;
    bool has_coins;
    uint32_t coins_offset;
    // Confirmed with the developer's before/after backups (PKP2NX-SAVE-01 S3);
    // until then a value is shown as unverified.
    bool coins_verified;
};

constexpr LayoutSpec kLayouts[] = {
    {0x02000046u, "1.0.4", 0x3EF3DCu, false, 0u, false},
    {0x0200017Du, "2.0.1", 0x470CEDu, true, 0x46D080u, false},
    // 3.0.0 coins: the developer's shown value, found once in the save (pair a,
    // 2026-12-18); the editor's layout uses the same place (save_fields.cpp).
    {0x02000258u, "3.0.0", 0x47BAA5u, true, 0x477A35u, true},
};

uint16_t rd16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

uint32_t rd32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

bool valid_zip_name(const std::string &name) {
    if (name.empty() || name.front() == '/' || name.find('\\') != std::string::npos)
        return false;
    for (unsigned char c : name) {
        if (c < 0x20) return false;
    }
    size_t pos = 0;
    while (pos < name.size()) {
        size_t slash = name.find('/', pos);
        std::string seg = (slash == std::string::npos) ? name.substr(pos) : name.substr(pos, slash - pos);
        if (seg == "." || seg == "..") return false;
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    return true;
}

bool inflate_exact(const uint8_t *src, size_t src_len, int window_bits, size_t expected_out,
                   std::vector<uint8_t> &out) {
    if (expected_out > kMaxEntryBytes) return false;
    out.assign(expected_out, 0);
    z_stream zs{};
    if (inflateInit2(&zs, window_bits) != Z_OK) return false;
    zs.next_in = const_cast<Bytef *>(src);
    zs.avail_in = static_cast<uInt>(src_len);
    zs.next_out = out.data();
    zs.avail_out = static_cast<uInt>(expected_out);
    int rc = inflate(&zs, Z_FINISH);
    size_t produced = zs.total_out;
    inflateEnd(&zs);
    return rc == Z_STREAM_END && produced == expected_out;
}

} // namespace

SaveReport parse_cmndat(const uint8_t *data, size_t len) {
    SaveReport r;
    if (!data || len < kCmndatHeader) {
        r.error = "CMNDAT.BIN is too small.";
        return r;
    }
    if (rd32(data) != kCmndatMagic) {
        r.error = "Invalid CMNDAT magic.";
        return r;
    }
    uint32_t ver = rd32(data + 4);
    uint32_t kind = rd32(data + 8);
    uint32_t active_len = rd32(data + 0x10);
    if (kind != kCmndatKind || active_len <= kCmndatHeader || active_len > len) {
        r.error = "Invalid CMNDAT header bounds or kind.";
        return r;
    }
    r.save_id = ver;

    const LayoutSpec *spec = nullptr;
    for (const auto &l : kLayouts) {
        if (l.save_id == ver) {
            spec = &l;
            break;
        }
    }
    if (!spec) {
        r.status = LayoutStatus::Unsupported;
        r.error = "Unsupported save layout.";
        return r;
    }

    std::vector<uint8_t> decoded;
    if (!inflate_exact(data + kCmndatHeader, active_len - kCmndatHeader, MAX_WBITS,
                       spec->decoded_bytes, decoded)) {
        r.status = LayoutStatus::Corrupt;
        r.error = "CMNDAT zlib stream failed or decoded size mismatched.";
        return r;
    }

    r.ok = true;
    r.status = LayoutStatus::Ok;
    r.version_label = spec->label;
    r.decoded_bytes = spec->decoded_bytes;
    if (spec->has_coins) {
        if (spec->coins_offset + 4 > decoded.size()) {
            r.ok = false;
            r.status = LayoutStatus::Corrupt;
            r.error = "Coins offset out of bounds.";
            return r;
        }
        r.coins_available = true;
        r.coins_verified = spec->coins_verified;
        r.life_coins = static_cast<int32_t>(rd32(decoded.data() + spec->coins_offset));
    }
    return r;
}

namespace {

// Reads exactly n bytes at off; false on a short read.
bool read_at(std::ifstream &in, uint64_t off, size_t n, std::vector<uint8_t> &out) {
    out.resize(n);
    in.clear();
    in.seekg(static_cast<std::streamoff>(off));
    return in && (n == 0 || (in.read(reinterpret_cast<char *>(out.data()),
                                     static_cast<std::streamsize>(n)) &&
                             static_cast<size_t>(in.gcount()) == n));
}

} // namespace

// Reads only the archive's end record, its central directory and the one
// CMNDAT.BIN entry: memory stays bounded by those, whatever the archive's
// size (SYDAT.BIN, the island, is never read).
SaveReport read_jksv_backup(const std::string &zip_path) {
    SaveReport r;
    std::ifstream in(zip_path, std::ios::binary | std::ios::ate);
    if (!in) {
        r.error = "Could not open backup archive.";
        return r;
    }
    const std::streamoff end = in.tellg();
    if (end < 22 || static_cast<uint64_t>(end) > kMaxArchiveBytes) {
        r.error = "Backup archive size is invalid or exceeds 1 GiB.";
        return r;
    }
    const uint64_t size = static_cast<uint64_t>(end);

    // End of central directory: in the last 22 + 65535 bytes.
    const uint64_t tail_len = std::min<uint64_t>(size, 65557);
    std::vector<uint8_t> tail;
    if (!read_at(in, size - tail_len, static_cast<size_t>(tail_len), tail)) {
        r.error = "Could not read the backup archive.";
        return r;
    }
    size_t eocd = std::string::npos;
    for (size_t i = tail.size() - 22;; --i) {
        if (rd32(tail.data() + i) == 0x06054b50u) {
            eocd = i;
            break;
        }
        if (i == 0) break;
    }
    if (eocd == std::string::npos) {
        r.error = "Missing ZIP directory.";
        return r;
    }
    const uint64_t eocd_off = size - tail_len + eocd;
    uint16_t disk = rd16(tail.data() + eocd + 4);
    uint16_t cd_disk = rd16(tail.data() + eocd + 6);
    uint16_t entries = rd16(tail.data() + eocd + 10);
    uint32_t cd_size = rd32(tail.data() + eocd + 12);
    uint32_t cd_off = rd32(tail.data() + eocd + 16);
    if (disk != 0 || cd_disk != 0 || cd_off > eocd_off || cd_size > eocd_off - cd_off ||
        cd_size > kMaxDirectoryBytes) {
        r.error = "Corrupt, multi-disk or oversized ZIP directory.";
        return r;
    }
    std::vector<uint8_t> cd;
    if (!read_at(in, cd_off, cd_size, cd)) {
        r.error = "Could not read the ZIP directory.";
        return r;
    }

    std::set<std::string> seen;
    bool has_meta = false, has_sydat = false, has_cmndat = false;
    std::vector<uint8_t> cmndat_bytes;
    size_t pos = 0;
    for (uint16_t idx = 0; idx < entries; ++idx) {
        if (pos + 46 > cd.size() || rd32(cd.data() + pos) != 0x02014b50u) {
            r.error = "Corrupt central directory entry.";
            return r;
        }
        uint16_t flags = rd16(cd.data() + pos + 8);
        uint16_t method = rd16(cd.data() + pos + 10);
        uint32_t crc = rd32(cd.data() + pos + 16);
        uint32_t comp_sz = rd32(cd.data() + pos + 20);
        uint32_t uncomp_sz = rd32(cd.data() + pos + 24);
        uint16_t nlen = rd16(cd.data() + pos + 28);
        uint16_t xlen = rd16(cd.data() + pos + 30);
        uint16_t clen = rd16(cd.data() + pos + 32);
        uint32_t ext_attr = rd32(cd.data() + pos + 38);
        uint32_t lhoff = rd32(cd.data() + pos + 42);
        if (pos + 46 + nlen + xlen + clen > cd.size()) {
            r.error = "Truncated ZIP entry metadata.";
            return r;
        }
        if ((flags & 1u) != 0 || (method != 0 && method != 8)) {
            r.error = "Unsupported ZIP encryption or compression.";
            return r;
        }
        if (((ext_attr >> 16) & 0170000u) == 0120000u) {
            r.error = "Symlinks are not allowed in backup archives.";
            return r;
        }
        std::string name(reinterpret_cast<const char *>(cd.data() + pos + 46), nlen);
        if (!valid_zip_name(name) || !seen.insert(name).second) {
            r.error = "Invalid or duplicate entry name in ZIP.";
            return r;
        }
        if (static_cast<uint64_t>(lhoff) + 30 > cd_off ||
            static_cast<uint64_t>(comp_sz) > cd_off - lhoff) {
            r.error = "ZIP entry lies outside the archive data.";
            return r;
        }
        if (!name.empty() && name.back() != '/') {
            if (name == ".nx_save_meta.bin" ||
                (name.size() > 18 && name.rfind("/.nx_save_meta.bin") == name.size() - 18))
                has_meta = true;
            if (name == "S00/SYDAT.BIN" ||
                (name.size() > 14 && name.rfind("/S00/SYDAT.BIN") == name.size() - 14))
                has_sydat = true;
            if (name == "G00/CMNDAT.BIN" ||
                (name.size() > 15 && name.rfind("/G00/CMNDAT.BIN") == name.size() - 15)) {
                if (has_cmndat) {
                    r.error = "Multiple CMNDAT.BIN entries in backup.";
                    return r;
                }
                if (uncomp_sz > kMaxEntryBytes || comp_sz > kMaxEntryBytes) {
                    r.error = "CMNDAT.BIN exceeds the size limit.";
                    return r;
                }
                std::vector<uint8_t> lh;
                if (!read_at(in, lhoff, 30, lh) || rd32(lh.data()) != 0x04034b50u) {
                    r.error = "Corrupt local ZIP header.";
                    return r;
                }
                uint64_t data_off = static_cast<uint64_t>(lhoff) + 30 + rd16(lh.data() + 26) +
                                    rd16(lh.data() + 28);
                std::vector<uint8_t> packed;
                if (data_off + comp_sz > cd_off || !read_at(in, data_off, comp_sz, packed)) {
                    r.error = "Truncated CMNDAT.BIN payload.";
                    return r;
                }
                if (method == 0) {
                    if (comp_sz != uncomp_sz) {
                        r.error = "Stored entry size mismatch.";
                        return r;
                    }
                    cmndat_bytes.swap(packed);
                } else if (!inflate_exact(packed.data(), comp_sz, -MAX_WBITS, uncomp_sz,
                                          cmndat_bytes)) {
                    r.error = "Could not decompress CMNDAT.BIN.";
                    return r;
                }
                if (crc32(0L, cmndat_bytes.data(), static_cast<uInt>(cmndat_bytes.size())) != crc) {
                    r.error = "CMNDAT.BIN CRC32 mismatch.";
                    return r;
                }
                has_cmndat = true;
            }
        }
        pos += 46 + nlen + xlen + clen;
    }

    if (!has_meta || !has_sydat || !has_cmndat) {
        r.error = "Missing required JKSV files (.nx_save_meta.bin, G00/CMNDAT.BIN, S00/SYDAT.BIN).";
        return r;
    }
    return parse_cmndat(cmndat_bytes.data(), cmndat_bytes.size());
}

} // namespace o2n::save
