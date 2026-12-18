// Host test of the PokoHexNX map model (src/save_editor/stage.*), with
// synthetic full-size stage files only. argv[1]: a scratch folder. Prints the
// peak memory of this process (the files are made in child processes).
#include "stage.hpp"

#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

using namespace o2n::save;

static int failures = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static void put16(std::vector<uint8_t>& v, size_t at, uint16_t x)
{
    v[at] = uint8_t(x);
    v[at + 1] = uint8_t(x >> 8);
}
static void put32(std::vector<uint8_t>& v, size_t at, uint32_t x)
{
    put16(v, at, uint16_t(x));
    put16(v, at + 2, uint16_t(x >> 16));
}
static uint32_t get32(const std::vector<uint8_t>& v, size_t at)
{
    return v[at] | v[at + 1] << 8 | v[at + 2] << 16 | uint32_t(v[at + 3]) << 24;
}

using Setup = std::function<void(std::vector<uint8_t>&)>;

// Builds a stage file in a child process, so this process's peak memory
// is only what the editor needs.
static std::vector<uint8_t> make_stage(const std::string& path, const Setup& setup,
                                       uint32_t version = StageSave::kVersion)
{
    pid_t pid = fork();
    if (pid == 0) {
        std::vector<uint8_t> raw(StageSave::kDataSize, 0);
        setup(raw);
        const size_t head = header_size(FileKind::Stage);
        uLongf cap = compressBound(raw.size());
        std::vector<uint8_t> f(head + cap, 0);
        if (compress2(f.data() + head, &cap, raw.data(), raw.size(), 1) != Z_OK) {
            _exit(2);
        }
        f.resize(head + cap);
        put32(f, 0, kSaveMagic);
        put32(f, 4, version);
        put32(f, 0x10, uint32_t(f.size()));
        std::FILE* o = std::fopen(path.c_str(), "wb");
        std::fwrite(f.data(), 1, f.size(), o);
        std::fclose(o);
        _exit(0);
    }
    int st = 0;
    waitpid(pid, &st, 0);
    if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
        std::abort();
    }
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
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

// Made-up tables: 100 is an editable 2x1x1 bed, 200 a fixed 1x1x1 object,
// 300 an interior floor; building type 5 is a house (item 777, floor 300).
struct FakeStage final : StageFacts {
    MapPartInfo part(uint16_t v) const override
    {
        if (v == 100) {
            return { 100, 1510, 2, 1, 1, true };
        }
        if (v == 101) {
            return { 100, 1511, 1, 1, 2, true };
        }
        if (v == 200 || v == 300) {
            return { v, 0, 1, 1, 1, false };
        }
        return {};
    }
    MapBuildingInfo building(uint8_t t) const override
    {
        return t == 5 ? MapBuildingInfo{ 777, 300, 0 } : MapBuildingInfo{};
    }
};

static constexpr size_t P = StageSave::kPartPool;

static void part(std::vector<uint8_t>& r, int i, uint32_t link, uint16_t var, int chunk, int lx, int y, int lz,
                 int dir, int handle)
{
    put32(r, P + i * 16, link);
    put32(r, P + i * 16 + 4, var | uint32_t(lx) << 13 | uint32_t(y) << 18 | uint32_t(lz) << 25 | uint32_t(dir) << 30);
    put32(r, P + i * 16 + 8, uint32_t(handle) << 4);
    put32(r, StageSave::kPoints + handle * 4, uint32_t(i) << 12 | uint32_t(chunk));
}

static void set_cell(std::vector<uint8_t>& r, int slot, int lx, int y, int lz, uint32_t v)
{
    size_t at = StageSave::kGrid + (size_t(slot) * StageSave::kChunkCells + (size_t(y) << 10 | lz << 5 | lx)) * 3;
    r[at] = uint8_t(v);
    r[at + 1] = uint8_t(v >> 8);
    r[at + 2] = uint8_t(v >> 16);
}

static void chunk_map(std::vector<uint8_t>& r, std::initializer_list<int> chunks)
{
    std::memset(r.data() + StageSave::kChunkMap, 0xFF, 0x2000);
    int s = 0;
    for (int c : chunks) {
        put16(r, StageSave::kChunkMap + c * 2, uint16_t(s++));
    }
    put32(r, StageSave::kChunkCount, uint32_t(s));
}

