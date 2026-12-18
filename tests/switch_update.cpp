// Native exercise of the same parser and installation code as the console.
// Run via scripts/test-switch-update.sh. All writes go to a fresh ignored tree.
#include "update.hpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using namespace swupd;
static bool corrupt, noSpace, blocked;
static string sample;
void swupd::get(const Source &, const string &name, size_t limit,
                const Sink &sink) {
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

int main(int argc, char **argv) {
  assert(argc == 3);
  sample = argv[1];
  http();
  string dir = argv[2];
  assert(fs::is_empty(dir));
  Source src{"https://test/", "test"};
  for (int cut = 0; cut <= 8; ++cut) {
    Paths p{dir + "/" + std::to_string(cut),
            dir + "/exefs" + std::to_string(cut), cut % 2 + 1};
    fs::create_directories(p.work());
    fs::create_directories(p.exefs);
    string runtime = p.exefs + "/main", app = p.root + "/PKP2NX.nro",
           alt = p.root + "/Ounce2NX.nro";
    string old(128, 'a');
    bool absent = cut == 7;
    if (!absent)
      put(runtime, old);
    put(app, "current");
    if (!absent)
      put(alt, "legacy");
    else
      p.active = 1;
    rejected([&] { check(p, src); });
    put(p.work() + "baseline", string("local-v1\n") +
                                   (absent ? "-" : digest(old)) + "\n" +
                                   digest("current") + "\n" +
                                   (absent ? "-" : digest("legacy")) + "\n");
    auto r = check(p, src);
    if (!cut) {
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
    assert(canUndo(p));
    if (cut < 7) {
      // Simulate loss of power after each possible rename boundary.
      int i = 0;
      for (auto path :
           {p.active == 1 ? alt : app, p.active == 1 ? app : alt, runtime}) {
        if (i++ < cut)
          fs::rename(path, path + ".prev");
        if (i++ < cut)
          fs::rename(path == runtime ? p.work() + "main.part" : path + ".part",
                     path);
      }
    } else {
      finish(p, false);
      assert(digest(readFile(runtime, 16777216)) == r.runtime.hash);
      assert(digest(readFile(app, 16777216)) == r.app.hash);
      assert(digest(readFile(alt, 16777216)) == r.app.hash);
      assert(status(p).find("not confirmed") != string::npos);
      auto logs = p.root + "/games/pokopia/logs/";
      fs::create_directories(logs);
      put(logs + "last.log",
          "runtime, based on Ounce2NX (build " + r.build +
              ")\nNVN: present 4 (texture slot 1, copied); 0 errors\n");
      assert(status(p).find("drew frames") != string::npos);
      if (cut == 8) {
        fs::rename(runtime + ".prev", runtime + ".missing");
        rejected([&] { finish(p, true); });
        fs::rename(runtime + ".missing", runtime + ".prev");
      }
    }
    finish(p, true);
    assert(!canUndo(p));
    assert(readFile(app, 32) == "current");
    if (absent)
      assert(!fs::exists(runtime) && !fs::exists(alt));
    else
      assert(readFile(runtime, 128) == old && readFile(alt, 32) == "legacy");
    rejected([&] { check(p, src); });
  }
  std::cout
      << "HTTP framing, signed package, bad inputs, rollback and replay OK\n";
}
