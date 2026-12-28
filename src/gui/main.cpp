// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "connection.hpp"
#include "desk.hpp"
#include "engine.hpp"
#include "kit.hpp"
#include "onlyone.hpp"
#include "screens.hpp"
#ifdef O2N_UI_TOURS
#include "script.hpp"
#endif
#include "tasks.hpp"

#include <borealis.hpp>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <string>

#ifdef _WIN32
#include <SDL_main.h>
#endif

using namespace o2n;
using namespace o2n::gui;

namespace
{

// O2N_GUI_REPO: the checkout for this run only. Set but empty it means none.
std::optional<std::string> checkoutForThisRun()
{
#ifdef _WIN32
    if (const wchar_t* path = _wgetenv(L"O2N_GUI_REPO"))
        return std::filesystem::path(path).u8string();
#else
    if (const char* path = std::getenv("O2N_GUI_REPO"))
        return path;
#endif
    return std::nullopt;
}

void chooseCheckout()
{
    std::string& repo = settings().repo;
    if (const auto given = checkoutForThisRun())
    {
        repo = *given;
        return;
    }
    // An app that brings a version of its own sets that up; others look for one near them.
    if (!enginePath(repo).empty() || !payload().dir.empty())
        return;
    const std::string found = findRepo();
    if (found.empty())
        return;
    repo = found;
    saveSettings();
}

// borealis reads ./resources: in the app's folder, or in the bundle on macOS.
void enterAppFolder()
{
    const std::string app = appDir();
    if (app.empty())
        return;
    std::error_code ignored;
    std::filesystem::path folder = std::filesystem::u8path(app);
#ifdef __APPLE__
    if (std::filesystem::is_directory(folder / "../Resources/resources", ignored))
        folder /= "../Resources";
#endif
    std::filesystem::current_path(folder, ignored);
}

// Closing would lose the work that runs, so that is asked first.
std::optional<desk::Dialog> questionBeforeClosing()
{
    const auto work = runningWork();
    if (work.empty())
        return std::nullopt;
    desk::Dialog question{"Close PKP2NX?", joinAnd(work) + " would stop." +
                          (buildingShaders() ? " The shaders go on without the app." : ""), "Stop and Close"};
    question.look = desk::Kind::Danger;
    return question;
}

#ifdef __APPLE__
void extendMacPath()
{
    const char* cur = std::getenv("PATH");
    std::string path(cur ? cur : "");
    const char* extra[] = {"/opt/homebrew/bin", "/usr/local/bin", "/opt/local/bin"};
    for (const char* dir : extra)
    {
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec))
            continue;
        std::string needle(dir);
        bool found = false;
        size_t pos = 0;
        while (pos <= path.size())
        {
            size_t colon = path.find(':', pos);
            size_t end   = (colon == std::string::npos) ? path.size() : colon;
            if (path.compare(pos, end - pos, needle) == 0)
            {
                found = true;
                break;
            }
            if (colon == std::string::npos)
                break;
            pos = colon + 1;
        }
        if (!found)
        {
            if (!path.empty())
                path.push_back(':');
            path += needle;
        }
    }
    setenv("PATH", path.c_str(), 1);
}
#endif

} // namespace

int main(int argc, char* argv[])
{
    ui::readArguments(argc, argv);
    if (!onlyOneOpen())
        return EXIT_SUCCESS;
    settings() = readSettings();
#ifdef __APPLE__
    extendMacPath();
#endif
    chooseCheckout();
    enterAppFolder();

    // The button symbols of the console are not needed here; borealis wants a font for them.
    brls::FontLoader::USER_ICON_PATH = brls::FontLoader::USER_FONT_PATH;
    if (!ui::openWindow(brls::LOCALE_EN_US))
        return EXIT_FAILURE;
    ui::applyStyle(ui::lookFrom(settings().look));
    desk::install(questionBeforeClosing, [] { return anyRunning("set:"); }, goBack);
    watchConnection();

    brls::Application::pushActivity(mainActivity());
#ifdef O2N_UI_TOURS
    ui::script::start();
#endif
    refreshAll();
    while (brls::Application::mainLoop())
    {
    }
    shutdown();
    return EXIT_SUCCESS;
}
