// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "icon.hpp"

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
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_ONLY_BMP
#define STBI_ONLY_GIF
#define STBI_ONLY_PSD
#include "stb_image.h"

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
#ifdef __GNUC__
#pragma GCC diagnostic pop
#endif

namespace o2n::gui::icon
{
namespace
{

using Bytes = std::vector<unsigned char>;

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

std::filesystem::path fromUtf8(const std::string& s)
{
#if defined(_WIN32) && defined(__cpp_char8_t)
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
#else
    return std::filesystem::u8path(s);
#endif
}

std::string toUtf8(const std::filesystem::path& p)
{
    auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

bool readFileBytes(const std::filesystem::path& p, std::vector<unsigned char>& out)
{
    std::ifstream in(p, std::ios::binary);
    if (!in)
        return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

void writeVec(void* ctx, void* data, int size)
{
    auto* dst = static_cast<std::vector<unsigned char>*>(ctx);
    auto* src = static_cast<const unsigned char*>(data);
    dst->insert(dst->end(), src, src + size);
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

void resampleAxis(const float* src, int srcLen, int stride, float* dst, int dstLen, int dstStride)
{
    double scale = static_cast<double>(srcLen) / static_cast<double>(dstLen);
    if (scale >= 1.0)
    {
        for (int o = 0; o < dstLen; ++o)
        {
            double lo = o * scale;
            double hi = (o + 1) * scale;
            int first = static_cast<int>(std::floor(lo));
            int last  = std::min(srcLen - 1, static_cast<int>(std::ceil(hi)) - 1);
            float acc[3] = {0.0f, 0.0f, 0.0f};
            for (int s = first; s <= last; ++s)
            {
                double overlap = std::min(hi, static_cast<double>(s + 1)) -
                                 std::max(lo, static_cast<double>(s));
                if (overlap <= 0.0)
                    continue;
                float w = static_cast<float>(overlap / scale);
                for (int c = 0; c < 3; ++c)
                    acc[c] += src[s * stride + c] * w;
            }
            for (int c = 0; c < 3; ++c)
                dst[o * dstStride + c] = acc[c];
        }
    }
    else
    {
        for (int o = 0; o < dstLen; ++o)
        {
            double pos = (o + 0.5) * scale - 0.5;
            int i0     = std::clamp(static_cast<int>(std::floor(pos)), 0, srcLen - 1);
            int i1     = std::clamp(i0 + 1, 0, srcLen - 1);
            float t    = static_cast<float>(pos - std::floor(pos));
            if (pos < 0.0)
                t = 0.0f;
            for (int c = 0; c < 3; ++c)
                dst[o * dstStride + c] = src[i0 * stride + c] * (1.0f - t) + src[i1 * stride + c] * t;
        }
    }
}

uint64_t fnv1a(const std::vector<unsigned char>& bytes)
{
    uint64_t h = 1469598103934665603ULL;
    for (unsigned char b : bytes)
    {
        h ^= b;
        h *= 1099511628211ULL;
    }
    return h;
}

bool isStaleIconName(const std::string& name, const std::string& folder)
{
    std::string prefix = folder + "-";
    if (name.size() != prefix.size() + 16 + 4)
        return false;
    if (name.compare(0, prefix.size(), prefix) != 0)
        return false;
    if (name.compare(name.size() - 4, 4, ".jpg") != 0)
        return false;
    for (size_t i = 0; i < 16; ++i)
    {
        if (!std::isxdigit(static_cast<unsigned char>(name[prefix.size() + i])))
            return false;
    }
    return true;
}

} // namespace

// scripts/pack-game.py has the same check in the same words.
std::string problem(const std::vector<unsigned char>& data)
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

int orientation(const std::vector<unsigned char>& jpeg)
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

std::vector<unsigned char> convert(const std::vector<unsigned char>& picture, std::string& why)
{
    if (picture.empty())
    {
        why = "not a picture this app reads (an empty file)";
        return {};
    }
    if (picture.size() > static_cast<size_t>(INT_MAX))
    {
        why = "not a picture this app reads (file too large)";
        return {};
    }

    int w = 0, h = 0, ch = 0;
    if (!stbi_info_from_memory(picture.data(), static_cast<int>(picture.size()), &w, &h, &ch))
    {
        const char* reason = stbi_failure_reason();
        why = std::string("not a picture this app reads (") + (reason ? reason : "unknown") + ")";
        return {};
    }

    if (static_cast<long long>(w) * static_cast<long long>(h) > (1LL << 27))
    {
        why = std::to_string(w) + "x" + std::to_string(h) + " pixels, more than this app converts";
        return {};
    }

    int wantCh = (ch == 2 || ch == 4) ? 4 : 3;
    int dw = 0, dh = 0, gotCh = 0;
    unsigned char* raw = stbi_load_from_memory(picture.data(), static_cast<int>(picture.size()),
                                               &dw, &dh, &gotCh, wantCh);
    if (!raw)
    {
        const char* reason = stbi_failure_reason();
        why = std::string("a picture that does not decode (") + (reason ? reason : "unknown") + ")";
        return {};
    }

    int orient  = orientation(picture);
    int dispW   = (orient >= 5 && orient <= 8) ? dh : dw;
    int dispH   = (orient >= 5 && orient <= 8) ? dw : dh;
    int side    = std::min(dispW, dispH);
    int offX    = (dispW - side) / 2;
    int offY    = (dispH - side) / 2;

    // One row of the square at a time: a full-size float copy of a large photo takes over 1 GB.
    std::vector<float> line(static_cast<size_t>(side) * 3);
    std::vector<float> tmp(static_cast<size_t>(side) * kSide * 3);
    for (int y = 0; y < side; ++y)
    {
        for (int x = 0; x < side; ++x)
        {
            int ux = x + offX;
            int uy = y + offY;
            int sx = ux, sy = uy;
            switch (orient)
            {
            case 2: sx = dispW - 1 - ux; sy = uy; break;
            case 3: sx = dispW - 1 - ux; sy = dispH - 1 - uy; break;
            case 4: sx = ux; sy = dispH - 1 - uy; break;
            case 5: sx = uy; sy = ux; break;
            case 6: sx = uy; sy = dh - 1 - ux; break;
            case 7: sx = dw - 1 - uy; sy = dh - 1 - ux; break;
            case 8: sx = dw - 1 - uy; sy = ux; break;
            default: break;
            }
            sx = std::clamp(sx, 0, dw - 1);
            sy = std::clamp(sy, 0, dh - 1);
            const unsigned char* p = raw + (static_cast<size_t>(sy) * dw + sx) * wantCh;
            float* d = line.data() + static_cast<size_t>(x) * 3;
            if (wantCh == 4)
            {
                float a = p[3] / 255.0f;
                for (int c = 0; c < 3; ++c)
                    d[c] = p[c] * a + 255.0f * (1.0f - a);
            }
            else
            {
                for (int c = 0; c < 3; ++c)
                    d[c] = static_cast<float>(p[c]);
            }
        }
        resampleAxis(line.data(), side, 3, tmp.data() + static_cast<size_t>(y) * kSide * 3, kSide,
                     3);
    }
    stbi_image_free(raw);

    std::vector<float> outF(static_cast<size_t>(kSide) * kSide * 3);
    for (int x = 0; x < kSide; ++x)
        resampleAxis(tmp.data() + static_cast<size_t>(x) * 3, side, kSide * 3,
                     outF.data() + static_cast<size_t>(x) * 3, kSide, kSide * 3);

    std::vector<unsigned char> rgb(static_cast<size_t>(kSide) * kSide * 3);
    for (size_t i = 0; i < rgb.size(); ++i)
        rgb[i] = static_cast<unsigned char>(std::clamp<long>(std::lround(outF[i]), 0, 255));

    const int qualities[] = {90, 85, 80, 70, 60, 50, 40};
    for (int q : qualities)
    {
        std::vector<unsigned char> encoded;
        if (!stbi_write_jpg_to_func(writeVec, &encoded, kSide, kSide, 3, rgb.data(), q))
        {
            why = "the JPEG could not be written";
            return {};
        }
        if (encoded.size() <= kMaxBytes)
            return encoded;
    }

    why = "no JPEG of it fits in 128 KiB";
    return {};
}

std::string fileFor(const std::string& path, const std::string& dir, const std::string& folder,
                    const std::string& keep, const std::string& ffmpeg, std::string& why)
{
    std::vector<unsigned char> data;
    if (!readFileBytes(fromUtf8(path), data))
    {
        why = "cannot read " + path;
        return {};
    }

    if (problem(data).empty() && orientation(data) == 1)
        return path;

    int pw = 0, ph = 0, pch = 0;
    bool readable = !data.empty() && data.size() <= static_cast<size_t>(INT_MAX) &&
                    stbi_info_from_memory(data.data(), static_cast<int>(data.size()), &pw, &ph,
                                          &pch);
    if (!readable)
    {
        const std::string noFfmpeg =
            "a picture of a kind this app reads only with ffmpeg (WebP, HEIC or AVIF), and ffmpeg "
            "was not found. Save the picture as JPG or PNG (in Paint: File > Save as > PNG) and "
            "choose that, or install ffmpeg as the movie guide shows";
        if (ffmpeg.empty())
        {
            why = path + ": " + noFfmpeg;
            return {};
        }

        std::error_code ec;
        std::filesystem::path dirPath = fromUtf8(dir);
        std::filesystem::create_directories(dirPath, ec);
        std::filesystem::path tmpPng = dirPath / fromUtf8(folder + "-decode.png");
        std::filesystem::remove(tmpPng, ec);

        Process proc;
        std::string startErr;
        std::vector<std::string> args = {ffmpeg, "-nostdin", "-v", "error", "-i", path,
                                         "-frames:v", "1", "-y", toUtf8(tmpPng)};
        if (!proc.start(args, {}, startErr))
        {
            why = path + ": " + noFfmpeg;
            return {};
        }

        std::string line, lastNonEmpty;
        while (proc.readLine(line))
        {
            if (!line.empty())
                lastNonEmpty = line;
        }
        int exitCode = proc.wait();

        std::vector<unsigned char> pngBytes;
        readFileBytes(tmpPng, pngBytes);
        std::filesystem::remove(tmpPng, ec);

        if (exitCode != 0 || pngBytes.empty())
        {
            why = path + ": not a picture this app or ffmpeg reads" +
                  (lastNonEmpty.empty() ? "" : " (" + lastNonEmpty + ")") +
                  ". Save it as JPG or PNG and choose that";
            return {};
        }
        data = std::move(pngBytes);
    }

    std::string reason;
    std::vector<unsigned char> jpg = convert(data, reason);
    if (jpg.empty())
    {
        why = path + ": " + reason;
        return {};
    }

    char hex[17];
    std::snprintf(hex, sizeof(hex), "%016llx", static_cast<unsigned long long>(fnv1a(jpg)));
    std::string outName = folder + "-" + hex + ".jpg";

    std::error_code ec;
    std::filesystem::path dirPath = fromUtf8(dir);
    std::filesystem::create_directories(dirPath, ec);
    std::filesystem::path outPath = dirPath / fromUtf8(outName);
    std::filesystem::path tmpPath = dirPath / fromUtf8(outName + ".tmp");

    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out)
        {
            why = "cannot write " + toUtf8(outPath);
            return {};
        }
        out.write(reinterpret_cast<const char*>(jpg.data()), static_cast<std::streamsize>(jpg.size()));
        out.close();
        if (out.fail())
        {
            std::filesystem::remove(tmpPath, ec);
            why = "cannot write " + toUtf8(outPath);
            return {};
        }
    }

    std::filesystem::rename(tmpPath, outPath, ec);
    if (ec)
    {
        std::filesystem::remove(tmpPath, ec);
        why = "cannot write " + toUtf8(outPath);
        return {};
    }

    std::filesystem::path keepNorm = keep.empty() ? std::filesystem::path{} : fromUtf8(keep).lexically_normal();
    for (const auto& entry : std::filesystem::directory_iterator(dirPath, ec))
    {
        if (ec)
            break;
        std::string name = toUtf8(entry.path().filename());
        if (name == outName || !isStaleIconName(name, folder))
            continue;
        if (!keepNorm.empty() && entry.path().lexically_normal() == keepNorm)
            continue;
        std::filesystem::remove(entry.path(), ec);
        ec.clear();
    }

    return toUtf8(outPath);
}

} // namespace o2n::gui::icon
