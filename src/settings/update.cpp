#include "update.hpp"
#include "optional/monocypher-ed25519.h"
#include "swupd_key.h"
extern "C" {
#include "o2n/codec.h"
}
#include <array>
#include <cerrno>
#include <cstdio>
#include <memory>
#include <sys/stat.h>
#include <unistd.h>

namespace swupd {
std::atomic_bool cancelled{false};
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
  Release parse() {
    Release r{};
    take("{\"schema\":1,\"product\":\"PKP2NX\",\"channel\":\"test\",\"title_"
         "id\":\"" +
         string(updateTitle) + "\",\"sequence\":");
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
    take(",\"pack\":\"O2NSHPK1\",\"compiler\":\"unchanged\",\"npdm\":"
         "\"unchanged\","
         "\"nacp\":\"unchanged\",\"side_files\":\"unchanged\"},\"runtime_build_"
         "id\":");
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

Release authenticate(const string &msg, const string &sig) {
  require(msg.size() <= 8192 && sig.size() == 64 &&
              crypto_ed25519_check(
                  reinterpret_cast<const uint8_t *>(sig.data()), updateKey,
                  reinterpret_cast<const uint8_t *>(msg.data()),
                  msg.size()) == 0,
          "Signature check failed. No update installed.");
  return Reader(msg).parse();
}

struct CloseFile { void operator()(FILE *f) const { fclose(f); } };
using Handle = std::unique_ptr<FILE, CloseFile>;
static Handle openFile(const string &path, const char *mode) {
  Handle h(fopen(path.c_str(), mode));
  require(bool(h), storage);
  return h;
}

static void flush(Handle &h) {
  require(fflush(h.get()) == 0 && fsync(fileno(h.get())) == 0 &&
              fclose(h.release()) == 0,
          storage);
}

static bool exists(const string &path) {
  struct stat st{};
  if (stat(path.c_str(), &st) == 0)
    return true;
  require(errno == ENOENT, storage);
  return false;
}

static void consume(const string &path, size_t limit, const Sink &sink) {
  auto h = openFile(path, "rb");
  std::array<char, 4096> buf;
  while (auto n = fread(buf.data(), 1, buf.size(), h.get())) {
    require(n <= limit, "File too large for the updater.");
    sink(buf.data(), n);
    limit -= n;
  }
  require(!ferror(h.get()), storage);
}

string readFile(const string &path, size_t limit) {
  string data;
  consume(path, limit, [&](auto ptr, size_t n) { data.append(ptr, n); });
  return data;
}

static string fingerprint(const string &path) {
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

static void download(const Source &src, const File &file, const string &dest) {
  auto h = openFile(dest, "wb");
  size_t left = file.size;
  O2nSha256 ctx;
  o2n_sha256_init(&ctx);
  get(src, file.name, file.size, [&](auto data, size_t n) {
    require(!cancelled && n <= left && fwrite(data, 1, n, h.get()) == n,
            storage);
    o2n_sha256_update(&ctx, data, n);
    left -= n;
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
  string state = "empty", build, log;
  std::array<string, 3> old, fresh;
  string body() const {
    string s = std::to_string(gen) + " " + std::to_string(seq) + " " + state +
               " " + build + " " + log;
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
    auto f = journal(p, slot);
    if (!exists(f))
      continue;
    found = true;
    auto raw = readFile(f, 1024);
    if (raw.size() <= 64 || digest(raw.substr(64)) != raw.substr(0, 64))
      continue;
    Record r;
    char a[16], b[17], h[7][65];
    if (sscanf(raw.c_str() + 64,
               "%u %u %15s %16s %64s %64s %64s %64s %64s %64s %64s", &r.gen,
               &r.seq, a, b, h[0], h[1], h[2], h[3], h[4], h[5], h[6]) != 11)
      continue;
    r.state = a;
    r.build = b;
    r.log = h[0];
    for (int i = 0; i < 3; i++) {
      r.old[i] = h[1 + i];
      r.fresh[i] = h[4 + i];
    }
    if (r.body() == raw.substr(64) && r.gen > best.gen)
      best = r;
  }
  require(!found || best.gen, conflict);
  return best;
}

static void save(const Paths &p, Record &r, const string &state) {
  r.state = state;
  ++r.gen;
  auto dest = journal(p, r.gen % 2);
  auto data = r.body();
  data = digest(data) + data;
  auto h = openFile(dest, "wb");
  require(fwrite(data.data(), 1, data.size(), h.get()) == data.size(), storage);
  flush(h);
  require(readFile(dest, 1024) == data, storage);
}

struct Targets {
  std::array<string, 3> live, part;
  explicit Targets(const Paths &p) {
    live = {p.exefs + "/main", p.root + "/PKP2NX.nro",
            p.root + "/Ounce2NX.nro"};
    part = {p.work() + "main.part", live[1] + ".part", live[2] + ".part"};
  }
};

static void compatible(const Paths &p, const Release &r, const Record &last) {
  require(!r.pc, "PC needed. " + r.reason);
  require(r.sequence > last.seq, "This update is already installed or older.");
  require(last.state == "empty" || last.state == "undone",
          "Undo or recover the previous test first.");
  require(r.baseline == "local-v1", "Use the PC to verify this installation.");
  preflight(p);
  Targets files(p);
  // Owner-approved preflight receipt, created offline for the specific card.
  string receipt = r.baseline + "\n";
  for (const auto &f : files.live) {
    require(!exists(f + ".prev"), conflict);
    receipt += fingerprint(f) + "\n";
  }
  require(exists(p.work() + "baseline") &&
              readFile(p.work() + "baseline", 256) == receipt,
          "PC needed. Verify the installed title, compiler, pack and current "
          "files.");
  require(p.active == 1 || p.active == 2, conflict);
  require(exists(files.live[p.active]), conflict);
  if (exists(files.live[0]))
    require(hex(reinterpret_cast<const unsigned char *>(
                    prefix(files.live[0], 64, 8).data()),
                8) != r.build,
            "Same runtime build. Use a different test baseline.");
}

Release check(const Paths &p, const Source &src) {
  string msg, sig;
  const string name = "pkp2nx-switch-update.json";
  get(src, name, 8192, [&](auto b, size_t n) { msg.append(b, n); });
  get(src, name + ".sig", 64, [&](auto b, size_t n) { sig.append(b, n); });
  auto r = authenticate(msg, sig);
  if (!r.pc)
    compatible(p, r, load(p));
  return r;
}

void stage(const Paths &p, const Source &src, const Release &r) {
  auto tx = load(p);
  compatible(p, r, tx);
  space(r.runtime.size + 2 * r.app.size);
  Targets f(p);
  auto payload = src;
  if (src.ca.empty()) {
    auto i = payload.base.find("/latest/download/");
    require(i != string::npos, invalid);
    payload.base.replace(i, string::npos, "/download/" + r.version + "/");
  }
  download(payload, r.runtime, f.part[0]);
  download(payload, r.app, f.part[1]);
  require(prefix(f.part[0], 0, 4) == "NSO0" &&
              prefix(f.part[1], 16, 4) == "NRO0" &&
              hex(reinterpret_cast<const unsigned char *>(
                      prefix(f.part[0], 64, 8).data()),
                  8) == r.build,
          invalid);
  auto copy = openFile(f.part[2], "wb");
  consume(f.part[1], maxFile, [&](auto b, size_t n) {
    require(fwrite(b, 1, n, copy.get()) == n, storage);
  });
  flush(copy);
  compatible(p, r, tx);
  tx.fresh = {r.runtime.hash, r.app.hash, r.app.hash};
  for (int i = 0; i < 3; ++i) {
    require(fingerprint(f.part[i]) == tx.fresh[i], storage);
    tx.old[i] = fingerprint(f.live[i]);
  }
  tx.log = logHash(p);
  tx.build = r.build;
  tx.seq = r.sequence;
  require(!cancelled, "Cancelled.");
  save(p, tx, "ready");
}

static void moveFile(const string &a, const string &b) {
  require(!exists(b) && rename(a.c_str(), b.c_str()) == 0, storage);
}

// Only after the UI closes. Undo works after any individual rename, including
// a first installation where there was no SD override or no legacy NRO.
void finish(const Paths &p, bool undo) {
  require(p.active == 1 || p.active == 2, conflict);
  idle();
  auto tx = load(p);
  Targets f(p);
  if (undo) {
    require(tx.state == "ready" || tx.state == "pending" || tx.state == "undo",
            "Nothing to undo.");
    save(p, tx, "undo");
  } else {
    require(tx.state == "ready", conflict);
    preflight(p);
  }
  int other = 3 - p.active;
  std::array<int, 3> order = undo ? std::array<int, 3>{0, other, p.active}
                                  : std::array<int, 3>{other, p.active, 0};
  for (int i : order) {
    auto path = f.live[i], backup = path + ".prev", part = f.part[i];
    auto live = fingerprint(path), old = tx.old[i], fresh = tx.fresh[i];
    auto prev = fingerprint(backup);
    require(prev == "-" || prev == old, conflict);
    if (undo) {
      if (live == old && prev == "-")
        continue;
      require(prev == old, conflict);
      if (live != "-") {
        require(live == fresh, conflict);
        moveFile(path, p.work() + "retained-" + std::to_string(tx.seq) + "-" +
                           std::to_string(i));
      }
      if (old != "-")
        moveFile(backup, path);
      require(fingerprint(path) == old, conflict);
    } else {
      if (live == fresh && prev == old)
        continue;
      require(fingerprint(part) == fresh, conflict);
      if (live != "-") {
        require(live == old && prev == "-", conflict);
        moveFile(path, backup);
      }
      require(fingerprint(backup) == old, conflict);
      moveFile(part, path);
      require(fingerprint(path) == fresh, conflict);
    }
    save(p, tx, tx.state);
  }
  save(p, tx, undo ? "undone" : "pending");
}

bool canUndo(const Paths &p) {
  auto r = load(p);
  return r.state == "ready" || r.state == "pending" || r.state == "undo";
}

string status(const Paths &p) {
  auto tx = load(p);
  if (tx.state == "empty")
    return "No previous update.";
  if (tx.state == "undone")
    return "Previous installation restored.";
  if (tx.state == "ready" || tx.state == "undo")
    return "Interrupted update. Choose Undo to restore, or reopen from the "
           "other app name if locked.";
  require(tx.state == "pending", conflict);
  auto hash = logHash(p);
  if (hash != "-" && hash != tx.log) {
    string log = readFile(bootLog(p), maxFile);
    size_t start =
        log.rfind("runtime, based on Ounce2NX (build " + tx.build + ")");
    if (start != string::npos &&
        log.find("runtime itself crashed", start) == string::npos) {
      for (size_t i = start; (i = log.find("NVN: present ", i)) != string::npos;
           ++i) {
        unsigned n = 0;
        auto end = log.find('\n', i);
        if (sscanf(log.c_str() + i, "NVN: present %u (texture slot", &n) == 1 &&
            n >= 4 && log.find(", copied);", i) < end)
          return "New build drew frames. Did the game start? Undo if it "
                 "failed.";
      }
    }
  }
  return "Boot not confirmed. Start the game or undo this update.";
}
} // namespace swupd