// PokoHex StageSaveTests.PreserveStaleLinksAndValidatePoints
static void test_pokohex_case(const std::string& dir)
{
    NoStageFacts none;
    auto setup = [](std::vector<uint8_t>& r) {
        chunk_map(r, { 0 });
        put32(r, StageSave::kPartCount, 2);
        put32(r, 0x587723, 1);
        put32(r, 0x587727, 1498);
        put32(r, 0x587733, 5);
        put32(r, 0x587737, 1498);
        put32(r, 0x58773B, 1 << 4);
        put32(r, 0x1207727, 1 << 12);
    };
    auto file = make_stage(dir + "/s1.bin", setup);
    {
        StageSave s = StageSave::open(file.data(), file.size(), none);
        CHECK(s.parts().size() == 2);
        CHECK(s.parts()[0].link() == 1 && s.parts()[1].link() == 5);
        CHECK(!s.edited() && s.write() == file);
    }
    auto bad = make_stage(dir + "/s2.bin", [&](std::vector<uint8_t>& r) {
        setup(r);
        put32(r, 0x1207727, 0);
    });
    CHECK(throws([&] { StageSave::open(bad.data(), bad.size(), none); }));
    bad = make_stage(dir + "/s2.bin", [&](std::vector<uint8_t>& r) {
        setup(r);
        put32(r, 0x1207727, (1 << 12) | 1);
    });
    CHECK(throws([&] { StageSave::open(bad.data(), bad.size(), none); }));
    bad = make_stage(dir + "/s2.bin", setup, 0x0300018C);
    CHECK(throws([&] { StageSave::open(bad.data(), bad.size(), none); }));
    bad = make_stage(dir + "/s2.bin", [&](std::vector<uint8_t>& r) {
        setup(r);
        put16(r, StageSave::kChunkMap + 2, 0); // two chunks on slot 0
        put32(r, StageSave::kChunkCount, 2);
    });
    CHECK(throws([&] { StageSave::open(bad.data(), bad.size(), none); }));
}

static void test_moves(const std::string& dir)
{
    FakeStage facts;
    auto file = make_stage(dir + "/s3.bin", [](std::vector<uint8_t>& r) {
        chunk_map(r, { 0, 1, 3965 });
        put32(r, StageSave::kPartCount, 6);
        part(r, 0, 0xFFFFFFFF, 100, 0, 3, 5, 4, 0, 0); // bed at (3,5,4), 2 wide
        part(r, 1, 0, 100, 0, 10, 5, 10, 0, 1);         // bed at (10,5,10)
        part(r, 2, 0xFFFFFFFF, 200, 1, 0, 5, 0, 0, 2);  // fixed object at (32,5,0)
        part(r, 3, 0xFFFFFFFF, 300, 3965, 0, 4, 0, 0, 3);
        part(r, 4, 0xFFFFFFFF, 0, 0, 0, 0, 0, 0, 4);    // an empty pool entry
        part(r, 5, 1, 100, 0, 20, 5, 20, 0, 5);         // bed with saved state
        for (int x : { 3, 4 }) {
            set_cell(r, 0, x, 5, 4, 0x7FF);
        }
        for (int x : { 10, 11 }) {
            set_cell(r, 0, x, 5, 10, 0x7FF);
        }
        for (int x : { 20, 21 }) {
            set_cell(r, 0, x, 5, 20, 0x7FF);
        }
        set_cell(r, 0, 25, 5, 4, 0x123); // something in the way, no part
        // House 1: built (row[8] = 3), type 5.
        r[StageSave::kBuildings + 1 * 18 + 7] = 5;
        r[StageSave::kBuildings + 1 * 18 + 8] = 3;
        r[StageSave::kBuildings + 1 * 18 + 10] = 0xFF;
        // Bed 5's position (20,5,20) as saved state elsewhere.
        const uint8_t pos[6] = { 20, 0, 5, 0, 20, 0 };
        std::memcpy(r.data() + 0x100, pos, 6);
    });
    StageSave s = StageSave::open(file.data(), file.size(), facts);
    CHECK(s.parts().size() == 5 && s.chunks() == (std::vector<int>{ 0, 1, 3965 }));
    const MapPart p0 = s.parts()[0];
    const MapPart p1 = s.parts()[1];
    const MapPart p2 = s.parts()[2];
    const MapPart p3 = s.parts()[3];
    const MapPart p5 = s.parts()[4];
    CHECK(p0.x() == 3 && p0.y() == 5 && p0.z() == 4 && (p0.bounds() == MapBounds{ 3, 5, 4, 2, 1, 1 }));
    CHECK(p2.x() == 32 && p3.z() == 61 * 32);

    // Interiors
    CHECK(s.interiors().size() == 1);
    CHECK(s.interiors()[0].item == 777 && s.interiors()[0].chunk == 3965 && s.interiors()[0].floor == 4);
    CHECK(s.interior_of(p3) && !s.interior_of(p0) && !s.can_edit(p3) && s.can_edit(p0) && !s.can_edit(p2));

    // Refusals: each leaves the map unchanged.
    CHECK(s.edit_error(p0, 100, 10, 5, 10, 0).find("overlaps") != std::string::npos);
    CHECK(s.edit_error(p2, 200, 40, 5, 4, 0).find("view-only") != std::string::npos);
    CHECK(s.edit_error(p0, 100, 100, 5, 4, 0).find("unallocated") != std::string::npos);
    CHECK(s.edit_error(p0, 100, 5000, 5, 4, 0).find("outside") != std::string::npos);
    CHECK(s.edit_error(p0, 100, 1952, 5, 1952, 0).find("Interior") != std::string::npos);
    CHECK(s.edit_error(p0, 100, 25, 5, 4, 0).find("occupied") != std::string::npos);
    CHECK(s.edit_error(p5, 100, 25, 5, 25, 0).find("saved state") != std::string::npos);
    CHECK(s.edit_error(p0, 200, 40, 5, 4, 0).find("view-only") != std::string::npos);
    CHECK(s.edit_error(p0, 100, 40, 5, 4, 4).find("direction") != std::string::npos);
    CHECK(throws([&] { s.set_part(p0, 100, 10, 5, 10, 0); }));
    CHECK(!s.edited());

    // Within its chunk, a turn: only cells and the location word change.
    CHECK(s.edit_error(p0, 101, 3, 5, 5, 0).empty());
    s.set_part(p0, 101, 3, 5, 5, 0);
    CHECK(s.cell(3, 5, 4) == 0x7FF && s.cell(3, 5, 5) == 0x7FF && s.cell(4, 5, 4) == 0);
    CHECK(p0.variation() == 101 && p0.chunk() == 0);
    s.undo();
    CHECK(!s.edited() && s.write() == file);

    // To another chunk: point and both chains follow.
    s.set_part(p0, 100, 40, 5, 4, 0);
    CHECK(s.edited());
    CHECK(s.cell(3, 5, 4) == 0 && s.cell(4, 5, 4) == 0 && s.cell(40, 5, 4) == 0x7FF && s.cell(41, 5, 4) == 0x7FF);
    CHECK(p0.chunk() == 1 && p0.x() == 40 && p0.z() == 4);
    CHECK(get32(s.data(), StageSave::kPoints) == 1);
    CHECK(p1.link() == 0xFFFFFFFF && p0.link() == 0xFFFFFFFF && p2.link() == 0);
    CHECK(s.can_undo() && !s.can_redo());
    s.undo();
    CHECK(!s.edited() && p0.x() == 3 && p1.link() == 0 && p2.link() == 0xFFFFFFFF);
    CHECK(s.write() == file);
    s.redo();
    CHECK(s.edited() && p0.x() == 40);
    auto out = s.write();
    StageSave r = StageSave::open(out.data(), out.size(), facts);
    CHECK(r.parts()[0].x() == 40 && r.parts()[0].chunk() == 1 && r.cell(41, 5, 4) == 0x7FF);
    CHECK(r.parts()[2].link() == 0 && !r.edited());
    // A move made from a part of another stage is refused.
    CHECK(r.edit_error(p1, 100, 12, 5, 12, 0).find("Select") != std::string::npos);
}

