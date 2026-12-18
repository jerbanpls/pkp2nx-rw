#include "save_reader.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>
#include <zlib.h>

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

} // namespace

int main() {
    const std::string p = "/tmp/test_jksv_backup.zip";

    // Valid 3.0.0
    write_zip(p, {
        {".nx_save_meta.bin", {1, 2, 3}},
        {"S00/SYDAT.BIN", {4, 5, 6}},
        {"G00/CMNDAT.BIN", make_cmndat(0x02000258u, 0x47BAA5u, 0x477A35u, 123456, true)},
    });
    auto r300 = o2n::save::read_jksv_backup(p);
    assert(r300.ok && r300.version_label == "3.0.0" && r300.coins_available && r300.life_coins == 123456);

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

    std::remove(p.c_str());
    std::printf("test_save_editor: PASS\n");
    return 0;
}
