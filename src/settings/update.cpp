#include "update.hpp"
#include "optional/monocypher-ed25519.h"
#include "rescue.hpp"
#include "verification.hpp"
extern "C" {
#include "o2n/codec.h"
#include "o2n/sdroot.h"
}
#include <array>
#include <cerrno>
#include <cstdio>
#include <map>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace swupd {
std::atomic_bool cancelled{false};
std::atomic<size_t> progressBytes{0}, progressTotal{0};
#ifndef __SWITCH__
std::function<void(const char *)> injection;
static void point(const char *name) {
  if (injection)
    injection(name);
}
#else
static void point(const char *) {}
#endif
static constexpr size_t maxFile = 16 * 1024 * 1024;
static const char *invalid = "Invalid update description.";
static const char *storage =
    "Check SD space and write access. Reopen Updates to recover.";
static const char *conflict =
    "Unexpected installation or backup. Keep files and use PC recovery.";
static const char *hexchars = "0123456789abcdef";

static string hex(const unsigned char *bytes, size_t size) {
  string out;
  for (size_t i = 0; i < size; ++i) {
    out += hexchars[bytes[i] >> 4];
    out += hexchars[bytes[i] & 15];
  }
  return out;
}

string digest(const string &data) {
  unsigned char hash[32];
  o2n_sha256(data.data(), data.size(), hash);
  return hex(hash, 32);
}

// The signer emits just one JSON form. Reject reordering, duplicates, escapes,
// extra keys and out-of-range sizes. Never interpret a network string as a
// path.
class Reader {
  const string &s;
  size_t pos = 0;

public:
  explicit Reader(const string &in) : s(in) {}
  void take(const string &literal) {
    require(s.compare(pos, literal.size(), literal) == 0, invalid);
    pos += literal.size();
  }
  string value(size_t max = 384) {
    take("\"");
    size_t start = pos;
    while (pos < s.size() && s[pos] != '"') {
      unsigned char ch = s[pos++];
      require(ch >= 32 && ch < 127 && ch != '\\' && pos - start <= max,
              invalid);
    }
    take("\"");
    return s.substr(start, pos - start - 1);
  }
  string hash(size_t len) {
    auto v = value(len);
    require(v.size() == len && digits(v, hexchars), invalid);
    return v;
  }
  unsigned number(unsigned max) {
    require(pos < s.size() && s[pos] != '0', invalid);
    uint64_t v = 0;
    while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9') {
      v = v * 10 + s[pos++] - '0';
      require(v <= max, invalid);
    }
    require(v > 0, invalid);
    return unsigned(v);
  }
  File file(const string &name) {
    take("{\"name\":\"" + name + "\",\"size\":");
    auto size = number(maxFile);
    take(",\"sha256\":");
    auto sum = hash(64);
    take("}");
    return {name, size, sum};
  }
  Release parse(bool prod = false) {
    Release r{};
    take("{\"schema\":2,\"product\":\"PKP2NX\",\"channel\":\"");
    take(prod ? "prod" : "test");
    take("\",\"title_id\":\"" + string(updateTitle) + "\",\"sequence\":");
    r.sequence = number(2147483647);
    take(",\"version\":");
    r.version = value(48);
    require(digits(r.version, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUV"
                              "WXYZ0123456789._-") &&
                r.version[0] != '.' && r.version[0] != '-',
            invalid);
    take(",\"commit\":");
    hash(40);
    take(",\"notes\":");
    r.notes = value();
    take(",\"pc_required\":");
    r.pc = s.compare(pos, 4, "true") == 0;
    take(r.pc ? "true" : "false");
    take(",\"pc_reason\":");
    r.reason = value();
    take(",\"compatibility\":{\"game\":\"" + string(updateGame) +
         "\",\"baseline\":");
    r.baseline = value(48);
    take(",\"pack\":\"O2NSHPK1\",\"module\":\"" + string(updateModule) +
         "\",\"compiler\":");
    r.compiler = hash(64);
    take(",\"npdm\":");
    r.npdm = hash(64);
    take(",\"nacp\":");
    r.nacp = hash(64);
    take(",\"side_files\":\"review-v2\"},\"runtime_build_id\":");
    r.build = hash(16);
    take(",\"files\":[");
    r.runtime = file("pkp2nx-game.nso");
    take(",");
    r.app = file("PKP2NX.nro");
    take("]}");
    require(pos == s.size(), invalid);
    return r;
  }
};

Release authenticate(const string &msg, const string &sig, bool prod) {
  require(!prod || updateProdReady, "This build has no release key.");
#ifdef PKP_RELEASE_ONLY
  require(prod, "Release updates only. Use the PC.");
  const unsigned char *key = updateProdKey;
#else
  const unsigned char *key = prod ? updateProdKey : updateKey;
#endif
  require(msg.size() <= 8192 && sig.size() == 64 &&
              crypto_ed25519_check(
                  reinterpret_cast<const uint8_t *>(sig.data()), key,
                  reinterpret_cast<const uint8_t *>(msg.data()),
                  msg.size()) == 0,
          "Signature check failed. No update installed.");
  auto r = Reader(msg).parse(prod);
  r.prod = prod;
  r.msg = msg;
  r.sig = sig;
  return r;
}

static bool exists(const string &path);
struct CloseFile {
  void operator()(FILE *f) const { fclose(f); }
};
using Handle = std::unique_ptr<FILE, CloseFile>;
static Handle openFile(const string &path, const char *mode) {
  if (mode[0] == 'w')
    (void)exists(path);
  Handle h(fopen(path.c_str(), mode));
  require(bool(h), storage);
  return h;
}

static void flush(Handle &h) {
  point("before flush");
  require(fflush(h.get()) == 0 && fsync(fileno(h.get())) == 0, storage);
  point("after flush");
  point("before close");
  require(fclose(h.release()) == 0, storage);
  point("after close");
}

