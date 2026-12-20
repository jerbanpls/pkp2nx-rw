// The desktop app updates itself from GitHub releases: a check at start that Settings can turn off, a question
// before anything is installed, full releases only unless the player asks
// for a test build in Settings, and every download checked against the
// release's SHA256SUMS signed with the production key (o2n_fetch.py
// app-update). The install: appupdate.cpp (AppImage) or the scripts in
// engine/ (apply-update.ps1 on Windows, apply-update.sh on macOS).
#pragma once

#include <string>

namespace o2n::gui
{
// Once per start, when on: asks GitHub; a newer full release is offered
// when no copy or build is running.
void checkAppUpdateAtStart();
// "PKP2NX x is ready": Update now or Later.
void offerAppUpdate(const std::string& version, bool test = false);
// Downloads, checks and installs (the app closes and starts again).
void downloadAppUpdate(bool test = false);
}
