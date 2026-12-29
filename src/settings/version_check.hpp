// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#pragma once

#include "update.hpp"

namespace swupd {

// The settings app and the game part (the runtime) belong together: a change of only one of them, by a
// homebrew store or by hand, leaves two versions on the card.
struct VersionCheck {
  string game;            // the game part's version; empty when it is older than its version file
  bool differs = false;   // from the version asked about
  bool installed = false; // the file on the card is the one that ran; without one the runtime is in the
                          // title, which may have been installed again since its last start
};

// By what the last start of Pokopia left on the card. Anything missing or unclear is no difference.
VersionCheck checkVersions(const Paths &, const string &app);
// For the player; empty when nothing differs. `updates`: this console can update the game (its version
// is the one that releases are made for).
string versionNote(const VersionCheck &, const string &app, bool updates);

// Whether `a` came before `b` by its numbers: PKP1.4.3 before PKP1.5, and PKP1.5-pre2 before PKP1.5.
bool olderVersion(const string &a, const string &b);

} // namespace swupd