static bool exists(const string &path) {
  struct stat st{};
#ifdef __SWITCH__
  int rc = stat(path.c_str(), &st);
#else
  int rc = lstat(path.c_str(), &st);
#endif
  if (rc == 0) {
    require(S_ISREG(st.st_mode), conflict);
    return true;
  }
  require(errno == ENOENT, storage);
  return false;
}

static void consume(const string &path, size_t limit, const Sink &sink) {
  auto h = openFile(path, "rb");
  // Past stdio, which asks the console for 1 KiB at a time: a program took seconds.
  std::vector<char> buf(256 * 1024);
  ssize_t n;
  while ((n = read(fileno(h.get()), buf.data(), buf.size())) > 0) {
    require(size_t(n) <= limit, "File too large for the updater.");
    sink(buf.data(), size_t(n));
    limit -= size_t(n);
  }
  require(n == 0, storage);
}

string readFile(const string &path, size_t limit) {
  string data;
  consume(path, limit, [&](auto ptr, size_t n) { data.append(ptr, n); });
  return data;
}

// What look() has read so far. Only there: every step that changes files reads them anew.
static thread_local std::map<string, string> *seen;

static string freshFingerprint(const string &path);
static string fingerprint(const string &path) {
  if (!seen)
    return freshFingerprint(path);
  auto known = seen->find(path);
  if (known == seen->end())
    known = seen->emplace(path, freshFingerprint(path)).first;
  return known->second;
}

static string freshFingerprint(const string &path) {
  if (!exists(path))
    return "-";
  O2nSha256 ctx;
  o2n_sha256_init(&ctx);
  consume(path, maxFile,
          [&](auto bytes, size_t n) { o2n_sha256_update(&ctx, bytes, n); });
  unsigned char hash[32];
  o2n_sha256_final(&ctx, hash);
  return hex(hash, 32);
}

static string prefix(const string &path, size_t skip, size_t count) {
  auto h = openFile(path, "rb");
  string data(count, '\0');
  require(!fseek(h.get(), skip, SEEK_SET) &&
              fread(data.data(), 1, count, h.get()) == count,
          conflict);
  return data;
}

static string bootLog(const Paths &p) {
  return p.root + "/games/pokopia/logs/last.log";
}

static string logHash(const Paths &p) {
  try {
    return fingerprint(bootLog(p));
  } catch (...) {
    return "-";
  }
}

// The time a file may take, from its size: enough at 8 KiB/s. A connection
// that brings nothing ends much sooner (waitNetwork).
static Clock::time_point deadlineFor(size_t size) {
  return Clock::now() + std::chrono::seconds(60 + size / (8 * 1024));
}

static void download(Source src, const File &file, const string &dest) {
  auto h = openFile(dest, "wb");
  src.deadline = deadlineFor(file.size);
  size_t left = file.size;
  O2nSha256 ctx;
  o2n_sha256_init(&ctx);
  get(src, file.name, file.size, [&](auto data, size_t n) {
    require(!cancelled && n <= left && fwrite(data, 1, n, h.get()) == n,
            storage);
    o2n_sha256_update(&ctx, data, n);
    left -= n;
    progressBytes += n;
  });
  flush(h);
  unsigned char result[32];
  o2n_sha256_final(&ctx, result);
  require(!left && hex(result, 32) == file.hash &&
              fingerprint(dest) == file.hash,
          "Download incomplete or damaged. Retry.");
}

// Two alternating records. Paths are constructed here, never loaded from disk.
// The three old and new hashes make each rename restartable at either boundary.
struct Record {
  unsigned gen = 0, seq = 0;
  string state = "empty", build, log, summary;
  std::array<string, 3> old, fresh;
  string body() const {
    string s = std::to_string(gen) + " " + std::to_string(seq) + " " + state +
               " " + build + " " + log + " " + summary;
    for (auto &h : old)
      s += " " + h;
    for (auto &h : fresh)
      s += " " + h;
    return s;
  }
};
static string journal(const Paths &p, int slot) {
  return p.work() + "journal." + std::to_string(slot);
}
static Record load(const Paths &p) {
  Record best;
  bool found = false;
  for (int slot = 0; slot < 2; ++slot) {
    Record r;
    try {
      auto f = journal(p, slot);
      if (!exists(f))
        continue;
      found = true;
      auto raw = readFile(f, 1024);
      if (raw.size() <= 64 || digest(raw.substr(64)) != raw.substr(0, 64))
        continue;
      char a[16], b[17], h[8][65];
      if (sscanf(raw.c_str() + 64,
                 "%u %u %15s %16s %64s %64s %64s %64s %64s %64s %64s %64s",
                 &r.gen, &r.seq, a, b, h[0], h[1], h[2], h[3], h[4], h[5], h[6],
                 h[7]) != 12)
        continue;
      r.state = a;
      r.build = b;
      r.log = h[0];
      r.summary = h[1];
      for (int i = 0; i < 3; i++) {
        r.old[i] = h[2 + i];
        r.fresh[i] = h[5 + i];
      }
      if (r.body() != raw.substr(64) || !r.seq || !r.gen ||
          r.gen >= 0xfffffffe || r.gen % 2 != unsigned(slot) ||
          r.build.size() != 16 || !digits(r.build, hexchars))
        continue;
      for (auto &sum : h)
        require(string(sum) == "-" ||
                    (string(sum).size() == 64 && digits(sum, hexchars)),
                conflict);
    } catch (const std::runtime_error &) {
      found = true;
      continue;
    }
    if (best.gen)
      require(best.gen + 1 == r.gen || r.gen + 1 == best.gen, conflict);
    if (r.gen > best.gen)
      best = r;
  }
  require(!found || best.gen, conflict);
  return best;
}

