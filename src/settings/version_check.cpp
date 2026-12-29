// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "version_check.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <sys/stat.h>
#include <vector>

extern "C" {
#include "o2n/version.h"
}

namespace swupd {
namespace {

// At most `limit` bytes from `offset`; empty when they cannot be read.
string part(const string &path, long offset, size_t limit) {
  FILE *f = fopen(path.c_str(), "rb");
  if (!f)
    return "";
  string data(limit, '\0');
  data.resize(fseek(f, offset, SEEK_SET) ? 0 : fread(data.data(), 1, limit, f));
  fclose(f);
  return data;
}

// The build ID after `tag`, 16 hex digits; empty when there is none.
string buildAfter(const string &text, const string &tag) {
  auto at = text.rfind(tag);
  if (at == string::npos)
    return "";
  auto id = text.substr(at + tag.size(), 16);
  return id.size() == 16 && digits(id, "0123456789abcdef") ? id : "";
}

// The build ID in an NSO's header, as the runtime writes its own.
string buildOf(const string &nso) {
  string id;
  for (unsigned char c : part(nso, 0x40, 8)) {
    id += "0123456789abcdef"[c >> 4];
    id += "0123456789abcdef"[c & 15];
  }
  return id;
}

// The numbers of a version, and last a 0 for a test build, a 1 for a release.
std::vector<unsigned long> numbersOf(const string &version) {
  std::vector<unsigned long> n;
  const char *at = version.c_str() + std::min(version.find_first_of("0123456789"), version.size());
  while (*at >= '0' && *at <= '9') {
    char *end;
    n.push_back(strtoul(at, &end, 10));
    at = end + (*end == '.');
  }
  n.resize(6);
  n.push_back(version.find("-pre") == string::npos);
  return n;
}

} // namespace

bool olderVersion(const string &a, const string &b) { return numbersOf(a) < numbersOf(b); }

VersionCheck checkVersions(const Paths &p, const string &app) {
  VersionCheck r;
  const string logs = p.root + "/games/pokopia/logs/";
  // Written at every start, by every version, also with the log off.
  const string build = buildAfter(part(logs + "last-summary.txt", 0, 1024), "\nBuild ");
  if (build.empty())
    return r;
  struct stat st{};
  const string runtime = p.exefs + "/main";
  if (stat(runtime.c_str(), &st) == 0) {
    if (buildOf(runtime) != build)
      return r; // changed since the last start: not known until the next one
    r.installed = true;
  } else if (errno != ENOENT) {
    return r;
  }
  const string file = part(logs + O2N_RUNTIME_VERSION_FILE, 0, 128);
  if (buildAfter(file, " ") == build) {
    r.game = file.substr(0, file.rfind(' '));
  } else {
    // A runtime from before that file. Its log, when one was kept, has the version in its first lines.
    const string log = part(logs + "last.log", 0, 4096), tail = " runtime, based on Ounce2NX (build ";
    auto end = log.find(tail + build), start = log.rfind("PKP2NX ", end);
    if (end != string::npos && start != string::npos)
      r.game = log.substr(start + 7, end - start - 7);
  }
  r.differs = r.game != app;
  return r;
}

string versionNote(const VersionCheck &v, const string &app, bool updates) {
  if (!v.differs)
    return "";
  const string game = v.game.empty() ? "an older version" : v.game;
  return "This app is " + app + ", but the game " + (v.installed ? "is " : "last ran as ") + game +
         ". The two belong together. " +
         (v.installed ? "" : "Installed the game again since then? Start it once and this message goes away. Otherwise: ") +
         (updates ? "Check for Update brings both to the same version. So does copying the game with the desktop app and installing it here."
                  : "Copy the game with the desktop app and install it here: that brings both to the same version.");
}

} // namespace swupd
