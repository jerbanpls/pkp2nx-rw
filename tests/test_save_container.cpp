// Host test of the PokoHexNX save container (src/save_editor/container.*),
// with synthetic files only: no game save is used.
#include "container.hpp"

#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <random>
#include <string>
#include <vector>

using namespace o2n::save;

static int failures = 0;
#define CHECK(c)                                                                 \
    do {                                                                         \
        if (!(c)) {                                                              \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);    \
            failures++;                                                          \
        }                                                                        \
    } while (0)

static void wr32(std::vector<uint8_t>& v, size_t at, uint32_t x)
{
    for (int i = 0; i < 4; i++) {
        v[at + i] = uint8_t(x >> (8 * i));
    }
}
static uint32_t rd32(const std::vector<uint8_t>& v, size_t at)
{
    return v[at] | v[at + 1] << 8 | v[at + 2] << 16 | uint32_t(v[at + 3]) << 24;
}

// Raw data that compresses some but not to nothing.
static std::vector<uint8_t> make_raw(size_t n, uint32_t seed)
{
    std::vector<uint8_t> raw(n);
    std::mt19937 rng(seed);
    for (size_t i = 0; i < n; i++) {
        raw[i] = (i % 7 == 0) ? uint8_t(rng()) : uint8_t(i / 64);
    }
    return raw;
}

// A file as the game writes one: header, zlib stream, then `slack` zero bytes
// of unused capacity.
static std::vector<uint8_t> make_file(FileKind kind, uint32_t version, const std::vector<uint8_t>& raw,
                                      size_t slack = 0, int level = 6)
{
    size_t head = header_size(kind);
    uLongf cap = compressBound(raw.size());
    std::vector<uint8_t> z(cap);
    if (compress2(z.data(), &cap, raw.data(), raw.size(), level) != Z_OK) {
        std::abort();
    }
    std::vector<uint8_t> f(head + cap + slack, 0);
    wr32(f, 0, kSaveMagic);
    wr32(f, 4, version);
    wr32(f, 8, 0x40001);
    wr32(f, 0x10, uint32_t(head + cap));
    for (size_t i = 0x14; i < head; i++) {
        f[i] = uint8_t(0xA0 + i); // header bytes that must be kept
    }
    std::memcpy(f.data() + head, z.data(), cap);
    return f;
}

static bool throws(const std::function<void()>& fn)
{
    try {
        fn();
    } catch (const SaveError&) {
        return true;
    }
    return false;
}

int main()
{
    const FileKind kinds[] = { FileKind::Common, FileKind::Stage, FileKind::Screenshot };
    for (FileKind k : kinds) {
        const size_t head = header_size(k);
        auto raw = make_raw(200000, 7);
        auto file = make_file(k, 0x0200017D, raw, 4096);

        // Open: exact data, version.
        Container c = Container::open(k, file.data(), file.size(), raw.size());
        CHECK(c.data() == raw);
        CHECK(c.version() == 0x0200017D);
        CHECK(peek_version(k, file.data(), file.size()) == 0x0200017D);

        // No-op write: the original bytes, unchanged.
        CHECK(!c.edited());
        CHECK(c.write() == file);

        // Edit round trip: header kept, +0x10 = new end, zero padding, data read back.
        c.data()[1234] ^= 0x5A;
        c.data()[raw.size() - 1] = 0x77;
        CHECK(c.edited());
        auto out = c.write();
        CHECK(out.size() >= file.size());
        CHECK(std::memcmp(out.data(), file.data(), 0x10) == 0);
        CHECK(std::memcmp(out.data() + 0x14, file.data() + 0x14, head - 0x14) == 0);
        uint32_t end = rd32(out, 0x10);
        CHECK(end > head && end <= out.size());
        for (size_t i = end; i < out.size(); i++) {
            if (out[i] != 0) {
                CHECK(!"padding is not zero");
                break;
            }
        }
        Container again = Container::open(k, out.data(), out.size(), raw.size());
        CHECK(again.data() == c.data());
        CHECK(again.data()[1234] == uint8_t(raw[1234] ^ 0x5A));

        // Edited back to the original: counts as unchanged, original bytes out.
        c.data()[1234] ^= 0x5A;
        c.data()[raw.size() - 1] = raw[raw.size() - 1];
        CHECK(!c.edited());
        CHECK(c.write() == file);

        // A file that grows (stored with no compression) is not cut to the old size.
        auto tight = make_file(k, 1, raw, 0, 9);
        Container g = Container::open(k, tight.data(), tight.size(), raw.size());
        std::mt19937 rng(3);
        for (auto& b : g.data()) {
            b = uint8_t(rng());
        }
        auto grown = g.write();
        CHECK(grown.size() > tight.size());
        CHECK(rd32(grown, 0x10) == grown.size());
        CHECK(Container::open(k, grown.data(), grown.size(), raw.size()).data() == g.data());

        // Refused: wrong magic, truncated, bad end offset, wrong size (both ways), damaged stream.
        auto bad = file;
        bad[0] ^= 1;
        CHECK(throws([&] { Container::open(k, bad.data(), bad.size(), raw.size()); }));
        CHECK(throws([&] { peek_version(k, bad.data(), bad.size()); }));
        CHECK(throws([&] { Container::open(k, file.data(), head - 1, raw.size()); }));
        bad = file;
        wr32(bad, 0x10, uint32_t(file.size() + 1));
        CHECK(throws([&] { Container::open(k, bad.data(), bad.size(), raw.size()); }));
        wr32(bad, 0x10, uint32_t(head));
        CHECK(throws([&] { Container::open(k, bad.data(), bad.size(), raw.size()); }));
        CHECK(throws([&] { Container::open(k, file.data(), file.size(), raw.size() + 1); }));
        CHECK(throws([&] { Container::open(k, file.data(), file.size(), raw.size() - 1); }));
        CHECK(throws([&] { Container::open(k, file.data(), file.size(), 0); }));
        bad = file;
        bad[head + 40] ^= 0xFF;
        CHECK(throws([&] { Container::open(k, bad.data(), bad.size(), raw.size()); }));
        // Cut stream: the end offset says less than the stream.
        bad = file;
        wr32(bad, 0x10, rd32(file, 0x10) - 10);
        CHECK(throws([&] { Container::open(k, bad.data(), bad.size(), raw.size()); }));

        // The +8 word: required for the common and photo saves only (as PokoHex).
        bad = file;
        wr32(bad, 8, 0x40002);
        bool refused = throws([&] { Container::open(k, bad.data(), bad.size(), raw.size()); });
        CHECK(refused == (k != FileKind::Stage));
    }
    // Every header size as PokoHex.
    CHECK(header_size(FileKind::Common) == 0x130);
    CHECK(header_size(FileKind::Stage) == 0x124);
    CHECK(header_size(FileKind::Screenshot) == 0x40);

    if (failures) {
        std::printf("SAVE_CONTAINER_FAIL %d\n", failures);
        return 1;
    }
    std::printf("SAVE_CONTAINER_PASS\n");
    return 0;
}
