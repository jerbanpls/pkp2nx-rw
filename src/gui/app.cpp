// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "connection.hpp"
#include "desk.hpp"
#include "engine.hpp"
#include "kit.hpp"
#include "paths.hpp"
#include "screens.hpp"
#include "selfupdate.hpp"
#include "tasks.hpp"
#include "widgets.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace o2n;
using namespace o2n::gui;

namespace
{

// Something to press in the window's top bar.
class BarButton : public desk::Pressable
{
  public:
    BarButton(const std::string& name, std::function<void()> onClick)
        : Pressable(std::move(onClick)), label(new desk::Text(name, desk::size::body, desk::color::text()))
    {
        setShrink(0.0f);
        setHeight(desk::CONTROL_HEIGHT);
        setPadding(0.0f, desk::gap::m, 0.0f, desk::gap::m);
        label->setSingleLine(true);
        addView(label);
    }

  protected:
    desk::Area ringed(const desk::Area& at) const override { return at.inset(1.0f); }

    void paintUnder(NVGcontext* vg, const desk::Area& at) override
    {
        if (desk::hovered(this))
            desk::fillBox(vg, at, desk::CONTROL_RADIUS, desk::color::hover());
    }

    desk::Text* label;
};

// Whether the console answers, with a light. It opens the page for that.
class ConnectionLight : public BarButton
{
  public:
    ConnectionLight() : BarButton("", [] { goTo(Screen::Console); })
    {
        setPaddingLeft(desk::gap::m + 18.0f);
        look();
    }

    void look()
    {
        const Reach reach = consoleReach();
        light = reach == Reach::Good ? desk::color::ok() : reach == Reach::Bad ? desk::color::bad() : desk::color::text3();
        label->setText(reachText());
    }

  protected:
    void paintOver(NVGcontext* vg, const desk::Area& at) override
    {
        desk::fillBox(vg, {at.x + desk::gap::m, at.middle() - 4.5f, 9.0f, 9.0f}, 4.5f, light);
        BarButton::paintOver(vg, at);
    }

  private:
    NVGcolor light{};
};

// All of the window: a bar with the name, the connection and the settings, and the page below.
class Shell : public desk::Root
{
  public:
    Shell()
    {
        setAlignItems(brls::AlignItems::STRETCH);
        listener = tasksChanged().listen([this](const std::string&) { connection->look(); });
        build();
    }

    // The page now shown is put back with the way there.
    void show(Screen next)
    {
        if (!way.empty() && way.back() == next)
            return; // it stays, with what was typed in it
        // A page that is on the way already is gone back to.
        const auto before = std::find(way.begin(), way.end(), next);
        way.erase(before, way.end());
        if (next == Screen::Home)
            way.clear();
        else if (way.empty())
            way.push_back(Screen::Home);
        way.push_back(next);
        openPage();
    }

    void back()
    {
        if (way.back() == Screen::Games && gamesBack())
            return;
        if (way.size() < 2)
            return;
        way.pop_back();
        openPage();
    }

    // All of it anew, in the colors that are in use now.
    void rebuild()
    {
        const std::vector<brls::View*> old = getChildren();
        build();
        brls::Application::giveFocus(brand);
        for (brls::View* view : old)
            removeView(view, true);
        openPage();
    }

  private:
    void build()
    {
        setBackgroundColor(desk::color::window());
        auto* top = desk::hbox();
        top->setPadding(desk::gap::s, desk::gap::xl, 0.0f, desk::gap::xl);
        top->setHeight(60.0f);
        top->setShrink(0.0f);
        brand = desk::add(top, makeBrand());
        top->addView(desk::spacer());
        connection = desk::add(top, new ConnectionLight());
        desk::add(top, new BarButton("Settings", [] { goTo(Screen::Settings); }), desk::gap::xs);
        addView(top);

        content = desk::vbox();
        content->setMinWidth(0.0f);
        content->setGrow(1.0f);
        content->setShrink(1.0f);
        addView(content);
        // The focus waits there while a page is taken away.
        desk::setParkingFocus(brand);
    }