static void save(const Paths &p, Record &r, const string &state) {
  point("before record");
  require(r.gen < 0xfffffffd, conflict);
  r.state = state;
  bool first = !r.gen;
  ++r.gen;
  auto dest = journal(p, r.gen % 2);
  auto data = r.body();
  data = digest(data) + data;
  // The first record of a card has no other to fall back on: it appears
  // whole or not at all, so a cut before it leaves a card with no history.
  auto target = first ? p.work() + "journal.new" : dest;
  auto h = openFile(target, "wb");
  point("before write");
  require(fwrite(data.data(), 1, data.size(), h.get()) == data.size(), storage);
  point("after write");
  flush(h);
  require(readFile(target, 1024) == data, storage);
  if (first) {
    require(!exists(dest), conflict);
    point("before rename");
    require(rename(target.c_str(), dest.c_str()) == 0, storage);
    point("after rename");
  }
  point("after record");
}

struct Targets {
  std::array<string, 3> live, part;
  explicit Targets(const Paths &p) {
    live = {p.exefs + "/main", p.root + "/PKP2NX.nro",
            p.root + "/Ounce2NX.nro"};
    part = {p.work() + "main.part", live[1] + ".part", live[2] + ".part"};
  }
};

// The recovery kit's files (Paths::rescue also holds the Rescue app itself).
static const char *kitFiles[] = {"inventory",      "inventory.sig",
                                 "release.json",   "release.sig",
                                 "original-0.bin", "original-1.bin",
                                 "original-2.bin"};

// A PC-provisioned card has a one-use permit, unused or spent, and keeps the
// PC's rules; every other card provisions its own updates (consoleCompatible).
static bool pcProvisioned(const Paths &p) {
  return exists(p.work() + "unused") || exists(p.work() + "spent");
}

static bool sameRelease(const Record &last, const Release &r) {
  return (last.state == "fetch" || last.state == "ready") &&
         last.seq == r.sequence && last.fresh[0] == r.runtime.hash &&
         last.fresh[1] == r.app.hash && last.build == r.build;
}

// No previous update, or one that is finished: installed (pending), undone,
// failed, closed, or a download of another release that never installed.
static bool cycleOpen(const Paths &p, const Record &last) {
  if (last.state == "empty")
    return !exists(p.work() + "spent") && !exists(p.rescue + "inventory");
  return last.state == "pending" || last.state == "undone" ||
         last.state == "failed" || last.state == "closed" ||
         last.state == "fetch" || last.state == "ready";
}

static void consoleCompatible(const Paths &p, const Release &r,
                              const Record &last) {
  require(r.prod && !r.msg.empty() && r.sig.size() == 64,
          "Test-server updates need the PC.");
  require(r.baseline == "local-v1", "Use the PC to verify this installation.");
  bool resume = sameRelease(last, r);
  require(resume || cycleOpen(p, last),
          last.state == "empty"
              ? "History missing. Open PKP2NX Rescue or use the PC."
              : "Undo or finish the previous update first.");
  preflight(p);
  Targets files(p);
  require(p.active == 1 || p.active == 2, conflict);
  require(exists(files.live[p.active]), conflict);
  std::array<string, 3> live;
  for (int i = 0; i < 3; i++)
    live[i] = fingerprint(files.live[i]);
  // One of the two may be here already. The app without its runtime (a
  // homebrew store replaces only the app): the install brings the runtime.
  if (exists(files.live[0]))
    require(hex(reinterpret_cast<const unsigned char *>(
                    prefix(files.live[0], 64, 8).data()),
                8) != r.build,
            live[1] == r.app.hash
                ? "This version is already installed."
                : "The game is already this version, but this app is not. "
                  "Copy PKP2NX.nro of " + r.version +
                      " to the console, or copy the game again with the "
                      "desktop app.");
  if (resume) {
    for (int i = 0; i < 3; i++)
      require(live[i] == last.old[i] && !exists(files.live[i] + ".prev"),
              conflict);
    if (last.state == "ready") {
      auto kit = inspectKit(p);
      require(!exists(p.rescue + "inventory.sig") &&
                  kit.sequence == r.sequence && kit.to == r.build &&
                  kit.fresh[0] == r.runtime.hash && kit.fresh[1] == r.app.hash &&
                  kit.old == last.old,
              conflict);
    }
    return;
  }
  // Shader packs record no compiler, so they are trusted to fit the runtime
  // they were installed with. When the installed runtime is the release this
  // console installed last, a different compiler needs rebuilt packs.
  if (exists(p.rescue + "release.json") && exists(p.rescue + "release.sig")) {
    try {
      auto before = authenticate(readFile(p.rescue + "release.json", 8192),
                                 readFile(p.rescue + "release.sig", 64), true);
      if (live[0] == before.runtime.hash)
        require(before.compiler == r.compiler, "compiler");
    } catch (const std::runtime_error &e) {
      require(string(e.what()) != "compiler",
              "PC needed. This version has a new shader compiler: rebuild the "
              "shader packs with the desktop app and install it from there.");
    }
  }
}

// The folder rename (o2n/sdroot.h). Releases before this one run from
// /switch/ounce2nx only: once the folder is /switch/pkp2nx, none of them may
// be installed (and none can come back by Undo: the rename waits for that).
static constexpr unsigned firstNewFolderSequence = 3;
static bool endsWith(const string &s, const string &tail) {
  return s.size() >= tail.size() &&
         !s.compare(s.size() - tail.size(), tail.size(), tail);
}
static string moveFlag(const Paths &p) {
  return p.root + "/" + O2N_SD_MOVE_OK;
}
// Any change to the installed files withdraws the permission first.
static void withdrawMove(const Paths &p) {
  if (exists(moveFlag(p)))
    require(!remove(moveFlag(p).c_str()), storage);
}

