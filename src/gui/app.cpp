// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "desk.hpp"
#include "engine.hpp"
#include "paths.hpp"
#include "screens.hpp"
#include "selfupdate.hpp"
#include "tasks.hpp"
#include "widgets.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace o2n;
using namespace o2n::gui;

namespace
{

// A tab in the window's top bar.
class NavTab : public desk::Pressable
{
  public:
    NavTab(uint32_t glyph, const std::string& name, std::function<void()> onClick)
        : Pressable(std::move(onClick)), glyph(glyph),
          icon(new desk::Icon(glyph, 16.0f, desk::color::text3())),
          label(new desk::Text(name, desk::size::body, desk::color::text2()))
    {
        setAxis(brls::Axis::ROW);
        setAlignItems(brls::AlignItems::CENTER);
        setShrink(0.0f);
        setHeight(desk::CONTROL_HEIGHT);
        setPadding(0.0f, 14.0f, 0.0f, 12.0f);
        label->setSingleLine(true);
        desk::add(this, icon);
        desk::add(this, label, desk::gap::s);
    }

    void setActive(bool on)
    {
        active = on;
        icon->setIcon(glyph, on ? desk::color::accent() : desk::color::text3());
        label->setTextColor(on ? desk::color::text() : desk::color::text2());
        label->setFace(on ? desk::Face::SemiBold : desk::Face::Regular);
    }

    // A small light: there is something to do on that page.
    void setBadge(bool on) { badge = on; }

  protected:
    desk::Area ringed(const desk::Area& at) const override { return at.inset(1.0f); }

    void paintUnder(NVGcontext* vg, const desk::Area& at) override
    {
        if (active || desk::hovered(this))
            desk::fillBox(vg, at, desk::CONTROL_RADIUS,
                          active ? desk::color::field() : desk::color::hover());
    }

    void paintOver(NVGcontext* vg, const desk::Area& at) override
    {
        if (active)
            desk::fillBox(vg, {at.x + 8.0f, at.y + at.h - 2.5f, at.w - 16.0f, 2.5f}, 1.25f,
                          desk::color::accent());
        if (badge)
            desk::fillBox(vg, {at.x + at.w - 9.5f, at.y + 3.5f, 7.0f, 7.0f}, 3.5f, desk::color::warn());
        Pressable::paintOver(vg, at);
    }

  private:
    uint32_t glyph;
    desk::Icon* icon;
    desk::Text* label;
    bool active = false, badge = false;
};

// All of the window: the bar with the tabs and the chosen checkout, and the page below.
class Shell : public desk::Root
{
  public:
    Shell()
    {
        listener = tasksChanged().listen([this](const std::string& key) {
            if (key.empty() || key == "doctor" || key == "games")
                showCheckout();
        });
        setAlignItems(brls::AlignItems::STRETCH);
        setBackgroundColor(desk::color::window());

        auto* top = desk::hbox();
        top->setBackgroundColor(nvgRGB(13, 17, 22));
        top->setPadding(0.0f, desk::gap::xl, 0.0f, desk::gap::xl);
        top->setHeight(56.0f);
        top->setShrink(0.0f);
        top->addView(makeBrand());
        desk::add(top, desk::rule(1.0f, 20.0f), desk::gap::l);
        addTabs(top);
        top->addView(desk::spacer());
        top->addView(makeCheckout());
        addView(top);
        addView(desk::rule());

        content = desk::vbox();
        content->setMinWidth(0.0f);
        content->setGrow(1.0f);
        content->setShrink(1.0f);
        addView(content);
        showCheckout();
    }

    void show(Screen s)
    {
        // Already there: the page stays, with what was typed in it.
        if (opened && s == screen)
        {
            if (s == Screen::Games)
                gamesShowList();
            return;
        }
        replacePage(s, markTab(s));
    }

  private:
    NavTab* markTab(Screen s)
    {
        NavTab* const chosen = tabs[static_cast<size_t>(s)];
        for (NavTab* tab : tabs)
            tab->setActive(tab == chosen);
        return chosen;
    }

    void replacePage(Screen s, NavTab* holder)
    {
        // The focus waits on the tab while the page under it is taken away.
        desk::setParkingFocus(holder);
        desk::clear(content, holder);
        screen = s;
        opened = true;

        brls::View* page = makePage(s);
        page->setGrow(1.0f);
        content->addView(page);
    }

    static brls::View* makePage(Screen s)
    {
        switch (s)
        {
        case Screen::Setup: return makeSetupTab();
        case Screen::Console: return makeConsoleTab();
        case Screen::Activity: return makeLogTab();
        case Screen::Settings: return makeSettingsTab();
        case Screen::Games: break;
        }
        return makeGamesTab();
    }