    void openPage()
    {
        desk::clear(content, brand);
        brls::View* page = makePage(way.back());
        page->setGrow(1.0f);
        content->addView(page);
        connection->look();
    }

    static brls::View* makePage(Screen s)
    {
        switch (s)
        {
        case Screen::Games: return makeGamesTab();
        case Screen::Setup: return makeSetupTab();
        case Screen::Console: return makeConsoleTab();
        case Screen::Saves: return makeSavesTab();
        case Screen::Help: return makeHelpTab();
        case Screen::Activity: return makeLogTab();
        case Screen::Settings: return makeSettingsTab();
        case Screen::Home: break;
        }
        return makeHomeTab();
    }

    // The app's name leads to the first page.
    static brls::View* makeBrand()
    {
        auto* logo = new brls::Image();
        logo->setImageFromRes("img/o2n_icon.png");
        logo->setDimensions(28.0f, 28.0f);
        logo->setCornerRadius(7.0f);
        auto* name = new desk::Text("PKP2NX", 19.0f, desk::color::text(), desk::Face::SemiBold);
        name->setSingleLine(true);
        auto* home = new desk::Row([] { goTo(Screen::Home); });
        home->setShrink(0.0f);
        home->setHeight(desk::CONTROL_HEIGHT);
        home->setPadding(0.0f, desk::gap::m, 0.0f, desk::gap::s);
        desk::add(home, logo);
        desk::add(home, name, desk::gap::s);
        return home;
    }

    TaskListener listener;
    std::vector<Screen> way; // the page shown, last, and those before it
    brls::View* brand           = nullptr;
    ConnectionLight* connection = nullptr;
    brls::Box* content          = nullptr;
};

Shell* g_shell = nullptr; // borealis owns it, from mainActivity() to the end

// Where the paths chosen for the games are to come from when `path` takes the place of `old`:
// from there, or else from the one of the app's own that was used last. A copy that is still
// due goes on with where it was from, since `old` never got them.
std::string sourceOfPaths(const std::string& old, const std::string& path)
{
    const std::string& due = settings().adoptFrom;
    if (!enginePath(due).empty() && !sameFolder(due, path))
        return due;
    if (sameFolder(old, path))
        return {};
    return enginePath(old).empty() ? newestCheckoutWithGames(path) : old;
}

// Brings them along if that is due, then the games are read. The setting stays until it went
// well, also over the app's end.
void bringPathsAlong()
{
    if (settings().adoptFrom.empty())
        return refreshGames();
    startTask("adopt-local", {"adopt-local", settings().adoptFrom}, [](const Task& t) {
        if (t.ok)
        {
            settings().adoptFrom.clear();
            saveSettings();
        }
        else
        {
            desk::confirm("Your Games' Settings Are Not Here Yet",
                          "The dumps, icons and choices of your games could not be copied from the "
                          "version you used before. " + t.trouble.text + " Nothing is lost: they are "
                          "still there, and the app tries again at its next start.",
                          "Try Again", bringPathsAlong);
        }
        refreshGames();
    });
}

void performSwitchRepo(std::string path, std::function<void()> after)
{
    const std::string old = std::exchange(settings().repo, path);
    settings().adoptFrom  = sourceOfPaths(old, path);
    saveSettings();
    resetTasks(); // what was learned about the old one
    refreshDoctor();
    bringPathsAlong();
    if (after)
        after();
}

// Whether the version this app carries is to be set up by itself: no checkout works, the one in
// use is of an older copy of the app, or its tools are not all there.
bool ownVersionDue()
{
    const std::string& repo = settings().repo;
    const std::string& own  = payload().commit;
    if (own.empty())
        return false;
    if (enginePath(repo).empty())
        return true;
    if (checkoutOrigin(repo) == "app" && checkoutCommit(repo) != own)
        return true;
    return usingBundled() && !bundledToolsReady();
}

// ---- What may have to be asked before the checkout changes ----

using Step = std::function<void()>;

// Changing the checkout stops what runs for the one in use.
void whenNothingRuns(const Step& then)
{
    const auto work = runningWork();
    if (work.empty())
        then();
    else
        desk::confirm("Switch the checkout?", joinAnd(work) + " would stop.", "Stop and Switch",
                      then, desk::Care::Destroys);
}

void whenTrusted(const std::string& path, const Step& then)
{
    if (checkoutTrusted(path))
        then();
    else
        askTrust(path, then);
}

} // namespace