static void compatible(const Paths &p, const Release &r, const Record &last) {
  require(!r.pc, "PC needed. " + r.reason);
  require(!endsWith(p.root, "/pkp2nx") ||
              r.sequence >= firstNewFolderSequence,
          "This version is older than the /switch/pkp2nx folder and cannot "
          "run from it.");
  if (!pcProvisioned(p)) {
    consoleCompatible(p, r, last);
    return;
  }
  require(!exists(p.work() + "spent") && exists(p.work() + "unused") &&
              readFile(p.work() + "unused", 24) ==
                  std::to_string(r.sequence) + "\n",
          "Already attempted or history missing. Use the PC.");
  require(last.state == "empty" ||
              ((last.state == "fetch" || last.state == "ready") &&
               last.seq == r.sequence && last.fresh[0] == r.runtime.hash &&
               last.fresh[1] == r.app.hash),
          "Undo or recover the previous test first.");
  require(r.baseline == "local-v1", "Use the PC to verify this installation.");
  preflight(p);
  Targets files(p);
  auto kit = inspectKit(p);
  require(kit.sequence == r.sequence && kit.to == r.build &&
              kit.fresh[0] == r.runtime.hash && kit.fresh[1] == r.app.hash,
          conflict);
  for (int i = 0; i < 3; i++)
    require(fingerprint(files.live[i]) == kit.old[i], conflict);
  for (const auto &f : files.live)
    require(!exists(f + ".prev"), conflict);
  const char *pc =
      "PC needed. Check installed metadata, compiler and pack files.";
  auto review = p.work() + "review";
  require(exists(review) && exists(review + ".sig"), pc);
  auto body = readFile(review, 2048), sig = readFile(review + ".sig", 64);
  require(sig.size() == 64 &&
              crypto_ed25519_check(
                  reinterpret_cast<const uint8_t *>(sig.data()), evidenceKey,
                  reinterpret_cast<const uint8_t *>(body.data()),
                  body.size()) == 0,
          pc);
  string expected = "review-v2\n" + fingerprint(p.rescue + "inventory") + "\n" +
                    r.compiler + "\n" + r.npdm + "\n" + r.nacp + "\n";
  for (string name :
       {"shaders.pack", "shaders.1.pack", "shaders.2.pack", "shaders.3.pack",
        "shaders.4.pack", "shaders.5.pack", "shaders.6.pack", "shaders.7.pack",
        "shaders.fix.pack", "shaders.sbuf", "shaders.gsfold", "movies.pack"}) {
    auto path = p.root + "/games/pokopia/" + name;
    if (!exists(path)) {
      expected += "-\n";
      continue;
    }
    struct stat st{};
    require(!stat(path.c_str(), &st) && st.st_size >= 8, pc);
    size_t n = st.st_size < 4096 ? st.st_size : 4096;
    expected += std::to_string(st.st_size) + " " +
                digest(prefix(path, 0, n) + prefix(path, st.st_size - n, n)) +
                "\n";
  }
  require(body == expected, pc);
  require(p.active == 1 || p.active == 2, conflict);
  require(exists(files.live[p.active]), conflict);
  if (exists(files.live[0]))
    require(hex(reinterpret_cast<const unsigned char *>(
                    prefix(files.live[0], 64, 8).data()),
                8) != r.build,
            "Same runtime build. Use a different test baseline.");
}

static Record loadReconciled(const Paths &p);

Release check(const Paths &p, const Source &src) {
  string msg, sig;
  const string name = "pkp2nx-switch-update.json";
  get(src, name, 8192, [&](auto b, size_t n) { msg.append(b, n); });
  get(src, name + ".sig", 64, [&](auto b, size_t n) { sig.append(b, n); });
  auto r = authenticate(msg, sig, src.ca.empty());
  if (!r.pc)
    compatible(p, r, loadReconciled(p));
  return r;
}

// GitHub release tags are "v" + version (vPKP1.0.1, vPKP1.1). Fetch the
// payload from the release the signed manifest names, never from whatever
// "latest" points at by then.
string pinnedRelease(const string &base, const string &version) {
  for (const char *feed : {"/latest/download/", "/download/testing/"}) {
    auto i = base.find(feed);
    if (i != string::npos)
      return base.substr(0, i) + "/download/v" + version + "/";
  }
  return base;
}

// The test-build channel lives in its own file: the update.ini reader of
// older settings apps turns updates off on any line it does not know.
static string channelFile(const Paths &p) { return p.root + "/update-channel.ini"; }

bool testingChannel(const Paths &p) {
  FILE *f = fopen(channelFile(p).c_str(), "rb");
  if (!f)
    return false;
  char buf[64] = {};
  size_t n = fread(buf, 1, sizeof buf - 1, f);
  fclose(f);
  string s(buf, n);
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
    s.pop_back();
  return s == "channel=testing";
}

void setTestingChannel(const Paths &p, bool on) {
  string path = channelFile(p);
  if (!on) {
    require(remove(path.c_str()) == 0 || errno == ENOENT,
            "Cannot save the test build setting.");
    return;
  }
  string tmp = path + ".tmp";
  FILE *f = fopen(tmp.c_str(), "wb");
  require(f, "Cannot save the test build setting.");
  bool ok = fputs("channel=testing\n", f) >= 0;
  ok = fclose(f) == 0 && ok;
  remove(path.c_str());
  require(ok && rename(tmp.c_str(), path.c_str()) == 0, "Cannot save the test build setting.");
}

// Where the signed manifest is read: the newest full release, or the fixed
// "testing" pre-release that holds the newest test build's manifest.
string feedBase(const string &releasesPrefix, bool testing) {
  return releasesPrefix + (testing ? "download/testing/" : "latest/download/");
}

static string retained(const Paths &, int);
static void moveFile(const string &, const string &);
static void verifySet(const Targets &, const Record &, bool);

static string aside(const Paths &p, const string &name) {
  for (int n = 0; n < 128; ++n) {
    auto dest = p.work() + "kept-" + std::to_string(n) + "-" + name;
    if (!exists(dest))
      return dest;
  }
  throw std::runtime_error(conflict);
}

// Old kit files move into updates/, never deleted: the Rescue app stays.
static void kitAside(const Paths &p) {
  for (auto name : kitFiles)
    if (exists(p.rescue + name))
      moveFile(p.rescue + name, aside(p, name));
}

