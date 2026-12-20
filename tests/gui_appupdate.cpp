// The self-update's AppImage swap and detached start (src/gui/appupdate.cpp).
// usage: gui_appupdate <empty dir>
#include "../src/gui/appupdate.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace fs = std::filesystem;
using namespace o2n::gui;

static std::string read(const fs::path& p)
{
    std::ifstream f(p);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

int main(int argc, char** argv)
{
    if (argc != 2) {
        return 2;
    }
    fs::path d = argv[1];
    int bad = 0;
    auto check = [&](bool ok, const std::string& what) {
        std::printf("%s %s\n", ok ? "OK" : "FAIL", what.c_str());
        bad += !ok;
    };
    std::ofstream(d / "app.AppImage") << "old";
    std::ofstream(d / "download") << "new";
    std::string why;
    bool ok = appupdate::replaceAppImage((d / "download").string(), (d / "app.AppImage").string(), why);
    check(ok, "swap works " + why);
    check(read(d / "app.AppImage") == "new", "the new one is in place");
    check(read(d / "app.AppImage.previous") == "old", "the old one stays as .previous");
    check((fs::status(d / "app.AppImage").permissions() & fs::perms::owner_exec) != fs::perms::none,
          "the new one is executable");
    check(!fs::exists(d / "app.AppImage.new"), "no .new left over");
    ok = appupdate::replaceAppImage((d / "missing").string(), (d / "app.AppImage").string(), why);
    check(!ok && read(d / "app.AppImage") == "new", "a missing download changes nothing");
    ok = appupdate::startDetached({ "/bin/sh", "-c", "echo started > \"$0\"", (d / "marker").string() }, why);
    for (int i = 0; i < 50 && !fs::exists(d / "marker"); i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    check(ok && read(d / "marker") == "started\n", "a detached program runs");
    setenv("PKP2NX_DROP_ME", "parent", 1);
    ok = appupdate::startDetached({ "/bin/sh", "-c", "echo \"[${PKP2NX_DROP_ME:-}]\" > \"$0\"",
                                    (d / "envmarker").string() },
                                  why, { "PKP2NX_DROP_ME" });
    for (int i = 0; i < 50 && !fs::exists(d / "envmarker"); i++) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    check(ok && read(d / "envmarker") == "[]\n", "a dropped variable does not reach the program");
    const char* kept = std::getenv("PKP2NX_DROP_ME");
    check(kept && std::string(kept) == "parent", "the app keeps its own variable");
    check(!appupdate::startDetached({ "/nonexistent/program" }, why), "a missing program is reported");
    return bad ? 1 : 0;
}
