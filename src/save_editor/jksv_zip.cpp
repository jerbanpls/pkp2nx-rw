#include "jksv_zip.hpp"

#include <sys/stat.h>
#include <zlib.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include <algorithm>
#include <cstring>
#include <set>

namespace o2n::save
{
void (*jksv_fault_hook)(const char* point) = nullptr;

namespace
{
constexpr uint64_t kMaxArchive = 0xFFFFFFFEu; // what the headers and the card's file system can hold
constexpr size_t kPiece = 128 * 1024;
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

void put_local(std::vector<uint8_t>& h, const ZipEntry& e)
{
    put32(h, kLocalSig);
    put16(h, e.needed);
    put16(h, e.flags);
    put16(h, e.method);
    put16(h, e.time);
    put16(h, e.date);
    put32(h, e.crc);
    put32(h, e.comp);
    put32(h, e.size);
    put16(h, uint16_t(e.name.size()));
    put16(h, 0);
    h.insert(h.end(), e.name.begin(), e.name.end());
}

void put_central(std::vector<uint8_t>& cd, const ZipEntry& e)
{
    put32(cd, kCentralSig);
    put16(cd, e.made_by);
    put16(cd, e.needed);
    put16(cd, e.flags);
    put16(cd, e.method);
    put16(cd, e.time);
    put16(cd, e.date);
    put32(cd, e.crc);
    put32(cd, e.comp);
    put32(cd, e.size);
    put16(cd, uint16_t(e.name.size()));
    put16(cd, 0);
    put16(cd, 0);
    put16(cd, 0);
    put16(cd, e.int_attr);
    put32(cd, e.ext_attr);
    put32(cd, e.local);
    cd.insert(cd.end(), e.name.begin(), e.name.end());
}
}

// ---- Writing ----

struct ZipWriter::Packer {
    z_stream zs{};
    std::vector<uint8_t> out = std::vector<uint8_t>(kPiece);
    bool ready = false;
    ~Packer()
    {
        if (ready) {
            deflateEnd(&zs);
        }
    }
};

ZipWriter::ZipWriter(const std::string& path)
{
    // A new file only (the "x" mode is not in every C library).
    if (exists(path)) {
        throw SaveError(path + " exists already.");
    }
    f_ = std::fopen(path.c_str(), "wb");
    if (!f_) {
        throw SaveError("Could not create " + path + ".");
    }
    std::setvbuf(f_, nullptr, _IONBF, 0); // large pieces only: a buffer would cut them up
}

ZipWriter::~ZipWriter()
{
    if (f_) {
        std::fclose(f_);
    }
}

void ZipWriter::put(const uint8_t* p, size_t n)
{
    if (at_ + n > kMaxArchive) {
        throw SaveError("The new backup would be too large.");
    }
    if (n && std::fwrite(p, 1, n, f_) != n) {
        throw SaveError("Could not write the new backup (is the SD card full?).");
    }
    at_ += n;
}

ZipEntry& ZipWriter::start(const ZipEntry& like)
{
    if (at_ >= kMaxArchive || entries_.size() >= 0xFFFF) {
        throw SaveError("The new backup would be too large.");
    }
    entries_.push_back(like);
    ZipEntry& e = entries_.back();
    e.needed = std::max<uint16_t>(like.needed, 20);
    e.flags = uint16_t(like.flags & ~0x0008); // the sizes are in the header, not after the data
    e.local = uint32_t(at_);
    std::vector<uint8_t> h;
    put_local(h, e);
    put(h.data(), h.size());
    return e;
}

void ZipWriter::copy(const ZipArchive& from, const ZipEntry& e)
{
    start(e);
    from.raw(e, [this](const uint8_t* b, size_t n) { put(b, n); });
}

void ZipWriter::begin(const ZipEntry& like, int level)
{
    packer_ = std::make_unique<Packer>();
    if (deflateInit2(&packer_->zs, level, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        throw SaveError("Could not start compression.");
    }
    packer_->ready = true;
    ZipEntry fresh = like;
    fresh.method = 8;
    fresh.crc = fresh.comp = fresh.size = 0;
    start(fresh);
}

void ZipWriter::deflate_some(const uint8_t* p, size_t n, int flush)
{
    z_stream& zs = packer_->zs;
    zs.next_in = const_cast<Bytef*>(p);
    zs.avail_in = uInt(n);
    int rc;
    do {
        zs.next_out = packer_->out.data();
        zs.avail_out = uInt(packer_->out.size());
        rc = deflate(&zs, flush);
        if (rc != Z_OK && rc != Z_STREAM_END && rc != Z_BUF_ERROR) {
            throw SaveError("Compression failed.");
        }
        const size_t made = packer_->out.size() - zs.avail_out;
        put(packer_->out.data(), made);
        entries_.back().comp += uint32_t(made);
    } while (zs.avail_out == 0 || (flush == Z_FINISH && rc != Z_STREAM_END));
}

void ZipWriter::add(const uint8_t* p, size_t n)
{
    ZipEntry& e = entries_.back();
    if (n > 0xFFFFFFFEu - e.size) {
        throw SaveError(e.name + " is too large for a ZIP entry.");
    }
    e.crc = uint32_t(crc32(e.crc, p, uInt(n)));
    e.size += uint32_t(n);
    deflate_some(p, n, Z_NO_FLUSH);
}

void ZipWriter::end()
{
    deflate_some(nullptr, 0, Z_FINISH);
    packer_.reset();
    // Its header was written before the sum and the sizes were known.
    const ZipEntry& e = entries_.back();
    std::vector<uint8_t> h;
    put_local(h, e);
    if (std::fseek(f_, long(e.local), SEEK_SET) != 0 ||
        std::fwrite(h.data(), 1, h.size(), f_) != h.size() ||
        std::fseek(f_, long(at_), SEEK_SET) != 0) {
        throw SaveError("Could not write the new backup (is the SD card full?).");
    }
}

void ZipWriter::finish()
{
    const uint64_t cd_off = at_;
    std::vector<uint8_t> cd;
    for (const ZipEntry& e : entries_) {
        put_central(cd, e);
    }
    const uint32_t cd_size = uint32_t(cd.size());
    put32(cd, kEndSig);
    put16(cd, 0);
    put16(cd, 0);
    put16(cd, uint16_t(entries_.size()));
    put16(cd, uint16_t(entries_.size()));
    put32(cd, cd_size);
    put32(cd, uint32_t(cd_off));
    put16(cd, 0);
    put(cd.data(), cd.size());
    std::FILE* f = f_;
    f_ = nullptr;
    // Out of every cache: the name it gets next promises that it is whole.
#ifdef _WIN32
    bool ok = std::fflush(f) == 0 && _commit(_fileno(f)) == 0;
#else
    bool ok = std::fflush(f) == 0 && fsync(fileno(f)) == 0;
#endif
    ok = std::fclose(f) == 0 && ok;
    if (!ok) {
        throw SaveError("Could not finish writing the new backup (is the SD card full?).");
    }
}

// ---- Reading ----

ZipArchive::ZipArchive(const std::string& path)
{
    f_ = std::fopen(path.c_str(), "rb");
    if (!f_) {
        throw SaveError("Could not open the backup " + path + ".");
    }
    std::setvbuf(f_, nullptr, _IONBF, 0);
    try {
        if (std::fseek(f_, 0, SEEK_END) != 0) {
            throw SaveError("Could not read the backup.");
        }
        long end = std::ftell(f_);
        if (end < 22 || uint64_t(end) > kMaxArchive) {
            throw SaveError("The backup's size is invalid or over 4 GB.");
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
            std::string own(rd16(lh + 26), '\0');
            read_at(uint64_t(z.local) + 30, reinterpret_cast<uint8_t*>(&own[0]), own.size());
            if (own != z.name) {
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

void ZipArchive::stream(const ZipEntry& e,
                        const std::function<void(const uint8_t*, size_t)>& sink) const
{
    struct Inflater {
        z_stream zs{};
        bool ready = false;
        ~Inflater()
        {
            if (ready) {
                inflateEnd(&zs);
            }
        }
    } in;
    in.ready = e.method == 0 || inflateInit2(&in.zs, -MAX_WBITS) == Z_OK;
    if (!in.ready) {
        throw SaveError("Could not start decompression.");
    }
    uLong crc = crc32(0L, Z_NULL, 0);
    uint64_t made = 0;
    const auto give = [&](const uint8_t* p, size_t n) {
        made += n;
        if (made > e.size) {
            throw SaveError(e.name + " in the backup is damaged (size).");
        }
        crc = crc32(crc, p, uInt(n));
        sink(p, n);
    };
    bool ended = e.method == 0;
    std::vector<uint8_t> out(e.method == 0 ? 0 : kPiece);
    raw(e, [&](const uint8_t* p, size_t n) {
        if (e.method == 0) {
            return give(p, n);
        }
        in.zs.next_in = const_cast<Bytef*>(p);
        in.zs.avail_in = uInt(n);
        do {
            if (ended) {
                throw SaveError(e.name + " in the backup is damaged (data after its end).");
            }
            in.zs.next_out = out.data();
            in.zs.avail_out = uInt(out.size());
            const int rc = inflate(&in.zs, Z_NO_FLUSH);
            if (rc != Z_OK && rc != Z_STREAM_END && rc != Z_BUF_ERROR) {
                throw SaveError(e.name + " in the backup is damaged (compression).");
            }
            ended = rc == Z_STREAM_END;
            if (const size_t got = out.size() - in.zs.avail_out) {
                give(out.data(), got);
            }
        } while (in.zs.avail_in || (in.zs.avail_out == 0 && !ended));
    });
    if (!ended || made != e.size || crc != e.crc) {
        throw SaveError(e.name + " in the backup is damaged (CRC).");
    }
}

std::string next_copy_path(const std::string& source, const std::string& when)
{
    std::string stem = source;
    if (stem.size() > 4 && stem.compare(stem.size() - 4, 4, ".zip") == 0) {
        stem.resize(stem.size() - 4);
    }
    for (int n = 1; n <= 999; n++) {
        std::string dest = stem + "-pokohexnx-" + when + std::to_string(n) + ".zip";
        if (!exists(dest)) {
            return dest;
        }
    }
    throw SaveError("Too many PokoHexNX copies of this backup.");
}

std::string write_edited_copy(const std::string& source,
                              const std::map<std::string, std::vector<uint8_t>>& replace, const std::string& when)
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

    std::string dest = next_copy_path(source, when), temp = dest + ".tmp";
    std::remove(temp.c_str()); // the half of a copy that was cut off

    std::vector<ZipEntry> placed;
    bool made = false;
    try {
        ZipWriter out(temp);
        made = true;
        for (const ZipEntry& e : src.entries()) {
            auto ed = edits.find(&e);
            if (ed == edits.end()) {
                out.copy(src, e);
                continue;
            }
            out.begin(e, Z_BEST_COMPRESSION);
            out.add(ed->second->data(), ed->second->size());
            out.end();
        }
        out.finish();
        placed = out.entries();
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
