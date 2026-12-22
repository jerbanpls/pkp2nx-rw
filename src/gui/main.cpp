// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "desk.hpp"
#include "engine.hpp"
#include "kit.hpp"
#include "screens.hpp"
#include "script.hpp"
#include "tasks.hpp"

#include <borealis.hpp>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#ifdef _WIN32
#include <SDL_main.h>
#endif

namespace
{

std::string getEnvUtf8(const char* name)
{
#ifdef _WIN32
    std::wstring wname(name, name + std::strlen(name));
    const wchar_t* val = _wgetenv(wname.c_str());
    if (!val || !val[0])
        return {};
    return std::filesystem::path(val).u8string();
#else
    const char* val = std::getenv(name);
    return (val && val[0]) ? std::string(val) : std::string{};
#endif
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
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "-d") == 0)
            brls::Logger::setLogLevel(brls::LogLevel::LOG_DEBUG);
    }

    o2n::gui::loadSettings();

#ifdef __APPLE__
    extendMacPath();
#endif

    std::string envRepo = getEnvUtf8("O2N_GUI_REPO");
    if (std::getenv("O2N_GUI_REPO")) // set but empty: start with no checkout
    {
        o2n::gui::settings().repo = envRepo;
    }
    else if (o2n::gui::enginePath(o2n::gui::settings().repo).empty() &&
             o2n::gui::payloadDir().empty())
    {
        std::string found = o2n::gui::findRepo();
        if (!found.empty())
        {
            o2n::gui::settings().repo = found;
            o2n::gui::saveSettings();
        }
    }

    std::string exeDir = o2n::gui::appDir();
    if (!exeDir.empty())
    {
        std::error_code ec;
        std::filesystem::path cwd = std::filesystem::u8path(exeDir);
#ifdef __APPLE__
        std::filesystem::path bundleRes = cwd / "../Resources";
        if (std::filesystem::is_directory(bundleRes / "resources", ec))
            cwd = bundleRes;
#endif
        std::filesystem::current_path(cwd, ec);
    }

    brls::Platform::APP_LOCALE_DEFAULT = brls::LOCALE_EN_US;
    brls::FontLoader::USER_ICON_PATH   = brls::FontLoader::USER_FONT_PATH;

    if (!brls::Application::init())
    {
        brls::Logger::error("borealis did not start");
        return EXIT_FAILURE;
    }

    brls::Application::createWindow("PKP2NX");
    o2n::ui::applyStyle();
    brls::Application::getPlatform()->setThemeVariant(brls::ThemeVariant::DARK);
    o2n::desk::install();

    o2n::desk::setCloseGuard([]() {
        auto work = o2n::gui::runningWork();
        if (work.empty())
            return false;
        if (o2n::desk::dialogOpen())
            return true;
        o2n::desk::confirm("Close PKP2NX?", o2n::gui::joinAnd(work) + " would stop.",
                           "Stop and close", []() { o2n::desk::closeWindow(); }, true);
        return true;
    });

    o2n::desk::setEscapeHandler([]() { o2n::gui::gamesShowList(); });

    brls::Application::pushActivity(o2n::gui::mainActivity());
    o2n::ui::script::start();

    o2n::gui::refreshDoctor();
    o2n::gui::refreshGames();

    while (brls::Application::mainLoop())
    {
    }

    o2n::gui::shutdown();
    return EXIT_SUCCESS;
}
