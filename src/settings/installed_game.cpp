// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "update.hpp"
#include <cstdio>
#include <memory>
extern "C" {
#include "o2n/dump.h"
}

namespace swupd {
InstalledGame installedGame(const Paths &p) {
  InstalledGame game;
  const string dir = p.root + "/games/pokopia";
  auto info = std::make_unique<O2nGameInfo>();
  if (o2n_profile_load(info.get(), (dir + "/game.ini").c_str())) {
    char id[17];
    snprintf(id, sizeof(id), "%016llx",
             static_cast<unsigned long long>(info->title_id));
    game.title = id;
  }
  // The game's files may be a merged dump or a base with an update beside it
  // (updates/<version>): the ID says which game version it is, whichever
  // layout holds it.
  O2nDump d{};
  if (o2n_dump_discover(dir.c_str(), &d, nullptr, 0))
    return game;
  game.data = d.romfs[0] != 0;
  unsigned char id[16];
  FILE *f = fopen((string(d.exefs) + "/main").c_str(), "rb");
  if (f && !fseek(f, 64, SEEK_SET) && fread(id, 1, sizeof(id), f) == sizeof(id))
    for (auto byte : id) {
      game.module += "0123456789abcdef"[byte >> 4];
      game.module += "0123456789abcdef"[byte & 15];
    }
  if (f)
    fclose(f);
  return game;
}
} // namespace swupd