static void writeFile(const string &path, const string &data) {
  auto h = openFile(path, "wb");
  require(fwrite(data.data(), 1, data.size(), h.get()) == data.size(), storage);
  flush(h);
}

// Ends a finished update so that a new one can start: the previous
// version's .prev copies and kit move aside into updates/.
static void closeCycle(const Paths &p, Record &tx) {
  Targets f(p);
  if (tx.state == "pending" || tx.state == "undone" || tx.state == "failed" ||
      tx.state == "fetch" || tx.state == "ready") {
    verifySet(f, tx, tx.state == "pending");
    save(p, tx, "closed");
  }
  require(tx.state == "empty" || tx.state == "closed", conflict);
  for (int i = 0; i < 3; i++) {
    if (exists(f.live[i] + ".prev"))
      moveFile(f.live[i] + ".prev", retained(p, i));
    if (exists(f.part[i]))
      moveFile(f.part[i], retained(p, i));
  }
}

// Whether the kit on the card is the console's own, whole, and the one for
// this update; throws when it is none. inspectKit reads and checks all of it,
// as Rescue does.
static bool kitIsFor(const Paths &p, const Release &r, const Record &tx) {
  auto kit = inspectKit(p);
  return !exists(p.rescue + "inventory.sig") &&
         readFile(p.rescue + "release.json", 8192) == r.msg &&
         kit.sequence == r.sequence && kit.to == r.build &&
         kit.old == tx.old && kit.fresh == tx.fresh;
}

// The console's own recovery kit, as the PC's (rescue.cpp inspectKit) but
// bound to the signed manifest instead of a PC signature. Written after the
// "fetch" record, so an interrupted kit is rewritten on the next try. A whole
// one stays as it is: another try of the same update needs no second copy.
static void writeKit(const Paths &p, const Release &r, const Record &tx) {
  try {
    if (kitIsFor(p, r, tx))
      return;
  } catch (const std::runtime_error &) {
    // None yet, or not whole.
  }
  kitAside(p);
  require(!mkdir(p.rescue.c_str(), 0777) || errno == EEXIST, storage);
  Targets f(p);
  size_t bytes = r.msg.size() + 1024;
  std::array<size_t, 3> size{};
  for (int i = 0; i < 3; i++) {
    struct stat st{};
    if (tx.old[i] != "-") {
      require(!stat(f.live[i].c_str(), &st), storage);
      size[i] = st.st_size;
      bytes += size[i];
    }
  }
  space(bytes);
  auto game = fingerprint(p.root + "/games/pokopia/game.ini");
  require(game != "-", "Set up the game on the PC first.");
  string from = "-";
  if (tx.old[0] != "-")
    from = hex(reinterpret_cast<const unsigned char *>(
                   prefix(f.live[0], 64, 8).data()),
               8);
  string inventory = "rescue-v1 " + string(updateTitle) + " " +
                     string(updateGame) + " " + string(updateModule) + " " +
                     game + " " + std::to_string(r.sequence) + " " + from +
                     " " + r.build + "\n";
  for (int i = 0; i < 3; i++) {
    if (tx.old[i] != "-") {
      auto copy = p.rescue + "original-" + std::to_string(i) + ".bin";
      auto h = openFile(copy, "wb");
      consume(f.live[i], maxFile, [&](auto b, size_t n) {
        require(fwrite(b, 1, n, h.get()) == n, storage);
      });
      flush(h);
      require(fingerprint(copy) == tx.old[i], conflict);
    }
    inventory += std::to_string(i) + " " + std::to_string(size[i]) + " " +
                 tx.old[i] + " " + tx.fresh[i] + "\n";
  }
  writeFile(p.rescue + "release.json", r.msg);
  writeFile(p.rescue + "release.sig", r.sig);
  writeFile(p.rescue + "inventory.part", inventory);
  moveFile(p.rescue + "inventory.part", p.rescue + "inventory");
  require(kitIsFor(p, r, tx), conflict);
}

void stage(const Paths &p, const Source &src, const Release &r) {
  progressBytes = 0;
  progressTotal = r.runtime.size + r.app.size;
  auto tx = loadReconciled(p);
  compatible(p, r, tx);
  withdrawMove(p);
  Targets f(p);
  // What an earlier try downloaded, broken or never installed. In these two
  // states no .part is anything else, and nothing goes back to one.
  if (tx.state == "fetch" || tx.state == "ready")
    for (auto &part : f.part)
      if (exists(part)) {
        point("before remove");
        require(!remove(part.c_str()), storage);
        point("after remove");
      }
  space(r.runtime.size + 2 * r.app.size);
  bool console = !pcProvisioned(p);
  bool resume = sameRelease(tx, r);
  if (console) {
    require(!mkdir(p.work().c_str(), 0777) || errno == EEXIST, storage);
    if (!resume)
      closeCycle(p, tx);
  }
  auto payload = src;
  if (src.ca.empty())
    payload.base = pinnedRelease(payload.base, r.version);
  for (int i = 0; i < 3; i++) {
    require(!exists(f.part[i]), conflict);
    tx.old[i] = fingerprint(f.live[i]);
  }
  // The settings app has one name now: an old Ounce2NX.nro is backed up
  // (.prev, and in the kit) and removed by the install; Undo and Rescue
  // put it back.
  tx.fresh = {r.runtime.hash, r.app.hash, "-"};
  tx.seq = r.sequence;
  tx.build = r.build;
  tx.log = logHash(p);
  tx.summary = fingerprint(p.root + "/games/pokopia/logs/last-summary.txt");
  save(p, tx, "fetch");
  if (console)
    writeKit(p, r, tx);
  download(payload, r.runtime, f.part[0]);
  download(payload, r.app, f.part[1]);
  require(prefix(f.part[0], 0, 4) == "NSO0" &&
              prefix(f.part[1], 16, 4) == "NRO0" &&
              hex(reinterpret_cast<const unsigned char *>(
                      prefix(f.part[0], 64, 8).data()),
                  8) == r.build,
          invalid);
  compatible(p, r, tx);
  // The settings app has one name now: an old Ounce2NX.nro is backed up
  // (.prev, and in the kit) and removed by the install; Undo and Rescue
  // put it back.
  tx.fresh = {r.runtime.hash, r.app.hash, "-"};
  for (int i = 0; i < 3; ++i) {
    require(fingerprint(f.part[i]) == tx.fresh[i], storage);
    require(tx.old[i] == fingerprint(f.live[i]), conflict);
  }
  tx.log = logHash(p);
  tx.summary = fingerprint(p.root + "/games/pokopia/logs/last-summary.txt");
  tx.build = r.build;
  tx.seq = r.sequence;
  require(!cancelled, "Canceled.");
  save(p, tx, "ready");
}

