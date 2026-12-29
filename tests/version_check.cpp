// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// Run by test_version_check.py in an empty folder of its own.
#include "version_check.hpp"

#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace fs = std::filesystem;
using namespace swupd;

static void put(const string &path, const string &data) {
  std::ofstream f(path, std::ios::binary);
  f << data;
  f.close();
  assert(f.good());
}

int main(int argc, char **argv) {
  assert(argc == 2);
  const string dir = argv[1], a = "0123456789abcdef", b = "fedcba9876543210", app = "PKP1.5";
  const Paths p{dir + "/root", dir + "/exefs", 1};
  const string logs = p.root + "/games/pokopia/logs/", summary = logs + "last-summary.txt",
               file = logs + "runtime-version.txt", log = logs + "last.log";
  auto ran = [&](const string &build) { put(summary, "Game ran and stopped: exit\nBuild " + build + " attempt 1111111111111111\n"); };
  auto note = [&] { return versionNote(checkVersions(p, app), app, true); };
  auto has = [&](const string &part) { return note().find(part) != string::npos; };

  assert(note().empty()); // nothing on the card
  fs::create_directories(logs);
  assert(note().empty()); // never started
  put(summary, "The game was closed.\n");
  assert(note().empty()); // no build in it
  put(summary, "x\nBuild unknown attempt 1111111111111111\n");
  assert(note().empty());

  // The runtime in the title (a desktop install), the log off.
  ran(a);
  put(file, app + " " + a + "\n");
  assert(note().empty());
  put(file, "PKP1.4-pre2 " + a + "\n");
  auto v = checkVersions(p, app);
  assert(v.differs && !v.installed && v.game == "PKP1.4-pre2");
  assert(has("last ran as PKP1.4-pre2") && has("This app is PKP1.5") && has("Start it once"));

  // An older runtime ran after the one that wrote the file: the file is not its own.
  put(file, app + " " + b + "\n");
  assert(checkVersions(p, app).differs && has("an older version"));
  // Check for Update is only named where it can do it.
  assert(has("Check for Update brings"));
  const string byPc = versionNote(checkVersions(p, app), app, false);
  assert(byPc.find("Check for Update") == string::npos && byPc.find("with the desktop app") != string::npos);
  fs::remove(file);
  assert(has("an older version"));
  // Its log names it; the log of another run does not.
  put(log, "I PKP2NX PKP1.3.2 runtime, based on Ounce2NX (build " + b + ") attempt 1\n");
  assert(has("an older version"));
  put(log, "I PKP2NX PKP1.3.2 runtime, based on Ounce2NX (build " + a + ") attempt 1\nmore PKP2NX text\n");
  assert(has("last ran as PKP1.3.2"));
  // The same version without its file (it could not be written).
  put(log, "I PKP2NX PKP1.5 runtime, based on Ounce2NX (build " + a + ") attempt 1\n");
  assert(note().empty());
  put(file, "torn");
  assert(note().empty());

  // The runtime as a file on the card (an update on the console).
  fs::create_directories(p.exefs);
  put(p.exefs + "/main", "short");
  assert(note().empty());
  put(p.exefs + "/main", "NSO0" + string(60, '\0') + "\x01\x23\x45\x67\x89\xab\xcd\xef" + string(60, '\0'));
  put(file, "PKP1.4 " + a + "\n");
  v = checkVersions(p, app);
  assert(v.differs && v.installed && has("the game is PKP1.4.") && !has("Start it once"));
  put(file, app + " " + a + "\n");
  assert(note().empty());
  // Updated since the last start: unknown, so no message.
  ran(b);
  put(file, "PKP1.4 " + b + "\n");
  assert(note().empty());

  // An offer that is older than the app says so.
  assert(olderVersion("PKP1.4.3", app) && olderVersion("PKP1.2.1.1", "PKP1.2.2") && olderVersion("PKP1.9", "PKP1.10"));
  assert(olderVersion("PKP1.5-pre2", app) && !olderVersion(app, "PKP1.5-pre2") && olderVersion(app, "PKP1.5.1-pre"));
  assert(!olderVersion(app, app) && !olderVersion("PKP1.5.1", app) && !olderVersion("PKP2", app));
  std::cout << "VERSION_CHECK_PASS" << std::endl;
}
