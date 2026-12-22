// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "script.hpp"

#ifdef O2N_UI_DESKTOP

#include <borealis.hpp>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <glad/glad.h>
#include <string>
#include <vector>

namespace o2n::ui::script
{
namespace
{

using Clock = std::chrono::steady_clock;

struct Step
{
    std::string cmd;
    std::string arg;
};

struct State
{
    std::deque<Step> queue;
    Clock::time_point nextAt{};
    bool active = false;
};

State g_state;

std::filesystem::path envPath(const char* name)
{
#ifdef _WIN32
    std::wstring wname(name, name + std::strlen(name));
    const wchar_t* val = _wgetenv(wname.c_str());
    if (!val || !val[0])
        return {};
    return std::filesystem::path(val);
#else
    const char* val = std::getenv(name);
    if (!val || !val[0])
        return {};
    return std::filesystem::path(val);
#endif
}

Step parseLine(const std::string& line)
{
    Step st;
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r'))
        ++i;
    size_t start = i;
    while (i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r')
        ++i;
    st.cmd = line.substr(start, i - start);
    if (i < line.size() && line[i] == ' ')
        ++i;
    st.arg = line.substr(i);
    return st;
}

bool lookupButton(const std::string& name, brls::ControllerButton& out)
{
    if (name == "a")
        out = brls::BUTTON_A;
    else if (name == "b")
        out = brls::BUTTON_B;
    else if (name == "x")
        out = brls::BUTTON_X;
    else if (name == "y")
        out = brls::BUTTON_Y;
    else if (name == "l")
        out = brls::BUTTON_LB;
    else if (name == "r")
        out = brls::BUTTON_RB;
    else if (name == "plus")
        out = brls::BUTTON_START;
    else if (name == "minus")
        out = brls::BUTTON_BACK;
    else if (name == "up")
        out = brls::BUTTON_NAV_UP;
    else if (name == "down")
        out = brls::BUTTON_NAV_DOWN;
    else if (name == "left")
        out = brls::BUTTON_NAV_LEFT;
    else if (name == "right")
        out = brls::BUTTON_NAV_RIGHT;
    else
        return false;
    return true;
}

void writeShot(const std::string& name)
{
    std::filesystem::path dir = envPath("O2N_UI_SHOTS");
    if (dir.empty())
        dir = ".";
#ifdef _WIN32
    std::filesystem::path file = dir / (std::filesystem::u8path(name) += ".ppm");
#else
    std::filesystem::path file = dir / (name + ".ppm");
#endif

    GLint vp[4] = {};
    glGetIntegerv(GL_VIEWPORT, vp);
    int w = vp[2];
    int h = vp[3];
    if (w <= 0 || h <= 0)
        return;

    std::vector<unsigned char> pixels(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());

    std::ofstream out(file, std::ios::binary);
    if (!out)
        return;
    out << "P6\n" << w << " " << h << "\n255\n";
    size_t rowBytes = static_cast<size_t>(w) * 3;
    for (int y = h - 1; y >= 0; --y)
        out.write(reinterpret_cast<const char*>(pixels.data() + static_cast<size_t>(y) * rowBytes),
                  static_cast<std::streamsize>(rowBytes));
    brls::Logger::info("script: shot {}", file.string());
}

void runStep(const Step& st)
{
    auto now = Clock::now();
    if (st.cmd == "wait")
    {
        double ms = std::atof(st.arg.c_str());
        if (ms < 0.0)
            ms = 0.0;
        g_state.nextAt = now + std::chrono::milliseconds(static_cast<long long>(ms));
    }
    else if (st.cmd == "press")
    {
        std::string name;
        int count = 1;
        size_t sp = st.arg.find(' ');
        if (sp == std::string::npos)
        {
            name = st.arg;
        }
        else
        {
            name  = st.arg.substr(0, sp);
            count = std::atoi(st.arg.c_str() + sp + 1);
            if (count < 1)
                count = 1;
        }

        brls::ControllerButton btn = brls::BUTTON_A;
        if (lookupButton(name, btn))
            brls::Application::onControllerButtonPressed(btn, false);
        else
            brls::Logger::error("script: no button {}", name);

        if (count > 1)
        {
            g_state.queue.push_front({"press", name + " " + std::to_string(count - 1)});
            g_state.nextAt = now + std::chrono::milliseconds(180);
        }
        else
        {
            g_state.nextAt = now + std::chrono::milliseconds(350);
        }
    }
    else if (st.cmd == "shot")
    {
        writeShot(st.arg);
    }
    else if (st.cmd == "focus")
    {
        brls::View* v = brls::Application::getCurrentFocus();
        if (!v)
        {
            brls::Logger::info("script: focus (none)");
        }
        else
        {
            std::string desc = v->describe();
            if (auto* cell = dynamic_cast<brls::DetailCell*>(v))
            {
                desc += " \"" + cell->title->getFullText() + "\" = \"" +
                        cell->detail->getFullText() + "\"";
            }
            brls::Logger::info("script: focus {}", desc);
        }
    }
    else if (st.cmd == "quit")
    {
        brls::Application::quit();
    }
}

} // namespace

void start()
{
    std::filesystem::path scriptPath = envPath("O2N_UI_SCRIPT");
    if (scriptPath.empty())
        return;

    std::ifstream in(scriptPath);
    if (!in)
        return;

    std::string line;
    while (std::getline(in, line))
    {
        if (line.empty() || line[0] == '#')
            continue;
        g_state.queue.push_back(parseLine(line));
    }
    if (g_state.queue.empty())
        return;

    g_state.nextAt = Clock::now() + std::chrono::milliseconds(800);
    g_state.active = true;

    brls::Application::getRunLoopEvent()->subscribe([]() {
        if (!g_state.active || g_state.queue.empty())
            return;
        if (Clock::now() < g_state.nextAt)
            return;
        Step st = std::move(g_state.queue.front());
        g_state.queue.pop_front();
        runStep(st);
    });
}

} // namespace o2n::ui::script

#else

namespace o2n::ui::script
{
void start()
{
}
} // namespace o2n::ui::script

#endif