    static brls::View* makeBrand()
    {
        auto* logo = new brls::Image();
        logo->setImageFromRes("img/o2n_icon.png");
        logo->setDimensions(26.0f, 26.0f);
        logo->setCornerRadius(6.0f);
        auto* name = new desk::Text("PKP2NX", 15.0f, desk::color::text(), desk::Face::SemiBold);
        name->setSingleLine(true);
        auto* brand = desk::hbox();
        brand->setShrink(0.0f);
        desk::add(brand, logo);
        desk::add(brand, name, desk::gap::s);
        return brand;
    }

    void addTabs(brls::Box* top)
    {
        // In the order of Screen.
        const std::pair<uint32_t, const char*> all[] = {
            {desk::glyph::GAMES, "Dump"},       {desk::glyph::SETUP, "Setup"},
            {desk::glyph::CONSOLE, "Console"},   {desk::glyph::ACTIVITY, "Activity"},
            {desk::glyph::SETTINGS, "Settings"},
        };
        for (const auto& [glyph, name] : all)
        {
            const Screen s = static_cast<Screen>(tabs.size());
            tabs.push_back(new NavTab(glyph, name, [this, s]() { show(s); }));
            desk::add(top, tabs.back(), tabs.size() > 1 ? desk::gap::xs : desk::gap::m);
        }
    }

    brls::View* makeCheckout()
    {
        repoPath = new desk::PathText("", desk::size::caption);
        repoPath->setGrow(0.0f);
        repoNote = desk::caption("");
        repoNote->setSingleLine(true);
        auto* chip = desk::panel();
        chip->setCornerRadius(desk::CONTROL_RADIUS);
        chip->setPadding(desk::gap::xs, desk::gap::m, desk::gap::xs, desk::gap::m);
        chip->setWidth(260.0f); // PathText has no width of its own
        chip->setShrink(0.0f);
        chip->addView(repoPath);
        chip->addView(repoNote);
        return chip;
    }

    // Does Setup have something missing, or could that not even be looked for?
    static bool setupNeeded()
    {
        const Task& doctor = task("doctor");
        if (doctor.ran && !doctor.ok)
            return true;
        const auto& checks = doctor.result["checks"].list();
        return std::any_of(checks.begin(), checks.end(),
                           [](const json::Value& check) { return check["status"].str() == "missing"; });
    }

    void showCheckout()
    {
        const std::string& repo  = settings().repo;
        const std::string commit = hello()["commit"].str().substr(0, 12);
        repoPath->setPath(repo);
        const std::string note = repo.empty()     ? "No checkout chosen"
                                 : commit.empty() ? ""
                                                  : "Commit " + commit;
        repoNote->setText(note);
        // An empty label asks for all the height there is.
        showIf(repoNote, !note.empty());
        tabs[static_cast<size_t>(Screen::Setup)]->setBadge(setupNeeded());
    }

    TaskListener listener;
    std::vector<NavTab*> tabs; // by Screen
    brls::Box* content       = nullptr;
    Screen screen            = Screen::Games;
    bool opened              = false; // a page is there
    desk::PathText* repoPath = nullptr;
    desk::Text* repoNote     = nullptr;
};

Shell* g_shell = nullptr; // the one there is, once the app has started

// The paths chosen for the games come along, from the old checkout or else from the one of
// the app's own that was used last; then the games are read.
void bringPathsAlong(const std::string& old, const std::string& path)
{
    std::string source;
    if (!sameFolder(old, path))
        source = enginePath(old).empty() ? newestCheckoutWithGames(path) : old;

    if (source.empty())
        return refreshGames();
    startTask("adopt-local", {"adopt-local", source}, [](const Task&) { refreshGames(); });
}

void performSwitchRepo(std::string path, std::function<void()> after)
{
    const std::string old = std::exchange(settings().repo, path);
    saveSettings();
    resetTasks(); // what was learned about the old one
    refreshDoctor();
    bringPathsAlong(old, path);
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
        desk::confirm("Switch the checkout?", joinAnd(work) + " would stop.", "Stop and switch",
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
    g_shell->show(ownVersion || notBuilt ? Screen::Setup : Screen::Games);
    if (ownVersion)
        useBundled();
    return new brls::Activity(g_shell);
}

void gui::goTo(Screen s)
{
    if (g_shell)
        g_shell->show(s);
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
    desk::confirm("Use this download?",
                  checkoutSource(path) +
                      "\n\nIts scripts run on this computer, with your keyset's path and your "
                      "console's login. Use it only if you trust where it came from.",
                  "Use it", trusted, desk::Care::Think);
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
        return path + " is not an Ounce2NX checkout (it has no tools/engine/o2n_engine.py).";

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
