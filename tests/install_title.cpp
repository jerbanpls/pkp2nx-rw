// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// src/settings/install.cpp on the made-up console of titles_desktop.c, with a title made here. Each
// install runs in a process of its own, so that a cut is one: what was only in memory is gone.
#include "install.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <random>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

extern "C" {
#include "o2n/codec.h"
#include "titles.h"
}

namespace fs = std::filesystem;
using namespace o2n::install;
using Bytes = std::vector<uint8_t>;

static unsigned fails;
#define CHECK(x)                                                                                    \
    do                                                                                              \
    {                                                                                               \
        if (!(x))                                                                                   \
        {                                                                                           \
            std::fprintf(stderr, "%d: %s [%s]\n", __LINE__, #x, scene.c_str());                     \
            ++fails;                                                                                \
        }                                                                                           \
    } while (0)

static std::string scene, card, titles;
constexpr uint64_t OURS = 0x0100000000abc000, OTHER = 0x0100000000def000;
constexpr int CUT = 77;

// ---- made-up titles ----

static Bytes noise(unsigned seed, size_t size)
{
    std::mt19937 dice(seed);
    Bytes bytes(size);
    for (uint8_t& b : bytes)
        b = static_cast<uint8_t>(dice());
    return bytes;
}

template <class Number> static void put(Bytes& to, Number number, size_t size = sizeof(Number))
{
    for (size_t i = 0; i < size; ++i)
        to.push_back(static_cast<uint8_t>(static_cast<uint64_t>(number) >> 8 * i));
}

static Bytes sha(const Bytes& of)
{
    Bytes digest(32);
    o2n_sha256(of.data(), of.size(), digest.data());
    return digest;
}

static std::string hex(const Bytes& of, size_t most)
{
    std::string text;
    char two[3];
    for (size_t i = 0; i < most; ++i)
    {
        std::snprintf(two, sizeof(two), "%02x", of[i]);
        text += two;
    }
    return text;
}

struct Made
{
    std::map<std::string, Bytes> files; // the contents, by the name in the NSP
    Bytes listing;                      // as the console lists it
    uint32_t version;
};

static void entry(Bytes& to, const Bytes& content, uint8_t type)
{
    const Bytes digest = sha(content);
    to.insert(to.end(), digest.begin(), digest.begin() + 16);
    put(to, content.size(), 6);
    put(to, type);
    put<uint8_t>(to, 0);
}

static Made make(unsigned seed, uint32_t version = 0, uint64_t id = OURS, unsigned controlSeed = 7,
                 uint8_t firstType = 1)
{
    const Bytes program = noise(seed, (1 << 20) + 5000 + seed), control = noise(controlSeed, 9000);
    Bytes cnmt;
    put(cnmt, id);
    put(cnmt, version);
    put<uint8_t>(cnmt, 0x80);
    put<uint8_t>(cnmt, 0);
    put<uint16_t>(cnmt, 16);
    put<uint16_t>(cnmt, 2);
    cnmt.resize(0x20);
    Bytes own;
    put<uint64_t>(own, id + 0x800);
    put<uint64_t>(own, 0);
    cnmt.insert(cnmt.end(), own.begin(), own.end());
    for (const auto& [content, type] : {std::pair{program, firstType}, {control, uint8_t(3)}})
    {
        const Bytes digest = sha(content);
        cnmt.insert(cnmt.end(), digest.begin(), digest.end());
        entry(cnmt, content, type);
    }
    cnmt.resize(cnmt.size() + 32);

    Made made{{}, {16, 0, 3, 0, 0, 0, 0, 0}, version};
    made.listing.insert(made.listing.end(), own.begin(), own.end());
    entry(made.listing, cnmt, 0);
    entry(made.listing, program, firstType);
    entry(made.listing, control, 3);
    made.files[hex(sha(program), 16) + ".nca"]   = program;
    made.files[hex(sha(control), 16) + ".nca"]   = control;
    made.files[hex(sha(cnmt), 16) + ".cnmt.nca"] = cnmt;
    return made;
}

static Bytes pack(const Made& made)
{
    Bytes nsp{'P', 'F', 'S', '0'}, data;
    std::string names;
    put<uint32_t>(nsp, made.files.size());
    for (const auto& file : made.files)
        names += file.first + '\0';
    names.resize((names.size() + 31) / 32 * 32);
    put<uint32_t>(nsp, names.size());
    put<uint32_t>(nsp, 0);
    uint32_t name = 0;
    for (const auto& [called, bytes] : made.files)
    {
        put<uint64_t>(nsp, data.size());
        put<uint64_t>(nsp, bytes.size());
        put<uint32_t>(nsp, name);
        put<uint32_t>(nsp, 0);
        name += called.size() + 1;
        data.insert(data.end(), bytes.begin(), bytes.end());
    }
    nsp.insert(nsp.end(), names.begin(), names.end());
    nsp.insert(nsp.end(), data.begin(), data.end());
    return nsp;
}

// ---- the card and the console ----

static void write(const fs::path& path, const Bytes& bytes)
{
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary)
        .write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

static void write(const fs::path& path, const std::string& text)
{
    write(path, Bytes(text.begin(), text.end()));
}

static const std::string NSP = "/install/Demo.nsp", RECEIPT = "/install/Demo.install.ini",
                         NOTE = "/install/unfinished.txt", RUNTIME = "/exefs/main",
                         ASIDE = "/updates/runtime-before-install-0";

static std::string receiptFor(const Bytes& nsp, uint64_t id = OURS)
{
    char line[40];
    std::snprintf(line, sizeof(line), "%016llx", static_cast<unsigned long long>(id));
    return "file = Demo.nsp\nsize = " + std::to_string(nsp.size()) + "\nsha256 = " + hex(sha(nsp), 32) +
           "\ntitle_id = " + line + "\nversion = PKP9.1\n";
}

static void copyToCard(const Bytes& nsp)
{
    write(card + NSP, nsp);
    write(card + RECEIPT, receiptFor(nsp));
}

// Puts a title on the console, as an installer would.
static void preinstall(const Made& made, int place, uint64_t id = OURS)
{
    const std::string home = titles + "/" + std::to_string(place) + "/";
    for (const auto& [name, bytes] : made.files)
        write(home + "contents/" + name.substr(0, 32), bytes);
    Bytes key;
    put(key, id);
    put(key, made.version);
    put<uint32_t>(key, 0x80);
    std::ofstream list(home + "list", std::ios::binary | std::ios::app);
    Bytes one = key;
    put<uint32_t>(one, made.listing.size());
    one.insert(one.end(), made.listing.begin(), made.listing.end());
    list.write(reinterpret_cast<const char*>(one.data()), static_cast<std::streamsize>(one.size()));
    char name[24];
    std::snprintf(name, sizeof(name), "%016llx", static_cast<unsigned long long>(id));
    put<uint64_t>(key, place);
    fs::create_directories(titles + "/records");
    std::ofstream(titles + "/records/" + name, std::ios::binary | std::ios::app)
        .write(reinterpret_cast<const char*>(key.data()), static_cast<std::streamsize>(key.size()));
}

using Snapshot = std::map<std::string, Bytes>;
static Snapshot snapshot()
{
    Snapshot all;
    for (const auto& item : fs::recursive_directory_iterator(titles))
        if (item.is_regular_file())
        {
            Bytes bytes(item.file_size());
            std::ifstream(item.path(), std::ios::binary)
                .read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            all[fs::relative(item.path(), titles)] = sha(bytes);
        }
    return all;
}

static const Made g_bystander = make(90, 3, OTHER, 91);

// Another title and another app's placeholder are always there.
static void fresh()
{
    fs::remove_all(card);
    fs::remove_all(titles);
    preinstall(g_bystander, 5, OTHER);
    write(titles + "/5/parts/00112233445566778899aabbccddeeff", Bytes(100));
    write(titles + "/4/contents/ffeeddccbbaa99887766554433221100", Bytes(100, 9));
    write(titles + "/4/list", Bytes());
}

static const Wanted& wanted()
{
    static const Wanted title{card, "Demo", "Demo Game", OURS, card + RUNTIME};
    return title;
}

// What `work` returns, from a process of its own (one is enough for questions about one state).
static bool g_apart;
static int apart(const std::string& fault, const std::function<int()>& work)
{
    if (g_apart)
        return work();
    std::fflush(nullptr);
    const pid_t child = fork();
    if (!child)
    {
        g_apart = true;
        setenv("O2N_UI_FAULT", fault.c_str(), 1);
        const int answer = work();
        std::fflush(nullptr);
        _exit(answer);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 100;
}

// The Ending, CUT, or 50 more when the text says that nothing was changed.
static int install(const std::string& fault = "")
{
    return apart(fault, [] {
        Progress progress;
        const Outcome end = run(wanted(), progress);
        if (end.ending == Ending::Failed && !std::getenv("QUIET"))
            std::printf("  %s: %s\n", end.title.c_str(), end.text.c_str());
        const bool nothing = end.text.find("Nothing was changed") != std::string::npos;
        return static_cast<int>(end.ending) + (nothing ? 50 : 0);
    });
}
constexpr int INSTALLED = static_cast<int>(Ending::Installed), SAME = static_cast<int>(Ending::Same),
              REFUSED = 50 + static_cast<int>(Ending::Failed), LATE = static_cast<int>(Ending::Failed),
              CANCELLED = 50 + static_cast<int>(Ending::Cancelled);

static Offer offered()
{
    return static_cast<Offer>(apart("", [] { return static_cast<int>(look(wanted()).offer); }));
}

enum { WHOLE = 1, LISTED = 2 }; // its contents and list; and the HOME Menu has it

// How far a title could be started, by asking the console anew.
static int starts(const Made& made, int place, uint64_t id = OURS)
{
    return apart("", [&] {
        O2nStore* store = nullptr;
        O2nTitleKey key{id, made.version, 0x80, 0, {}};
        Bytes data(4096);
        size_t size = 0;
        o2n_store_open(&store, static_cast<O2nPlace>(place));
        if (o2n_store_get(store, &key, data.data(), data.size(), &size))
            return 0;
        data.resize(size);
        if (data != made.listing)
            return 0;
        for (const auto& file : made.files)
        {
            Bytes have(file.second.size());
            O2nContentId content;
            for (size_t i = 0; i < sizeof(content.c); ++i)
                content.c[i] = static_cast<uint8_t>(std::stoul(file.first.substr(2 * i, 2), nullptr, 16));
            if (o2n_store_read(store, &content, 0, have.data(), have.size()) || have != file.second)
                return 0;
        }
        o2n_store_close(store);
        O2nTitleRecord record[8];
        uint32_t count = 0;
        o2n_record_list(id, record, 8, &count);
        for (uint32_t i = 0; i < count; ++i)
            if (!std::memcmp(&record[i].key, &key, sizeof(key)) && record[i].place == place)
                return WHOLE | LISTED;
        return int(WHOLE);
    });
}

static bool bystandersAreWell()
{
    return starts(g_bystander, 5, OTHER) == (WHOLE | LISTED) &&
           fs::file_size(titles + "/5/parts/00112233445566778899aabbccddeeff") == 100 &&
           fs::file_size(titles + "/4/contents/ffeeddccbbaa99887766554433221100") == 100;
}

// ---- the tests ----

struct Start
{
    const char* name;
    std::function<void()> before; // what the console has
    std::vector<std::pair<const Made*, int>> old;
    int place; // where the new one goes
    bool crash = false; // also with the lists in memory living on
};

static void installs(const Start& start, const Made& fresher)
{
    scene           = start.name;
    const Bytes nsp = pack(fresher);
    const auto set  = [&] {
        fresh();
        start.before();
        copyToCard(nsp);
        write(card + RUNTIME, "the updater's");
    };
    const auto new_starts = [&] { return starts(fresher, start.place); };
    const auto old_starts = [&] {
        bool any = start.old.empty();
        for (const auto& [made, place] : start.old)
            any |= starts(*made, place) == (WHOLE | LISTED);
        return any;
    };

    set();
    CHECK(offered() == Offer::Ready);
    CHECK(old_starts());
    CHECK(install() == INSTALLED);
    CHECK(new_starts() == (WHOLE | LISTED));
    CHECK(!fs::exists(card + NOTE));
    CHECK(!fs::exists(card + RUNTIME) && fs::file_size(card + ASIDE) == 13);
    CHECK(offered() == Offer::Same);
    CHECK(bystandersAreWell());
    write(card + RUNTIME, "a newer one"); // of an update since then: that one stays
    const Snapshot good = snapshot();
    for (const auto& [made, place] : start.old) // no old content is left over
        for (const auto& file : made->files)
            CHECK(fresher.files.count(file.first) ||
                  !fs::exists(titles + "/" + std::to_string(place) + "/contents/" + file.first.substr(0, 32)));
    CHECK(install("fail 1") == SAME); // no step at all
    CHECK(snapshot() == good);
    CHECK(fs::exists(card + RUNTIME));

    unsigned steps = 0, unlisted = 0;
    for (const char* fault : {"cut ", "crash ", "fail "})
        for (unsigned step = 1; start.crash || std::strcmp(fault, "crash "); ++step)
        {
            scene = std::string(start.name) + ", " + fault + std::to_string(step);
            set();
            const Snapshot before = snapshot();
            const int end         = install(fault + std::to_string(step));
            if (end == INSTALLED)
            {
                steps = std::max(steps, step - 1);
                CHECK(snapshot() == good); // the last one refreshes the picture only
                if (*fault != 'f')
                    break;
                if (step >= steps)
                    break;
                continue;
            }
            CHECK(end == CUT || end == REFUSED || end == LATE);
            const int state = apart("", [&] {
                return new_starts() | old_starts() << 2 | bystandersAreWell() << 3 |
                       static_cast<int>(offered()) << 4;
            });
            const bool isNew = state & WHOLE, isListed = state & LISTED, isOld = state & 4;
            const Offer offer = static_cast<Offer>(state >> 4);
            CHECK(isOld || isNew);
            CHECK(!isNew || !fs::exists(card + RUNTIME));
            CHECK(end != REFUSED || fs::exists(card + RUNTIME));
            CHECK(state & 8);
            if (!start.old.empty() && !isOld && !isListed)
                ++unlisted; // between taking the old record away and the new one
            if (end == REFUSED) // "Nothing was changed", and nothing is left over
                CHECK(isOld && snapshot() == before);
            CHECK(offer == Offer::Ready || (offer == Offer::Same && snapshot() == good));
            const int again = install();
            CHECK(again == INSTALLED || again == SAME);
            CHECK(new_starts() == (WHOLE | LISTED));
            CHECK(snapshot() == good);
            CHECK(!fs::exists(card + NOTE));
            CHECK(step < 60);
            if (step >= 60)
                break;
        }
    std::printf("%s: %u steps, in %u the HOME Menu has neither\n", start.name, steps, unlisted);
    CHECK(steps >= 9);
}

static void refuses(const std::string& what, const std::function<void(Bytes&, std::string&)>& spoil)
{
    scene = what;
    fresh();
    preinstall(make(1), 5);
    Bytes nsp           = pack(make(2));
    std::string receipt = receiptFor(nsp);
    spoil(nsp, receipt);
    write(card + NSP, nsp);
    write(card + RECEIPT, receipt.empty() ? receiptFor(nsp) : receipt);
    const Snapshot before = snapshot();
    std::printf("%s\n", what.c_str());
    CHECK(install() == REFUSED);
    CHECK(snapshot() == before);
    CHECK(!fs::exists(card + NOTE));
}

static void number(Bytes& in, size_t at, uint64_t value, size_t size)
{
    std::memcpy(in.data() + at, &value, size);
}

static void refusals()
{
    // An emptied receipt is made anew for the spoiled file.
    refuses("a changed byte", [](Bytes& nsp, std::string&) { nsp[nsp.size() / 2] ^= 1; });
    refuses("cut short", [](Bytes& nsp, std::string&) { nsp.resize(nsp.size() - 1); });
    refuses("empty", [](Bytes& nsp, std::string& r) { nsp.clear(); r.clear(); });
    refuses("another title ID in the receipt",
            [](Bytes& nsp, std::string& r) { r = receiptFor(nsp, OTHER); });
    refuses("a receipt cut short", [](Bytes&, std::string& r) { r.resize(60); });
    refuses("a receipt of noise", [](Bytes&, std::string& r) { r = std::string("\0\xff=\x01", 4); });
    refuses("a receipt for another file",
            [](Bytes&, std::string& r) { r.replace(r.find("Demo"), 4, "Dem0"); });
    refuses("a content under a wrong name", [](Bytes& nsp, std::string& r) {
        nsp.back() ^= 1;
        r.clear();
    });
    refuses("another title inside", [](Bytes& nsp, std::string& r) {
        nsp = pack(make(2, 0, OTHER));
        r.clear();
    });
    refuses("a content of a kind that no application has", [](Bytes& nsp, std::string& r) {
        nsp = pack(make(2, 0, OURS, 7, 6));
        r.clear();
    });
    refuses("one content too many", [](Bytes& nsp, std::string& r) {
        Made made = make(2);
        made.files[hex(sha(noise(5, 50)), 16) + ".nca"] = noise(5, 50);
        nsp = pack(made);
        r.clear();
    });
    refuses("a ticket", [](Bytes& nsp, std::string& r) {
        Made made = make(2);
        made.files["00112233445566778899aabbccddeeff.tik"] = Bytes(700);
        nsp = pack(made);
        r.clear();
    });
    // Places and lengths in the table: entry 0 is at 16, of place, length and name.
    const struct
    {
        const char* what;
        size_t at;
        uint64_t value;
        size_t size;
    } numbers[] = {
        {"not a PFS0", 0, 0x31534650, 4},
        {"no contents", 4, 0, 4},
        {"too many contents", 4, 0x7fffffff, 4},
        {"a number of contents that wraps", 4, 0xffffffff, 4},
        {"names of no length", 8, 0, 4},
        {"names past the end", 8, 0xfffffff0, 4},
        {"a place past the end", 16, 1ull << 40, 8},
        {"a place that wraps", 16, ~0ull, 8},
        {"a place in another content", 16, 5000, 8},
        {"a length past the end", 24, 1ull << 40, 8},
        {"a length that wraps", 24, ~0ull - 10, 8},
        {"a length of 0", 24, 0, 8},
        {"a name past the end", 32, 0x10000, 4},
        {"a name at its end", 32, 0x7f, 4},
    };
    for (const auto& n : numbers)
        refuses(n.what, [&n](Bytes& nsp, std::string& r) {
            number(nsp, n.at, n.value, n.size);
            r.clear();
        });
}

static void otherFaults()
{
    const Made old = make(1), next = make(2);
    const auto set = [&] {
        fresh();
        preinstall(old, 5);
        copyToCard(pack(next));
    };
    for (const char* fault : {"full", "bytes 700000", "signature", "flip"})
    {
        scene = fault;
        set();
        const Snapshot before = snapshot();
        std::printf("%s\n", fault);
        CHECK(install(fault) == REFUSED);
        CHECK(snapshot() == before);
        CHECK(install() == INSTALLED);
    }

    scene = "a game runs";
    set();
    setenv("O2N_UI_APP_TID", "123", 1);
    CHECK(install() == REFUSED);
    unsetenv("O2N_UI_APP_TID");

    scene = "cancelled";
    for (const bool later : {false, true})
    {
        const Snapshot before = snapshot();
        const int end         = apart("slow 60", [later] {
            Progress progress;
            std::thread player([&] {
                while (later && progress.stage != Stage::Copying)
                    std::this_thread::yield();
                progress.cancel = true;
            });
            const Outcome outcome = run(wanted(), progress);
            player.join();
            return outcome.ending == Ending::Cancelled ? CANCELLED : 0;
        });
        CHECK(end == CANCELLED);
        CHECK(snapshot() == before);
    }

    scene = "an installed content is damaged";
    CHECK(install() == INSTALLED);
    const Snapshot good = snapshot();
    for (const auto& file : next.files)
    {
        Bytes damaged = file.second;
        damaged[5] ^= 1;
        write(titles + "/5/contents/" + file.first.substr(0, 32), damaged);
        CHECK(install() == INSTALLED);
        CHECK(snapshot() == good);
        fs::remove(titles + "/5/contents/" + file.first.substr(0, 32));
        CHECK(offered() == Offer::Ready);
        CHECK(install() == INSTALLED);
        CHECK(snapshot() == good);
    }

    scene = "no receipt";
    fs::remove(card + RECEIPT);
    CHECK(offered() == Offer::NoReceipt);
    CHECK(install() == REFUSED);
    fs::remove(card + NSP);
    CHECK(offered() == Offer::Nothing);
}

int main(int argc, char** argv)
{
    if (argc != 2)
        return 2;
    card   = std::string(argv[1]) + "/card";
    titles = std::string(argv[1]) + "/titles";
    setenv("O2N_UI_TITLES", titles.c_str(), 1);
    unsetenv("O2N_UI_APP_TID");

    refusals();
    otherFaults();
    setenv("QUIET", "1", 1);
    const Made first = make(1), second = make(2), older = make(3, 65536);
    installs({"nothing before", [] {}, {}, 5}, second);
    installs({"packed again", [&] { preinstall(first, 5); }, {{&first, 5}}, 5, true}, second);
    installs({"another version", [&] { preinstall(older, 5); }, {{&older, 5}}, 5, true}, second);
    installs({"internal storage", [&] { preinstall(first, 4); }, {{&first, 4}}, 4}, second);
    installs({"in both places",
              [&] {
                  preinstall(first, 5);
                  preinstall(older, 4);
              },
              {{&first, 5}, {&older, 4}},
              5},
             second);
    if (fails)
        return 1;
    std::puts("INSTALL_TITLE_PASS");
}
