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
constexpr size_t kMaxZipBytes = 64u << 20;
constexpr size_t kMaxEntryBytes = 16u << 20;

struct LayoutSpec {
    uint32_t save_id;
    const char *label;
    uint32_t decoded_bytes;
    bool has_coins;
    uint32_t coins_offset;
};

constexpr LayoutSpec kLayouts[] = {
    {0x02000046u, "1.0.4", 0x3EF3DCu, false, 0u},
    {0x0200017Du, "2.0.1", 0x470CEDu, true, 0x46D080u},
    {0x02000258u, "3.0.0", 0x47BAA5u, true, 0x477A35u},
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
        r.life_coins = static_cast<int32_t>(rd32(decoded.data() + spec->coins_offset));
    }
    return r;
}

SaveReport read_jksv_backup(const std::string &zip_path) {
    SaveReport r;
    std::ifstream in(zip_path, std::ios::binary | std::ios::ate);
    if (!in) {
        r.error = "Could not open backup archive.";
        return r;
    }
    std::streamsize sz = in.tellg();
    if (sz < 22 || static_cast<size_t>(sz) > kMaxZipBytes) {
        r.error = "Backup archive size is invalid or exceeds 64 MiB.";
        return r;
    }
    std::vector<uint8_t> zip(static_cast<size_t>(sz));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char *>(zip.data()), sz)) {
        r.error = "Failed reading backup archive.";
        return r;
    }

    // Locate End of Central Directory.
    size_t eocd = std::string::npos;
    size_t min_pos = zip.size() > 65557 ? zip.size() - 65557 : 0;
    for (size_t i = zip.size() - 22;; --i) {
        if (rd32(zip.data() + i) == 0x06054b50u) {
            eocd = i;
            break;
        }
        if (i == min_pos) break;
    }
    if (eocd == std::string::npos) {
        r.error = "Missing ZIP directory.";
        return r;
    }
    uint16_t disk = rd16(zip.data() + eocd + 4);
    uint16_t cd_disk = rd16(zip.data() + eocd + 6);
    uint16_t entries = rd16(zip.data() + eocd + 10);
    uint32_t cd_size = rd32(zip.data() + eocd + 12);
    uint32_t cd_off = rd32(zip.data() + eocd + 16);
    if (disk != 0 || cd_disk != 0 || cd_off > eocd || cd_size > eocd - cd_off) {
        r.error = "Corrupt or multi-disk ZIP archive.";
        return r;
    }

    std::set<std::string> seen;
    bool has_meta = false, has_sydat = false, has_cmndat = false;
    std::vector<uint8_t> cmndat_bytes;
    size_t pos = cd_off;
    for (uint16_t idx = 0; idx < entries; ++idx) {
        if (pos + 46 > cd_off + cd_size || rd32(zip.data() + pos) != 0x02014b50u) {
            r.error = "Corrupt central directory entry.";
            return r;
        }
        uint16_t flags = rd16(zip.data() + pos + 8);
        uint16_t method = rd16(zip.data() + pos + 10);
        uint32_t crc = rd32(zip.data() + pos + 16);
        uint32_t comp_sz = rd32(zip.data() + pos + 20);
        uint32_t uncomp_sz = rd32(zip.data() + pos + 24);
        uint16_t nlen = rd16(zip.data() + pos + 28);
        uint16_t xlen = rd16(zip.data() + pos + 30);
        uint16_t clen = rd16(zip.data() + pos + 32);
        uint32_t ext_attr = rd32(zip.data() + pos + 38);
        uint32_t lhoff = rd32(zip.data() + pos + 42);
        if (pos + 46 + nlen + xlen + clen > cd_off + cd_size) {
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
        std::string name(reinterpret_cast<const char *>(zip.data() + pos + 46), nlen);
        if (!valid_zip_name(name) || !seen.insert(name).second) {
            r.error = "Invalid or duplicate entry name in ZIP.";
            return r;
        }
        if (uncomp_sz > kMaxEntryBytes || comp_sz > kMaxZipBytes) {
            r.error = "ZIP entry exceeds size limit.";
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
                if (lhoff + 30 > cd_off || rd32(zip.data() + lhoff) != 0x04034b50u) {
                    r.error = "Corrupt local ZIP header.";
                    return r;
                }
                uint16_t ln = rd16(zip.data() + lhoff + 26);
                uint16_t lx = rd16(zip.data() + lhoff + 28);
                size_t data_off = static_cast<size_t>(lhoff) + 30 + ln + lx;
                if (data_off + comp_sz > cd_off) {
                    r.error = "Truncated CMNDAT.BIN payload.";
                    return r;
                }
                if (method == 0) {
                    if (comp_sz != uncomp_sz) {
                        r.error = "Stored entry size mismatch.";
                        return r;
                    }
                    cmndat_bytes.assign(zip.data() + data_off, zip.data() + data_off + comp_sz);
                } else {
                    if (!inflate_exact(zip.data() + data_off, comp_sz, -MAX_WBITS, uncomp_sz,
                                       cmndat_bytes)) {
                        r.error = "Failed inflating CMNDAT.BIN.";
                        return r;
                    }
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
