// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The app's saves (src/settings/saves*.cpp) on a made-up console, with a failure at every single
// step. test_saves_app.py builds this: the calls below that begin with fault_ stand in for the C
// library's in the code under test, and only there. argv[1]: an empty folder.
#include "../src/settings/saves.hpp"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <random>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace o2n;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(c)                                                                          \
    do {                                                                                  \
        if (!(c)) {                                                                       \
            std::fprintf(stderr, "%d (%s): %s\n", __LINE__, situation.c_str(), #c);       \
            ++failures;                                                                   \
        }                                                                                 \
    } while (0)
static std::string situation = "start";

// ---- Failures ----

enum class Fault {
    None,
    Cut,    // the power goes before this call
    Once,   // this call fails
    Onward, // this and every one after it: a card or a console that is gone
    Garble, // a write that says it worked and did not
};
static Fault fault = Fault::None;
static long calls, at; // which call it is
static long commits, garbledCommit; // after this commit a file of the save is wrong
static std::string realSave;

static bool fails(bool write = false)
{
    if (++calls < at || fault == Fault::None)
        return false;
    if (calls > at && fault != Fault::Onward)
        return false;
    if (fault == Fault::Cut)
        _exit(77);
    errno = EIO;
    return fault != Fault::Garble || write;
}

extern "C" {
FILE* fault_fopen(const char* p, const char* m) { return fails() ? nullptr : fopen(p, m); }
int fault_fclose(FILE* f) { const bool bad = fails(); return fclose(f) || bad ? EOF : 0; }
int fault_fflush(FILE* f) { return fails() ? EOF : fflush(f); }
int fault_fsync(int f) { return fails() ? -1 : fsync(f); }
int fault_rename(const char* a, const char* b)
{
    // The console's rename does not replace a file.
    struct stat info;
    if (!stat(b, &info)) { errno = EEXIST; return -1; }
    return fails() ? -1 : rename(a, b);
}
int fault_remove(const char* p) { return fails() ? -1 : remove(p); }
int fault_mkdir(const char* p, mode_t m) { return fails() ? -1 : mkdir(p, m); }
int fault_rmdir(const char* p) { return fails() ? -1 : rmdir(p); }
DIR* fault_opendir(const char* p) { return fails() ? nullptr : opendir(p); }
struct dirent* fault_readdir(DIR* d) { return fails() ? nullptr : readdir(d); }
size_t fault_fread(void* p, size_t s, size_t n, FILE* f)
{
    if (!fails())
        return fread(p, s, n, f);
    f->_flags |= 0x20; // glibc's error mark, for ferror
    return 0;
}
size_t fault_fwrite(const void* p, size_t s, size_t n, FILE* f)
{
    if (!fails(true))
        return fwrite(p, s, n, f);
    if (fault == Fault::Garble) {
        std::string wrong(static_cast<const char*>(p), s * n);
        wrong[wrong.size() / 2] ^= 1;
        return fwrite(wrong.data(), s, n, f);
    }
    return fwrite(p, 1, s * n / 2, f) / s; // half of it got there
}
uint32_t fault_commit(void)
{
    if (fails())
        return 0x999;
    const uint32_t rc = o2n_ui_save_commit();
    if (!rc && ++commits == garbledCommit) {
        std::fstream file(realSave + "/G00/CMNDAT.BIN", std::ios::in | std::ios::out | std::ios::binary);
        file.seekp(500);
        file.put('?');
    }
    return rc;
}
O2nUiSave fault_open(uint64_t t, const O2nUiPlayer* p, bool w)
{
    O2nUiSave no = {};
    no.rc = 0x999;
    return fails() ? no : o2n_ui_save_open(t, p, w);
}
}

// ---- The made-up console ----

using Files = std::map<std::string, std::string>;
constexpr uint64_t TITLE = 0x0100AABBCCDD0000, OTHER = 0x0100AABBCCDD1000;
static fs::path top;
static saves::Place place;

static std::string noise(size_t size, unsigned seed)
{
    std::mt19937 random(seed);
    std::string s(size, '\0');
    for (size_t i = 0; i < size; i += 1 + i % 3)
        s[i] = static_cast<char>(random());
    return s;
}
static Files saveOf(unsigned seed)
{
    std::string common = std::string("\x35\x87\x01\x00", 4) + noise(60000, seed);
    const uint32_t magic = SAVE_MAGIC;
    std::memcpy(common.data(), &magic, 4);
    return { { "G00/CMNDAT.BIN", common },
             { "S00/SYDAT.BIN", noise(5000, seed + 1) },
             { "G00/STGDAT01.BIN", noise(400000, seed + 2) },
             { "G00/" + std::string(seed % 2 ? "odd" : "even") + ".BIN", noise(30000, seed + 3) },
             { "SAME.BIN", noise(20000, 5) },
             { "EMPTY.BIN", "" } };
}
static void put(const fs::path& folder, const Files& files)
{
    fs::remove_all(folder);
    fs::create_directories(folder);
    for (const auto& [name, data] : files) {
        fs::create_directories((folder / name).parent_path());
        std::ofstream(folder / name, std::ios::binary) << data;
    }
}
static Files get(const fs::path& folder)
{
    Files files;
    if (fs::exists(folder))
        for (const auto& e : fs::recursive_directory_iterator(folder))
            if (e.is_regular_file()) {
                std::ifstream in(e.path(), std::ios::binary);
                files[fs::relative(e.path(), folder)] = { std::istreambuf_iterator<char>(in), {} };
            }
    return files;
}
static fs::path saveAt(const std::string& player, uint64_t title = TITLE)
{
    char id[20];
    std::snprintf(id, sizeof id, "%016llX", static_cast<unsigned long long>(title));
    return top / "saves" / id / player;
}
static O2nUiPlayer named(const std::string& name)
{
    for (const O2nUiPlayer& p : saves::players(place))
        if (name == p.name)
            return p;
    return {};
}
static const saves::Tell QUIET = [](const std::string&) {};

// Every step, or only every so many: the first of them, and how many to go on.
static long stride = 1;

// The files of the save, without what a cut-off restore has got ready.
static Files whole(const Files& save)
{
    Files files;
    for (const auto& [name, data] : save)
        if (name.rfind(".pkp2nx-restore/", 0))
            files[name] = data;
    return files;
}

// A child with a fault does the work; how it ended.
static int child(Fault what, long number, const std::function<bool()>& work)
{
    const pid_t pid = fork();
    if (!pid) {
        fault = what;
        at    = number;
        calls = 0;
        _exit(work() ? 0 : 1);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1; // -1: a signal ended it
}

static std::string freshCard(const Files& backup, const Files& current)
{
    fs::remove_all(top / "card");
    fs::create_directories(place.root + "/logs");
    put(saveAt("Ann"), backup);
    const O2nUiPlayer ann = named("Ann");
    const saves::Answer made = saves::backUp(place, ann, QUIET);
    CHECK(made.done);
    const std::string path = saves::list(place).at(0).path;
    // Its own date, so that later ones are later.
    const std::string dated = place.folder() + "/Ann - 2026-12-20_10-00-00.zip";
    fs::rename(path, dated);
    put(saveAt("Ann"), current);
    return dated;
}

// ---- The tests ----

static void roundTrip()
{
    situation = "round trip";
    const Files old = saveOf(10), now = saveOf(21), bob = saveOf(30), other = saveOf(40);
    put(saveAt("Bob"), bob);
    put(saveAt("Ann", OTHER), other);
    const std::string backup = freshCard(old, now);

    uint32_t version;
    std::memcpy(&version, old.at("G00/CMNDAT.BIN").data() + 4, 4);
    CHECK(version && saves::versionOf(backup) == version);
    const saves::Answer answer = saves::restore(place, backup, named("Ann"), QUIET);
    CHECK(answer.done);
    CHECK(get(saveAt("Ann")) == old);
    CHECK(get(saveAt("Bob")) == bob);
    CHECK(get(saveAt("Ann", OTHER)) == other);
    CHECK(!fs::exists(place.folder() + "/restore-unfinished.txt"));

    // What there was before goes back the same way, and to another player's save.
    std::vector<saves::Backup> all = saves::list(place);
    CHECK(all.size() == 2 && all[0].kind == saves::Kind::BeforeRestore && all[0].player == "Ann");
    CHECK(all[1].kind == saves::Kind::Yours);
    CHECK(saves::restore(place, all[0].path, named("Bob"), QUIET).done);
    CHECK(get(saveAt("Bob")) == now);
    CHECK(get(saveAt("Ann")) == old);

    // The same one again: nothing to write, still right.
    CHECK(saves::restore(place, backup, named("Ann"), QUIET).done);
    CHECK(get(saveAt("Ann")) == old);
    fs::remove_all(saveAt("Bob"));
}

static void collisions()
{
    situation = "names";
    freshCard(saveOf(10), saveOf(21));
    for (int i = 0; i < 4; ++i)
        CHECK(saves::backUp(place, named("Ann"), QUIET).done);
    CHECK(saves::list(place).size() == 5);
    // An edited copy stands before the backup it was made from.
    fs::copy_file(place.folder() + "/Ann - 2026-12-20_10-00-00.zip",
                  place.folder() + "/Ann - 2026-12-20_10-00-00-pokohexnx-1.zip");
    CHECK(saves::list(place).at(4).kind == saves::Kind::Edited);
    CHECK(saves::list(place).at(5).kind == saves::Kind::Yours);
    fs::remove(place.folder() + "/Ann - 2026-12-20_10-00-00-pokohexnx-1.zip");
    put(saveAt("a:b?/.."), {}); // Linux takes this as a folder in a folder: gone again below
    fs::remove_all(saveAt("a:b?"));
    put(saveAt("\xE3\x83\x9D"), saveOf(3));
    CHECK(saves::backUp(place, named("\xE3\x83\x9D"), QUIET).done);
    CHECK(saves::list(place).at(0).player == saves::nameInFiles(named("\xE3\x83\x9D")));
    fs::remove_all(saveAt("\xE3\x83\x9D"));
}

static void deleting()
{
    situation = "deleting";
    const Files now = saveOf(21);
    const std::string backup = freshCard(saveOf(10), now), note = place.folder() + "/restore-unfinished.txt";
    CHECK(saves::backUp(place, named("Ann"), QUIET).done);
    const Files was = get(place.folder());
    CHECK(was.size() == 2);

    // A restore that was cut off still needs it, whichever of the note's two names is there.
    for (const char* end : { "", ".new" }) {
        std::ofstream(note + end) << "0000000000000000 0000000000000000 0\nAnn\n" << backup << "\nend\n";
        CHECK(!saves::erase(place, backup).done);
        fs::remove(note + end);
        CHECK(get(place.folder()) == was);
    }
    fault = Fault::Onward;
    calls = at = 0;
    const saves::Answer refused = saves::erase(place, backup);
    fault = Fault::None;
    CHECK(!refused.done && !refused.text.empty() && get(place.folder()) == was);

    CHECK(saves::erase(place, backup).done);
    CHECK(!fs::exists(backup) && get(place.folder()).size() == 1);
    CHECK(get(saveAt("Ann")) == now);

    CHECK(!saves::asked(place));
    std::ofstream(place.folder() + "/backup-wanted.txt") << "x";
    CHECK(saves::asked(place) && saves::list(place).size() == 1);
    saves::forgetAsked(place);
    CHECK(!saves::asked(place));
}

static void refusals()
{
    situation = "refusals";
    const Files old = saveOf(10), now = saveOf(21);
    const std::string backup = freshCard(old, now);
    const O2nUiPlayer ann = named("Ann");
    const auto untouched = [&](const char* what, const std::string& path, const O2nUiPlayer& who) {
        situation = what;
        const Files card = get(place.folder());
        const saves::Answer answer = saves::restore(place, path, who, QUIET);
        CHECK(!answer.done && !answer.title.empty() && !answer.text.empty());
        CHECK(get(saveAt("Ann")) == now);
        CHECK(get(place.folder()) == card);
    };

    std::ifstream in(backup, std::ios::binary);
    const std::string good{ std::istreambuf_iterator<char>(in), {} };
    const std::string bad = (top / "bad.zip").string();
    // Not in the directory at the end: a time or an attribute there has no sum over it.
    for (size_t wrongAt = 39; wrongAt < good.size() - 600; wrongAt += good.size() / 40) {
        std::string wrong = good;
        wrong[wrongAt] ^= 0x11;
        std::ofstream(bad, std::ios::binary) << wrong;
        untouched("a wrong byte", bad, ann);
    }
    // There it is refused, or what comes out is right all the same.
    for (size_t wrongAt = good.size() - 600; wrongAt < good.size(); wrongAt += 7) {
        situation = "a wrong byte in the directory";
        std::string wrong = good;
        wrong[wrongAt] ^= 0x11;
        std::ofstream(bad, std::ios::binary) << wrong;
        const bool done = saves::restore(place, bad, ann, QUIET).done;
        const Files save = get(saveAt("Ann"));
        CHECK(save == (done ? old : now));
        put(saveAt("Ann"), now);
    }
    std::ofstream(bad, std::ios::binary) << good.substr(0, good.size() / 2);
    untouched("half a zip", bad, ann);
    std::ofstream(bad, std::ios::binary) << "";
    untouched("an empty file", bad, ann);
    untouched("no file", (top / "none.zip").string(), ann);
    for (const auto& e : fs::directory_iterator(top / "zips"))
        untouched(e.path().filename().c_str(), e.path().string(), ann);
    CHECK(!saves::versionOf((top / "none.zip").string()) && !saves::versionOf((top / "zips/photo.zip").string()));
    CHECK(!saves::versionOf((top / "zips/not-the-games.zip").string()));
    O2nUiPlayer nobody = {};
    nobody.id[0] = 7;
    std::snprintf(nobody.name, sizeof nobody.name, "Cid");
    untouched("a player without a save", backup, nobody);
    CHECK(!fs::exists(saveAt("Cid")));

    setenv("O2N_UI_CARD_ROOM", "1000000", 1);
    untouched("a full card", backup, ann);
    situation = "a full card, backing up";
    const Files card = get(place.folder());
    CHECK(!saves::backUp(place, ann, QUIET).done);
    CHECK(get(place.folder()) == card);
    unsetenv("O2N_UI_CARD_ROOM");

    setenv("O2N_UI_APP_TID", "0100AABBCCDD0000", 1);
    untouched("the game runs", backup, ann);
    situation = "the game runs";
    CHECK(!saves::backUp(place, ann, QUIET).done);
    setenv("O2N_UI_APP_TID", "0100AABBCCDD1000", 1);
    situation = "another game runs";
    CHECK(saves::backUp(place, ann, QUIET).done);
    unsetenv("O2N_UI_APP_TID");

    situation = "nothing played yet";
    put(saveAt("Ann"), { { "S00/SYDAT.BIN", "x" } });
    CHECK(!saves::backUp(place, ann, QUIET).done);
    CHECK(saves::restore(place, backup, ann, QUIET).done);
    CHECK(get(saveAt("Ann")) == old);
    put(saveAt("Ann"), {});
    CHECK(saves::restore(place, backup, ann, QUIET).done);
    CHECK(get(saveAt("Ann")) == old);
}

static void roomInTheSave()
{
    const Files old = saveOf(10), now = saveOf(21);
    const std::string backup = freshCard(old, now);
    // Two of them do not fit: it has to grow, and where it cannot nothing happens.
    for (const bool grows : { true, false }) {
        situation = grows ? "a save that grows" : "a save that cannot grow";
        setenv("O2N_UI_SAVE_SIZE", "800000", 1);
        setenv("O2N_UI_SAVE_GROW", grows ? "yes" : "no", 1);
        put(saveAt("Ann"), now);
        CHECK(saves::restore(place, backup, named("Ann"), QUIET).done == grows);
        CHECK(get(saveAt("Ann")) == (grows ? old : now));
        CHECK(saves::lookForCutOff(place).is == saves::CutOff::Is::None);
    }
    unsetenv("O2N_UI_SAVE_SIZE");
    unsetenv("O2N_UI_SAVE_GROW");
}

// Whatever happened, afterwards: the backups are all whole, the first one is as it was, and the
// save is the old one or the new one. Then the app is started again.
static void afterwards(const std::string& backup, const Files& was, const Files& old, const Files& now,
                       bool said)
{
    const Files save = get(saveAt("Ann"));
    CHECK(whole(save) == old || whole(save) == now);
    if (said)
        CHECK(save == old);
    const Files card = get(place.folder());
    for (const auto& [name, data] : was)
        CHECK(card.count(name) && card.at(name) == data);

    const saves::CutOff cut = saves::lookForCutOff(place);
    CHECK(!cut.repair);
    if (cut.is == saves::CutOff::Is::Open) {
        CHECK(whole(save) == now && cut.backup == backup);
        if (calls++ % 2) {
            CHECK(saves::finish(place, cut, QUIET).done);
            CHECK(get(saveAt("Ann")) == old);
        } else {
            CHECK(saves::drop(place, cut).done);
            CHECK(get(saveAt("Ann")) == now);
        }
    }
    CHECK(saves::lookForCutOff(place).is == saves::CutOff::Is::None);
    const Files left = get(saveAt("Ann"));
    CHECK(left == old || left == now);
}

// The backups that the last try made would fill the memory these files are in.
static void onlyKeep(const Files& was)
{
    for (const auto& [file, data] : get(place.folder()))
        if (!was.count(file))
            fs::remove(place.folder() + "/" + file);
}

static void everyStep(bool restoring)
{
    const Files old = saveOf(10), now = saveOf(21);
    const std::string backup = freshCard(old, now);
    const Files was = get(place.folder());
    const O2nUiPlayer ann = named("Ann");
    const auto work = [&] {
        return (restoring ? saves::restore(place, backup, ann, QUIET) : saves::backUp(place, ann, QUIET)).done;
    };
    const std::pair<Fault, const char*> kinds[] = { { Fault::Cut, "cut at " }, { Fault::Once, "one failure at " },
                                                    { Fault::Onward, "all fails from " }, { Fault::Garble, "garbled at " } };
    long seen[5] = {}, asked = 0;
    for (const auto& [kind, name] : kinds)
        for (long n = 1 + static_cast<long>(kind) % stride; n < 100000; n += stride) {
            situation = std::string(restoring ? "restore, " : "backup, ") + name + std::to_string(n);
            put(saveAt("Ann"), now);
            onlyKeep(was);
            // How many calls there are: the child tells by its exit, 0 with no fault reached.
            const fs::path reached = top / "reached";
            fs::remove(reached);
            const int end = child(kind, n, [&] {
                const bool done = work();
                if (calls >= n)
                    std::ofstream(reached) << "x";
                return done;
            });
            CHECK(end == 77 || end == 0 || end == 1);
            if (end != 77 && !fs::exists(reached))
                break;
            ++seen[static_cast<int>(kind)];
            asked += fs::exists(place.folder() + "/restore-unfinished.txt");
            if (restoring)
                afterwards(backup, was, old, now, end == 0);
            else {
                CHECK(get(saveAt("Ann")) == now);
                afterwards(backup, was, now, now, false);
            }
            // Nothing unfinished has the name of a backup.
            for (const saves::Backup& b : saves::list(place))
                if (!was.count(b.name)) {
                    CHECK(saves::restore(place, b.path, ann, QUIET).done);
                    CHECK(get(saveAt("Ann")) == now);
                    break;
                }
        }
    std::printf("%s: %ld cuts, %ld single failures, %ld lasting ones, %ld garbled; %ld left a note\n",
                restoring ? "restore" : "backup", seen[1], seen[2], seen[3], seen[4], asked);
    CHECK(seen[1] * stride > 40 && std::labs(seen[2] - seen[1]) <= 1);
}

// The save goes wrong after the last commit: the old one comes back, also after more trouble.
static void puttingBack()
{
    const Files old = saveOf(10), now = saveOf(21);
    long lasts = 0;
    situation = "putting back";
    const std::string backup = freshCard(old, now);
    const Files was = get(place.folder());
    const O2nUiPlayer ann = named("Ann");
    realSave = saveAt("Ann");
    // Which commit is the last of a restore?
    commits = garbledCommit = 0;
    CHECK(saves::restore(place, backup, ann, QUIET).done);
    const long last = commits;
    CHECK(last > 3);
    for (long n = 0; n < 100000; n += n ? stride : 1) {
        situation = "putting back, cut at " + std::to_string(n);
        put(saveAt("Ann"), now);
        onlyKeep(was);
        commits = 0;
        garbledCommit = last;
        const fs::path reached = top / "reached";
        fs::remove(reached);
        const int end = child(n ? Fault::Cut : Fault::None, n, [&] {
            const bool done = saves::restore(place, backup, ann, QUIET).done;
            std::ofstream(reached) << "x";
            return done;
        });
        garbledCommit = 0;
        if (end != 77) {
            CHECK(end == 1 && get(saveAt("Ann")) == now);
            CHECK(saves::lookForCutOff(place).is == saves::CutOff::Is::None);
            if (n)
                break;
            continue;
        }
        const Files save = whole(get(saveAt("Ann")));
        const saves::CutOff cut = saves::lookForCutOff(place);
        if (cut.repair) {
            if (!lasts++) { // the same note, but the earlier save is back already
                const Files wrong = get(saveAt("Ann")), notes = get(place.folder());
                put(saveAt("Ann"), now);
                CHECK(saves::lookForCutOff(place).is == saves::CutOff::Is::Over);
                CHECK(saves::lookForCutOff(place).is == saves::CutOff::Is::None);
                CHECK(get(saveAt("Ann")) == now);
                put(place.folder(), notes);
                fs::remove_all(saveAt("Ann")); // and with a player whose save is deleted
                CHECK(saves::lookForCutOff(place).is == saves::CutOff::Is::None);
                put(place.folder(), notes);
                put(saveAt("Ann"), wrong);
            }
            CHECK(saves::finish(place, cut, QUIET).done);
            CHECK(get(saveAt("Ann")) == now);
        } else // before anything was wrong, or between the wrong save and the note about it
            CHECK(save == now || cut.is == saves::CutOff::Is::Over);
    }
    CHECK(lasts * stride > 20);
    std::printf("putting back: %ld cuts mended at the next start\n", lasts);
}

static void names()
{
    situation = "names";
    O2nUiPlayer a = {}, b = {};
    a.id[0] = 0x1234, b.id[0] = 0x1235;
    const auto named = [](O2nUiPlayer& p, const char* name) {
        std::snprintf(p.name, sizeof p.name, "%s", name);
        return saves::nameInFiles(p);
    };
    CHECK(named(a, "Ann") == "Ann" && named(b, "Ann") == "Ann");
    CHECK(named(a, "\u3042") == "Player 1234" && named(b, "\u3042") == "Player 1235");
    CHECK(named(a, "Jos\u00e9") == "Jos 1234" && named(a, "") == "Player 1234");
}

static void words()
{
    situation = "words";
    const auto when = [](const char* text) { return saves::madeAt(text, 0); };
    const std::time_t now = when("2026-12-25_20-00-00");
    CHECK(saves::inWords(when("Ann - 2026-12-25_03-10-00.zip"), now) == "Today, 3:10 AM");
    CHECK(saves::inWords(when("2026-12-24 20-03.zip"), now) == "Yesterday, 8:03 PM");
    CHECK(saves::inWords(when("2026-12-23_00-05-59 (2)-pokohexnx-1.zip"), now) == "December 23, 12:05 AM");
    CHECK(saves::inWords(when("2020-01-01_01-01-01 - 2025-12-23_12-00-00.zip"), now) == "December 23, 2025, 12:00 PM");
    CHECK(saves::inWords(when("2026-12-31_10-00-00"), when("2027-01-01_10-00-00")) == "Yesterday, 10:00 AM");
    CHECK(when("Pokopia.zip") == 0 && when("2026-12-24.zip") == 0);
}

int main(int argc, char** argv)
{
    top = argc > 1 ? argv[1] : ".";
    place.root  = (top / "card/switch/pkp2nx").string();
    place.title = TITLE;
    const bool talk = std::getenv("TALK") != nullptr;
    place.log = [talk](const std::string& line) {
        if (talk)
            std::fprintf(stderr, "  %s: %s\n", situation.c_str(), line.c_str());
    };
    setenv("O2N_SD_ROOT", place.root.c_str(), 1);
    setenv("O2N_UI_SAVES", (top / "saves").c_str(), 1);
    setenv("O2N_UI_SAVE_JOURNAL", "524288", 1); // so that a restore takes several commits
    if (const char* every = std::getenv("SAVES_APP_STRIDE"))
        stride = std::atol(every);
    std::printf("every %ld. step\n", stride);
    words();
    names();
    roundTrip();
    collisions();
    deleting();
    refusals();
    roomInTheSave();
    everyStep(false);
    everyStep(true);
    puttingBack();
    // One backup stays for the PC app to read.
    freshCard(saveOf(10), saveOf(21));
    CHECK(saves::backUp(place, named("Ann"), QUIET).done);
    std::puts(failures ? "SAVES_APP_FAIL" : "SAVES_APP_PASS");
    return failures != 0;
}
