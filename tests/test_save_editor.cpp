#include "save_reader.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <vector>
#include <zlib.h>
#ifdef __linux__
#include <sys/resource.h>
#endif

namespace {

void wr16(std::vector<uint8_t> &b, uint16_t v) {
    b.push_back(v & 0xff);
    b.push_back((v >> 8) & 0xff);
}

void wr32(std::vector<uint8_t> &b, uint32_t v) {
    b.push_back(v & 0xff);
    b.push_back((v >> 8) & 0xff);
    b.push_back((v >> 16) & 0xff);
    b.push_back((v >> 24) & 0xff);
}

std::vector<uint8_t> make_cmndat(uint32_t save_id, uint32_t dec_size, uint32_t coin_off, int32_t coins, bool has_coins) {
    std::vector<uint8_t> raw(dec_size, 0);
    if (has_coins) {
        uint32_t u = static_cast<uint32_t>(coins);
        raw[coin_off] = u & 0xff;
        raw[coin_off + 1] = (u >> 8) & 0xff;
        raw[coin_off + 2] = (u >> 16) & 0xff;
        raw[coin_off + 3] = (u >> 24) & 0xff;
    }
    uLongf zlen = compressBound(dec_size);
    std::vector<uint8_t> zbuf(zlen);
    assert(compress2(zbuf.data(), &zlen, raw.data(), dec_size, Z_BEST_SPEED) == Z_OK);
    zbuf.resize(zlen);

    std::vector<uint8_t> out(0x130, 0);
    auto set32 = [&](size_t off, uint32_t v) {
        out[off] = v & 0xff;
        out[off + 1] = (v >> 8) & 0xff;
        out[off + 2] = (v >> 16) & 0xff;
        out[off + 3] = (v >> 24) & 0xff;
    };
    set32(0x00, 0x31227687u);
    set32(0x04, save_id);
    set32(0x08, 0x40001u);
    set32(0x10, static_cast<uint32_t>(0x130 + zbuf.size()));
    out.insert(out.end(), zbuf.begin(), zbuf.end());
    return out;
}

struct ZipItem {
    std::string name;
    std::vector<uint8_t> data;
    bool corrupt_crc = false;
};

void write_zip(const std::string &path, const std::vector<ZipItem> &items) {
    std::vector<uint8_t> z, cd;
    for (const auto &it : items) {
        uint32_t lhoff = static_cast<uint32_t>(z.size());
        uint32_t crc = crc32(0L, it.data.data(), static_cast<uInt>(it.data.size()));
        if (it.corrupt_crc) crc ^= 1u;
        wr32(z, 0x04034b50u);
        wr16(z, 20); wr16(z, 0); wr16(z, 0); wr16(z, 0); wr16(z, 0);
        wr32(z, crc);
        wr32(z, static_cast<uint32_t>(it.data.size()));
        wr32(z, static_cast<uint32_t>(it.data.size()));
        wr16(z, static_cast<uint16_t>(it.name.size()));
        wr16(z, 0);
        z.insert(z.end(), it.name.begin(), it.name.end());
        z.insert(z.end(), it.data.begin(), it.data.end());

        wr32(cd, 0x02014b50u);
        wr16(cd, 20); wr16(cd, 20); wr16(cd, 0); wr16(cd, 0); wr16(cd, 0); wr16(cd, 0);
        wr32(cd, crc);
        wr32(cd, static_cast<uint32_t>(it.data.size()));
        wr32(cd, static_cast<uint32_t>(it.data.size()));
        wr16(cd, static_cast<uint16_t>(it.name.size()));
        wr16(cd, 0); wr16(cd, 0); wr16(cd, 0); wr16(cd, 0);
        wr32(cd, 0);
        wr32(cd, lhoff);
        cd.insert(cd.end(), it.name.begin(), it.name.end());
    }
    uint32_t cd_off = static_cast<uint32_t>(z.size());
    z.insert(z.end(), cd.begin(), cd.end());
    wr32(z, 0x06054b50u);
    wr16(z, 0); wr16(z, 0);
    wr16(z, static_cast<uint16_t>(items.size()));
    wr16(z, static_cast<uint16_t>(items.size()));
    wr32(z, static_cast<uint32_t>(cd.size()));
    wr32(z, cd_off);
    wr16(z, 0);
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(z.data()), z.size());
}