static long peak_kib()
{
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    return ru.ru_maxrss;
}

// What the console does: open one stage, move one bed, write the copy.
static void memory_only(const std::string& dir)
{
    FakeStage facts;
    long before = peak_kib();
    std::vector<uint8_t> out;
    {
        std::vector<uint8_t> file = make_stage(dir + "/m.bin", [](std::vector<uint8_t>& r) {
            chunk_map(r, { 0, 1 });
            put32(r, StageSave::kPartCount, 1);
            part(r, 0, 0xFFFFFFFF, 100, 0, 3, 5, 4, 0, 0);
            for (int x : { 3, 4 }) {
                set_cell(r, 0, x, 5, 4, 0x7FF);
            }
            // Fill the grid and pool with data that compresses like a real map.
            for (size_t i = StageSave::kGrid + 0x100000; i < StageSave::kDataSize; i += 7) {
                r[i] = uint8_t(i * 2654435761u >> 24);
            }
        });
        StageSave s = StageSave::open(file.data(), file.size(), facts);
        s.set_part(s.parts()[0], 100, 40, 5, 4, 0);
        out = s.write();
        std::printf("file %zu bytes, written copy %zu bytes\n", file.size(), out.size());
    }
    std::printf("memory: peak RSS %ld KiB at start, %ld KiB after open + move + write\n", before, peak_kib());
}

int main(int argc, char** argv)
{
    std::string dir = argc > 1 ? argv[1] : ".";
    if (argc > 2 && std::string(argv[2]) == "memory") {
        memory_only(dir);
        return 0;
    }
    test_pokohex_case(dir);
    test_moves(dir);
    std::printf("peak RSS %ld KiB (open, edit, write and reopen a %zu-byte stage)\n", peak_kib(),
                size_t(StageSave::kDataSize));
    if (failures) {
        std::printf("STAGE_FAIL %d\n", failures);
        return 1;
    }
    std::printf("STAGE_PASS\n");
    return 0;
}