static bool damaged(const string &path, int index) {
  struct stat st{};
  require(!stat(path.c_str(), &st), storage);
  return st.st_size < 128 ||
         prefix(path, index ? 16 : 0, 4) != (index ? "NRO0" : "NSO0");
}

// Retained files always have a fresh name, even after a cancelled retry.
static string retained(const Paths &p, int index) {
  for (int n = 0; n < 128; ++n) {
    auto dest = p.work() + "retained-" + std::to_string(index) + "-" +
                std::to_string(n);
    if (!exists(dest))
      return dest;
  }
  throw std::runtime_error(conflict);
}

static void moveFile(const string &a, const string &b) {
  require(exists(a) && !exists(b), conflict);
  if (seen)
    seen->clear();
  point("before rename");
  require(rename(a.c_str(), b.c_str()) == 0, storage);
  point("after rename");
}

static void verifySet(const Targets &f, const Record &tx, bool installed) {
  point("before verify");
  for (int i = 0; i < 3; i++) {
    require(fingerprint(f.live[i]) == (installed ? tx.fresh[i] : tx.old[i]),
            conflict);
    require(fingerprint(f.live[i] + ".prev") == (installed ? tx.old[i] : "-"),
            conflict);
  }
  point("after verify");
}

// PKP2NX Rescue puts an update's old files back from its kit and leaves the
// journal and the .prev copies alone (rescue.cpp has no part in the updater's
// state), so the journal still says "installed" and every later step refused
// the card. When the live files are exactly the journal's old ones, each .prev
// holds the same or is gone, and the kit on the card is this update's, it was
// a Rescue restore: it is recorded as "undone" and the .prev copies move
// aside into updates/ (never deleted).
static bool rescuedBack(const Paths &p, const Record &tx) {
  if (tx.state != "pending" && tx.state != "install" && tx.state != "undo")
    return false;
  Targets f(p);
  bool differs = false;
  for (int i = 0; i < 3; i++) {
    auto live = fingerprint(f.live[i]), prev = fingerprint(f.live[i] + ".prev");
    if (live != tx.old[i] || (prev != "-" && prev != tx.old[i]))
      return false;
    differs |= tx.old[i] != tx.fresh[i];
  }
  if (!differs)
    return false;
  try {
    auto kit = inspectKit(p);
    return kit.old == tx.old && kit.fresh[0] == tx.fresh[0] &&
           kit.fresh[1] == tx.fresh[1] && kit.sequence == tx.seq &&
           kit.to == tx.build;
  } catch (const std::runtime_error &) {
    return false;
  }
}

// Another version came from the PC or a store after an update here: the live
// files are whole programs, but not the set the journal knows. Undo and Keep
// can't use such files, and the next update needs neither. What is missing or
// damaged is no such copy, except the runtime: installing the game's title
// puts it aside (install.cpp). An interrupted install or Undo stays as it is.
static bool replacedOutside(const Paths &p, const Record &tx) {
  const bool pending = tx.state == "pending";
  if (!pending && tx.state != "undone" && tx.state != "failed" &&
      tx.state != "fetch" && tx.state != "ready")
    return false;
  Targets f(p);
  const auto &known = pending ? tx.fresh : tx.old;
  bool differs = false;
  for (int i = 0; i < 3; i++) {
    auto live = fingerprint(f.live[i]), prev = fingerprint(f.live[i] + ".prev");
    if (prev != "-" && (!pending || prev != tx.old[i]))
      return false;
    if (live == known[i])
      continue;
    if (live == "-" ? i == 1 : damaged(f.live[i], i))
      return false;
    differs = true;
  }
  return differs;
}

// The state that a finished update really has when its files were changed
// without the updater; null when the journal is right.
static const char *changedTo(const Paths &p, const Record &tx) {
  return rescuedBack(p, tx) ? "undone" : replacedOutside(p, tx) ? "closed" : nullptr;
}

static Record loadReconciled(const Paths &p) {
  auto tx = load(p);
  const char *state = changedTo(p, tx);
  if (!state)
    return tx;
  Targets f(p);
  for (int i = 0; i < 3; i++)
    if (exists(f.live[i] + ".prev"))
      moveFile(f.live[i] + ".prev", retained(p, i));
  save(p, tx, state);
  return tx;
}

static void restore(const Paths &p, const Targets &f, Record &tx,
                    bool explicitUndo) {
  // Check the entire recovery source before displacing anything.
  for (int i = 0; i < 3; i++) {
    auto live = fingerprint(f.live[i]), prev = fingerprint(f.live[i] + ".prev");
    if (live == tx.old[i] && prev == "-")
      continue;
    require(prev == tx.old[i], conflict);
    if (live != "-" && live != tx.fresh[i])
      require(explicitUndo && damaged(f.live[i], i), conflict);
    if (live != "-")
      retained(p, i);
  }
  save(p, tx, "undo");
  for (int i : {0, p.active, 3 - p.active}) {
    auto path = f.live[i], backup = path + ".prev";
    auto live = fingerprint(path);
    if (live == tx.old[i] && !exists(backup))
      continue;
    require(fingerprint(backup) == tx.old[i], conflict);
    if (live != "-") {
      require(live == tx.fresh[i] || (explicitUndo && damaged(path, i)),
              conflict);
      save(p, tx, "undo");
      moveFile(path, retained(p, i));
      save(p, tx, "undo");
    }
    if (tx.old[i] != "-") {
      save(p, tx, "undo");
      moveFile(backup, path);
      save(p, tx, "undo");
    }
    require(fingerprint(path) == tx.old[i], conflict);
  }
  verifySet(f, tx, false);
  save(p, tx, explicitUndo ? "undone" : "failed");
}