// A backup with an island (SYDAT.BIN) of big_bytes zeros, written in chunks
// so the test itself never holds it in memory.
void write_big_zip(const std::string &path, size_t big_bytes, const std::vector<uint8_t> &cmndat) {
    std::ofstream out(path, std::ios::binary);
    std::vector<uint8_t> cd;
    uint32_t off = 0;
    auto entry = [&](const std::string &name, uint32_t size, uint32_t crc,
                     const std::function<void()> &body) {
        std::vector<uint8_t> h;
        wr32(h, 0x04034b50u);
        wr16(h, 20); wr16(h, 0); wr16(h, 0); wr16(h, 0); wr16(h, 0);
        wr32(h, crc); wr32(h, size); wr32(h, size);
        wr16(h, static_cast<uint16_t>(name.size())); wr16(h, 0);
        h.insert(h.end(), name.begin(), name.end());
        out.write(reinterpret_cast<const char *>(h.data()), h.size());
        body();
        wr32(cd, 0x02014b50u);
        wr16(cd, 20); wr16(cd, 20); wr16(cd, 0); wr16(cd, 0); wr16(cd, 0); wr16(cd, 0);
        wr32(cd, crc); wr32(cd, size); wr32(cd, size);
        wr16(cd, static_cast<uint16_t>(name.size()));
        wr16(cd, 0); wr16(cd, 0); wr16(cd, 0); wr16(cd, 0);
        wr32(cd, 0); wr32(cd, off);
        cd.insert(cd.end(), name.begin(), name.end());
        off += static_cast<uint32_t>(h.size() + size);
    };
    std::vector<uint8_t> zeros(1u << 20, 0);
    uLong zcrc = crc32(0L, Z_NULL, 0);
    for (size_t left = big_bytes; left; left -= std::min(left, zeros.size()))
        zcrc = crc32(zcrc, zeros.data(), static_cast<uInt>(std::min(left, zeros.size())));
    std::vector<uint8_t> meta{1};
    entry(".nx_save_meta.bin", 1, crc32(0L, meta.data(), 1),
          [&] { out.write(reinterpret_cast<const char *>(meta.data()), 1); });
    entry("S00/SYDAT.BIN", static_cast<uint32_t>(big_bytes), static_cast<uint32_t>(zcrc), [&] {
        for (size_t left = big_bytes; left; left -= std::min(left, zeros.size()))
            out.write(reinterpret_cast<const char *>(zeros.data()), std::min(left, zeros.size()));
    });
    entry("G00/CMNDAT.BIN", static_cast<uint32_t>(cmndat.size()),
          crc32(0L, cmndat.data(), static_cast<uInt>(cmndat.size())),
          [&] { out.write(reinterpret_cast<const char *>(cmndat.data()), cmndat.size()); });
    std::vector<uint8_t> e;
    wr32(e, 0x06054b50u); wr16(e, 0); wr16(e, 0); wr16(e, 3); wr16(e, 3);
    wr32(e, static_cast<uint32_t>(cd.size())); wr32(e, off); wr16(e, 0);
    out.write(reinterpret_cast<const char *>(cd.data()), cd.size());
    out.write(reinterpret_cast<const char *>(e.data()), e.size());
}

long peak_kib() {
#ifdef __linux__
    struct rusage u{};
    getrusage(RUSAGE_SELF, &u);
    return u.ru_maxrss;
#else
    return -1;
#endif
}

} // namespace

