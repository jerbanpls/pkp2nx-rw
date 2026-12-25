// Host test of the PokoHexNX backup writer (src/save_editor/jksv_zip.*), with
// synthetic JKSV-like archives only. argv[1]: a scratch folder.
#include "jksv_zip.hpp"

#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <random>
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

static void p16(std::vector<uint8_t>& v, uint16_t x)
{
    v.push_back(uint8_t(x));
    v.push_back(uint8_t(x >> 8));
}
static void p32(std::vector<uint8_t>& v, uint32_t x)
{
    p16(v, uint16_t(x));
    p16(v, uint16_t(x >> 16));
}

struct Item {
    std::string name;
    std::vector<uint8_t> data;
    bool deflate;
};

static std::vector<uint8_t> raw_deflate(const std::vector<uint8_t>& in)
{
    z_stream zs{};
    deflateInit2(&zs, 6, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY);
    std::vector<uint8_t> out(deflateBound(&zs, uLong(in.size())));
    zs.next_in = const_cast<Bytef*>(in.data());
    zs.avail_in = uInt(in.size());
    zs.next_out = out.data();
    zs.avail_out = uInt(out.size());
    deflate(&zs, Z_FINISH);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return out;
}

// A ZIP as minizip (JKSV) writes one, with a data descriptor flag and a local
// extra field, so the copy's rebuilt headers are exercised.
static void write_zip(const std::string& path, const std::vector<Item>& items)
{
    std::FILE* f = std::fopen(path.c_str(), "wb");
    std::vector<uint8_t> cd;
    uint32_t at = 0;
    for (const Item& it : items) {
        std::vector<uint8_t> packed = it.deflate ? raw_deflate(it.data) : it.data;
        uint32_t crc = uint32_t(crc32(0L, it.data.data(), uInt(it.data.size())));
        std::vector<uint8_t> h;
        p32(h, 0x04034b50);
        p16(h, 20);
        p16(h, 0);
        p16(h, it.deflate ? 8 : 0);
        p16(h, 0x6000);
        p16(h, 0x5992);
        p32(h, crc);
        p32(h, uint32_t(packed.size()));
        p32(h, uint32_t(it.data.size()));
        p16(h, uint16_t(it.name.size()));
        p16(h, 4);
        h.insert(h.end(), it.name.begin(), it.name.end());
        p32(h, 0xCAFE0002); // an extra field the copy drops
        std::fwrite(h.data(), 1, h.size(), f);
        std::fwrite(packed.data(), 1, packed.size(), f);
        p32(cd, 0x02014b50);
        p16(cd, 0x031e);
        p16(cd, 20);
        p16(cd, 0);
        p16(cd, it.deflate ? 8 : 0);
        p16(cd, 0x6000);
        p16(cd, 0x5992);
        p32(cd, crc);
        p32(cd, uint32_t(packed.size()));
        p32(cd, uint32_t(it.data.size()));
        p16(cd, uint16_t(it.name.size()));
        p16(cd, 0);
        p16(cd, 0);
        p16(cd, 0);
        p16(cd, 0);
        p32(cd, 0x81a40000);
        p32(cd, at);
        cd.insert(cd.end(), it.name.begin(), it.name.end());
        at += uint32_t(h.size() + packed.size());
    }
    std::fwrite(cd.data(), 1, cd.size(), f);
    std::vector<uint8_t> e;
    p32(e, 0x06054b50);
    p16(e, 0);
    p16(e, 0);
    p16(e, uint16_t(items.size()));
    p16(e, uint16_t(items.size()));
    p32(e, uint32_t(cd.size()));
    p32(e, at);
    p16(e, 0);
    std::fwrite(e.data(), 1, e.size(), f);
    std::fclose(f);
}

