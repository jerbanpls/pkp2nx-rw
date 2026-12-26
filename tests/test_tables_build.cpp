// Host test of the PokoHexNX table builder (src/save_editor/tables_build.*),
// with made-up LINKDATA archives written by this test only: no game file is
// read and no game text is used. argv[1]: a scratch folder.
#include "tables_build.hpp"

#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <set>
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

using Bytes = std::vector<uint8_t>;

static void p16(Bytes& v, size_t at, uint16_t x)
{
    v[at] = uint8_t(x);
    v[at + 1] = uint8_t(x >> 8);
}
static void p32(Bytes& v, size_t at, uint32_t x)
{
    p16(v, at, uint16_t(x));
    p16(v, at + 2, uint16_t(x >> 16));
}
static void p64(Bytes& v, size_t at, uint64_t x)
{
    p32(v, at, uint32_t(x));
    p32(v, at + 4, uint32_t(x >> 32));
}

static Bytes param(int count, int version, int stride, int padding = 0)
{
    Bytes t(64 + size_t(count) * stride + padding, 0);
    p32(t, 0, uint32_t(count));
    p32(t, 4, uint32_t(version));
    return t;
}

// A text table; rows given by index, the rest empty strings.
static Bytes text(int count, int stride, const std::map<int, std::string>& rows)
{
    Bytes t(64 + size_t(count) * stride, 0);
    p32(t, 0, uint32_t(count));
    p32(t, 4, 2);
    for (int i = 0; i < count; i++) {
        auto it = rows.find(i);
        std::string s = it == rows.end() ? "" : it->second;
        size_t field = 64 + size_t(i) * stride;
        p32(t, field, uint32_t(t.size() - field));
        t.insert(t.end(), s.begin(), s.end());
        t.push_back(0);
    }
    return t;
}

// The blocked zlib form: odd blocks stored raw, even ones compressed.
static Bytes blocked(const Bytes& raw, uint32_t block)
{
    uint32_t count = uint32_t((raw.size() + block - 1) / block);
    Bytes o(12 + count * 4, 0);
    p32(o, 0, block);
    p32(o, 4, count);
    p32(o, 8, uint32_t(raw.size()));
    o.resize((o.size() + 127) & ~size_t(127), 0);
    for (uint32_t i = 0; i < count; i++) {
        size_t at = size_t(i) * block, n = std::min<size_t>(block, raw.size() - at);
        Bytes slot;
        if (i % 2) {
            slot.assign(raw.begin() + at, raw.begin() + at + n);
        } else {
            uLongf cap = compressBound(n);
            Bytes z(cap);
            compress2(z.data(), &cap, raw.data() + at, n, 6);
            z.resize(cap); // ends with the big-endian Adler-32
            slot.resize(4);
            p32(slot, 0, uint32_t(z.size()));
            slot.insert(slot.end(), z.begin(), z.end());
        }
        p32(o, 12 + i * 4, uint32_t(slot.size()));
        o.insert(o.end(), slot.begin(), slot.end());
        o.resize((o.size() + 127) & ~size_t(127), 0);
    }
    return o;
}

static void write_archive(const std::string& dir, int count, const std::map<int, Bytes>& entries,
                          const std::set<int>& compressed = {})
{
    mkdir(dir.c_str(), 0755);
    Bytes idx(size_t(count) * 32, 0), data;
    for (const auto& [i, raw] : entries) {
        bool z = compressed.count(i) != 0;
        Bytes stored = z ? blocked(raw, 0x10000) : raw;
        p64(idx, i * 32, data.size());
        p64(idx, i * 32 + 8, raw.size());
        p64(idx, i * 32 + 16, stored.size());
        p64(idx, i * 32 + 24, z ? 1 : 0);
        data.insert(data.end(), stored.begin(), stored.end());
    }
    std::FILE* f = std::fopen((dir + "/LI_C0_R.IDX").c_str(), "wb");
    std::fwrite(idx.data(), 1, idx.size(), f);
    std::fclose(f);
    f = std::fopen((dir + "/LD_C0_R.BIN").c_str(), "wb");
    std::fwrite(data.data(), 1, data.size(), f);
    std::fclose(f);
}