// The runtime's override folder (atmosphere/contents/<title>/exefs) and its
// parents: a game installed by the desktop app has none yet, its runtime is
// in the title. The new runtime goes there and takes the title's place.
static void makeFolders(const string &dir) {
  auto start = dir.find(":/");
  size_t pos = start == string::npos ? 0 : start + 1; // the root's '/'
  for (;;) {
    pos = dir.find('/', pos + 1);
    auto part = pos == string::npos ? dir : dir.substr(0, pos);
    struct stat st{};
    if (stat(part.c_str(), &st))
      require(errno == ENOENT && !mkdir(part.c_str(), 0777), storage);
    else
      require(S_ISDIR(st.st_mode), conflict);
    if (pos == string::npos)
      return;
  }
}

static void apply(const Paths &p, bool undo, const Release *offer) {
  require(p.active == 1 || p.active == 2, conflict);
  idle();
  auto tx = loadReconciled(p);
  Targets f(p);
  if (undo) {
    require(canUndo(p), "Nothing to undo.");
    restore(p, f, tx, true);
    return;
  }
  require(offer && tx.state == "ready" && offer->sequence == tx.seq &&
              offer->runtime.hash == tx.fresh[0] &&
              offer->app.hash == tx.fresh[1] && tx.fresh[2] == "-" &&
              tx.build == offer->build,
          conflict);
  bool permit = pcProvisioned(p);
  compatible(p, *offer, tx);
  withdrawMove(p);
  verifySet(f, tx, false);
  for (int i = 0; i < 3; i++)
    require(fingerprint(f.part[i]) == tx.fresh[i], conflict);
  space(0);
  makeFolders(p.exefs);
  // A one-use, PC-provisioned permit survives loss of both journals. Missing
  // or consumed permits never mean a new card, even after offline Rescue.
  // A console-provisioned card has its kit for that (cycleOpen).
  save(p, tx, "install");
  if (permit)
    moveFile(p.work() + "unused", p.work() + "spent");
  save(p, tx, "install");
  try {
    for (int i : {3 - p.active, p.active, 0}) {
      auto path = f.live[i], backup = path + ".prev";
      require(fingerprint(path) == tx.old[i] && !exists(backup), conflict);
      if (tx.old[i] != "-") {
        save(p, tx, "install");
        moveFile(path, backup);
        save(p, tx, "install");
      }
      if (tx.fresh[i] != "-") {
        save(p, tx, "install");
        moveFile(f.part[i], path);
      }
      require(fingerprint(path) == tx.fresh[i], conflict);
      save(p, tx, "install");
    }
    verifySet(f, tx, true);
    save(p, tx, "pending");
  } catch (...) {
    // Do not depend on another successful journal write to put back a
    // displaced live file when the card has just filled up.
    for (int i : {0, p.active, 3 - p.active}) {
      auto path = f.live[i], backup = path + ".prev";
      if (!exists(path) && tx.old[i] != "-" && fingerprint(backup) == tx.old[i])
        moveFile(backup, path);
    }
    restore(p, f, tx, false);
    throw;
  }
}

void finish(const Paths &p, bool undo, const Release *offer) {
  try {
#ifdef __SWITCH__
    extern void releaseResources();
    releaseResources();
#endif
    apply(p, undo, offer);
  } catch (const std::exception &e) {
    try {
      auto tx = load(p);
      auto msg = std::to_string(tx.gen) + " " + (undo ? "Undo" : "Install") +
                 " failed. " + e.what();
      auto file = openFile(p.work() + "exit-error", "wb");
      require(fwrite(msg.data(), 1, msg.size(), file.get()) == msg.size(),
              storage);
      flush(file);
    } catch (...) {
    } // Status also reconciles the journal against live files.
    throw;
  }
}

bool canUndo(const Paths &p) {
  auto r = load(p);
  return (r.state == "install" || r.state == "pending" || r.state == "undo") &&
         !changedTo(p, r);
}

bool canKeep(const Paths &p) {
  auto r = load(p);
  return r.state == "pending" && !changedTo(p, r);
}

void keep(const Paths &p) {
  auto tx = load(p);
  require(tx.state == "pending", "No installed update to keep.");
  verifySet(Targets(p), tx, true);
  save(p, tx, "closed");
}

// The settings app's own Rescue app, from its romfs: the one on the card
// may predate the folder rename and would look in the old folder.
static void installRescue(const Paths &p, const string &app) {
  auto dest = p.rescue + "PKP2NX-Rescue.nro", part = dest + ".part";
  auto want = fingerprint(app);
  require(want != "-", storage);
  if (fingerprint(dest) == want)
    return;
  require(!mkdir(p.rescue.c_str(), 0777) || errno == EEXIST, storage);
  struct stat st{};
  require(!stat(app.c_str(), &st), storage);
  space(st.st_size);
  {
    auto h = openFile(part, "wb");
    consume(app, maxFile, [&](auto b, size_t n) {
      require(fwrite(b, 1, n, h.get()) == n, storage);
    });
    flush(h);
  }
  require(fingerprint(part) == want, storage);
  if (exists(dest))
    moveFile(dest, aside(p, "PKP2NX-Rescue.nro"));
  moveFile(part, dest);
}

void renewRescue(const Paths &p, const string &rescueApp) {
  const auto tx = load(p);
  if (tx.state == "install" || tx.state == "undo")
    return; // the player may be about to need the one that is there
  require(!mkdir(p.work().c_str(), 0777) || errno == EEXIST, storage);
  installRescue(p, rescueApp);
}

