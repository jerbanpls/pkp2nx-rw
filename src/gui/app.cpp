// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "desk.hpp"
#include "engine.hpp"
#include "paths.hpp"
#include "screens.hpp"
#include "selfupdate.hpp"
#include "tasks.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace o2n::gui
{
namespace
{

// A tab in the window's top bar.
class NavTab : public desk::Pressable
{
  public:
    NavTab(uint32_t glyph, const std::string& name, std::function<void()> onClick)
        : Pressable(std::move(onClick)), glyph(glyph),
          icon(new desk::Icon(glyph, 16.0f, desk::color::text3())),
          label(desk::text(name, desk::size::body, desk::color::text2()))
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

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override
    {
        if (active || desk::hovered(this))
            bar(vg, x, y, width, height, desk::CONTROL_RADIUS,
                active ? desk::color::field() : desk::color::hover());
        Pressable::draw(vg, x, y, width, height, style, ctx);
        if (active)
            bar(vg, x + 8.0f, y + height - 2.5f, width - 16.0f, 2.5f, 1.25f, desk::color::accent());
        if (badge)
            bar(vg, x + width - 9.5f, y + 3.5f, 7.0f, 7.0f, 3.5f, desk::color::warn());
        if (isFocused() && desk::focusVisible())
            desk::drawFocusRing(vg, x + 1.0f, y + 1.0f, width - 2.0f, height - 2.0f,
                                desk::CONTROL_RADIUS);
    }

  private:
    static void bar(NVGcontext* vg, float x, float y, float w, float h, float radius, NVGcolor c)
    {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, w, h, radius);
        nvgFillColor(vg, c);
        nvgFill(vg);
    }

    uint32_t glyph;
    desk::Icon* icon;
    desk::Text* label;
    bool active = false;
    bool badge  = false;
};

// All of the window: the bar with the tabs and the chosen checkout, and the page below.
class Shell : public brls::Box
{
  public:
    Shell() : brls::Box(brls::Axis::COLUMN), listener([this](const std::string& key) {
        if (key.empty() || key == "doctor" || key == "games")
            showCheckout();
    })
    {
        setAlignItems(brls::AlignItems::STRETCH);
        setBackgroundColor(desk::color::window());

        auto* top = desk::hbox();
        top->setBackgroundColor(nvgRGB(13, 17, 22));
        top->setPadding(0.0f, desk::gap::xl, 0.0f, desk::gap::xl);
        top->setHeight(56.0f);
        top->setShrink(0.0f);
        top->addView(makeBrand());
        desk::add(top, line(1.0f, 20.0f), desk::gap::l);
        addTabs(top);
        top->addView(desk::spacer());
        top->addView(makeCheckout());
        addView(top);
        addView(line(brls::View::AUTO, 1.0f));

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


    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override
    {
        desk::beginFrame(this);
        Box::draw(vg, x, y, width, height, style, ctx);
        desk::drawOverlay(vg, this);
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

    static brls::View* line(float width, float height)
    {
        auto* rule = new brls::Box();
        rule->setBackgroundColor(desk::color::line());
        rule->setDimensions(width, height);
        rule->setShrink(0.0f);
        return rule;
    }

    static brls::View* makeBrand()
    {
        auto* logo = new brls::Image();
        logo->setImageFromRes("img/o2n_icon.png");
        logo->setDimensions(26.0f, 26.0f);
        logo->setCornerRadius(6.0f);
        auto* name = desk::text("PKP2NX", 15.0f, desk::color::text(), desk::Face::SemiBold);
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
        const json::Value& checks = doctor.result["checks"];
        for (size_t i = 0; i < checks.size(); ++i)
        {
            if (checks[i]["status"].str() == "missing")
                return true;
        }
        return false;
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
        repoNote->setVisibility(note.empty() ? brls::Visibility::GONE
                                             : brls::Visibility::VISIBLE);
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

Shell* g_shell = nullptr;

// Drops what was learned about the checkout in use before, and asks again about the health.
void forgetOldCheckout()
{
    resetTasks();
    forgetHello();
    gamesForget();
    refreshDoctor();
}

// The paths chosen for the games come along, from the old checkout or else from the one of
// the app's own that was used last; then the games are read.
void bringPathsAlong(const std::string& old, const std::string& path)
{
    std::string source;
    if (!sameFolder(old, path))
        source = enginePath(old).empty() ? newestCheckoutWithGames(path) : old;

    if (!source.empty())
        startTask("adopt-local", {"adopt-local", source}, [](const Task&) { refreshGames(); });
    else
        refreshGames();
}

void performSwitchRepo(std::string path, std::function<void()> after)
{
    const std::string old = std::exchange(settings().repo, path);
    saveSettings();
    forgetOldCheckout();
    bringPathsAlong(old, path);
    if (after)
        after();
}

// Whether the version this app carries is to be set up by itself: no checkout works, the one in
// use is of an older copy of the app, or its tools are not all there.
bool ownVersionDue()
{
    const std::string& repo = settings().repo;
    const std::string own   = payloadCommit();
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
                      then, true);
}

void whenTrusted(const std::string& path, const Step& then)
{
    if (checkoutTrusted(path))
        then();
    else
        askTrust(path, then);
}

} // namespace

brls::Activity* mainActivity()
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

void goTo(Screen s)
{
    if (g_shell)
        g_shell->show(s);
}

std::string joinAnd(const std::vector<std::string>& items)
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

bool usingBundled()
{
    std::string p = payloadCheckout();
    return !p.empty() && p == settings().repo;
}

void askTrust(const std::string& path, std::function<void()> then)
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
                  "Use it", trusted, false, false);
}

void useBundled()
{
    const std::string payload = payloadDir();
    if (payload.empty())
        return;
    startFetchTask("bundled", {"bundled", payload, dataDir()}, [](const Task& t) {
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
        std::string why;
        if (sameFolder(dir, settings().repo))
            performSwitchRepo(dir, nullptr);
        else
            useRepo(dir, why);
    });
}

bool useRepo(const std::string& path, std::string& why, std::function<void()> after)
{
    if (enginePath(path).empty())
    {
        why = path + " is not an Ounce2NX checkout (it has no tools/engine/o2n_engine.py).";
        return false;
    }
    if (!sameFolder(path, settings().repo) || !checkoutTrusted(path))
    {
        const auto change = [path, after]() { performSwitchRepo(path, after); };
        whenNothingRuns([path, change]() { whenTrusted(path, change); });
    }
    else if (after) // in use already
    {
        after();
    }
    return true;
}

} // namespace o2n::gui
