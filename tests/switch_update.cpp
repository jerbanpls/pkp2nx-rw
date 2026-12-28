#include "rescue.hpp"
#include "swupd_key.h"
// Native exercise of the same parser and installation code as the console.
// Run via scripts/test-switch-update.sh. All writes go to a fresh ignored tree.
#include "update.hpp"
extern "C" {
#include "o2n/sdroot.h"
}
#include <algorithm>
#include <array>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

namespace fs = std::filesystem;
using namespace swupd;
static bool corrupt, noSpace, blocked;
static string sample;
static std::vector<Clock::duration> allowed; // the time left at each get
static InstalledGame onCard{updateTitle, updateModule, true};
InstalledGame swupd::installedGame(const Paths &) { return onCard; }
void swupd::get(const Source &src, const string &name, size_t limit,
                const Sink &sink) {
  allowed.push_back(src.deadline - Clock::now());
  auto body = readFile(sample + "/" + name, limit);
  if (corrupt && name == "PKP2NX.nro")
    body.back() ^= 1;
  sink(body.data(), body.size());
}
void swupd::idle() { require(!blocked, "game running"); }
void swupd::space(size_t) { require(!noSpace, "full"); }
void swupd::preflight(const Paths &) { idle(); }

static void rejected(const std::function<void()> &test) {
  try {
    test();
  } catch (const std::runtime_error &) {
    return;
  }
  assert(false && "expected rejection");
}
static void put(const string &name, const string &data) {
  std::ofstream f(name, std::ios::binary);
  f << data;
  f.close();
  assert(f.good());
}
static void http() {
  string out;
  auto parse = [&](string data) {
    out.clear();
    return response(
        [&]() {
          string next = data.substr(0, 3);
          data.erase(0, next.size());
          return next;
        },
        5, [&](auto p, size_t n) { out.append(p, n); });
  };
  const string ok = "HTTP/1.1 200 OK\r\n";
  assert(parse(ok + "Content-Length: 5\r\n\r\nhello").empty() &&
         out == "hello");
  assert(
      parse(
          ok +
          "Transfer-Encoding: chunked\r\n\r\n2\r\nhe\r\n3\r\nllo\r\n0\r\n\r\n")
          .empty() &&
      out == "hello");
  assert(parse("HTTP/1.1 302 Found\r\nLocation: /next\r\n\r\n") == "/next");
  for (auto s :
       {"Content-Length: 6\r\n\r\nabcdef", "Content-Length: 3\r\n\r\nab",
        "Content-Length: 3\r\nTransfer-Encoding: chunked\r\n\r\nabc",
        "Content-Length: 1\r\nContent-Length: 1\r\n\r\nx",
        "Transfer-Encoding: chunked\r\n\r\nfff\r\n",
        "Transfer-Encoding: chunked\r\n\r\n1\r\na\r\n"})
    rejected([&] { parse(ok + s); });
  cancelled = true;
  rejected([&] { parse(ok + "Content-Length: 1\r\n\r\nx"); });
  cancelled = false;
}

// Kill the child without unwinding anything. The next process sees only disk.
static void cuts(const Paths &original, const Release &r, bool undo,
                 const string &app = "current") {
  for (int cut = 1; cut < 512; ++cut) {
    string base =
        original.root + (undo ? "-undo" : "-cut") + std::to_string(cut);
    Paths card{base, base + "-exefs", original.active, original.rescue};
    fs::copy(original.root, card.root, fs::copy_options::recursive);
    fs::copy(original.exefs, card.exefs, fs::copy_options::recursive);
    auto pid = fork();
    assert(pid >= 0);
    if (!pid) {
      int count = 0;
      injection = [&](const char *) {
        if (++count == cut)
          _exit(42);
      };
      finish(card, undo, &r);
      _exit(0);
    }
    int result;
    assert(waitpid(pid, &result, 0) == pid && WIFEXITED(result));
    assert(WEXITSTATUS(result) == 0 || WEXITSTATUS(result) == 42);
    assert(!status(card).empty());
    if (canUndo(card))
      finish(card, true);
    assert(readFile(card.exefs + "/main", 128) == string(128, 'a'));
    assert(readFile(card.root + "/PKP2NX.nro", 256) == app);
    assert(readFile(card.root + "/Ounce2NX.nro", 128) == "legacy");
    if (WEXITSTATUS(result) == 0) {
      std::cout << (undo ? "Undo" : "Install") << " restart points " << cut - 1
                << std::endl;
      return;
    }
  }
  assert(false);
}

