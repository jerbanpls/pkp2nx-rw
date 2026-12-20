// The home-screen icon: the check the title builder makes
// (scripts/pack-game.py icon_problem) and any picture made into an icon
// that passes it. Nothing of borealis here.
#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace o2n::gui::icon
{
// The most bytes an icon may have (pack-game.py ICON_MAX) and its side.
constexpr size_t kMaxBytes = 0x20000;
constexpr int kSide        = 256;

// "" when data is an icon the title builder takes: a baseline JPEG of
// 256x256 pixels and at most 128 KiB. Else what is wrong, in pack-game.py's
// words.
std::string problem(const std::vector<unsigned char>& data);

// The EXIF orientation of a JPEG (1 to 8); 1 when it has none.
int orientation(const std::vector<unsigned char>& jpeg);

// A picture (JPEG, PNG, BMP, GIF or PSD) as such an icon: turned upright as
// its EXIF orientation says, transparent parts on white, its middle square
// scaled to 256x256, saved as a baseline JPEG (4:2:0) at the best quality
// that fits in 128 KiB. Empty when it cannot be made; `why` then says why.
std::vector<unsigned char> convert(const std::vector<unsigned char>& picture, std::string& why);

// The icon file for the picture at `path` (paths in UTF-8): the picture
// itself when the title builder takes it as it is, else its conversion,
// saved in `dir` as <folder>-<16 hex digits>.jpg. The folder's earlier
// conversions there go, but `keep` (the icon chosen now). "" when there is
// none; `why` then says why. A picture of a format this app does not read
// itself (WebP, HEIC, AVIF) goes through `ffmpeg` (a program path or name;
// empty: none) first.
std::string fileFor(const std::string& path, const std::string& dir, const std::string& folder,
                    const std::string& keep, const std::string& ffmpeg, std::string& why);
}
