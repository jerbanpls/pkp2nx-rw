// Desktop checks: a line-based script of button presses, waits and
// screenshots, read from $O2N_UI_SCRIPT. Screenshots go to
// $O2N_UI_SHOTS/<name>.ppm. Not built into the console's app.
//
//   wait 500          milliseconds
//   press a|b|x|y|l|r|plus|minus|up|down|left|right [count]
//   shot <name>
//   focus             log the focused view and its title
//   quit
#include "script.hpp"

#include <borealis.hpp>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <sstream>
#include <vector>

#ifdef O2N_UI_DESKTOP
#include <glad/glad.h>
#ifdef _WIN32
#include <filesystem>
#endif
#endif

namespace o2n::ui::script
{
#ifdef O2N_UI_DESKTOP
namespace
{
std::deque<std::string> g_lines;
double g_resume = 0;

double nowMs()
{
    using namespace std::chrono;
    return (double)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

bool buttonFor(const std::string& n, brls::ControllerButton& b)
{
    static const struct {
        const char* name;
        brls::ControllerButton button;
    } k[] = {
        {"a", brls::BUTTON_A},          {"b", brls::BUTTON_B},
        {"x", brls::BUTTON_X},          {"y", brls::BUTTON_Y},
        {"l", brls::BUTTON_LB},         {"r", brls::BUTTON_RB},
        {"plus", brls::BUTTON_START},   {"minus", brls::BUTTON_BACK},
        {"up", brls::BUTTON_NAV_UP},    {"down", brls::BUTTON_NAV_DOWN},
        {"left", brls::BUTTON_NAV_LEFT}, {"right", brls::BUTTON_NAV_RIGHT},
    };
    for (auto& e : k) {
        if (n == e.name) {
            b = e.button;
            return true;
        }
    }
    return false;
}

void shot(const std::string& name)
{
#ifdef _WIN32
    const wchar_t* dir = _wgetenv(L"O2N_UI_SHOTS");
    auto path = std::filesystem::path(dir && *dir ? dir : L".") /
                std::filesystem::u8path(name + ".ppm");
#else
    const char* dir = std::getenv("O2N_UI_SHOTS");
    std::string path = std::string(dir && *dir ? dir : ".") + "/" + name + ".ppm";
#endif
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    int w = vp[2], h = vp[3];
    std::vector<unsigned char> px((size_t)w * h * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, px.data());
#ifdef _WIN32
    FILE* f = _wfopen(path.c_str(), L"wb");
#else
    FILE* f = std::fopen(path.c_str(), "wb");
#endif
    if (!f) {
        return;
    }
    std::fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = h - 1; y >= 0; y--) {
        std::fwrite(&px[(size_t)y * w * 3], 1, (size_t)w * 3, f);
    }
    std::fclose(f);
#ifdef _WIN32
    brls::Logger::info("script: shot {}", path.u8string());
#else
    brls::Logger::info("script: shot {}", path);
#endif
}

void step()
{
    if (g_lines.empty() || nowMs() < g_resume) {
        return;
    }
    std::string line = g_lines.front();
    g_lines.pop_front();
    std::istringstream in(line);
    std::string cmd, arg;
    in >> cmd;
    std::getline(in, arg);
    if (!arg.empty() && arg[0] == ' ') {
        arg.erase(0, 1);
    }
    if (cmd == "wait") {
        g_resume = nowMs() + std::atof(arg.c_str());
    } else if (cmd == "press") {
        std::istringstream a(arg);
        std::string name;
        int count = 1;
        a >> name >> count;
        brls::ControllerButton b;
        if (buttonFor(name, b)) {
            // One press a step: presses in the same frame count once.
            brls::Application::onControllerButtonPressed(b, false);
            if (count > 1) {
                g_lines.push_front("press " + name + " " + std::to_string(count - 1));
            }
        } else {
            brls::Logger::error("script: no button {}", name);
        }
        g_resume = nowMs() + (count > 1 ? 180 : 350);
    } else if (cmd == "shot") {
        shot(arg);
    } else if (cmd == "focus") {
        brls::View* v = brls::Application::getCurrentFocus();
        std::string what = v ? v->describe() : "(none)";
        if (auto c = dynamic_cast<brls::DetailCell*>(v)) {
            what += " \"" + c->title->getFullText() + "\" = \"" + c->detail->getFullText() + "\"";
        }
        brls::Logger::info("script: focus {}", what);
    } else if (cmd == "quit") {
        brls::Application::quit();
    }
}
}

void start()
{
#ifdef _WIN32
    const wchar_t* path = _wgetenv(L"O2N_UI_SCRIPT");
#else
    const char* path = std::getenv("O2N_UI_SCRIPT");
#endif
    if (!path || !*path) {
        return;
    }
#ifdef _WIN32
    std::ifstream f{std::filesystem::path(path)};
#else
    std::ifstream f(path);
#endif
    std::string line;
    while (std::getline(f, line)) {
        if (!line.empty() && line[0] != '#') {
            g_lines.push_back(line);
        }
    }
    if (!g_lines.empty()) {
        g_resume = nowMs() + 800; // the first frames and the tab animation
        brls::Application::getRunLoopEvent()->subscribe([] { step(); });
    }
}
#else
void start()
{
}
#endif
}
