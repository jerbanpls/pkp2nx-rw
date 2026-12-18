#pragma once
#include "update.hpp"
#include <algorithm>
#include <cstdio>
#include <dirent.h>
#include <memory>
#include <sys/stat.h>
#include <vector>

namespace swupd {
using LogDirs = std::vector<std::pair<string, string>>;

inline bool logName(const string &s) {
  return s.size() <= 96 &&
         digits(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456"
                   "789._-") &&
         s.front() != '.' && s.front() != '-' && s.find("..") == string::npos;
}

inline string bundleLogs(const LogDirs &dirs, const string &version,
                         const string &fw) {
  struct Entry {
    time_t modified;
    string path, name;
    long size;
  };
  std::vector<Entry> entries;
  for (const auto &[folder, prefix] : dirs) {
    if (!prefix.empty() && !logName(prefix))
      continue;
    std::unique_ptr<DIR, int (*)(DIR *)> dir(opendir(folder.c_str()), closedir);
    if (!dir)
      continue;
    while (auto *item = readdir(dir.get())) {
      string name = item->d_name;
      auto ext = name.substr(name.find_last_of('.') + 1);
      if (!logName(name) || name == "drawdump.txt" || name == "meta.txt" ||
          name.find_last_of('.') == string::npos ||
          (ext != "log" && ext != "txt"))
        continue;
      string path = folder + "/" + name;
      struct stat st{};
      if (!stat(path.c_str(), &st) && S_ISREG(st.st_mode) && st.st_size > 0)
        entries.push_back({st.st_mtime, path,
                           prefix.empty() ? name : prefix + "/" + name,
                           static_cast<long>(st.st_size)});
    }
  }
  std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
    return a.modified > b.modified;
  });
  constexpr size_t cap = 8 * 1024 * 1024;
  string body = "PKPLOGS1\nsource=switch\nversion=" + version + "\nfw=" + fw +
                "\ngame=all\n\n";
  size_t initial = body.size();
  body.reserve(cap);
  for (const auto &e : entries) {
    require(!cancelled, "Cancelled.");
    size_t size = std::min<long>(e.size, 2 * 1024 * 1024);
    string line = "=== " + e.name + " " + std::to_string(size) + "\n";
    if (body.size() + line.size() + size > cap)
      continue;
    std::unique_ptr<FILE, int (*)(FILE *)> f(fopen(e.path.c_str(), "rb"),
                                             fclose);
    if (!f || fseek(f.get(), e.size - size, SEEK_SET))
      continue;
    auto start = body.size();
    body += line;
    auto offset = body.size();
    body.resize(offset + size);
    if (fread(body.data() + offset, 1, size, f.get()) != size)
      body.resize(start);
  }
  require(body.size() > initial, "No readable logs found.");
  return body;
}
} // namespace swupd
