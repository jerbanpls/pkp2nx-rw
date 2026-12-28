#pragma once

#include <atomic>
#include <chrono>
#include <functional>
#include <stdexcept>
#include <string>

namespace swupd {
using std::string;
using Sink = std::function<void(const char *, size_t)>;
inline void require(bool ok, const string &why) {
  if (!ok)
    throw std::runtime_error(why);
}
inline bool digits(const string &s, const char *alphabet) {
  return !s.empty() && s.find_first_not_of(alphabet) == string::npos;
}
struct File {
  string name;
  size_t size;
  string hash;
};
struct Release {
  string version, notes, reason, baseline, build, compiler, npdm, nacp;
  unsigned sequence;
  bool pc;
  File runtime, app;
  bool prod = false;
  // The signed manifest as fetched: a console-made recovery kit keeps it.
  string msg, sig;
};
using Clock = std::chrono::steady_clock;
struct Source {
  string base, ca;
  // For all of a check; each file of a download gets its own (stage).
  Clock::time_point deadline = Clock::now() + std::chrono::seconds(60);
};
struct Paths {
  string root, exefs;
  int active;
  string rescue = "sdmc:/switch/PKP2NX-Rescue/";
  string work() const { return root + "/updates/"; }
};
extern std::atomic_bool cancelled;
extern std::atomic<size_t> progressBytes, progressTotal;
string testHost(const Source &, uint16_t port = 8443);
string postLogs(const Source &, const string &token, const string &body);
void parseUrl(const Source &, string &host, uint16_t &port, string &basePath);
string pinnedRelease(const string &base, const string &version);
bool testingChannel(const Paths &);
void setTestingChannel(const Paths &, bool on);
string feedBase(const string &releasesPrefix, bool testing);
void waitNetwork(const Source &, const string &, const std::function<bool()> &);
void get(const Source &, const string &asset, size_t limit, const Sink &);
string response(const std::function<string()> &read, size_t limit,
                const Sink &sink);
string readFile(const string &path, size_t limit);
string digest(const string &data);
Release authenticate(const string &msg, const string &sig, bool prod = false);
Release check(const Paths &, const Source &);
void stage(const Paths &, const Source &, const Release &);
void finish(const Paths &, bool undo, const Release *offer = nullptr);
string status(const Paths &);
void preflight(const Paths &);
// The game on this console, from game.ini and the game's own files. What
// cannot be read stays empty.
struct InstalledGame {
  string title, module; // the ID of its main program: one for each game version
  bool data = false;    // its RomFS is there
};
InstalledGame installedGame(const Paths &);
void idle();
#ifndef __SWITCH__
extern std::function<void(const char *)> injection;
#endif
void space(size_t bytes);
bool canUndo(const Paths &);
// An installed update (pending) is kept: Undo ends, the next update starts a
// new cycle and the folder rename may go ahead.
bool canKeep(const Paths &);
void keep(const Paths &);
// status, canUndo and canKeep for the page, with each file read once.
struct Look {
  string status;
  bool canUndo = false, canKeep = false;
};
Look look(const Paths &);
// Settings app start: the Rescue app that came with this app, in place of an older one.
void renewRescue(const Paths &, const string &rescueApp);
// Settings app start: allows the rename of /switch/ounce2nx to
// /switch/pkp2nx (o2n/sdroot.h) when no update can be undone, setting the
// recovery kit aside and installing rescueApp (empty: none) as the Rescue
// app. Returns a note for the Updates page, empty when nothing is pending.
string prepareMove(const Paths &, const string &rescueApp);
} // namespace swupd
