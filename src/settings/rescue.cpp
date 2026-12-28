// Offline, fixed-path restoration. No dependency on the updater state machine.
#include "rescue.hpp"
#include "optional/monocypher-ed25519.h"
#include "verification.hpp"
extern "C" {
#include "o2n/codec.h"
}
#include <cerrno>
#include <cstdio>
#include <memory>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

namespace swupd {
namespace {
const char *badKit = "Wrong or incomplete recovery kit. Use the PC backup.";
const char *unsafe =
    "Unrecognized files or installation. Keep files and use the PC.";
const char *io = "SD operation failed. Reopen Rescue or use the PC backup.";
// No kit at all: no update was ever installed on this console, so there is
// nothing for Rescue to put back (installs from the desktop app keep none).
const char *nothing =
    "Nothing to undo. Rescue only puts back files after an update installed "
    "on this console (App Settings > Updates). Nothing was installed that way "
    "here, so no files were changed. To repair an install made with the "
    "desktop app, copy it to the console again from the desktop app.";
struct Close {
  void operator()(FILE *f) const { fclose(f); }
};
using Handle = std::unique_ptr<FILE, Close>;
constexpr size_t maxBytes = 16 * 1024 * 1024;

bool file(const string &path) {
  struct stat st{};
#ifdef __SWITCH__
  int rc = stat(path.c_str(), &st);
#else
  int rc = lstat(path.c_str(), &st);
#endif
  if (rc == 0) {
    require(S_ISREG(st.st_mode), unsafe);
    return true;
  }
  require(errno == ENOENT, io);
  return false;
}
string read(const string &path, size_t limit) {
  require(file(path), badKit);
  Handle f(fopen(path.c_str(), "rb"));
  require(bool(f), io);
  string data;
  char buf[8192];
  while (auto n = fread(buf, 1, sizeof(buf), f.get())) {
    require(data.size() + n <= limit, badKit);
    data.append(buf, n);
  }
  require(!ferror(f.get()), io);
  return data;
}
string hex(const unsigned char *data, size_t size) {
  const char *alphabet = "0123456789abcdef";
  string s;
  for (size_t i = 0; i < size; i++) {
    s += alphabet[data[i] >> 4];
    s += alphabet[data[i] & 15];
  }
  return s;
}
string hash(const string &bytes) {
  unsigned char out[32];
  o2n_sha256(bytes.data(), bytes.size(), out);
  return hex(out, sizeof(out));
}
string identity(const string &path) {
  return file(path) ? hash(read(path, maxBytes)) : "-";
}
string unique(const Paths &p, int i, const string &suffix) {
  for (int j = 0; j < 128; j++) {
    string path = p.work() + "rescue-" + std::to_string(i) + "-" +
                  std::to_string(j) + suffix;
    if (!file(path))
      return path;
  }
  throw std::runtime_error(io);
}
void point(const char *name) {
#ifndef __SWITCH__
  if (injection)
    injection(name);
#else
  (void)name;
#endif
}
void move(const string &src, const string &dst) {
  require(file(src) && !file(dst), unsafe);
  point("before rescue move");
  require(!rename(src.c_str(), dst.c_str()), io);
  point("after rescue move");
}
} // namespace
Kit inspectKit(const Paths &p) {
  Kit kit{};
  auto base = p.rescue;
  auto msg = read(base + "inventory", 8192);
  // A PC-made kit signs its inventory. One the console made itself keeps the
  // release-signed manifest it installs instead, and its inventory must name
  // exactly that release (checked below); the originals are checked by hash.
  string release;
  if (file(base + "inventory.sig")) {
    auto sig = read(base + "inventory.sig", 64);
    require(sig.size() == 64 &&
                crypto_ed25519_check(
                    reinterpret_cast<const uint8_t *>(sig.data()), evidenceKey,
                    reinterpret_cast<const uint8_t *>(msg.data()),
                    msg.size()) == 0,
            badKit);
  } else {
    release = read(base + "release.json", 8192);
    auto sig = read(base + "release.sig", 64);
    require(updateProdReady && sig.size() == 64 &&
                crypto_ed25519_check(
                    reinterpret_cast<const uint8_t *>(sig.data()), updateProdKey,
                    reinterpret_cast<const uint8_t *>(release.data()),
                    release.size()) == 0,
            badKit);
  }
  std::istringstream input(msg);
  string tag, title, game, module, ini;
  input >> tag >> title >> game >> module >> ini >> kit.sequence >> kit.from >>
      kit.to;
  require(input && tag == "rescue-v1" && title == updateTitle &&
              game == updateGame && module == updateModule && kit.sequence &&
              kit.from != kit.to && kit.to.size() == 16,
          unsafe);
  if (release.empty()) {
    require(ini == identity(p.root + "/games/pokopia/game.ini") && ini != "-",
            unsafe);
  } else {
    // Another copy from the PC brings another game.ini, and the kit stays
    // right for it: the game's title and version are what counts. Without the
    // game's files there is no version to compare.
    const auto installed = installedGame(p);
    require(installed.title == title &&
                (installed.module.empty() || installed.module == module),
            unsafe);
  }
  kit.live = {p.exefs + "/main", p.root + "/PKP2NX.nro",
              p.root + "/Ounce2NX.nro"};
  for (int i = 0; i < 3; i++) {
    unsigned role = 3;
    input >> role >> kit.size[i] >> kit.old[i] >> kit.fresh[i];
    require(input && role == unsigned(i) && kit.size[i] <= maxBytes &&
                (kit.fresh[i].size() == 64 || (i == 2 && kit.fresh[i] == "-")) &&
                // the app may be the release's already, the runtime never
                (i == 1 || kit.old[i] != kit.fresh[i] || kit.fresh[i] == "-"),
            badKit);
    kit.copy[i] = base + "original-" + std::to_string(i) + ".bin";
    if (!kit.size[i]) {
      require(kit.old[i] == "-" && !file(kit.copy[i]) &&
                  (i != 0 || kit.from == "-"),
              badKit);
    } else {
      auto data = read(kit.copy[i], maxBytes);
      require(data.size() == kit.size[i] && hash(data) == kit.old[i], badKit);
      if (i == 0)
        require(
            data.size() >= 72 &&
                hex(reinterpret_cast<const unsigned char *>(data.data() + 64),
                    8) == kit.from,
            badKit);
    }
  }
  // Role 2 is the old name Ounce2NX.nro: a PC kit writes the new app there
  // too, the console's own kit retires it ("-").
  require((kit.fresh[2] == kit.fresh[1] || kit.fresh[2] == "-") &&
              (kit.size[1] || kit.size[2]),
          badKit);
  input >> std::ws;
  require(input.eof(), badKit);
  if (!release.empty()) {
    // The manifest is the builder's canonical, fixed-order JSON.
    auto has = [&](const string &part) {
      return release.find(part) != string::npos;
    };
    require(has("\"channel\":\"prod\",") &&
                has(",\"sequence\":" + std::to_string(kit.sequence) + ",") &&
                has(",\"pc_required\":false,") &&
                has(",\"runtime_build_id\":\"" + kit.to + "\",") &&
                has(",\"sha256\":\"" + kit.fresh[0] + "\"}") &&
                has(",\"sha256\":\"" + kit.fresh[1] + "\"}"),
            badKit);
  }
  return kit;
}
bool kitLeft(const Paths &p) {
  for (auto name : {"inventory", "inventory.sig", "release.json", "release.sig"})
    if (file(p.rescue + name))
      return true;
  return false;
}
Scan scan(const Paths &p) {
  Scan s{};
  require(kitLeft(p), nothing);
  s.kit = inspectKit(p);
  auto &kit = s.kit;
  for (int i = 0; i < 3; i++) {
    auto path = kit.live[i];
    auto live = s.current[i] = identity(path);
    if (live == kit.old[i])
      continue;
    if (live != "-" && live != kit.fresh[i]) {
      auto data = read(path, maxBytes);
      // Never displace a different, apparently intact program.
      require(data.size() < 128 ||
                  data.compare(i ? 16 : 0, 4, i ? "NRO0" : "NSO0") != 0,
              unsafe);
    }
    s.bytes += kit.size[i];
    s.changes += (kit.size[i] ? "Restore " : "Move aside ") + path + "\n";
  }
  return s;
}
void repair(const Paths &p, const Scan &confirmed) {
  idle();
  auto s = scan(p);
  auto &k = s.kit;
  require(s.current == confirmed.current && k.old == confirmed.kit.old &&
              k.fresh == confirmed.kit.fresh &&
              k.sequence == confirmed.kit.sequence,
          unsafe);
  if (s.changes.empty())
    return;
  space(s.bytes);
  require(!mkdir(p.work().c_str(), 0777) || errno == EEXIST, io);
  struct stat st{};
  require(!stat(p.work().c_str(), &st) && S_ISDIR(st.st_mode), io);
  std::array<string, 3> part, kept;
  for (int i = 0; i < 3; i++) {
    if (s.current[i] == k.old[i])
      continue;
    kept[i] = unique(p, i, ".kept");
    if (!k.size[i])
      continue;
    part[i] = unique(p, i, ".part");
    auto data = read(k.copy[i], maxBytes);
    Handle f(fopen(part[i].c_str(), "wb"));
    point("before rescue write");
    require(f && fwrite(data.data(), 1, data.size(), f.get()) == data.size(),
            io);
    point("before rescue flush");
    require(!fflush(f.get()) && !fsync(fileno(f.get())), io);
    point("before rescue close");
    require(!fclose(f.release()), io);
    point("before rescue verification");
    require(identity(part[i]) == k.old[i], badKit);
    point("after rescue verification");
  }
  idle();
  for (int i : {1, 2, 0}) {
    if (s.current[i] == k.old[i])
      continue;
    require(identity(k.live[i]) == s.current[i], unsafe);
    if (s.current[i] != "-")
      move(k.live[i], kept[i]);
    if (k.size[i])
      move(part[i], k.live[i]);
    require(identity(k.live[i]) == k.old[i], io);
  }
  require(scan(p).changes.empty(), io);
}
} // namespace swupd