int main() {
    const std::string p = (std::filesystem::temp_directory_path() / "test_jksv_backup.zip").string();

    // Valid 3.0.0
    write_zip(p, {
        {".nx_save_meta.bin", {1, 2, 3}},
        {"S00/SYDAT.BIN", {4, 5, 6}},
        {"G00/CMNDAT.BIN", make_cmndat(0x02000258u, 0x47BAA5u, 0x477A35u, 123456, true)},
    });
    auto r300 = o2n::save::read_jksv_backup(p);
    assert(r300.ok && r300.version_label == "3.0.0" && r300.coins_available && r300.life_coins == 123456);
    // Coin locations are not confirmed for any version yet (PKP2NX-SAVE-01 S3).
    assert(!r300.coins_verified);
    std::printf("3.0.0 coins unverified\n");

    // Valid 1.0.4 (coins unavailable)
    write_zip(p, {
        {".nx_save_meta.bin", {1}},
        {"S00/SYDAT.BIN", {2}},
        {"G00/CMNDAT.BIN", make_cmndat(0x02000046u, 0x3EF3DCu, 0, 0, false)},
    });
    auto r104 = o2n::save::read_jksv_backup(p);
    assert(r104.ok && r104.version_label == "1.0.4" && !r104.coins_available);

    // Corrupt CRC
    write_zip(p, {
        {".nx_save_meta.bin", {1}},
        {"S00/SYDAT.BIN", {2}},
        {"G00/CMNDAT.BIN", make_cmndat(0x02000258u, 0x47BAA5u, 0x477A35u, 99, true), true},
    });
    assert(!o2n::save::read_jksv_backup(p).ok);

    // Path traversal rejected
    write_zip(p, {
        {"../.nx_save_meta.bin", {1}},
        {"S00/SYDAT.BIN", {2}},
        {"G00/CMNDAT.BIN", {3}},
    });
    assert(!o2n::save::read_jksv_backup(p).ok);

    // Unsupported layout rejected
    auto bad_ver = make_cmndat(0x02000999u, 100, 0, 0, false);
    auto r_unk = o2n::save::parse_cmndat(bad_ver.data(), bad_ver.size());
    assert(!r_unk.ok && r_unk.status == o2n::save::LayoutStatus::Unsupported);

    // An entry pointing past the archive data is refused before any read.
    write_zip(p, {
        {".nx_save_meta.bin", {1}},
        {"S00/SYDAT.BIN", {2}},
        {"G00/CMNDAT.BIN", make_cmndat(0x02000258u, 0x47BAA5u, 0x477A35u, 7, true)},
    });
    {
        std::fstream f(p, std::ios::in | std::ios::out | std::ios::binary);
        f.seekg(0, std::ios::end);
        const std::streamoff n = f.tellg();
        std::vector<char> z(static_cast<size_t>(n));
        f.seekg(0);
        f.read(z.data(), n);
        // The last central entry's local-header offset (CMNDAT): beyond the data.
        size_t cd = 0;
        for (size_t i = 0; i + 4 <= z.size(); ++i)
            if (std::memcmp(&z[i], "PK\x01\x02", 4) == 0) cd = i;
        uint32_t bad = 0x7fffffffu;
        f.seekp(static_cast<std::streamoff>(cd + 42));
        f.write(reinterpret_cast<const char *>(&bad), 4);
    }
    auto r_off = o2n::save::read_jksv_backup(p);
    assert(!r_off.ok && r_off.error.find("outside") != std::string::npos);

    // A cut-off archive (no end record) is refused.
    {
        std::ofstream t(p, std::ios::binary | std::ios::trunc);
        t << "PK\x03\x04 truncated";
    }
    assert(!o2n::save::read_jksv_backup(p).ok);

    // An 80 MiB backup: only the directory and CMNDAT.BIN are read, so peak
    // memory grows by far less than the archive.
    {
        auto cm = make_cmndat(0x02000258u, 0x47BAA5u, 0x477A35u, 4242, true);
        write_big_zip(p, 80u << 20, cm);
    }
    const long before = peak_kib();
    auto big = o2n::save::read_jksv_backup(p);
    const long after = peak_kib();
    assert(big.ok && big.life_coins == 4242);
    if (before >= 0) {
        std::printf("peak memory grew by %ld KiB for an 80 MiB archive\n", after - before);
        assert(after - before < 24 * 1024);
    }
    std::printf("large archive read bounded\n");

    std::remove(p.c_str());
    std::printf("test_save_editor: PASS\n");
    return 0;
}