static bool throws(const std::function<void()>& fn, const char* needle = nullptr)
{
    try {
        fn();
    } catch (const SaveError& e) {
        return !needle || std::strstr(e.what(), needle);
    }
    return false;
}

// A full 12298-entry archive with a few rows of each table filled in.
static std::map<int, Bytes> full_archive()
{
    std::map<int, Bytes> e;
    Bytes items = param(4600, 3, 68);
    // Item 10: name row 5, paint path 2 through variation 7 -> part 9.
    p16(items, 64 + 10 * 68 + 34, 5);
    p32(items, 64 + 10 * 68 + 12, 7);
    items[64 + 10 * 68 + 0x3A] = 2;
    // Item 11: name row 6, paint path 1 through block 3 -> part 9.
    p16(items, 64 + 11 * 68 + 34, 6);
    p32(items, 64 + 11 * 68 + 12, 3);
    items[64 + 11 * 68 + 0x3A] = 1;
    p16(items, 64 + 12 * 68 + 34, 3001); // out of range: no name
    e[983] = items;
    e[4453 + 192 + 1] = text(3001, 32, { { 5, "Test Bed" }, { 6, "Caf\xC3\xA9 Toy" } });
    e[4453 + 192] = text(3001, 32, { { 5, "Bed jp" } });
    Bytes blocks = param(2048, 3, 16);
    p16(blocks, 64 + 3 * 16 + 8, 9);
    e[34] = blocks;
    Bytes parts = param(4096, 0, 80);
    p16(parts, 64 + 9 * 80 + 6, 10); // part 9 is item 10
    parts[64 + 9 * 80 + 0x41] = 3;   // two colours
    parts[64 + 9 * 80 + 0x4D] = 8;   // patterns
    parts[64 + 9 * 80 + 0x26] = 1;   // rectangular placement
    e[40] = parts;
    Bytes vars = param(4096, 3, 16);
    p16(vars, 64 + 7 * 16 + 4, 9); // variation 7 -> part 9, model 2
    p16(vars, 64 + 7 * 16, 2);
    e[41] = vars;
    Bytes sizes(1088, 0);
    p32(sizes, 0, 255);
    sizes[64 + 4 * 4] = 2;
    sizes[64 + 4 * 4 + 1] = 1;
    sizes[64 + 4 * 4 + 2] = 3;
    e[42] = sizes;
    Bytes models = param(4096, 0, 100);
    models[64 + 2 * 100 + 0x5B] = 4; // shape 4: 2x1x3
    models[64 + 2 * 100 + 0x5F] = 2;
    e[44] = models;
    Bytes b = param(128, 0, 92);
    p16(b, 64 + 5 * 92 + 0x32, 7);
    p16(b, 64 + 5 * 92 + 0x14, 300);
    p16(b, 64 + 5 * 92 + 0x12, 301);
    e[51] = b;
    Bytes dex = param(1024, 3, 104);
    p16(dex, 64 + 20 * 104 + 24, 20);
    p16(dex, 64 + 20 * 104 + 40, 3); // row 20 is dex slot 3
    e[1066] = dex;
    Bytes rec = param(1500, 0, 44);
    p16(rec, 64 + 4 * 44 + 18, 11);
    e[493] = rec;
    Bytes cook = param(101, 0, 20, 4);
    p16(cook, 64 + 2 * 20, 10);
    e[490] = cook;
    e[4933 + 1] = text(1024, 8, { { 20, "<m:Name>mon" } });
    e[4537 + 1] = text(501, 12, { { 1, "Grass <x:y> Patch" } });
    e[4942 + 1] = text(61, 8, { { 1, "Skill one" } });
    e[2332 + 1] = text(128, 8, { { 2, "Wave" } });
    e[5059 + 1] = text(101, 8, { { 12, "Op twelve" } });
    e[4870 + 1] = text(64, 8, { { 0, "Frame" } });
    e[4141 + 1] = text(16, 8, { { 15, "Filter" } });
    e[2260 + 1] = text(1024, 8, { { 1, "<n:Name>mon" } });
    e[5086 + 1] = text(32, 8, { { 2, "Test <b:Beach>" } });
    for (int base : { 4933, 4537, 4942, 2332, 5059, 4870, 4141, 2260, 5086 }) {
        e[base] = e[base + 1];
    }
    return e;
}