string prepareMove(const Paths &p, const string &rescueApp) {
  if (!endsWith(p.root, "/ounce2nx"))
    return "";
  auto target = p.root.substr(0, p.root.size() - 8) + "pkp2nx";
  struct stat st{};
  if (!stat(target.c_str(), &st))
    return "Folder: /switch/ounce2nx (old name). A folder /switch/pkp2nx "
           "without games is in the way of the rename: move its files into "
           "/switch/ounce2nx and delete it.";
  bool settled = false;
  try {
    status(p); // the history is whole and matches the files
    auto tx = load(p);
    settled = tx.state == "closed" || tx.state == "undone" ||
              tx.state == "failed" ||
              (tx.state == "empty" && cycleOpen(p, tx));
  } catch (const std::runtime_error &) {
  }
  if (!settled) {
    withdrawMove(p);
    return "Folder: /switch/ounce2nx (old name). It becomes /switch/pkp2nx "
           "once this update is kept or undone.";
  }
  require(!mkdir(p.work().c_str(), 0777) || errno == EEXIST, storage);
  // The kit restores files from before the rename; it is kept in updates/.
  kitAside(p);
  if (!rescueApp.empty())
    installRescue(p, rescueApp);
  if (!exists(moveFlag(p)))
    writeFile(moveFlag(p), "move\n");
  return "Folder: /switch/ounce2nx (old name). It becomes /switch/pkp2nx the "
         "next time the game starts.";
}

string status(const Paths &p) {
  auto tx = loadReconciled(p);
  if (exists(p.work() + "exit-error")) {
    auto msg = readFile(p.work() + "exit-error", 512);
    auto tag = std::to_string(tx.gen) + " ";
    if (msg.compare(0, tag.size(), tag) == 0)
      return msg.substr(tag.size()) + " Try Undo or open PKP2NX Rescue.";
  }
  if (tx.state == "empty") {
    require((exists(p.work() + "unused") && !exists(p.work() + "spent")) ||
                cycleOpen(p, tx),
            "History missing. Open PKP2NX Rescue or use the PC.");
    return "No previous update.";
  }
  if (tx.state == "closed")
    return "No update in progress.";
  if (tx.state == "install" || tx.state == "undo")
    return "Interrupted update. Choose Undo or open PKP2NX Rescue.";
  verifySet(Targets(p), tx, tx.state == "pending");
  if (tx.state == "fetch" || tx.state == "ready")
    return "Install not completed. Check again to retry.";
  if (tx.state == "undone" || tx.state == "failed")
    return "Previous installation restored.";
  require(tx.state == "pending", conflict);
  const string unknown =
      "Boot not confirmed. Start the game or undo this update.";
  auto logPath = bootLog(p),
       summaryPath = p.root + "/games/pokopia/logs/last-summary.txt";
  if (!exists(summaryPath) || fingerprint(summaryPath) == tx.summary)
    return unknown;
  auto summary = readFile(summaryPath, 1024);
  const string named = "\nBuild " + tx.build + " attempt ";
  auto marker = summary.find('\n');
  if (marker == string::npos || summary.compare(marker, named.size(), named))
    return unknown;
  auto attempt = summary.substr(marker + named.size());
  if (attempt.size() != 17 || attempt.back() != '\n')
    return unknown;
  attempt.pop_back();
  if (!digits(attempt, hexchars))
    return unknown;
  summary.resize(marker);
  if (summary.find("crashed") != string::npos ||
      summary.find("failed") != string::npos ||
      summary.find("Could not start") != string::npos ||
      (summary.rfind("Game ran and stopped: ", 0) == 0 &&
       summary.rfind("Game ran and stopped: exit ", 0) != 0))
    return "New build reported a failure. Choose Undo or open PKP2NX Rescue.";
  // The game writes a log only with Log Detail on, and that is off by default.
  if (!exists(logPath) || logHash(p) == tx.log)
    return "The new version was started. If it played well, choose Keep.";
  auto log = readFile(logPath, maxFile);
  auto start = log.rfind("runtime, based on Ounce2NX (build ");
  auto wanted = "runtime, based on Ounce2NX (build " + tx.build + ") attempt " + attempt;
  if (start == string::npos || log.compare(start, wanted.size(), wanted))
    return unknown;
  // A picture of the game was shown after this start and before `end`.
  auto drew = [&](size_t end) {
    for (size_t i = start;
         (i = log.find("NVN: present ", i)) != string::npos && i < end; ++i) {
      unsigned n = 0, slot = 0;
      int consumed = 0;
      if (log.find('\n', i) != string::npos &&
          sscanf(log.c_str() + i, "NVN: present %u (texture slot %u, copied); %n",
                 &n, &slot, &consumed) == 2 &&
          consumed > 0 && n >= 4 && slot > 0)
        return true;
    }
    return false;
  };
  // Closed from the HOME menu (how most players stop) or hung: no final report
  // either way, so the player decides.
  if (summary.rfind("Game entered but the runtime did not write a final "
                    "report", 0) == 0)
    return drew(string::npos)
               ? "Boot not confirmed, but the game drew frames. Closing it from "
                 "HOME looks like this. If it played well, choose Keep."
               : unknown;
  auto stopped = log.find("game stopped: exit", start);
  if (summary.rfind("Game ran and stopped: exit ", 0) == 0 &&
      stopped != string::npos && drew(stopped))
    return "New build drew frames and exited. Verify play yourself. Undo "
           "remains available.";
  return unknown;
}

Look look(const Paths &p) {
  struct Remember {
    std::map<string, string> files;
    Remember() { seen = &files; }
    ~Remember() { seen = nullptr; }
  } remember;
  Look now;
  try {
    now.status = status(p);
  } catch (const std::exception &e) {
    now.status = e.what();
  }
  try {
    now.canUndo = p.active && canUndo(p);
    now.canKeep = canKeep(p);
  } catch (const std::exception &) {
  }
  return now;
}
} // namespace swupd
