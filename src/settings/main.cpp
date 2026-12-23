// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// PKP2NX settings app (homebrew NRO). Lists the games under
// sdmc:/switch/pkp2nx/games and edits each one's settings.ini. It does not
// launch games; each game is its own installed HOME menu title.

#include "games.hpp"
#include "kit.hpp"
#include "screens.hpp"
#include "script.hpp"

#ifdef PKP_SWITCH_UPDATE
#include "update_ui.hpp"
#endif

#ifdef __SWITCH__
#include <switch.h>
#endif

#include <borealis.hpp>
#include <cstring>
#include <string>
#include <vector>

namespace
{

#ifdef __SWITCH__
void installStandardSystemFont()
{
    PlFontData stdFont{};
    if (R_FAILED(plGetSharedFontByType(&stdFont, PlSharedFontType_Standard)))
        return;

    const std::string fallbackNames[] = {
        brls::FONT_CHINESE_SIMPLIFIED,
        brls::FONT_CHINESE_SIMPLIFIED_EXT,
        brls::FONT_CHINESE_TRADITIONAL,
        brls::FONT_KOREAN_REGULAR,
        brls::FONT_SWITCH_ICONS,
        brls::FONT_MATERIAL_ICONS,
    };

    std::vector<int> fallbacks;
    for (const auto& name : fallbackNames)
    {
        int handle = brls::Application::getFont(name);
        if (handle != brls::FONT_INVALID)
            fallbacks.push_back(handle);
    }

    if (!brls::Application::loadFontFromMemory(brls::FONT_CHINESE_SIMPLIFIED, stdFont.address,
                                                 stdFont.size, false))
    {
        return;
    }

    int primary = brls::Application::getFont(brls::FONT_CHINESE_SIMPLIFIED);
    if (primary == brls::FONT_INVALID)
        return;

    NVGcontext* vg = brls::Application::getNVGContext();
    for (int fb : fallbacks)
        nvgAddFallbackFontId(vg, primary, fb);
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

#ifdef PKP_SWITCH_UPDATE
    swupd::init(argc > 0 ? argv[0] : nullptr);
#endif

    o2n::ui::loadGames();

    brls::Platform::APP_LOCALE_DEFAULT = brls::LOCALE_AUTO;

    if (!brls::Application::init())
    {
        brls::Logger::error("borealis did not start");
        return 1;
    }

    brls::Application::createWindow("PKP2NX");

#ifdef PKP_SWITCH_UPDATE
    swupd::prepareFolder();
#endif

#ifdef __SWITCH__
    installStandardSystemFont();
#endif

    o2n::ui::applyStyle();
    brls::Application::getPlatform()->setThemeVariant(brls::ThemeVariant::DARK);
    brls::Application::setGlobalQuit(true);
    brls::Application::pushActivity(o2n::ui::mainActivity());
#ifdef PKP_SWITCH_UPDATE
    swupd::warnVersions();
#endif
    o2n::ui::script::start();

    while (brls::Application::mainLoop())
    {
#ifdef PKP_SWITCH_UPDATE
        swupd::tick();
#endif
    }

#ifdef PKP_SWITCH_UPDATE
    swupd::shutdown();
#endif
    return 0;
}