static long peak_kib()
{
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    return ru.ru_maxrss;
}

int main(int argc, char** argv)
{
    std::string dir = argc > 1 ? argv[1] : ".";

    // 1. A full archive, items compressed in blocks.
    std::string full = dir + "/full";
    auto entries = full_archive();
    write_archive(full, 12298, entries, { 983, 40 });
    {
        FolderSource src(full);
        GameTables t = build_tables(src, "en");
        CHECK(t.entry_count == 12298 && t.items.size() == 4600);
        CHECK(t.items[10] == "Test Bed" && t.items[11] == "Caf\xC3\xA9 Toy" && t.items[12].empty() && t.items[0].empty());
        CHECK(t.item_paint.size() == 4600 && t.item_paint[10] == 6 && t.item_paint[11] == 6 && t.item_paint[1] == 0);
        const uint8_t* row = t.map_parts.data() + 7 * 8;
        CHECK(row[0] == 9 && row[2] == 10 && row[4] == 2 && row[5] == 1 && row[6] == 3 && row[7] == 1);
        CHECK(t.map_parts[8 * 8] == 0);
        const uint8_t* bld = t.map_buildings.data() + 5 * 6;
        CHECK(bld[0] == 10 && (bld[2] | bld[3] << 8) == 300 && (bld[4] | bld[5] << 8) == 301);
        CHECK(t.dex_rows[3] == 20 && t.dex_rows[4] == 0xFFFF && t.dex[3] == "mmon" && t.dex[4].empty());
        CHECK(t.recipes.size() == 1500 && t.recipes[4] == 11 && t.cooking.size() == 101 && t.cooking[2] == 10);
        CHECK(t.habitats.size() == 501 && t.habitats[1] == "Grass x Patch");
        CHECK(t.skills.size() == 64 && t.skills[1] == "Skill one" && t.skills[63].empty());
        CHECK(t.reactions[2] == "Wave" && t.photo_ops.size() == 128 && t.photo_ops[12] == "Op twelve");
        CHECK(t.frames[0] == "Frame" && t.filters[15] == "Filter");
        CHECK(t.villagers[5] == "nmon" && t.villagers[1].empty()); // the table's row 1
        CHECK(t.areas.size() == 32 && t.areas[2] == "Test b" && t.areas[1].empty());
        CHECK(t.item_kinds.size() == 4600 && t.item_kinds[10] == 2 && t.item_kinds[11] == 1 && t.item_kinds[12] == 0);
        auto pack = encode_pack(t);
        CHECK(pack.size() > 16 && std::memcmp(pack.data(), "PKHXTBL1", 8) == 0);
        // Another language reads its own name table.
        CHECK(throws([&] { build_tables(src, "fr"); }));
        CHECK(throws([&] { build_tables(src, "xx"); }, "language"));
    }

    // 2. Peak memory of a build, in a child process.
    {
        int fd[2];
        if (pipe(fd) != 0) {
            return 2;
        }
        pid_t pid = fork();
        if (pid == 0) {
            FolderSource src(full);
            GameTables t = build_tables(src, "en");
            long kib = peak_kib();
            if (write(fd[1], &kib, sizeof kib) != sizeof kib) {
                _exit(3);
            }
            _exit(0);
        }
        long kib = 0;
        CHECK(read(fd[0], &kib, sizeof kib) == sizeof kib);
        int st = 0;
        waitpid(pid, &st, 0);
        std::printf("peak RSS of a build: %ld KiB\n", kib);
        CHECK(kib > 0 && kib < 64 * 1024);
    }

    // 3. The older layout: item names only.
    {
        std::map<int, Bytes> e;
        Bytes items = param(4600, 2, 64);
        p16(items, 64 + 10 * 64 + 28, 5);
        e[853] = items;
        e[4453 + 1] = text(3001, 32, { { 5, "Old Bed" } });
        write_archive(dir + "/old", 11783, e);
        FolderSource src(dir + "/old");
        GameTables t = build_tables(src, "en");
        CHECK(t.items[10] == "Old Bed" && t.map_parts.empty() && t.skills.empty());
        CHECK(encode_pack(t).size() < encode_pack(build_tables(*std::make_unique<FolderSource>(full), "en")).size());
    }

    // 4. An unknown version: refused, its numbers not guessed.
    write_archive(dir + "/new", 13001, { { 983, param(4600, 3, 68) } });
    {
        FolderSource src(dir + "/new");
        CHECK(throws([&] { build_tables(src, "en"); }, "13001"));
    }

    // 5. Damage: a bad checksum, bad padding, an entry past the data, no files.
    {
        auto bad = entries;
        write_archive(dir + "/bad", 12298, bad, { 983 });
        std::string ld = dir + "/bad/LD_C0_R.BIN";
        // Where entry 983 starts in the data file.
        Bytes ix(32);
        std::FILE* f = std::fopen((dir + "/bad/LI_C0_R.IDX").c_str(), "rb");
        std::fseek(f, 983 * 32, SEEK_SET);
        std::fread(ix.data(), 1, 32, f);
        std::fclose(f);
        long base = long(ix[0] | ix[1] << 8 | ix[2] << 16 | ix[3] << 24);
        f = std::fopen(ld.c_str(), "r+b");
        std::fseek(f, base, SEEK_SET);
        // The first block's stream ends 4 bytes before its slot end: flip a checksum byte.
        Bytes head(64);
        std::fread(head.data(), 1, head.size(), f);
        uint32_t slot = head[12] | head[13] << 8 | head[14] << 16 | uint32_t(head[15]) << 24;
        size_t first = (12 + 5 * 4 + 127) & ~size_t(127);
        std::fseek(f, base + long(first + slot - 1), SEEK_SET);
        int c = std::fgetc(f);
        std::fseek(f, base + long(first + slot - 1), SEEK_SET);
        std::fputc(c ^ 0x40, f);
        std::fclose(f);
        FolderSource src(dir + "/bad");
        CHECK(throws([&] { build_tables(src, "en"); }));

        write_archive(dir + "/pad", 12298, entries, { 983 });
        f = std::fopen((dir + "/pad/LD_C0_R.BIN").c_str(), "r+b");
        std::fseek(f, base + long(first - 1), SEEK_SET); // last byte of the block table padding
        std::fputc(1, f);
        std::fclose(f);
        FolderSource pad(dir + "/pad");
        CHECK(throws([&] { build_tables(pad, "en"); }, "block table"));

        write_archive(dir + "/short", 12298, entries);
        truncate((dir + "/short/LD_C0_R.BIN").c_str(), 100);
        FolderSource sh(dir + "/short");
        CHECK(throws([&] { build_tables(sh, "en"); }, "entry is invalid"));

        FolderSource none(dir + "/missing");
        CHECK(throws([&] { build_tables(none, "en"); }, "not found"));
    }

    // 6. The 3.0.0 layout (12897 entries): 6000 items of 56 bytes, 4000 names,
    // map part rows of 84 bytes; names and paint on, map moves off.
    {
        std::map<int, Bytes> e;
        Bytes items = param(6000, 3, 56);
        p16(items, 64 + 4782 * 56 + 34, 3999);
        p16(items, 64 + 8 * 56 + 34, 2);
        p32(items, 64 + 8 * 56 + 12, 7); // item 8: variation 7 -> part 9
        items[64 + 8 * 56 + 0x2E] = 2;
        p32(items, 64 + 4782 * 56 + 12, 3); // the last one: block 3 -> part 10
        items[64 + 4782 * 56 + 0x2E] = 1;
        e[1097] = items;
        Bytes blocks = param(2048, 3, 16);
        p16(blocks, 64 + 3 * 16 + 8, 10);
        e[38] = blocks;
        e[4914 + 1] = text(4000, 32, { { 2, "tomato" }, { 3999, "Last" } });
        Bytes parts = param(4096, 0, 84);
        p16(parts, 64 + 9 * 84 + 6, 4782);
        parts[64 + 9 * 84 + 0x46] = 4; // three colours
        parts[64 + 9 * 84 + 0x52] = 8; // patterns
        parts[64 + 10 * 84 + 0x46] = 2; // one colour, no patterns
        e[44] = parts;
        Bytes vars = param(4096, 3, 16);
        p16(vars, 64 + 7 * 16 + 4, 9);
        e[45] = vars;
        Bytes sizes(1088, 0);
        p32(sizes, 0, 255);
        sizes[64] = 2;
        sizes[65] = 1;
        sizes[66] = 1;
        e[46] = sizes;
        e[48] = param(4096, 0, 100);
        Bytes b = param(128, 0, 92);
        p16(b, 64 + 0x32, 7);
        e[55] = b;
        e[1186] = param(1024, 3, 104);
        Bytes rec = param(1500, 0, 44);
        p16(rec, 64 + 44 + 18, 4782); // past 4600: fine on 3.0.0
        e[551] = rec;
        e[548] = param(101, 0, 20, 4);
        e[5211 + 1] = text(1024, 8, {});
        e[4797 + 1] = text(501, 12, {});
        e[5220 + 1] = text(61, 8, { { 3, "Move three" } });
        e[2538 + 1] = text(254, 8, { { 130, "Late" } });
        e[5337 + 1] = text(101, 8, {});
        e[5148 + 1] = text(64, 8, {});
        e[4356 + 1] = text(16, 8, {});
        e[2439 + 1] = text(1024, 8, {});
        e[5364 + 1] = text(32, 8, { { 12, "Town" } });
        write_archive(dir + "/v300", 12897, e, { 1097 });
        FolderSource src(dir + "/v300");
        GameTables t = build_tables(src, "en");
        CHECK(t.items.size() == 6000 && t.items[8] == "tomato" && t.items[4782] == "Last");
        CHECK(t.item_paint.size() == 6000 && t.item_paint[8] == 7 && t.item_paint[4782] == 1);
        CHECK(t.reactions.size() == 254 && t.reactions[130] == "Late");
        CHECK(t.item_paint[9] == 0 && t.skills[3] == "Move three" && t.recipes[1] == 4782);
        const uint8_t* row = t.map_parts.data() + 7 * 8;
        CHECK(row[0] == 9 && (row[2] | row[3] << 8) == 4782 && row[4] == 0 && row[7] == 0); // not movable
        CHECK(t.map_buildings[0] == (4782 & 0xFF));
        CHECK(archive_layout(12897) && archive_layout(12897)->paint && !archive_layout(12897)->map_moves);
    }

    // 7. The same archive as a packed RomFS (index + two data parts), read
    // across the part boundary, gives the same tables.
    {
        Bytes idx, ld;
        auto slurp = [](const std::string& p) {
            Bytes v;
            std::FILE* f = std::fopen(p.c_str(), "rb");
            int c;
            while ((c = std::fgetc(f)) != EOF) {
                v.push_back(uint8_t(c));
            }
            std::fclose(f);
            return v;
        };
        idx = slurp(full + "/LI_C0_R.IDX");
        ld = slurp(full + "/LD_C0_R.BIN");
        Bytes data = Bytes(37, 0xEE); // another file first
        size_t idx_at = data.size();
        data.insert(data.end(), idx.begin(), idx.end());
        size_t ld_at = data.size();
        data.insert(data.end(), ld.begin(), ld.end());
        size_t cut = ld_at + ld.size() / 2 + 13;
        std::string game = dir + "/game";
        std::string pack = game + "/updates/300/romfs.o2n-pack";
        mkdir(game.c_str(), 0755);
        mkdir((game + "/updates").c_str(), 0755);
        mkdir((game + "/updates/300").c_str(), 0755);
        mkdir((game + "/updates/300/exefs").c_str(), 0755);
        for (const char* f : { "/updates/300/exefs/main", "/updates/300/exefs/main.npdm", "/updates/300/exefs/rtld" }) {
            std::FILE* m = std::fopen((game + f).c_str(), "wb");
            std::fclose(m);
        }
        mkdir(pack.c_str(), 0755);
        auto put = [](const std::string& p, const uint8_t* d, size_t n) {
            std::FILE* f = std::fopen(p.c_str(), "wb");
            std::fwrite(d, 1, n, f);
            std::fclose(f);
        };
        put(pack + "/0", data.data(), cut);
        put(pack + "/1", data.data() + cut, data.size() - cut);
        Bytes ix(0x18 + 16, 0);
        std::memcpy(ix.data(), "O2NRPAK1", 8);
        p32(ix, 8, 3);
        p32(ix, 12, 2);
        p64(ix, 16, data.size());
        p64(ix, 24, cut);
        p64(ix, 32, data.size() - cut);
        auto entry = [&](uint64_t off, uint64_t size, const std::string& path) {
            ix.resize((ix.size() + 7) & ~size_t(7), 0);
            size_t at = ix.size();
            ix.resize(at + 20, 0);
            p64(ix, at, off);
            p64(ix, at + 8, size);
            p16(ix, at + 18, uint16_t(path.size()));
            ix.insert(ix.end(), path.begin(), path.end());
        };
        entry(0, 37, "other.bin");
        entry(idx_at, idx.size(), "LI_C0_R.IDX");
        entry(ld_at, ld.size(), "LD_C0_R.BIN");
        put(pack + "/index", ix.data(), ix.size());

        auto src = open_romfs(game + "/updates/300/romfs");
        GameTables a = build_tables(*src, "en");
        FolderSource loose(full);
        GameTables b = build_tables(loose, "en");
        CHECK(a.items == b.items && a.map_parts == b.map_parts && a.reactions == b.reactions);

        // 8. The cached pack: built once, kept while the game files stay,
        // rebuilt when they change; a stale temporary file is replaced.
        for (const char* g : { "/game", "/game2" }) { // from an earlier run
            std::remove((dir + g + "/pokohex/pokohex.pack").c_str());
            std::remove((dir + g + "/pokohex/pokohex.pack.tmp").c_str());
        }
        bool rebuilt = false;
        std::string path;
        try {
            path = ensure_pack(game, "en", &rebuilt);
        } catch (const SaveError& e) {
            std::fprintf(stderr, "ensure_pack: %s\n", e.what());
            return 1;
        }
        CHECK(rebuilt && path == game + "/pokohex/pokohex.pack");
        Bytes p1 = slurp(path);
        CHECK(std::memcmp(p1.data(), "PKHXTBL1", 8) == 0 && pack_key(p1).find("; en") != std::string::npos);
        CHECK(ensure_pack(game, "en", &rebuilt) == path && !rebuilt); // kept
        CHECK(ensure_pack(game, "jp", &rebuilt) == path && rebuilt);   // another language
        CHECK(ensure_pack(game, "en", &rebuilt) == path && rebuilt);
        // Bytes outside LINKDATA change: kept.
        Bytes other = data;
        other[0] = 0xEF;
        put(pack + "/0", other.data(), cut);
        CHECK(ensure_pack(game, "en", &rebuilt) == path && !rebuilt);
        // A loose RomFS whose files are rewritten (same tables, new file
        // sizes: a new game update): rebuilt; a leftover temporary file is
        // replaced.
        std::string loose_game = dir + "/game2";
        mkdir(loose_game.c_str(), 0755);
        mkdir((loose_game + "/exefs").c_str(), 0755);
        for (const char* f : { "/exefs/main", "/exefs/main.npdm", "/exefs/rtld" }) {
            std::FILE* m = std::fopen((loose_game + f).c_str(), "wb");
            std::fclose(m);
        }
        write_archive(loose_game + "/romfs", 12298, entries);
        CHECK(!ensure_pack(loose_game, "en", &rebuilt).empty() && rebuilt);
        CHECK(!ensure_pack(loose_game, "en", &rebuilt).empty() && !rebuilt);
        write_archive(loose_game + "/romfs", 12298, entries, { 983 });
        put(loose_game + "/pokohex/pokohex.pack.tmp", data.data(), 10);
        CHECK(!ensure_pack(loose_game, "en", &rebuilt).empty() && rebuilt);
        CHECK(slurp(loose_game + "/pokohex/pokohex.pack").size() == p1.size());
        struct stat st;
        CHECK(stat((loose_game + "/pokohex/pokohex.pack.tmp").c_str(), &st) != 0);
        CHECK(throws([&] { ensure_pack(dir + "/nothing", "en"); }, "not on the SD card"));
    }

    if (failures) {
        std::printf("TABLES_BUILD_FAIL %d\n", failures);
        return 1;
    }
    std::printf("TABLES_BUILD_PASS\n");
    return 0;
}
