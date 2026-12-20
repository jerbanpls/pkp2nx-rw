// The desktop app's self-update, the parts without borealis: putting a new
// AppImage in place and starting a program that outlives the app (the
// Windows and macOS install scripts, the new AppImage).
#pragma once

#include <string>
#include <vector>

namespace o2n::gui::appupdate
{
// Puts `file` (a checked download) in place of the AppImage at `target`:
// copied beside it, made executable, then renamed over it (Linux lets a
// running file be replaced). The old one stays as <target>.previous. false
// and why when it could not; `target` is then unchanged.
bool replaceAppImage(const std::string& file, const std::string& target, std::string& why);

// Starts argv[0] (a full path) detached from this process: its own session
// or process group, no console window, so it keeps running after the app
// quits. false and why when it could not start.
// drop: environment variables the started program does not get (POSIX only);
// this app's own environment is left as it is.
bool startDetached(const std::vector<std::string>& argv, std::string& why,
                   const std::vector<std::string>& drop = {});
}
