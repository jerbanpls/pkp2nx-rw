// The icon picker's pictures of formats stb_image does not read (WebP, HEIC):
// icon::fileFor sends them through ffmpeg, and the result is an icon the
// title builder takes. Usage: gui_icon_ffmpeg <out dir> <ffmpeg> <picture>...
// Each picture must convert; then the first one again with no ffmpeg must
// fail with the "save it as JPG or PNG" advice.
#include "../src/gui/icon.hpp"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace o2n::gui;

int main(int argc, char** argv)
{
    if (argc < 4) {
        std::fprintf(stderr, "usage: gui_icon_ffmpeg <out dir> <ffmpeg> <picture>...\n");
        return 2;
    }
    std::string dir = argv[1], ffmpeg = argv[2];
    int bad = 0;
    for (int i = 3; i < argc; i++) {
        std::string why;
        std::string out = icon::fileFor(argv[i], {dir, "game" + std::to_string(i), ""}, ffmpeg, why);
        if (out.empty()) {
            std::printf("FAIL %s: %s\n", argv[i], why.c_str());
            bad++;
            continue;
        }
        std::ifstream f(out, std::ios::binary);
        std::vector<unsigned char> jpg((std::istreambuf_iterator<char>(f)),
                                       std::istreambuf_iterator<char>());
        std::string problem = icon::problem(jpg);
        std::printf("%s %s -> %s (%zu bytes)%s\n", problem.empty() ? "OK" : "FAIL", argv[i],
                    out.c_str(), jpg.size(), problem.empty() ? "" : (" " + problem).c_str());
        bad += !problem.empty();
    }
    std::string why;
    std::string none = icon::fileFor(argv[3], {dir, "nofff", ""}, "", why);
    bool advice = none.empty() && why.find("Save the picture as JPG or PNG") != std::string::npos;
    std::printf("%s no ffmpeg: %s\n", advice ? "OK" : "FAIL", why.c_str());
    bad += !advice;
    std::string missing = icon::fileFor(argv[3], {dir, "nofff", ""}, "/nonexistent/ffmpeg", why);
    advice = missing.empty() && why.find("ffmpeg was not found") != std::string::npos;
    std::printf("%s ffmpeg not there: %s\n", advice ? "OK" : "FAIL", why.c_str());
    bad += !advice;
    return bad ? 1 : 0;
}