static void rescueTests(const Paths &p, bool absent) {
  auto runtime = p.exefs + "/main", app = p.root + "/PKP2NX.nro",
       alt = p.root + "/Ounce2NX.nro";
  fs::rename(p.work(), p.root + "/lost");
  fs::rename(app, app + ".lost");
  if (fs::exists(alt))
    fs::rename(alt, alt + ".lost");
  auto report = scan(p);
  assert(!report.changes.empty() && !fs::exists(app));
  blocked = true;
  rejected([&] { repair(p, report); });
  blocked = false;
  noSpace = true;
  rejected([&] { repair(p, report); });
  noSpace = false;
  auto source = p.rescue + "original-1.bin";
  put(source, "bad");
  rejected([&] { repair(p, report); });
  put(source, "current");
  auto sig = p.rescue + "inventory.sig", good = readFile(sig, 64);
  put(sig, "bad");
  rejected([&] { scan(p); });
  put(sig, good);
  put(app, string(16, 'x') + "NRO0" + string(150, 'X'));
  rejected([&] { scan(p); });
  fs::rename(app, app + ".unknown");
  assert(!fs::exists(alt));
  if (!absent) {
    put(app, "broken");
    put(alt, "broken");
    for (int cut = 1; cut < 100; cut++) {
      auto root = p.root + "-restore" + std::to_string(cut);
      Paths test{root, root + "-exefs", 0, p.rescue};
      fs::copy(p.root, root, fs::copy_options::recursive);
      fs::copy(p.exefs, test.exefs, fs::copy_options::recursive);
      auto pid = fork();
      assert(pid >= 0);
      if (!pid) {
        int count = 0;
        injection = [&](const char *) {
          if (++count == cut)
            _exit(42);
        };
        repair(test, scan(test));
        _exit(0);
      }
      int result;
      assert(waitpid(pid, &result, 0) == pid && WIFEXITED(result));
      repair(test, scan(test));
      assert(scan(test).changes.empty());
      if (WEXITSTATUS(result) == 0) {
        std::cout << "Rescue restart points " << cut - 1 << std::endl;
        break;
      }
      assert(cut < 99 && WEXITSTATUS(result) == 42);
    }
  }
  repair(p, scan(p));
  assert(scan(p).changes.empty() && readFile(app, 32) == "current");
  assert(fs::exists(runtime) != absent && fs::exists(alt) != absent);
  rejected([&] { status(p); });   // here the journal itself is missing: still refused
}
// A console the PC never set up: it makes its own kit for each update and
// can update again and again (update.cpp consoleCompatible).
static string hashOf(const string &path);
// The rename of /switch/ounce2nx to /switch/pkp2nx (o2n/sdroot.h, update.cpp
// prepareMove): allowed only when nothing can be undone, withdrawn by any
// new update, and no release from before it installs afterwards.
template <class Fresh, class Installed>
static void folderTests(const string &dir, Fresh fresh, Installed installed,
                        const Source &src) {
  fs::create_directories(dir + "/move/switch");
  auto m = fresh("move/switch/ounce2nx");
  const string target = dir + "/move/switch/pkp2nx", flag = m.root + "/updates/move-ok";
  // The choice of folder; a stray new folder without games/ does not count.
  assert(string(o2n_sd_pick(target.c_str(), m.root.c_str())) == m.root);
  fs::create_directories(target + "/updates");
  assert(string(o2n_sd_pick(target.c_str(), m.root.c_str())) == m.root);
  assert(prepareMove(m, "").find("in the way") != string::npos && !fs::exists(flag));
  fs::create_directories(target + "/games");
  assert(string(o2n_sd_pick(target.c_str(), m.root.c_str())) == target);
  fs::remove_all(target);
  assert(o2n_sd_move_dirs(target.c_str(), m.root.c_str()) == 0); // no permission
  // A card with no history may move at once.
  assert(prepareMove(m, "").find("next time") != string::npos && fs::exists(flag));
  // Installing withdraws it; while Undo is possible it is not given.
  sample = dir + "/mini";
  auto r = check(m, src);
  stage(m, src, r);
  assert(!fs::exists(flag));
  finish(m, false, &r);
  assert(installed(m, r) && canKeep(m));
  assert(prepareMove(m, "").find("kept or undone") != string::npos && !fs::exists(flag));
  put(flag, "move\n"); // a stale permission is taken back too
  prepareMove(m, "");
  assert(!fs::exists(flag));
  // Kept: Undo ends, the kit and the old Rescue app are set aside, the
  // settings app's own Rescue app is installed.
  keep(m);
  assert(!canUndo(m) && !canKeep(m) && status(m) == "No update in progress.");
  rejected([&] { keep(m); });
  auto app = dir + "/move/rescue-app.nro";
  put(app, "new rescue");
  put(m.rescue + "PKP2NX-Rescue.nro", "old rescue");
  assert(fs::exists(m.rescue + "inventory"));
  assert(prepareMove(m, app).find("next time") != string::npos && fs::exists(flag));
  assert(readFile(m.rescue + "PKP2NX-Rescue.nro", 64) == "new rescue");
  assert(!fs::exists(m.rescue + "inventory") && !fs::exists(m.rescue + "original-0.bin"));
  bool oldKept = false, kitKept = false;
  for (auto &e : fs::directory_iterator(m.work())) {
    auto name = e.path().filename().string();
    oldKept |= name.find("PKP2NX-Rescue.nro") != string::npos &&
               readFile(e.path().string(), 64) == "old rescue";
    kitKept |= name.find("-inventory") != string::npos;
  }
  assert(oldKept && kitKept);
  // Twice is harmless.
  prepareMove(m, app);
  assert(fs::exists(flag) && readFile(m.rescue + "PKP2NX-Rescue.nro", 64) == "new rescue");
  // The game's start renames the folder, once.
  assert(o2n_sd_move_dirs(target.c_str(), m.root.c_str()) == 1);
  assert(!fs::exists(m.root) && !fs::exists(target + "/updates/move-ok"));
  assert(string(o2n_sd_pick(target.c_str(), m.root.c_str())) == target);
  assert(o2n_sd_move_dirs(target.c_str(), m.root.c_str()) == 0);
  Paths n{target, m.exefs, 1, m.rescue};
  assert(status(n) == "No update in progress." && prepareMove(n, app).empty());
  // Later versions of this app bring their Rescue along too.
  put(app, "newer rescue");
  renewRescue(n, app);
  assert(readFile(n.rescue + "PKP2NX-Rescue.nro", 64) == "newer rescue");
  // From the new folder: older releases are refused, newer ones install and
  // undo as before.
  sample = dir + "/mini-old";
  try {
    check(n, src);
    assert(false);
  } catch (const std::runtime_error &e) {
    assert(string(e.what()).find("/switch/pkp2nx") != string::npos);
  }
  sample = dir + "/mini2";
  auto r2 = check(n, src);
  stage(n, src, r2);
  finish(n, false, &r2);
  assert(installed(n, r2));
  finish(n, true);
  assert(installed(n, r));
  // The same old release still installs from the old folder (control).
  fs::create_directories(dir + "/stay/switch");
  auto o = fresh("stay/switch/ounce2nx");
  sample = dir + "/mini-old";
  auto old = check(o, src);
  stage(o, src, old);
  finish(o, false, &old);
  assert(installed(o, old));
  // A rename that fails leaves the old folder in use and is not retried.
  fs::create_directories(dir + "/busy/switch/ounce2nx/updates");
  put(dir + "/busy/switch/ounce2nx/updates/move-ok", "move\n");
  fs::create_directories(dir + "/busy/switch/pkp2nx");
  assert(o2n_sd_move_dirs((dir + "/busy/switch/pkp2nx").c_str(),
                          (dir + "/busy/switch/ounce2nx").c_str()) == 0);
  fs::remove(dir + "/busy/switch/pkp2nx");
  fs::create_directories(dir + "/busy/x");
  assert(o2n_sd_move_dirs((dir + "/busy/x/missing/pkp2nx").c_str(),
                          (dir + "/busy/switch/ounce2nx").c_str()) == -1);
  assert(fs::exists(dir + "/busy/switch/ounce2nx") &&
         !fs::exists(dir + "/busy/switch/ounce2nx/updates/move-ok"));
  std::cout << "FOLDER_MOVE_PASS" << std::endl;
}
static string hashOf(const string &path) {
  return digest(readFile(path, 16777216));
}
// Another version arrives from the PC after an update here: the live files are
// whole programs that the journal does not know. That ends the update, and
// the next one works. A cut on the way ends the same.
template <class Fresh, class Installed>
static void replacedTests(const string &dir, Fresh fresh, Installed installed,
                          const Source &src) {
  const string app = string(16, 'n') + "NRO0" + string(180, 'n');
  int number = 0;
  for (string state : {"pending", "undone", "ready", "failed"})
    for (string copied : {"app", "both", "title"}) {
      if (copied == "title" && state != "pending")
        continue; // there is no runtime of an update to put aside
      auto base = fresh("replaced" + std::to_string(number++));
      sample = dir + "/mini";
      auto r = check(base, src);
      stage(base, src, r);
      if (state == "failed") {
        injection = [](const char *what) {
          if (string(what) == "before rename")
            throw std::runtime_error("locked");
        };
        rejected([&] { finish(base, false, &r); });
        injection = {};
      } else if (state != "ready") {
        finish(base, false, &r);
        if (state == "undone")
          finish(base, true);
      }
      const string main = copied == "both" ? "NSO0" + string(180, 'n') : "";
      if (copied == "title")
        fs::rename(base.exefs + "/main", base.root + "/updates/runtime-before-install-0");
      else
        put(base.root + "/PKP2NX.nro", app);
      if (!main.empty())
        put(base.exefs + "/main", main);
      for (int cut = 1;; ++cut) {
        assert(cut < 100);
        Paths p{base.root + "-cut" + std::to_string(cut), base.exefs + "-cut" + std::to_string(cut),
                1, base.root + "-cut" + std::to_string(cut) + "-rescue/"};
        fs::copy(base.root, p.root, fs::copy_options::recursive);
        fs::copy(base.exefs, p.exefs, fs::copy_options::recursive);
        fs::copy(base.rescue, p.rescue, fs::copy_options::recursive);
        auto pid = fork();
        assert(pid >= 0);
        if (!pid) {
          int count = 0;
          injection = [&](const char *) {
            if (++count == cut)
              _exit(42);
          };
          status(p);
          _exit(0);
        }
        int result;
        assert(waitpid(pid, &result, 0) == pid && WIFEXITED(result));
        assert(!canUndo(p) && !canKeep(p));
        assert(status(p) == "No update in progress.");
        // Nothing of the player's was touched, and nothing was deleted.
        assert(copied == "title" || readFile(p.root + "/PKP2NX.nro", 256) == app);
        assert(main.empty() || readFile(p.exefs + "/main", 256) == main);
        bool kept = state != "pending";
        for (auto &e : fs::directory_iterator(p.work()))
          kept |= e.file_size() == 128 &&
                  readFile(e.path().string(), 128) == string(128, 'a');
        assert(kept);
        for (auto f : {p.exefs + "/main", p.root + "/PKP2NX.nro", p.root + "/Ounce2NX.nro"})
          assert(!fs::exists(f + ".prev"));
        if (WEXITSTATUS(result) == 0) {
          sample = dir + "/mini2";
          auto next = check(p, src);
          stage(p, src, next);
          finish(p, false, &next);
          assert(installed(p, next) && canUndo(p));
          finish(p, true);
          assert(copied == "title" || readFile(p.root + "/PKP2NX.nro", 256) == app);
          break;
        }
        assert(WEXITSTATUS(result) == 42);
      }
    }
  // A damaged or lost app is no copy: Undo stays, and works.
  for (bool lost : {false, true}) {
    auto p = fresh(lost ? "app-lost" : "app-damaged");
    sample = dir + "/mini";
    auto r = check(p, src);
    stage(p, src, r);
    finish(p, false, &r);
    if (lost)
      fs::remove(p.root + "/PKP2NX.nro");
    else
      put(p.root + "/PKP2NX.nro", "damaged");
    rejected([&] { status(p); });
    assert(canUndo(p));
    assert(look(p).status == status(p) && look(p).canUndo && look(p).canKeep == canKeep(p));
    finish(p, true);
    assert(readFile(p.root + "/PKP2NX.nro", 64) == "current");
  }
  std::cout << "REPLACED_OUTSIDE_PASS" << std::endl;
}
// Downloads that break and are tried again: they leave nothing more on the card
// each time, and the recovery kit, right from the first try on, is not made
// again. A cut anywhere in a retry leaves the old files, Rescue's kit whole and
// a next try that works; Undo and Rescue then go back.
template <class Fresh, class Original, class Installed>
static void retryTests(const string &dir, Fresh fresh, Original original,
                       Installed installed, const Source &src) {
  auto listing = [](const Paths &p) {
    std::vector<string> names;
    for (auto &folder : {p.root + "/", p.work(), p.rescue})
      for (auto &e : fs::directory_iterator(folder))
        names.push_back(e.path().string());
    std::sort(names.begin(), names.end());
    return names;
  };
  sample = dir + "/mini";
  auto p = fresh("retry");
  auto r = check(p, src);
  auto broken = [&](const Paths &card) {
    corrupt = true;
    rejected([&] { stage(card, src, r); });
    corrupt = false;
  };
  broken(p);
  assert(fs::exists(p.root + "/PKP2NX.nro.part") && scan(p).changes.empty());
  auto kit = p.rescue + "original-0.bin";
  fs::last_write_time(kit, fs::file_time_type(std::chrono::hours(1)));
  const auto written = fs::last_write_time(kit);
  // A download that is right and was not installed goes the same way.
  for (int again = 0; again < 4; ++again) {
    auto before = listing(p);
    if (again % 2)
      stage(p, src, r);
    else
      broken(p);
    for (auto &name : listing(p)) // the journal has two files, by turns
      assert(name.find("journal.") != string::npos ||
             std::count(before.begin(), before.end(), name));
    assert(fs::last_write_time(kit) == written && original(p));
  }
  broken(p);
  // A kit that is damaged, or for another release, is made anew.
  {
    auto good = readFile(kit, 256);
    put(kit, "damaged");
    broken(p);
    assert(readFile(kit, 256) == good && scan(p).changes.empty());
  }
  bool ended = false;
  for (int cut = 1; !ended; ++cut) {
    assert(cut < 200);
    auto name = p.root + "-cut" + std::to_string(cut);
    Paths c{name, name + "-exefs", 1, name + "-rescue/"};
    fs::copy(p.root, c.root, fs::copy_options::recursive);
    fs::copy(p.exefs, c.exefs, fs::copy_options::recursive);
    fs::copy(p.rescue, c.rescue, fs::copy_options::recursive);
    auto pid = fork();
    assert(pid >= 0);
    if (!pid) {
      int count = 0;
      injection = [&](const char *) {
        if (++count == cut)
          _exit(42);
      };
      stage(c, src, r);
      _exit(0);
    }
    int result;
    assert(waitpid(pid, &result, 0) == pid && WIFEXITED(result));
    assert(WEXITSTATUS(result) == 0 || WEXITSTATUS(result) == 42);
    ended = WEXITSTATUS(result) == 0;
    assert(original(c) && !status(c).empty() && !canUndo(c));
    assert(scan(c).changes.empty()); // the kit was whole at every moment
    stage(c, src, check(c, src));
    finish(c, false, &r);
    assert(installed(c, r) && canUndo(c));
    if (cut % 2) {
      finish(c, true);
    } else {
      repair(c, scan(c));
      assert(status(c) == "Previous installation restored.");
    }
    assert(original(c));
    if (ended)
      std::cout << "Retry restart points " << cut - 1 << std::endl;
  }
  // Another release after a broken download: its own kit, and the first one's
  // download is gone.
  sample = dir + "/mini2";
  auto other = check(p, src);
  stage(p, src, other);
  assert(scan(p).kit.sequence == other.sequence);
  for (auto &e : fs::directory_iterator(p.work()))
    assert(e.path().filename().string().find("retained-") == string::npos);
  finish(p, false, &other);
  assert(installed(p, other));
  finish(p, true);
  assert(original(p));
  sample = dir + "/mini";
  std::cout << "RETRY_PASS" << std::endl;
}
static void consoleTests(const string &dir) {
  const string plain = dir + "/plain";
  auto fresh = [&](const string &name) {
    Paths p{dir + "/" + name, dir + "/" + name + "-exefs", 1,
            dir + "/" + name + "-rescue/"};
    fs::copy(plain, p.root, fs::copy_options::recursive);
    fs::create_directories(p.exefs);
    put(p.exefs + "/main", string(128, 'a'));
    put(p.root + "/PKP2NX.nro", "current");
    put(p.root + "/Ounce2NX.nro", "legacy");
    return p;
  };
  auto original = [](const Paths &p) {
    return readFile(p.exefs + "/main", 128) == string(128, 'a') &&
           readFile(p.root + "/PKP2NX.nro", 64) == "current" &&
           readFile(p.root + "/Ounce2NX.nro", 64) == "legacy";
  };
  auto installed = [](const Paths &p, const Release &r) {
    return hashOf(p.exefs + "/main") == r.runtime.hash &&
           hashOf(p.root + "/PKP2NX.nro") == r.app.hash &&
           !fs::exists(p.root + "/Ounce2NX.nro");
  };
  Source src{"https://github.com/" + string(updateRepo) + "/releases/latest/download/", ""};
  sample = dir + "/mini";
  auto p = fresh("console");
  assert(status(p) == "No previous update.");
  rejected([&] { check(p, {"https://test/", "test"}); });
  auto r = check(p, src);
  auto bad = r;
  bad.sig = string(64, 'x');
  bad.prod = false;
  rejected([&] { stage(p, src, bad); });
  noSpace = true;
  rejected([&] { stage(p, src, r); });
  noSpace = false;
  // A slow connection: each file has its own time, whatever was used before.
  {
    auto late = src;
    late.deadline = Clock::now() - std::chrono::seconds(1);
    allowed.clear();
    stage(p, late, r);
    assert(allowed.size() == 2);
    for (auto left : allowed)
      assert(left > std::chrono::seconds(50));
    auto big = r;
    big.app.size = 6 * 1024 * 1024; // refused as too short, after it was asked for
    allowed.clear();
    rejected([&] { stage(p, src, big); });
    assert(allowed.size() == 2 && allowed[1] > std::chrono::minutes(10) &&
           allowed[1] < std::chrono::minutes(20));
  }
  stage(p, src, r);
  assert(fs::exists(p.rescue + "inventory") && !fs::exists(p.rescue + "inventory.sig"));
  assert(!fs::exists(p.work() + "unused") && original(p) && !canUndo(p));
  assert(scan(p).changes.empty());
  finish(p, false, &r);
  assert(installed(p, r) && canUndo(p));
  assert(readFile(p.root + "/Ounce2NX.nro.prev", 64) == "legacy");
  assert(readFile(p.rescue + "original-2.bin", 64) == "legacy");
  assert(status(p).find("not confirmed") != string::npos);
  rejected([&] { check(p, src); }); // already installed
  // Rescue restores from the console's kit, and only from a signed one.
  auto report = scan(p);
  assert(!report.changes.empty());
  for (auto name : {"release.sig", "release.json", "inventory"}) {
    auto path = p.rescue + name, good = readFile(path, 8192);
    put(path, good.substr(0, good.size() - 1) + (good.back() == 'x' ? "y" : "x"));
    rejected([&] { scan(p); });
    put(path, good);
  }
  {
    // The game was copied from the PC again: another game.ini, the same title
    // and version. Another title or version is refused.
    auto path = p.root + "/games/pokopia/game.ini", good = readFile(path, 8192);
    put(path, "another profile");
    assert(!scan(p).changes.empty());
    put(path, good);
    onCard.module = "76a489f3bd3642fa5e18bd83d32c98ba";
    rejected([&] { scan(p); });
    onCard.module.clear(); // the game's files are gone
    assert(!scan(p).changes.empty());
    onCard = {"0100000000000000", updateModule, true};
    rejected([&] { scan(p); });
    onCard.title.clear(); // no game.ini, or a broken one
    rejected([&] { scan(p); });
    onCard.title = updateTitle;
  }
  {
    // Consistent in itself but naming another release: only the binding to
    // the signed manifest refuses it.
    auto path = p.rescue + "inventory", good = readFile(path, 8192);
    auto at = good.find(" 42 ");
    assert(at != string::npos);
    put(path, good.substr(0, at) + " 41 " + good.substr(at + 4));
    rejected([&] { scan(p); });
    put(path, good);
  }
  fs::rename(p.rescue + "release.sig", p.rescue + "release.sig.gone");
  rejected([&] { scan(p); });
  fs::rename(p.rescue + "release.sig.gone", p.rescue + "release.sig");
  {
    Paths copy{p.root + "-rescued", p.exefs + "-rescued", 1, p.root + "-rescued-rescue/"};
    fs::copy(p.root, copy.root, fs::copy_options::recursive);
    fs::copy(p.exefs, copy.exefs, fs::copy_options::recursive);
    fs::copy(p.rescue, copy.rescue, fs::copy_options::recursive);
    repair(copy, scan(copy));
    assert(original(copy) && scan(copy).changes.empty());
    // The journal still said "installed": the updater recognises the Rescue
    // restore (files as the kit's old ones), records it as restored, offers
    // no Undo or Keep, sets the .prev copies aside and installs again.
    assert(!canUndo(copy) && !canKeep(copy));
    assert(status(copy) == "Previous installation restored.");
    for (auto f : {copy.exefs + "/main", copy.root + "/PKP2NX.nro", copy.root + "/Ounce2NX.nro"})
      assert(!fs::exists(f + ".prev"));
    assert(original(copy) && !canUndo(copy));
    auto again = check(copy, src);
    stage(copy, src, again);
    finish(copy, false, &again);
    assert(installed(copy, again) && canUndo(copy));
    finish(copy, true);
    assert(original(copy));
    std::cout << "RESCUE_JOURNAL_PASS" << std::endl;
  }
  {
    // Not a Rescue restore: the live files are neither the old nor the new
    // ones. The journal is left alone and the card stays refused.
    Paths odd{p.root + "-odd", p.exefs + "-odd", 1, p.root + "-odd-rescue/"};
    fs::copy(p.root, odd.root, fs::copy_options::recursive);
    fs::copy(p.exefs, odd.exefs, fs::copy_options::recursive);
    fs::copy(p.rescue, odd.rescue, fs::copy_options::recursive);
    put(odd.root + "/PKP2NX.nro", "something else");
    assert(canUndo(odd));
    rejected([&] { status(odd); });
  }
  // Undo, then the same release again.
  finish(p, true);
  assert(original(p) && !canUndo(p));
  assert(status(p).find("restored") != string::npos);
  r = check(p, src);
  stage(p, src, r);
  finish(p, false, &r);
  assert(installed(p, r));
  // A newer release while that one is installed: the old copies move aside.
  sample = dir + "/mini2";
  auto r2 = check(p, src);
  assert(r2.sequence == 43);
  stage(p, src, r2);
  for (auto f : {p.exefs + "/main", p.root + "/PKP2NX.nro", p.root + "/Ounce2NX.nro"})
    assert(!fs::exists(f + ".prev"));
  finish(p, false, &r2);
  assert(installed(p, r2));
  finish(p, true); // undo goes back to the first release, not further
  assert(installed(p, r));
  stage(p, src, check(p, src));
  finish(p, false, &r2);
  assert(installed(p, r2));
  // A new shader compiler: the installed release's packs may not fit.
  sample = dir + "/mini3";
  try {
    check(p, src);
    assert(false);
  } catch (const std::runtime_error &e) {
    assert(string(e.what()).find("shader compiler") != string::npos);
  }
  // Back to an older release (test builds turned off) is allowed.
  sample = dir + "/mini";
  auto down = check(p, src);
  stage(p, src, down);
  finish(p, false, &down);
  assert(installed(p, down));
  assert(scan(p).kit.sequence == 42);
  // Lost history: the kit exists but both records are gone.
  for (auto j : {"journal.0", "journal.1"})
    fs::remove(p.work() + j);
  rejected([&] { status(p); });
  rejected([&] { check(p, src); });
  // A card set up after the rename: no Ounce2NX.nro before or after.
  {
    auto n = fresh("one-name");
    fs::remove(n.root + "/Ounce2NX.nro");
    sample = dir + "/mini";
    auto rn = check(n, src);
    stage(n, src, rn);
    finish(n, false, &rn);
    assert(installed(n, rn) && !fs::exists(n.root + "/Ounce2NX.nro.prev"));
    auto report = scan(n);
    assert(!report.changes.empty());
    finish(n, true);
    assert(!fs::exists(n.root + "/Ounce2NX.nro") &&
           readFile(n.root + "/PKP2NX.nro", 64) == "current");
  }
  // A store put only the new settings app on the card: the release brings the runtime, and Undo and
  // Rescue go back to what was there.
  {
    auto h = fresh("half");
    sample = dir + "/mini";
    const string app = readFile(sample + "/PKP2NX.nro", 256);
    put(h.root + "/PKP2NX.nro", app);
    auto rh = check(h, src);
    stage(h, src, rh);
    cuts(h, rh, false, app);
    finish(h, false, &rh);
    assert(installed(h, rh) && canUndo(h) && !status(h).empty());
    cuts(h, rh, true, app);
    Paths back{h.root + "-rescued", h.exefs + "-rescued", 1, h.rescue};
    fs::copy(h.root, back.root, fs::copy_options::recursive);
    fs::copy(h.exefs, back.exefs, fs::copy_options::recursive);
    repair(back, scan(back));
    assert(readFile(back.exefs + "/main", 128) == string(128, 'a') &&
           readFile(back.root + "/PKP2NX.nro", 256) == app);
    assert(status(back) == "Previous installation restored.");
    keep(h);
    rejected([&] { check(h, src); }); // both are there now
    // The other way round, an older app with the release's runtime: it says what to do.
    put(h.root + "/PKP2NX.nro", "older");
    try {
      check(h, src);
      assert(false);
    } catch (const std::runtime_error &e) {
      assert(string(e.what()).find("Copy PKP2NX.nro of " + rh.version) != string::npos);
    }
    std::cout << "HALF_UPDATE_PASS" << std::endl;
  }
  // An abandoned download of another release does not block the next one.
  auto q = fresh("abandon");
  sample = dir + "/mini2";
  auto other = check(q, src);
  stage(q, src, other);
  sample = dir + "/mini";
  auto first = check(q, src);
  stage(q, src, first);
  finish(q, false, &first);
  assert(installed(q, first));
  // Power cuts anywhere while staging, then the next try finishes.
  for (int cut = 1; cut < 400; ++cut) {
    auto c = fresh("stage-cut" + std::to_string(cut));
    auto pid = fork();
    assert(pid >= 0);
    if (!pid) {
      int count = 0;
      injection = [&](const char *) {
        if (++count == cut)
          _exit(42);
      };
      stage(c, src, check(c, src));
      _exit(0);
    }
    int result;
    assert(waitpid(pid, &result, 0) == pid && WIFEXITED(result));
    assert(WEXITSTATUS(result) == 0 || WEXITSTATUS(result) == 42);
    assert(original(c) && !status(c).empty());
    auto again = check(c, src);
    stage(c, src, again);
    finish(c, false, &again);
    assert(installed(c, again));
    if (WEXITSTATUS(result) == 0) {
      std::cout << "Console stage restart points " << cut - 1 << std::endl;
      break;
    }
    assert(cut < 399);
  }
  retryTests(dir, fresh, original, installed, src);
  // Power cuts while installing and undoing (the same checks as the PC's).
  auto k = fresh("console-cuts");
  auto rk = check(k, src);
  stage(k, src, rk);
  cuts(k, rk, false);
  finish(k, false, &rk);
  cuts(k, rk, true);
  folderTests(dir, fresh, installed, src);
  replacedTests(dir, fresh, installed, src);
  std::cout << "CONSOLE_UPDATE_PASS" << std::endl;
}

