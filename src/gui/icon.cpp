// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "icon.hpp"

#include "paths.hpp"
#include "proc.hpp"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>

// stb's own code, not ours: its warnings are left out.
#ifdef __GNUC__
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#ifndef __clang__
#pragma GCC diagnostic ignored "-Wreturn-local-addr"
#endif
#endif
// Only what is needed of it: each kind of picture is one more way for a bad file to do harm.
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC // borealis has a copy of its own
#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_PSD
#include "stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

using namespace o2n::gui;
using namespace o2n::gui::icon;

namespace
{

unsigned be16(const unsigned char* p)
{
    return p[0] << 8 | p[1];
}

// The segments of a JPEG one after the other, up to where the picture itself begins.
class Segments
{
  public:
    explicit Segments(const Bytes& jpeg) : file(jpeg) {}
    static bool fits(const Bytes& file) { return file.size() >= 2 && be16(file.data()) == 0xFFD8; }

    // Goes to the next segment that has a length; false when there is none.
    bool next()
    {
        while (after + 4 <= file.size())
        {
            const unsigned char mark = file[after + 1];
            if (file[after] != 0xFF)
            {
                broken = after;
                return false;
            }
            if (mark == 0xFF) // filler
                after += 1;
            else if (mark == 0xD8 || mark == 0x01 || (mark & 0xF8) == 0xD0) // no length follows
                after += 2;
            else if (mark == 0xD9 || mark == 0xDA) // the end, or the picture
                return false;
            else
            {
                kind   = mark;
                start  = after;
                length = be16(&file[start + 2]);
                after  = start + 2 + length;
                return true;
            }
        }
        return false;
    }

    // SOFn, which tells the size and the way of coding. DHT, JPG and DAC are among their numbers.
    bool isFrame() const { return (kind & 0xF0) == 0xC0 && kind != 0xC4 && kind != 0xC8 && kind != 0xCC; }

    unsigned char kind = 0;
    size_t start       = 0; // of its marker; the length and then the content follow
    size_t length      = 0; // as it says itself: with the two bytes of the length
    size_t broken      = 0; // where a marker had to be and is not

