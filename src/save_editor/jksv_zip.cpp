#include "jksv_zip.hpp"

#include <sys/stat.h>
#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <set>

namespace o2n::save
{
void (*jksv_fault_hook)(const char* point) = nullptr;

namespace
{
constexpr uint64_t kMaxArchive = 1ull << 30;
constexpr size_t kMaxDirectory = 4u << 20;
constexpr uint32_t kLocalSig = 0x04034b50, kCentralSig = 0x02014b50, kEndSig = 0x06054b50;

uint16_t rd16(const uint8_t* p)
{
    return uint16_t(p[0] | p[1] << 8);
}
uint32_t rd32(const uint8_t* p)
{
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
void put16(std::vector<uint8_t>& v, uint16_t x)
{
    v.push_back(uint8_t(x));
    v.push_back(uint8_t(x >> 8));
}
void put32(std::vector<uint8_t>& v, uint32_t x)
{
    put16(v, uint16_t(x));
    put16(v, uint16_t(x >> 16));
}

bool safe_name(const std::string& n)
{
    if (n.empty() || n.size() > 512 || n.front() == '/' || n.find('\\') != std::string::npos ||
        n.find(':') != std::string::npos) {
        return false;
    }
    for (unsigned char c : n) {
        if (c < 0x20 || c == 0x7f) {
            return false;
        }
    }
    size_t pos = 0;
    while (pos <= n.size()) {
        size_t slash = n.find('/', pos);
        std::string seg = n.substr(pos, slash == std::string::npos ? std::string::npos : slash - pos);
        if (seg == "." || seg == ".." || (seg.empty() && slash != std::string::npos)) {
            return false;
        }
        if (slash == std::string::npos) {
            break;
        }
        pos = slash + 1;
    }
    return true;
}

bool ends_with_name(const std::string& entry, const std::string& name)
{
    return entry == name ||
           (entry.size() > name.size() + 1 &&
            entry.compare(entry.size() - name.size() - 1, std::string::npos, "/" + name) == 0);
}

bool exists(const std::string& p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}

std::vector<uint8_t> deflate_raw(const std::vector<uint8_t>& in)
{
    z_stream zs{};
    if (deflateInit2(&zs, Z_BEST_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw SaveError("Could not start compression.");
    }
    std::vector<uint8_t> out(deflateBound(&zs, uLong(in.size())));
    zs.next_in = const_cast<Bytef*>(in.data());
    zs.avail_in = uInt(in.size());
    zs.next_out = out.data();
    zs.avail_out = uInt(out.size());
    int rc = deflate(&zs, Z_FINISH);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    if (rc != Z_STREAM_END) {
        throw SaveError("Compression failed.");
    }
    return out;
}

// Writes to a new file only.
class Out
{
  public:
    explicit Out(const std::string& path)
    {
        // A new file only (the "x" mode is not in every C library).
        if (exists(path)) {
            throw SaveError(path + " exists already.");
        }
        f_ = std::fopen(path.c_str(), "wb");
        if (!f_) {
            throw SaveError("Could not create " + path + ".");
        }
    }
    ~Out()
    {
        if (f_) {
            std::fclose(f_);
        }
    }
    void put(const uint8_t* p, size_t n)
    {
        if (n && std::fwrite(p, 1, n, f_) != n) {
            throw SaveError("Could not write the new backup (is the SD card full?).");
        }
        at_ += n;
    }
    void put(const std::vector<uint8_t>& v) { put(v.data(), v.size()); }
    uint64_t at() const { return at_; }
    void close()
    {
        bool ok = std::fflush(f_) == 0;
        ok = std::fclose(f_) == 0 && ok;
        f_ = nullptr;
        if (!ok) {
            throw SaveError("Could not finish writing the new backup (is the SD card full?).");
        }
    }

  private:
    std::FILE* f_ = nullptr;
    uint64_t at_ = 0;
};
}

ZipArchive::ZipArchive(const std::string& path)
{
    f_ = std::fopen(path.c_str(), "rb");
    if (!f_) {
        throw SaveError("Could not open the backup " + path + ".");
    }
    try {
        if (std::fseek(f_, 0, SEEK_END) != 0) {
            throw SaveError("Could not read the backup.");
        }
        long end = std::ftell(f_);
        if (end < 22 || uint64_t(end) > kMaxArchive) {
            throw SaveError("The backup's size is invalid or over 1 GiB.");
        }
        size_ = uint64_t(end);
        size_t tail_len = size_t(std::min<uint64_t>(size_, 22 + 65535));
        std::vector<uint8_t> tail(tail_len);
        read_at(size_ - tail_len, tail.data(), tail_len);
        size_t eocd = std::string::npos;
        for (size_t i = tail_len - 22;; --i) {
            if (rd32(&tail[i]) == kEndSig) {
                eocd = i;
                break;
            }
            if (i == 0) {
                break;
            }
        }
        if (eocd == std::string::npos) {
            throw SaveError("The backup has no ZIP directory.");
        }
        const uint8_t* e = &tail[eocd];
        uint64_t eocd_off = size_ - tail_len + eocd;
        uint16_t count = rd16(e + 10);
        uint32_t cd_size = rd32(e + 12), cd_off = rd32(e + 16);
        if (rd16(e + 4) || rd16(e + 6) || rd16(e + 8) != count || cd_off == 0xFFFFFFFFu ||
            cd_off > eocd_off || cd_size > eocd_off - cd_off || cd_size > kMaxDirectory) {
            throw SaveError("The backup's ZIP directory is damaged or not supported.");
        }
        std::vector<uint8_t> cd(cd_size);
        read_at(cd_off, cd.data(), cd_size);
        std::set<std::string> seen;
        size_t pos = 0;
        for (uint16_t i = 0; i < count; i++) {
            if (pos + 46 > cd.size() || rd32(&cd[pos]) != kCentralSig) {
                throw SaveError("The backup's ZIP directory is damaged.");
            }
            const uint8_t* c = &cd[pos];
            ZipEntry z;
            z.made_by = rd16(c + 4);
            z.needed = rd16(c + 6);
            z.flags = rd16(c + 8);
            z.method = rd16(c + 10);
            z.time = rd16(c + 12);
            z.date = rd16(c + 14);
            z.crc = rd32(c + 16);
            z.comp = rd32(c + 20);
            z.size = rd32(c + 24);
            uint16_t nlen = rd16(c + 28), xlen = rd16(c + 30), clen = rd16(c + 32);
            z.int_attr = rd16(c + 36);
            z.ext_attr = rd32(c + 38);
            z.local = rd32(c + 42);
            if (pos + 46 + nlen + xlen + clen > cd.size()) {
                throw SaveError("The backup's ZIP directory is cut short.");
            }
            z.name.assign(reinterpret_cast<const char*>(c + 46), nlen);
            if ((z.flags & 1) || (z.method != 0 && z.method != 8)) {
                throw SaveError("The backup uses ZIP encryption or compression PokoHexNX cannot read.");
            }
            if (z.comp == 0xFFFFFFFFu || z.size == 0xFFFFFFFFu || z.local == 0xFFFFFFFFu) {
                throw SaveError("ZIP64 backups are not supported.");
            }
            if (((z.ext_attr >> 16) & 0170000u) == 0120000u) {
                throw SaveError("The backup holds a link, which is not allowed.");
            }
            if (!safe_name(z.name) || !seen.insert(z.name).second) {
                throw SaveError("The backup holds an unsafe or repeated name.");
            }
            if (uint64_t(z.local) + 30 > cd_off) {
                throw SaveError("A ZIP entry lies outside the archive data.");
            }
            uint8_t lh[30];
            read_at(z.local, lh, 30);
            if (rd32(lh) != kLocalSig) {
                throw SaveError("A ZIP entry's header is damaged.");
            }
            z.data = uint64_t(z.local) + 30 + rd16(lh + 26) + rd16(lh + 28);
            if (z.data > cd_off || z.comp > cd_off - z.data) {
                throw SaveError("A ZIP entry lies outside the archive data.");
            }
            if (z.method == 0 && z.comp != z.size) {
                throw SaveError("A stored ZIP entry has mismatched sizes.");
            }
            entries_.push_back(std::move(z));
            pos += 46 + nlen + xlen + clen;
        }
    } catch (...) {
        std::fclose(f_);
        f_ = nullptr;
        throw;
    }
}

ZipArchive::~ZipArchive()
{
    if (f_) {
        std::fclose(f_);
    }
}

void ZipArchive::read_at(uint64_t off, uint8_t* out, size_t n) const
{
    if (off > size_ || n > size_ - off || std::fseek(f_, long(off), SEEK_SET) != 0 ||
        std::fread(out, 1, n, f_) != n) {
        throw SaveError("Could not read the backup.");
    }
}

const ZipEntry* ZipArchive::find(const std::string& name) const
{
    const ZipEntry* hit = nullptr;
    for (const ZipEntry& e : entries_) {
        if (ends_with_name(e.name, name)) {
            if (hit) {
                throw SaveError("The backup holds " + name + " more than once.");
            }
            hit = &e;
        }
    }
    return hit;
}

std::vector<uint8_t> ZipArchive::read(const ZipEntry& e, size_t limit) const
{
    if (e.size > limit || e.comp > limit + (limit >> 3) + 1024) {
        throw SaveError(e.name + " is larger than expected.");
    }
    std::vector<uint8_t> packed(e.comp);
    read_at(e.data, packed.data(), packed.size());
    std::vector<uint8_t> out = e.method == 0 ? std::move(packed)
                                             : inflate_exact(packed.data(), packed.size(), e.size,
                                                             -MAX_WBITS, e.name + " entry");
    if (crc32(0L, out.data(), uInt(out.size())) != e.crc) {
        throw SaveError(e.name + " in the backup is damaged (CRC).");
    }
    return out;
}

std::string next_copy_path(const std::string& source)
{
    std::string stem = source;
    if (stem.size() > 4 && stem.compare(stem.size() - 4, 4, ".zip") == 0) {
        stem.resize(stem.size() - 4);
    }
    for (int n = 1; n <= 999; n++) {
        std::string dest = stem + "-pokohexnx-" + std::to_string(n) + ".zip";
        if (!exists(dest) && !exists(dest + ".tmp")) {
            return dest;
        }
    }
    throw SaveError("Too many PokoHexNX copies of this backup.");
}

std::string write_edited_copy(const std::string& source,
                              const std::map<std::string, std::vector<uint8_t>>& replace)
{
    ZipArchive src(source);
    // Which entry each replacement is for; every one must match exactly one.
    std::map<const ZipEntry*, const std::vector<uint8_t>*> edits;
    for (const auto& r : replace) {
        const ZipEntry* e = src.find(r.first);
        if (!e) {
            throw SaveError("The backup has no " + r.first + ".");
        }
        edits[e] = &r.second;
    }

    std::string dest = next_copy_path(source), temp = dest + ".tmp";

    struct Placed {
        const ZipEntry* e;
        uint32_t crc, comp, size, local;
        uint16_t method;
    };
    std::vector<Placed> placed;
    bool made = false;
    try {
        Out out(temp);
        made = true;
        for (const ZipEntry& e : src.entries()) {
            auto ed = edits.find(&e);
            std::vector<uint8_t> packed;
            Placed p{ &e, e.crc, e.comp, e.size, uint32_t(out.at()), e.method };
            if (ed != edits.end()) {
                const std::vector<uint8_t>& data = *ed->second;
                if (data.size() >= 0xFFFFFFFFu) {
                    throw SaveError(e.name + " is too large for a ZIP entry.");
                }
                packed = deflate_raw(data);
                p.crc = uint32_t(crc32(0L, data.data(), uInt(data.size())));
                p.size = uint32_t(data.size());
                p.comp = uint32_t(packed.size());
                p.method = 8;
            }
            if (out.at() >= 0xFFFFFFFFu) {
                throw SaveError("The new backup would be too large.");
            }
            std::vector<uint8_t> h;
            put32(h, kLocalSig);
            put16(h, std::max<uint16_t>(e.needed, 20));
            put16(h, uint16_t(e.flags & ~0x0008)); // sizes are in this header
            put16(h, p.method);
            put16(h, e.time);
            put16(h, e.date);
            put32(h, p.crc);
            put32(h, p.comp);
            put32(h, p.size);
            put16(h, uint16_t(e.name.size()));
            put16(h, 0);
            h.insert(h.end(), e.name.begin(), e.name.end());
            out.put(h);
            if (ed != edits.end()) {
                out.put(packed);
            } else {
                src.raw(e, [&](const uint8_t* b, size_t n) { out.put(b, n); });
            }
            placed.push_back(p);
        }
        uint64_t cd_off = out.at();
        std::vector<uint8_t> cd;
        for (const Placed& p : placed) {
            const ZipEntry& e = *p.e;
            put32(cd, kCentralSig);
            put16(cd, e.made_by);
            put16(cd, std::max<uint16_t>(e.needed, 20));
            put16(cd, uint16_t(e.flags & ~0x0008));
            put16(cd, p.method);
            put16(cd, e.time);
            put16(cd, e.date);
            put32(cd, p.crc);
            put32(cd, p.comp);
            put32(cd, p.size);
            put16(cd, uint16_t(e.name.size()));
            put16(cd, 0);
            put16(cd, 0);
            put16(cd, 0);
            put16(cd, e.int_attr);
            put32(cd, e.ext_attr);
            put32(cd, p.local);
            cd.insert(cd.end(), e.name.begin(), e.name.end());
        }
        if (cd_off + cd.size() >= 0xFFFFFFFFu) {
            throw SaveError("The new backup would be too large.");
        }
        out.put(cd);
        std::vector<uint8_t> end;
        put32(end, kEndSig);
        put16(end, 0);
        put16(end, 0);
        put16(end, uint16_t(placed.size()));
        put16(end, uint16_t(placed.size()));
        put32(end, uint32_t(cd.size()));
        put32(end, uint32_t(cd_off));
        put16(end, 0);
        out.put(end);
        out.close();
        if (jksv_fault_hook) {
            jksv_fault_hook("temp-written");
        }

        // Read the copy back: same entries in the same order, the same stored
        // bytes for each unedited one, the new data for each edited one.
        // In a block of its own: the console renames no file that is still open.
        {
            ZipArchive copy(temp);
            if (copy.entries().size() != src.entries().size()) {
                throw SaveError("The new backup did not read back the same.");
            }
            for (size_t i = 0; i < placed.size(); i++) {
                const ZipEntry& a = src.entries()[i];
                const ZipEntry& b = copy.entries()[i];
                if (a.name != b.name || b.crc != placed[i].crc || b.size != placed[i].size) {
                    throw SaveError("The new backup did not read back the same.");
                }
                auto ed = edits.find(&a);
                if (ed != edits.end()) {
                    if (copy.read(b, ed->second->size()) != *ed->second) {
                        throw SaveError("The new backup did not read back the same.");
                    }
                    continue;
                }
                // Compare the stored bytes piece by piece.
                if (a.comp != b.comp || a.method != b.method) {
                    throw SaveError("The new backup did not read back the same.");
                }
                std::vector<uint8_t> x(64 * 1024), y(64 * 1024);
                for (uint64_t at = 0; at < a.comp; at += x.size()) {
                    size_t n = size_t(std::min<uint64_t>(x.size(), a.comp - at));
                    src.raw_at(a, at, x.data(), n);
                    copy.raw_at(b, at, y.data(), n);
                    if (std::memcmp(x.data(), y.data(), n) != 0) {
                        throw SaveError("The new backup did not read back the same.");
                    }
                }
            }
        }
        if (jksv_fault_hook) {
            jksv_fault_hook("before-rename");
        }
        if (exists(dest) || std::rename(temp.c_str(), dest.c_str()) != 0) {
            throw SaveError("Could not name the new backup " + dest + ".");
        }
    } catch (const SaveError&) {
        if (made) {
            std::remove(temp.c_str());
        }
        throw;
    }
    return dest;
}
}
