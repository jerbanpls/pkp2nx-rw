#pragma once

#include <atomic>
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
};
struct Source {
  string base, ca;
};
struct Paths {
  string root, exefs;
  int active;
  string rescue = "sdmc:/switch/PKP2NX-Rescue/";
  string work() const { return root + "/updates/"; }
};
extern std::atomic_bool cancelled;
void get(const Source &, const string &asset, size_t limit, const Sink &);
string response(const std::function<string()> &read, size_t limit,
                const Sink &sink);
string readFile(const string &path, size_t limit);
string digest(const string &data);
Release authenticate(const string &msg, const string &sig);
Release check(const Paths &, const Source &);
void stage(const Paths &, const Source &, const Release &);
void finish(const Paths &, bool undo, const Release *offer = nullptr);
string status(const Paths &);
void preflight(const Paths &);
void idle();
#ifndef __SWITCH__
extern std::function<void(const char *)> injection;
#endif
void space(size_t bytes);
bool canUndo(const Paths &);
} // namespace swupd