  private:
    const Bytes& file;
    size_t after = 2;
};

// Not a folder either: it opens as a file does, and reading it throws.
std::optional<Bytes> readFile(const std::filesystem::path& file)
{
    std::error_code ec;
    std::ifstream in(file, std::ios::binary);
    if (!in || !std::filesystem::is_regular_file(file, ec))
        return std::nullopt;
    Bytes bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    return in.bad() ? std::nullopt : std::optional<Bytes>(std::move(bytes));
}

// Under another name first: an icon in use is there whole, or as it was.
bool writeFile(const std::filesystem::path& file, const Bytes& bytes)
{
    auto fresh = file;
    fresh += ".tmp";
    std::error_code failed, ignored;
    std::ofstream out(fresh, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (out)
        std::filesystem::rename(fresh, file, failed);
    if (out && !failed)
        return true;
    std::filesystem::remove(fresh, ignored);
    return false;
}

// The orientation tag of Exif data, which is a small TIFF file; 1 (upright) without a good one.
int exifOrientation(const unsigned char* tiff, size_t size)
{
    if (size < 8 || tiff[0] != tiff[1] || (tiff[0] != 'I' && tiff[0] != 'M'))
        return 1;
    // "II": the lowest byte of a number comes first, "MM": the highest.
    const auto number = [tiff, lowFirst = tiff[0] == 'I'](size_t at, int bytes) {
        uint32_t value = 0;
        for (int i = 0; i < bytes; ++i)
            value = value << 8 | tiff[at + (lowFirst ? bytes - 1 - i : i)];
        return value;
    };
    const size_t table = number(4, 4);
    if (number(2, 2) != 42 || table > size - 2)
        return 1;
    size_t entry = table + 2;
    for (uint32_t left = number(table, 2); left > 0 && entry + 12 <= size; --left, entry += 12)
    {
        if (number(entry, 2) != 0x0112)
            continue;
        const bool oneShort = number(entry + 2, 2) == 3 && number(entry + 4, 4) == 1;
        const uint32_t turn = number(entry + 8, 2);
        return oneShort && turn >= 1 && turn <= 8 ? static_cast<int>(turn) : 1;
    }
    return 1;
}

// A decoded picture: rows from the top, 3 bytes a pixel, or 4 with the opacity last.
struct Picture
{
    std::unique_ptr<unsigned char, void (*)(void*)> pixels{nullptr, stbi_image_free};
    int width = 0, height = 0;
    int channels = 3;
};

std::string stbReason()
{
    const char* reason = stbi_failure_reason();
    return std::string(" (") + (reason ? reason : "unknown") + ")";
}

// Whether stb knows the kind of picture, and if so its size.
bool lookAt(const Bytes& file, Picture& picture)
{
    return !file.empty() && file.size() <= INT_MAX &&
           stbi_info_from_memory(file.data(), static_cast<int>(file.size()), &picture.width,
                                 &picture.height, &picture.channels);
}

// Without pixels, and with `why`, when that fails.
Picture decode(const Bytes& file, std::string& why)
{
    constexpr long long MOST_PIXELS = 1 << 27; // four bytes each, all in memory at once
    Picture picture;
    if (!lookAt(file, picture))
    {
        why = "not a picture this app reads";
        why += file.empty()            ? " (an empty file)"
               : file.size() > INT_MAX ? " (file too large)"
                                       : stbReason();
        return picture;
    }
    if (static_cast<long long>(picture.width) * picture.height > MOST_PIXELS)
    {
        why = std::to_string(picture.width) + "x" + std::to_string(picture.height) +
              " pixels, more than this app converts";
        return picture;
    }
    // Grey becomes colour, with or without an opacity.
    picture.channels = picture.channels % 2 == 0 ? 4 : 3;
    picture.pixels.reset(stbi_load_from_memory(file.data(), static_cast<int>(file.size()), &picture.width,
                                               &picture.height, nullptr, picture.channels));
    if (!picture.pixels)
        why = "a picture that does not decode" + stbReason();
    return picture;
}

// The largest square from the middle of a picture as it is meant to be seen: a walk over the
// pixels as they are stored, so many from one to the next to the right and to the one below.
struct Square
{
    int side;
    ptrdiff_t first, right, down;
};

Square middleSquare(int width, int height, int orientation)
{
    // What brings the stored picture upright: a swap of x and y for the last four, and before
    // that, in what is stored, x or y or both counted from the other end.
    const bool swapped = orientation >= 5;
    const bool fromRight =
        orientation == 2 || orientation == 3 || orientation == 7 || orientation == 8;
    const bool fromBelow =
        orientation == 3 || orientation == 4 || orientation == 6 || orientation == 7;

    const int side    = std::min(width, height);
    const ptrdiff_t x = (width - side) / 2, y = (height - side) / 2, row = width;
    Square square{side, 0, fromRight ? -1 : 1, fromBelow ? -row : row};
    square.first = (fromBelow ? height - 1 - y : y) * row + (fromRight ? width - 1 - x : x);
    if (swapped)
        std::swap(square.right, square.down);
    return square;
}

// For each point of a line drawn anew: the old points it is mixed from, and how much of each.
struct Part
{
    int from;
    float share;
};
using Mix = std::vector<std::vector<Part>>;

Mix resized(int from, int to)
{
    const double scale = static_cast<double>(from) / to; // old points for each new one
    Mix mix(to);
    for (int i = 0; i < to; ++i)
    {
        if (scale >= 1.0)
        {
            // Smaller: the mean of all it covers, those at the ends in part.
            const double start = i * scale, end = (i + 1) * scale;
            for (int old = static_cast<int>(start); old < from && old < end; ++old)
            {
                const double covered = std::min(end, old + 1.0) - std::max(start, 1.0 * old);
                if (covered > 0.0)
                    mix[i].push_back({old, static_cast<float>(covered / scale)});
            }
        }
        else
        {
            // Larger: between the middles of the two nearest.
            const double at  = std::max(0.0, (i + 0.5) * scale - 0.5);
            const int before = static_cast<int>(at);
            const float next = static_cast<float>(at - before);
            mix[i].push_back({before, 1.0f - next});
            mix[i].push_back({std::min(before + 1, from - 1), next});
        }
    }
    return mix;
}

// Draws one line anew; the steps are from a point to the next, whose three colours lie together.
void redraw(const Mix& mix, const float* line, int step, float* to, int toStep)
{
    for (const auto& parts : mix)
    {
        for (int colour = 0; colour < 3; ++colour)
        {
            float sum = 0.0f;
            for (const Part& part : parts)
                sum += line[static_cast<size_t>(part.from) * step + colour] * part.share;
            to[colour] = sum;
        }
        to += toStep;
    }
}

// The icon's pixels, three bytes each.
Bytes drawIcon(const Picture& picture, const Square& square)
{
    constexpr int ROW = kSide * 3;
    const Mix mix     = resized(square.side, kSide);

    // Across first, one row of the square after the other: as floats a large photo would take
    // over 1 GB.
    std::vector<float> line(static_cast<size_t>(square.side) * 3);
    std::vector<float> narrow(static_cast<size_t>(square.side) * ROW);
    for (int y = 0; y < square.side; ++y)
    {
        ptrdiff_t at = square.first + y * square.down;
        for (size_t x = 0; x < line.size(); x += 3, at += square.right)
        {
            const unsigned char* pixel = picture.pixels.get() + at * picture.channels;
            const float opacity        = picture.channels == 4 ? pixel[3] / 255.0f : 1.0f;
            for (int colour = 0; colour < 3; ++colour) // on white
                line[x + colour] = pixel[colour] * opacity + 255.0f * (1.0f - opacity);
        }
        redraw(mix, line.data(), 3, &narrow[static_cast<size_t>(y) * ROW], 3);
    }

    std::vector<float> icon(kSide * ROW);
    for (int x = 0; x < ROW; x += 3)
        redraw(mix, &narrow[x], ROW, &icon[x], ROW);
    Bytes pixels(icon.size());
    std::transform(icon.begin(), icon.end(), pixels.begin(), [](float value) {
        return static_cast<unsigned char>(std::clamp(std::lround(value), 0L, 255L));
    });
    return pixels;
}

// The best JPEG of it that is not too large.
Bytes encode(const Bytes& pixels, std::string& why)
{
    const auto append = [](void* to, void* data, int size) {
        const auto* bytes = static_cast<const unsigned char*>(data);
        static_cast<Bytes*>(to)->insert(static_cast<Bytes*>(to)->end(), bytes, bytes + size);
    };
    Bytes jpeg;
    for (const int quality : {90, 85, 80, 70, 60, 50, 40})
    {
        jpeg.clear();
        const bool written = stbi_write_jpg_to_func(append, &jpeg, kSide, kSide, 3, pixels.data(), quality);
        if (written && jpeg.size() <= kMaxBytes)
            return jpeg;
        why = written ? "no JPEG of it fits in 128 KiB" : "the JPEG could not be written";
        if (!written)
            break;
    }
    return {};
}

// A made icon is called by its game and by what is in it: a new picture has a new name, and
// nothing goes on showing an old one. The hash is FNV-1a; its start is off by a digit, and has to
// stay, as the names are in use.
std::string iconName(const std::string& game, const Bytes& jpeg)
{
    unsigned long long hash = 1469598103934665603ULL;
    for (const unsigned char byte : jpeg)
        hash = (hash ^ byte) * 1099511628211ULL;
    char hex[17];
    std::snprintf(hex, sizeof(hex), "%016llx", hash);
    return game + "-" + hex + ".jpg";
}

bool isIconOf(const std::string& game, const std::string& name)
{
    const std::string start = game + "-", end = ".jpg";
    return name.size() == start.size() + 16 + end.size() && name.compare(0, start.size(), start) == 0 &&
           name.compare(name.size() - end.size(), end.size(), end) == 0 &&
           std::all_of(name.begin() + start.size(), name.end() - end.size(),
                       [](unsigned char c) { return std::isxdigit(c) != 0; });
}

// Icons made before for a game. Those named here stay.
void removeOldIcons(const std::filesystem::path& folder, const std::string& game,
                    const std::filesystem::path& made, const std::filesystem::path& inUse)
{
    std::error_code ec;
    for (std::filesystem::directory_iterator at(folder, ec), end; !ec && at != end; at.increment(ec))
    {
        const auto file = at->path().lexically_normal();
        std::error_code ignored;
        if (isIconOf(game, toUtf8(file.filename())) && file != made.lexically_normal() &&
            file != inUse.lexically_normal())
            std::filesystem::remove(file, ignored);
    }
}

// What ffmpeg makes of a picture stb does not know, as a PNG file. Empty, with `why`, without one.
Bytes throughFfmpeg(const std::string& ffmpeg, const std::string& path,
                    const std::filesystem::path& png, std::string& why)
{
    std::error_code ec;
    Process program;
    bool started = false;
    if (!ffmpeg.empty())
    {
        std::filesystem::create_directories(png.parent_path(), ec);
        std::filesystem::remove(png, ec);
        // The reason would be news to nobody: for the user it is one that is not there.
        started = program.start({{ffmpeg, "-nostdin", "-v", "error", "-i", path, "-frames:v", "1", "-y",
                                  toUtf8(png)}}).empty();
    }
    if (!started)
    {
        why = "a picture of a kind this app reads only with ffmpeg (WebP, HEIC or AVIF), and ffmpeg "
              "was not found. Save the picture as JPG or PNG (in Paint: File > Save as > PNG) and "
              "choose that, or install ffmpeg as the movie guide shows";
        return {};
    }
    std::string said;
    while (const auto line = program.readLine())
    {
        if (!line->empty()) // the last one says most
            said = " (" + *line + ")";
    }
    const int exitCode = program.wait();
    Bytes picture      = readFile(png).value_or(Bytes{});
    std::filesystem::remove(png, ec);
    if (exitCode == 0 && !picture.empty())
        return picture;
    why = "not a picture this app or ffmpeg reads" + said + ". Save it as JPG or PNG and choose that";
    return {};
}

} // namespace

// scripts/pack-game.py has the same check in the same words.
std::string icon::problem(const Bytes& data)
{
    if (data.size() > kMaxBytes)
        return std::to_string(data.size()) + " bytes, more than the " + std::to_string(kMaxBytes) +
               " an icon may have";
    if (!Segments::fits(data))
        return "not a JPEG file";

    Segments part(data);
    while (part.next())
    {
        if (!part.isFrame())
            continue;
        if (part.kind != 0xC0)
        {
            char text[64];
            const bool progressive = (part.kind & 3) == 2;
            std::snprintf(text, sizeof(text), "not a baseline JPEG (frame type 0x%02x%s)", part.kind,
                          progressive ? ", progressive" : "");
            return text;
        }
        if (part.start + 9 > data.size())
            return "a broken JPEG (frame header cut off)";
        const unsigned height = be16(&data[part.start + 5]), width = be16(&data[part.start + 7]);
        if (width == kSide && height == kSide)
            return {};
        return std::to_string(width) + "x" + std::to_string(height) + ", not 256x256";
    }
    if (part.broken)
        return "a broken JPEG (no marker at byte " + std::to_string(part.broken) + ")";
    return "a JPEG without a frame header";
}

int icon::orientation(const Bytes& jpeg)
{
    static constexpr char kExif[] = {'E', 'x', 'i', 'f', 0, 0};
    if (!Segments::fits(jpeg))
        return 1;
    for (Segments part(jpeg); part.next();)
    {
        if (part.length < 2 || part.start + 2 + part.length > jpeg.size())
            return 1;
        const size_t content = part.start + 4;
        if (part.kind == 0xE1 && part.length >= 2 + sizeof(kExif) &&
            std::memcmp(&jpeg[content], kExif, sizeof(kExif)) == 0)
            return exifOrientation(&jpeg[content] + sizeof(kExif), part.length - 2 - sizeof(kExif));
    }
    return 1;
}

Bytes icon::convert(const Bytes& picture, std::string& why)
{
    const Picture decoded = decode(picture, why);
    if (!decoded.pixels)
        return {};
    const Square square = middleSquare(decoded.width, decoded.height, orientation(picture));
    return encode(drawIcon(decoded, square), why);
}

// Gives the path of the icon: the picked file itself if the console can take it, else a new one
// on the shelf, where the game's older icons go but for the one in use.
std::string icon::fileFor(const std::string& path, const Shelf& shelf, const std::string& ffmpeg, std::string& why)
{
    std::optional<Bytes> picked = readFile(fromUtf8(path));
    if (!picked)
    {
        why = path + ": no such file, or it cannot be read";
        return {};
    }
    if (problem(*picked).empty() && orientation(*picked) == 1)
        return path;

    const std::filesystem::path icons = fromUtf8(shelf.folder);
    std::string trouble;
    Picture known;
    if (!lookAt(*picked, known))
        picked = throughFfmpeg(ffmpeg, path, icons / fromUtf8(shelf.game + "-decode.png"), trouble);
    const Bytes jpeg = trouble.empty() ? convert(*picked, trouble) : Bytes{};
    if (jpeg.empty())
    {
        why = path + ": " + trouble;
        return {};
    }

    const std::filesystem::path made = icons / fromUtf8(iconName(shelf.game, jpeg));
    std::error_code ignored;
    std::filesystem::create_directories(icons, ignored);
    if (!writeFile(made, jpeg))
    {
        why = "cannot write " + toUtf8(made);
        return {};
    }
    removeOldIcons(icons, shelf.game, made, fromUtf8(shelf.inUse));
    return toUtf8(made);
}