static std::vector<uint8_t> slurp(const std::string& p)
{
    std::ifstream in(p, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}
static bool exists(const std::string& p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0;
}
static std::vector<uint8_t> pattern(size_t n, uint32_t seed)
{
    std::vector<uint8_t> v(n);
    std::mt19937 r(seed);
    for (size_t i = 0; i < n; i++) {
        v[i] = i % 5 ? uint8_t(i >> 7) : uint8_t(r());
    }
    return v;
}
// An independent reader: Python's zipfile must accept the copy and its CRCs.
static bool python_accepts(const std::string& p)
{
    std::string cmd = "python3 -I -c \"import sys,zipfile; z=zipfile.ZipFile(sys.argv[1]); "
                      "sys.exit(1 if z.testzip() else 0)\" '" + p + "'";
    return std::system(cmd.c_str()) == 0;
}
static long peak_kib()
{
    struct rusage ru;
    getrusage(RUSAGE_SELF, &ru);
    return ru.ru_maxrss;
}

struct Killed {}; // the console losing power: no clean-up code runs

// This process's open files whose name ends in .tmp (Linux).
static int open_copies()
{
    int n = 0;
    for (int fd = 0; fd < 1024; fd++) {
        char to[4096];
        const ssize_t len = readlink(("/proc/self/fd/" + std::to_string(fd)).c_str(), to, sizeof to);
        n += len > 4 && !std::memcmp(to + len - 4, ".tmp", 4);
    }
    return n;
}

int main(int argc, char** argv)
{
    std::string dir = argc > 1 ? argv[1] : ".";
    std::system(("rm -f '" + dir + "'/b*.zip* '" + dir + "'/big*.zip*").c_str());

    std::vector<Item> items = {
        { ".nx_save_meta.bin", pattern(0x100, 1), false },
        { "G00/CMNDAT.BIN", pattern(300000, 2), true },
        { "G00/STGDAT01.BIN", pattern(200000, 3), true },
        { "S00/SYDAT.BIN", pattern(5000, 4), false },
    };
    const std::string src = dir + "/b.zip";
    write_zip(src, items);
    const auto before = slurp(src);

    // 1. No edits: a new copy, same entries, same stored bytes. At the rename no
    // file may be open under the new copy's name: the console refuses it then.
    jksv_fault_hook = [](const char* p) {
        if (!std::strcmp(p, "before-rename")) CHECK(open_copies() == 0);
    };
    std::string c1 = write_edited_copy(src, {});
    jksv_fault_hook = nullptr;
    CHECK(c1 == dir + "/b-pokohexnx-1.zip");
    CHECK(python_accepts(c1));
    {
        ZipArchive a(src), b(c1);
        CHECK(a.entries().size() == b.entries().size());
        for (size_t i = 0; i < a.entries().size(); i++) {
            CHECK(a.entries()[i].name == b.entries()[i].name);
            CHECK(a.read(a.entries()[i], 1 << 20) == b.read(b.entries()[i], 1 << 20));
            std::vector<uint8_t> x, y;
            a.raw(a.entries()[i], [&](const uint8_t* d, size_t n) { x.insert(x.end(), d, d + n); });
            b.raw(b.entries()[i], [&](const uint8_t* d, size_t n) { y.insert(y.end(), d, d + n); });
            CHECK(x == y);
        }
    }

    // 2. One edit (and a name collision: -1 exists, so -2).
    auto edited = items[1].data;
    edited[777] ^= 0xFF;
    std::string c2 = write_edited_copy(src, { { "G00/CMNDAT.BIN", edited } });
    CHECK(c2 == dir + "/b-pokohexnx-2.zip");
    CHECK(python_accepts(c2));
    {
        ZipArchive b(c2);
        CHECK(b.read(*b.find("G00/CMNDAT.BIN"), 1 << 20) == edited);
        CHECK(b.read(*b.find("S00/SYDAT.BIN"), 1 << 20) == items[3].data);
        CHECK(b.read(*b.find("G00/STGDAT01.BIN"), 1 << 20) == items[2].data);
    }
    CHECK(slurp(src) == before);

    // 3. An entry the backup does not have, or an unsafe archive: refused, nothing made.
    bool refused = false;
    try {
        write_edited_copy(src, { { "G00/NOPE.BIN", edited } });
    } catch (const SaveError&) {
        refused = true;
    }
    CHECK(refused && !exists(dir + "/b-pokohexnx-3.zip") && !exists(dir + "/b-pokohexnx-3.zip.tmp"));
    for (const char* bad : { "../evil", "/abs", "a//b", "x\\y" }) {
        write_zip(dir + "/bad.zip", { { bad, pattern(10, 5), false } });
        refused = false;
        try {
            ZipArchive z(dir + "/bad.zip");
        } catch (const SaveError&) {
            refused = true;
        }
        CHECK(refused);
    }
    write_zip(dir + "/bad.zip", { { "a", pattern(10, 5), false }, { "a", pattern(10, 6), false } });
    refused = false;
    try {
        ZipArchive z(dir + "/bad.zip");
    } catch (const SaveError&) {
        refused = true;
    }
    CHECK(refused);

    // 4. A write error after the temporary file: it is removed, nothing named.
    jksv_fault_hook = [](const char* p) {
        if (!std::strcmp(p, "temp-written")) {
            throw SaveError("simulated SD card error");
        }
    };
    refused = false;
    try {
        write_edited_copy(src, { { "CMNDAT.BIN", edited } });
    } catch (const SaveError&) {
        refused = true;
    }
    CHECK(refused && !exists(dir + "/b-pokohexnx-3.zip") && !exists(dir + "/b-pokohexnx-3.zip.tmp"));

    // 5. Killed after the check, before the rename: the source is intact, no
    // copy has the final name; the next copy takes its place.
    jksv_fault_hook = [](const char* p) {
        if (!std::strcmp(p, "before-rename")) {
            throw Killed{};
        }
    };
    bool killed = false;
    try {
        write_edited_copy(src, { { "CMNDAT.BIN", edited } });
    } catch (const Killed&) {
        killed = true;
    }
    CHECK(killed && !exists(dir + "/b-pokohexnx-3.zip") && exists(dir + "/b-pokohexnx-3.zip.tmp"));
    jksv_fault_hook = nullptr;
    CHECK(write_edited_copy(src, { { "CMNDAT.BIN", edited } }) == dir + "/b-pokohexnx-3.zip");
    CHECK(python_accepts(dir + "/b-pokohexnx-3.zip") && !exists(dir + "/b-pokohexnx-3.zip.tmp"));
    CHECK(slurp(src) == before);

    // 6. An 80 MiB archive (a big stored entry) is copied without loading it.
    {
        // Made in a child process, so this process's peak stays low.
        pid_t pid = fork();
        if (pid == 0) {
            std::vector<Item> big = items;
            big[3].data = pattern(80u << 20, 9);
            write_zip(dir + "/big.zip", big);
            _exit(0);
        }
        int st = 0;
        waitpid(pid, &st, 0);
        CHECK(WIFEXITED(st) && WEXITSTATUS(st) == 0);
        long base = peak_kib();
        std::string c = write_edited_copy(dir + "/big.zip", { { "CMNDAT.BIN", edited } });
        long grew = peak_kib() - base;
        std::printf("peak growth %ld KiB copying an 80 MiB archive\n", grew);
        CHECK(grew < 24 * 1024);
        CHECK(python_accepts(c));
    }

    if (failures) {
        std::printf("JKSV_WRITER_FAIL %d\n", failures);
        return 1;
    }
    std::printf("JKSV_WRITER_PASS\n");
    return 0;
}