brls::Activity* gui::mainActivity()
{
    g_shell = new Shell();
    brls::sync([]() { checkAppUpdateAtStart(); });

    const std::string& repo = settings().repo;
    const bool ownVersion   = ownVersionDue();
    const bool notBuilt     = !repo.empty() && !checkoutHasRuntime(repo);
    g_shell->show(notBuilt && !ownVersion ? Screen::Setup : Screen::Home);
    if (ownVersion)
        useBundled();
    else if (!enginePath(settings().adoptFrom).empty())
        bringPathsAlong();
    return new brls::Activity(g_shell);
}

void gui::goTo(Screen s)
{
    if (g_shell)
        g_shell->show(s);
}

void gui::goBack()
{
    if (g_shell)
        g_shell->back();
}

void gui::showLook()
{
    // After the frame: the control that asked for it goes with the rest.
    brls::sync([]() {
        ui::applyStyle(ui::lookFrom(settings().look));
        g_shell->rebuild();
    });
}

std::string gui::joinAnd(const std::vector<std::string>& items)
{
    if (items.empty())
        return {};
    auto lowerLead = [](const std::string& s) {
        if (s.size() >= 2 && s[0] >= 'A' && s[0] <= 'Z' && !(s[1] >= 'A' && s[1] <= 'Z'))
        {
            std::string out = s;
            out[0]          = static_cast<char>(out[0] + ('a' - 'A'));
            return out;
        }
        return s;
    };

    if (items.size() == 1)
        return items[0];

    std::string out = items[0];
    for (size_t i = 1; i < items.size(); ++i)
    {
        out += (i + 1 == items.size()) ? " and " : ", ";
        out += lowerLead(items[i]);
    }
    return out;
}

bool gui::usingBundled()
{
    const std::string& own = payload().checkout;
    return !own.empty() && own == settings().repo;
}

void gui::askTrust(const std::string& path, std::function<void()> then)
{
    const auto trusted = [path, then]() {
        trustCheckout(path);
        if (then)
            then();
    };
    desk::confirm("Trust this checkout?",
                  "It was downloaded from " + checkoutSource(path) +
                      "\n\nIts scripts run on this computer, with your keyset's path and your "
                      "console's login. Use it only if you trust where it came from.",
                  "Use It", trusted, desk::Care::Think);
}

void gui::useBundled()
{
    const std::string& brought = payload().dir;
    if (brought.empty())
        return;
    const auto use = [](const Task& t) {
        if (!t.ok)
            return;
        // Copies: the task is gone once the checkout changes.
        const std::string python = t.result["python"].str(), dir = t.result["dir"].str();
        if (!python.empty())
        {
            settings().python = python;
            saveSettings();
        }
        if (dir.empty())
            return;
        trustCheckout(dir);
        // Where the one in use was it is a new one all the same: everything is read again.
        if (sameFolder(dir, settings().repo))
            performSwitchRepo(dir, nullptr);
        else
            useRepo(dir);
    };
    startTask("bundled", {"bundled", brought, dataDir()}, use, Program::Fetcher);
}

std::string gui::useRepo(const std::string& path, std::function<void()> then)
{
    if (enginePath(path).empty())
        return path + " is not a PKP2NX checkout (it has no tools/engine/o2n_engine.py).";

    if (!sameFolder(path, settings().repo) || !checkoutTrusted(path))
    {
        const auto change = [path, then]() { performSwitchRepo(path, then); };
        whenNothingRuns([path, change]() { whenTrusted(path, change); });
    }
    else if (then) // in use already
    {
        then();
    }
    return {};
}