int main(int argc, char **argv) {
  assert(argc == 3);
  sample = argv[1];
  http();
  {
    // A console with no recovery kit (a desktop install): Rescue says there is
    // nothing to undo, not that the kit is wrong. A partial kit stays wrong.
    auto base = string(argv[2]) + "/no-kit";
    fs::remove_all(base);
    fs::create_directories(base + "/rescue");
    Paths none{base + "/root", base + "/exefs", 1, base + "/rescue/"};
    auto message = [&] {
      try {
        scan(none);
      } catch (const std::runtime_error &e) {
        return string(e.what());
      }
      return string("no error");
    };
    assert(message().rfind("Nothing to undo.", 0) == 0);
    put(none.rescue + "inventory", "rescue-v1");
    assert(message().rfind("Wrong or incomplete recovery kit.", 0) == 0);
    fs::remove_all(base);
  }
  for (string bad : {"https://test:8443/", "https://192.0.2.999:8443/",
                     "https://192.168.1.1:8443/path/", "http://127.0.0.1:8443/",
                     "https://127.0.0.1:443/"}) {
    rejected([&] { testHost({bad, "cert"}); });
  }
  Source logs{"https://127.0.0.1:8444/", "cert"};
  assert(testHost(logs, 8444) == "127.0.0.1");
  rejected([&] { testHost(logs); });
  rejected([&] { testHost({"https://127.0.0.1:8443/", "cert"}, 8444); });
  for (string phase : {"Connect", "Secure connection", "Send", "Receive"}) {
    Source net{"https://127.0.0.1:8443/", "cert"};
    assert(testHost(net) == "127.0.0.1");
    auto begin = Clock::now();
    std::thread worker([&] {
      rejected([&] { waitNetwork(net, phase, [] { return false; }); });
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    cancelled = true;
    worker.join();
    cancelled = false;
    assert(Clock::now() - begin < std::chrono::seconds(2));
    net.deadline = Clock::now() + std::chrono::milliseconds(45);
    rejected([&] { waitNetwork(net, phase, [] { return false; }); });
    assert(Clock::now() - begin < std::chrono::seconds(2));
  }
  string ghHost, ghPath;
  uint16_t ghPort = 0;
  string repoUrl = "https://github.com/" + string(updateRepo) + "/releases/latest/download/";
  parseUrl({repoUrl, ""}, ghHost, ghPort, ghPath);
  assert(ghHost == "github.com" && ghPort == 443 &&
         ghPath == "/" + string(updateRepo) + "/releases/latest/download/");
  parseUrl({"https://objects.githubusercontent.com/github-production-release-asset/123", ""},
           ghHost, ghPort, ghPath);
  assert(ghHost == "objects.githubusercontent.com" && ghPort == 443);
  rejected([&] { parseUrl({"https://evil.example.com/PKP2NX.nro", ""}, ghHost, ghPort, ghPath); });
  rejected([&] { parseUrl({"https://github.com/other/repo/releases/latest/download/", ""}, ghHost, ghPort, ghPath); });
  // Release tags are "v" + version; the payload comes from that release.
  assert(pinnedRelease(repoUrl, "PKP1.1") ==
         "https://github.com/" + string(updateRepo) + "/releases/download/vPKP1.1/");
  string fixedUrl = "https://github.com/" + string(updateRepo) + "/releases/download/vPKP1.0.1/";
  assert(pinnedRelease(fixedUrl, "PKP1.1") == fixedUrl);
  assert(pinnedRelease("https://127.0.0.1:8443/", "PKP1.1") == "https://127.0.0.1:8443/");
  // Test builds: the manifest comes from the fixed "testing" pre-release, the payload from its own tag.
  string rel = "https://github.com/" + string(updateRepo) + "/releases/";
  assert(feedBase(rel, false) == repoUrl);
  assert(feedBase(rel, true) == rel + "download/testing/");
  assert(pinnedRelease(feedBase(rel, true), "PKP1.2-pre2") == rel + "download/vPKP1.2-pre2/");
  {
    string chdir = string(argv[2]) + "/channel";
    fs::create_directories(chdir);
    Paths cp{chdir, chdir + "/exefs", 1};
    fs::remove(chdir + "/update-channel.ini");
    assert(!testingChannel(cp));
    setTestingChannel(cp, true);
    assert(testingChannel(cp));
    setTestingChannel(cp, true);
    assert(testingChannel(cp));
    setTestingChannel(cp, false);
    assert(!testingChannel(cp) && !fs::exists(chdir + "/update-channel.ini"));
    setTestingChannel(cp, false); // already off
    { FILE *f = fopen((chdir + "/update-channel.ini").c_str(), "wb"); fputs("channel=release\n", f); fclose(f); }
    assert(!testingChannel(cp));
    { FILE *f = fopen((chdir + "/update-channel.ini").c_str(), "wb"); fputs("channel=testing\r\n", f); fclose(f); }
    assert(testingChannel(cp));
    std::cout << "UPDATE_CHANNEL_PASS" << std::endl;
  }
  std::cout << "Numeric addresses, cancellation and deadlines OK" << std::endl;
  string dir = argv[2];
  assert(fs::exists(dir + "/mini"));
  Source src{repoUrl, ""};
  for (int cut = 0; cut <= 9; ++cut) {
    if (cut == 9)
      sample = dir + "/mini";
    Paths p{dir + "/" + std::to_string(cut),
            dir + "/exefs" + std::to_string(cut), cut % 2 + 1,
            dir + "/kit" + std::to_string(cut) + "/"};
    fs::create_directories(p.work());
    bool absent = cut == 7;
    // A desktop install has no override folder: the install makes it.
    if (!absent)
      fs::create_directories(p.exefs);
    else
      fs::remove_all(p.exefs);
    string runtime = p.exefs + "/main", app = p.root + "/PKP2NX.nro",
           alt = p.root + "/Ounce2NX.nro";
    string old(128, 'a');
    if (!absent)
      put(runtime, old);
    put(app, "current");
    if (!absent)
      put(alt, "legacy");
    else
      p.active = 1;
    auto review = p.work() + "review";
    fs::rename(review, review + ".missing");
    rejected([&] { check(p, src); });
    fs::rename(review + ".missing", review);
    rejected([&] { check(p, {"https://test/", "test"}); });
    for (auto path : {review + ".sig", p.rescue + "inventory.sig"}) {
      auto original = readFile(path, 64);
      put(path, string(64, 'x'));
      rejected([&] { check(p, src); });
      put(path, original);
    }
    auto r = check(p, src);
    if (!cut) {
      for (auto field : {&Release::compiler, &Release::npdm, &Release::nacp}) {
        auto other = r;
        other.*field = "unknown";
        rejected([&] { stage(p, src, other); });
      }
      for (auto name : {"shaders.pack", "shaders.sbuf", "game.ini"}) {
        auto path = p.root + "/games/pokopia/" + name;
        fs::rename(path, path + ".missing");
        rejected([&] { check(p, src); });
        fs::rename(path + ".missing", path);
      }
      noSpace = true;
      rejected([&] { stage(p, src, r); });
      noSpace = false;
      blocked = true;
      rejected([&] { stage(p, src, r); });
      blocked = false;
      corrupt = true;
      rejected([&] { stage(p, src, r); });
      corrupt = false;
      auto bad = r;
      bad.pc = true;
      rejected([&] { stage(p, src, bad); });
      bad = r;
      bad.baseline = "unknown";
      rejected([&] { stage(p, src, bad); });
      assert(!canUndo(p) && readFile(runtime, 128) == old);
    }
    stage(p, src, r);
    assert(!canUndo(p));
    if (cut == 9)
      cuts(p, r, false);
    if (cut == 0) {
      check(p, src);
      stage(p, src, r);
      noSpace = true;
      rejected([&] { finish(p, false, &r); });
      noSpace = false;
      assert(status(p).find("failed") != string::npos);
    }
    if (cut < 6) {
      int moves = 0;
      injection = [&](const char *what) {
        // The permit move is rename 1; an install has 5 more (6 total).
        if (string(what) == "before rename" && ++moves == std::min(cut + 2, 6))
          throw std::runtime_error("locked");
      };
      rejected([&] { finish(p, false, &r); });
      injection = {};
      assert(status(p).find("failed") != string::npos);
    } else {
      finish(p, false, &r);
      assert(canUndo(p));
      if (cut == 9)
        cuts(p, r, true);
      assert(digest(readFile(runtime, 16777216)) == r.runtime.hash);
      assert(digest(readFile(app, 16777216)) == r.app.hash);
      // The old name is retired: backed up as .prev, not written again.
      assert(!fs::exists(alt));
      assert(absent ? !fs::exists(alt + ".prev") : readFile(alt + ".prev", 32) == "legacy");
      assert(status(p).find("not confirmed") != string::npos);
      auto logs = p.root + "/games/pokopia/logs/";
      fs::create_directories(logs);
      string header = "runtime, based on Ounce2NX (build " + r.build +
                      ") attempt aaaaaaaaaaaaaaaa\n";
      string frame = "NVN: present 4 (texture slot 1, copied); 0 errors\ngame "
                     "stopped: exit\n";
      string tag = "\nBuild " + r.build + " attempt aaaaaaaaaaaaaaaa\n";
      put(logs + "last.log", header + frame);
      auto summary = logs + "last-summary.txt";
      assert(status(p).find("not confirmed") != string::npos);
      put(summary, "Game ran and stopped: exit at X" + tag);
      assert(status(p).find("drew frames") != string::npos);
      // Without Log Detail there is no log, only the summary.
      fs::rename(logs + "last.log", logs + "away.log");
      assert(status(p).find("choose Keep") != string::npos);
      put(summary, "The runtime itself crashed." + tag);
      assert(status(p).find("failure") != string::npos);
      put(summary, "Game ran and stopped: exit at X" + tag);
      fs::rename(logs + "away.log", logs + "last.log");
      put(logs + "last.log",
          header + frame + "runtime, based on Ounce2NX (build old)");
      assert(status(p).find("not confirmed") != string::npos);
      put(logs + "last.log", header + "NVN: present 4 (texture slot 1, no "
                                      "image);\ngame stopped: exit\n");
      assert(status(p).find("not confirmed") != string::npos);
      put(logs + "last.log", header + frame);
      for (string text :
           {"Self-test passed",
            "Game entered but the runtime did not write a final report",
            "truncated"}) {
        put(summary, text + tag);
        assert(status(p).find("not confirmed") != string::npos);
      }
      // Closed from HOME: frames in the log offer Keep, no frames do not.
      put(summary, "Game entered but the runtime did not write a final report" + tag);
      put(logs + "last.log", header + "NVN: present 4 (texture slot 1, copied); 0 errors\n");
      assert(status(p).find("choose Keep") != string::npos);
      put(logs + "last.log", header + "NVN: present 3 (texture slot 1, copied); 0 errors\n");
      assert(status(p).find("choose Keep") == string::npos);
      put(logs + "last.log", header + frame);
      put(summary, "Game ran and stopped: exit at X" + tag + "incomplete");
      assert(status(p).find("not confirmed") != string::npos);
      put(summary, "The runtime itself crashed." + tag);
      assert(status(p).find("failure") != string::npos);
      if (cut == 8) {
        fs::rename(runtime + ".prev", runtime + ".missing");
        rejected([&] { finish(p, true); });
        fs::rename(runtime + ".missing", runtime + ".prev");
      }
      if (cut == 7 || cut == 9) {
        rescueTests(p, absent);
        continue;
      }
      if (cut == 6)
        put(app, "damaged");
      finish(p, true);
    }
    assert(!canUndo(p));
    assert(readFile(app, 32) == "current");
    if (absent)
      assert(!fs::exists(runtime) && !fs::exists(alt));
    else
      assert(readFile(runtime, 128) == old && readFile(alt, 32) == "legacy");
    rejected([&] { check(p, src); });
    if (cut == 8) {
      auto j = p.work() + "journal.";
      put(j + "0", string(1100, 'a'));
      // One torn journal: the other is used. Here that one says "undo" with
      // the old files back in place, so status records the undo as done.
      assert(status(p) == "Previous installation restored.");
      put(j + "0", string(1100, 'a'));
      put(j + "1", "torn");
      rejected([&] { status(p); });
      rejected([&] { check(p, src); });
    }
  }
  std::cout
      << "HTTP framing, signed package, bad inputs, rollback and replay OK\n";
  consoleTests(dir);
}
