// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// A script is a text file with one step a line; empty lines, lines that start with # and steps
// that are not known are skipped.
//
//   wait MS             before the next step
//   press BUTTON [N]    N times, 1 if not said
//   key NAME [N]        the same for a key of the keyboard, by SDL's name for it (desktop app)
//   shot NAME           a picture, NAME.ppm in O2N_UI_SHOTS (else in the current folder)
//   focus               writes to the log what is selected
//   quit

#include "script.hpp"

#ifndef O2N_UI_DESKTOP

void o2n::ui::script::start() {}

#else

#include <SDL.h>
#include <algorithm>
#include <borealis.hpp>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glad/glad.h>
#include <queue>
#include <string>
#include <utility>
#include <vector>

namespace
{

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

constexpr milliseconds AT_START(800);     // the first page has appeared
constexpr milliseconds AFTER_PRESS(350);  // what it opened, too
constexpr milliseconds BETWEEN_PRESSES(180);

struct Step
{
    std::string command;
    std::string rest; // of the line
};

std::queue<Step> g_steps;
Clock::time_point g_next; // nothing happens before

// The press that is going on: which button, and how often still.
struct
{
    std::string button;
    int left = 0;
} g_press;

std::filesystem::path envPath(const char* name)
{
#ifdef _WIN32
    const std::wstring wide(name, name + std::strlen(name));
    const wchar_t* value = _wgetenv(wide.c_str());
#else
    const char* value = std::getenv(name);
#endif
    return value ? std::filesystem::path(value) : std::filesystem::path();
}

Step parseLine(const std::string& line)
{
    const char* const blanks = " \t\r";
    const size_t from        = line.find_first_not_of(blanks);
    if (from == std::string::npos)
        return {};
    const size_t to = line.find_first_of(blanks, from);
    if (to == std::string::npos)
        return {line.substr(from), ""};
    // One space parts them; any more belong to the rest, as in the name of a picture.
    return {line.substr(from, to - from), line.substr(line[to] == ' ' ? to + 1 : to)};
}

const std::pair<const char*, brls::ControllerButton> BUTTONS[] = {
    {"a", brls::BUTTON_A},
    {"b", brls::BUTTON_B},
    {"x", brls::BUTTON_X},
    {"y", brls::BUTTON_Y},
    {"l", brls::BUTTON_LB},
    {"r", brls::BUTTON_RB},
    {"plus", brls::BUTTON_START},
    {"minus", brls::BUTTON_BACK},
    {"up", brls::BUTTON_NAV_UP},
    {"down", brls::BUTTON_NAV_DOWN},
    {"left", brls::BUTTON_NAV_LEFT},
    {"right", brls::BUTTON_NAV_RIGHT},
};

// One press of the button in g_press.
void pressOnce()
{
    const brls::ControllerButton* button = nullptr;
    for (const auto& [name, value] : BUTTONS)
        if (g_press.button == name)
            button = &value;

    g_press.left--;
    g_next = Clock::now() + (g_press.left > 0 ? BETWEEN_PRESSES : AFTER_PRESS);
    if (button)
        brls::Application::onControllerButtonPressed(*button, false);
    else
        brls::Logger::error("script: no button {}", g_press.button);
}

void press(const std::string& what)
{
    const size_t space = what.find(' ');
    g_press.button     = what.substr(0, space);
    g_press.left       = 1;
    if (space != std::string::npos)
        g_press.left = std::max(1, std::atoi(what.c_str() + space + 1));
    pressOnce();
}

void key(const std::string& what)
{
    const size_t space = what.find(' ');
    const std::string name = what.substr(0, space);
    const int times = space == std::string::npos ? 1 : std::max(1, std::atoi(what.c_str() + space + 1));
    for (int i = 0; i < times; i++)
        for (const Uint32 way : {SDL_KEYDOWN, SDL_KEYUP})
        {
            SDL_Event event{};
            event.type                = way;
            event.key.keysym.scancode = SDL_GetScancodeFromName(name.c_str());
            event.key.keysym.sym      = SDL_GetKeyFromName(name.c_str());
            SDL_PushEvent(&event);
        }
    g_next = Clock::now() + AFTER_PRESS;
}

void wait(const std::string& ms)
{
    const double length = std::max(0.0, std::atof(ms.c_str()));
    g_next              = Clock::now() + milliseconds(static_cast<long long>(length));
}

// The picture in the window, as a PPM file: no library is needed to write or to read it.
void takeShot(const std::string& name)
{
#ifdef _WIN32
    const std::filesystem::path file = std::filesystem::u8path(name + ".ppm");
#else
    const std::filesystem::path file = name + ".ppm";
#endif
    std::filesystem::path folder = envPath("O2N_UI_SHOTS");
    if (folder.empty())
        folder = ".";

    GLint view[4] = {}; // x, y, width, height
    glGetIntegerv(GL_VIEWPORT, view);
    const GLint width = view[2], height = view[3];
    if (width <= 0 || height <= 0)
        return;

    const size_t line = static_cast<size_t>(width) * 3;
    std::vector<char> pixels(line * height);
    glPixelStorei(GL_PACK_ALIGNMENT, 1); // no filling: a width need not divide by 4
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());

    std::ofstream out(folder / file, std::ios::binary);
    if (!out)
        return;
    out << "P6\n" << width << " " << height << "\n255\n";
    // OpenGL begins with the bottom line, a picture file with the top one
    for (size_t above = pixels.size(); above > 0; above -= line)
        out.write(&pixels[above - line], static_cast<std::streamsize>(line));
    brls::Logger::info("script: shot {}", (folder / file).string());
}

void sayFocus()
{
    brls::View* const selected = brls::Application::getCurrentFocus();
    std::string what           = selected ? selected->describe() : "(none)";
    if (auto* cell = dynamic_cast<brls::DetailCell*>(selected))
        what += " \"" + cell->title->getFullText() + "\" = \"" + cell->detail->getFullText() + "\"";
    brls::Logger::info("script: selected {}", what);
}

const std::pair<const char*, void (*)(const std::string& rest)> COMMANDS[] = {
    {"wait", wait},
    {"press", press},
    {"key", key},
    {"shot", takeShot},
    {"focus", [](const std::string&) { sayFocus(); }},
    {"quit", [](const std::string&) { brls::Application::quit(); }},
};

// In each turn of the main loop: at most one step or one press.
void playOn()
{
    if (Clock::now() < g_next)
        return;
    if (g_press.left > 0)
        return pressOnce();
    if (g_steps.empty())
        return;
    const Step step = std::move(g_steps.front());
    g_steps.pop();
    for (const auto& [name, act] : COMMANDS)
        if (step.command == name)
            return act(step.rest);
}

} // namespace

void o2n::ui::script::start()
{
    const std::filesystem::path script = envPath("O2N_UI_SCRIPT");
    if (script.empty())
        return;
    std::ifstream file(script);
    for (std::string line; std::getline(file, line);)
        if (!line.empty() && line[0] != '#')
            g_steps.push(parseLine(line));
    if (g_steps.empty())
        return;
    g_next = Clock::now() + AT_START;
    brls::Application::getRunLoopEvent()->subscribe(playOn);
}

#endif
