// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// PKP2NX settings app (homebrew NRO). Lists the games under
// sdmc:/switch/pkp2nx/games and edits each one's settings.ini. It does not
// launch games; each game is its own installed HOME menu title.

#include "fan.hpp"
#include "games.hpp"
#include "kit.hpp"
#include "screens.hpp"
#include "script.hpp"

#ifdef PKP_SWITCH_UPDATE
#include "update_ui.hpp"
#include <algorithm>
#endif

#ifdef __SWITCH__
#include <switch.h>
#endif

#include <borealis.hpp>

namespace
{

#ifdef __SWITCH__
// Labels are drawn in the font that borealis calls Chinese (simplified), the console's own, in
// which quotes and accented letters are as wide as a Chinese sign. The console's standard font
// takes that name here; what it lacks still comes from the fonts of borealis. To be done before
// the first label: borealis looks the font up only once.
void drawLabelsInStandardFont()
{
    using brls::Application;
    PlFontData font{};
    const int wide = Application::getFont(brls::FONT_CHINESE_SIMPLIFIED);
    if (R_FAILED(plGetSharedFontByType(&font, PlSharedFontType_Standard)) ||
        !Application::loadFontFromMemory(brls::FONT_CHINESE_SIMPLIFIED, font.address, font.size,
                                         false))
        return;

    const int standard  = Application::getFont(brls::FONT_CHINESE_SIMPLIFIED);
    const auto fallback = [standard](int other) {
        nvgAddFallbackFontId(Application::getNVGContext(), standard, other); // -1: no such font
    };
    fallback(wide);
    for (const auto& name : {brls::FONT_CHINESE_SIMPLIFIED_EXT, brls::FONT_CHINESE_TRADITIONAL,
                             brls::FONT_KOREAN_REGULAR, brls::FONT_SWITCH_ICONS,
                             brls::FONT_MATERIAL_ICONS})
        fallback(Application::getFont(name));
}
#endif

// The updater's part in each step; nothing in a build without it.
#ifdef PKP_SWITCH_UPDATE
namespace updater = swupd;
#else
namespace updater
{
void init(const char*) {}
void prepareFolder() {}
void tick() {}
void shutdown() {}
} // namespace updater
#endif

} // namespace

int main(int argc, char* argv[])
{
    o2n::ui::readArguments(argc, argv);
    updater::init(argc > 0 ? argv[0] : nullptr);
    o2n::ui::loadGames();
    const o2n::ui::OldFanProgram oldFan = o2n::ui::removeOldFanProgram();

    if (!o2n::ui::openWindow(brls::LOCALE_AUTO))
        return 1;
    updater::prepareFolder();
#ifdef __SWITCH__
    drawLabelsInStandardFont();
#endif
    o2n::ui::applyStyle(o2n::ui::savedLook());
    brls::Application::setGlobalQuit(true);
    brls::Application::pushActivity(o2n::ui::mainActivity());
#ifdef PKP_SWITCH_UPDATE
    // A title that waits to be installed brings the game to this app's version.
    const auto& games = o2n::ui::games();
    if (std::none_of(games.begin(), games.end(), o2n::ui::titleWaits))
        swupd::warnVersions();
#endif
    if (oldFan == o2n::ui::OldFanProgram::Removed)
        o2n::ui::alert("Fan Option Removed", "The fan program from PKP1.4.1 is off this console. Your console controls its own fan again.");
    else if (oldFan == o2n::ui::OldFanProgram::StillThere)
        o2n::ui::alert("Fan Option Not Removed", "Turn the console off, put the SD card in a computer, and delete the folder "
                                                 "atmosphere/contents/00FF0000504B4650.");
    o2n::ui::script::start();

    while (brls::Application::mainLoop())
        updater::tick();
    updater::shutdown();
    return 0;
}
