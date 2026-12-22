// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "desk.hpp"
#include "engine.hpp"
#include "screens.hpp"
#include "selfupdate.hpp"
#include "tasks.hpp"

#include <memory>
#include <string>
#include <vector>

namespace o2n::gui
{
namespace
{

std::string stripTrailingSlashes(std::string p)
{
    while (p.size() > 1 && (p.back() == '/' || p.back() == '\\'))
        p.pop_back();
    return p;
}

class NavTab : public desk::Pressable
{
  public:
    NavTab(uint32_t codepoint, const std::string& label, std::function<void()> onClick)
        : Pressable(std::move(onClick))
    {
        setAxis(brls::Axis::ROW);
        setAlignItems(brls::AlignItems::CENTER);
        setHeight(desk::CONTROL_HEIGHT);
        setPadding(0.0f, 14.0f, 0.0f, 12.0f);
        setShrink(0.0f);

        icon = new desk::Icon(codepoint, 16.0f, desk::color::text3());
        icon->setWidth(16.0f);
        icon->setHeight(16.0f);
        icon->setShrink(0.0f);
        addView(icon);

        text = desk::text(label, desk::size::body, desk::color::text2(), desk::Face::Regular);
        text->setSingleLine(true);
        text->setMarginLeft(desk::gap::s);
        addView(text);
    }

    void setActive(bool on)
    {
        active = on;
        icon->setIcon(glyphId, on ? desk::color::accent() : desk::color::text3());
        text->setTextColor(on ? desk::color::text() : desk::color::text2());
        text->setFace(on ? desk::Face::SemiBold : desk::Face::Regular);
    }

    void setGlyph(uint32_t cp)
    {
        glyphId = cp;
        icon->setIcon(cp, active ? desk::color::accent() : desk::color::text3());
    }

    void setBadge(bool show)
    {
        badge = show;
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override
    {
        bool hov = desk::hovered(this);
        if (active || hov)
        {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x, y, width, height, desk::CONTROL_RADIUS);
            nvgFillColor(vg, active ? desk::color::field() : desk::color::hover());
            nvgFill(vg);
        }

        Pressable::draw(vg, x, y, width, height, style, ctx);

        if (active)
        {
            nvgBeginPath(vg);
            nvgRoundedRect(vg, x + 8.0f, y + height - 2.5f, width - 16.0f, 2.5f, 1.25f);
            nvgFillColor(vg, desk::color::accent());
            nvgFill(vg);
        }

        if (badge)
        {
            nvgBeginPath(vg);
            nvgCircle(vg, x + width - 6.0f, y + 7.0f, 3.5f);
            nvgFillColor(vg, desk::color::warn());
            nvgFill(vg);
        }

        if (isFocused() && desk::focusVisible())
            desk::drawFocusRing(vg, x + 1.0f, y + 1.0f, width - 2.0f, height - 2.0f,
                                desk::CONTROL_RADIUS);
    }

  private:
    uint32_t glyphId   = 0;
    desk::Icon* icon   = nullptr;
    desk::Text* text   = nullptr;
    bool active        = false;
    bool badge         = false;
};

class Shell : public brls::Box
{
  public:
    Shell()
        : brls::Box(brls::Axis::COLUMN),
          listener([this](const std::string& key) {
              if (key.empty() || key == "doctor" || key == "games")
                  updateChrome();
          })
    {
        setBackgroundColor(desk::color::window());
        setAlignItems(brls::AlignItems::STRETCH);

        auto* header = desk::hbox();
        header->setHeight(56.0f);
        header->setShrink(0.0f);
        header->setBackgroundColor(nvgRGB(13, 17, 22));
        header->setPadding(0.0f, desk::gap::xl, 0.0f, desk::gap::xl);

        auto* brand = desk::hbox();
        brand->setShrink(0.0f);
        auto* logo = new brls::Image();
        logo->setImageFromRes("img/o2n_icon.png");
        logo->setWidth(26.0f);
        logo->setHeight(26.0f);
        logo->setCornerRadius(6.0f);
        brand->addView(logo);

        auto* brandText = desk::text("PKP2NX", 15.0f, desk::color::text(), desk::Face::SemiBold);
        brandText->setSingleLine(true);
        brandText->setMarginLeft(desk::gap::s);
        brand->addView(brandText);
        header->addView(brand);

        auto* sep = new brls::Box();
        sep->setWidth(1.0f);
        sep->setHeight(20.0f);
        sep->setShrink(0.0f);
        sep->setMarginLeft(desk::gap::l);
        sep->setMarginRight(desk::gap::m);
        sep->setBackgroundColor(desk::color::line());
        header->addView(sep);

        struct NavDef
        {
            uint32_t glyph;
            const char* label;
            Screen screen;
        };
        const NavDef defs[] = {
            {desk::glyph::GAMES, "Games", Screen::Games},
            {desk::glyph::SETUP, "Setup", Screen::Setup},
            {desk::glyph::CONSOLE, "Console", Screen::Console},
            {desk::glyph::ACTIVITY, "Activity", Screen::Activity},
            {desk::glyph::SETTINGS, "Settings", Screen::Settings},
        };
        for (size_t i = 0; i < 5; ++i)
        {
            Screen target = defs[i].screen;
            auto* tab     = new NavTab(defs[i].glyph, defs[i].label, [this, target]() {
                if (target == Screen::Games && currentScreen == Screen::Games)
                    gamesShowList();
                else
                    show(target);
            });
            tab->setGlyph(defs[i].glyph);
            if (i > 0)
                tab->setMarginLeft(desk::gap::xs);
            header->addView(tab);
            navTabs.push_back(tab);
        }

        header->addView(desk::spacer());

        auto* chip = desk::vbox();
        chip->setShrink(0.0f);
        chip->setMaxWidth(260.0f);
        chip->setBackgroundColor(desk::color::panel());
        chip->setBorderColor(desk::color::line());
        chip->setBorderThickness(1.0f);
        chip->setCornerRadius(desk::CONTROL_RADIUS);
        chip->setPadding(4.0f, desk::gap::m, 4.0f, desk::gap::m);

        repoPath = new desk::PathText("", desk::size::caption, desk::color::text2());
        repoPath->setGrow(0.0f);
        chip->addView(repoPath);

        repoNote = desk::text("", desk::size::caption, desk::color::text3());
        repoNote->setSingleLine(true);
        chip->addView(repoNote);
        header->addView(chip);

        addView(header);

        auto* edge = new brls::Box();
        edge->setHeight(1.0f);
        edge->setShrink(0.0f);
        edge->setBackgroundColor(desk::color::line());
        addView(edge);

        content = desk::vbox();
        content->setGrow(1.0f);
        content->setShrink(1.0f);
        content->setMinWidth(0.0f);
        addView(content);

        updateChrome();
    }

    void show(Screen s)
    {
        if (opened && s == currentScreen)
        {
            // Already there: keep the page and what was typed in it.
            if (s == Screen::Games)
                gamesShowList();
            return;
        }
        opened        = true;
        currentScreen = s;
        size_t idx    = static_cast<size_t>(s);
        for (size_t i = 0; i < navTabs.size(); ++i)
            navTabs[i]->setActive(i == idx);

        if (idx < navTabs.size())
            desk::setParkingFocus(navTabs[idx]);

        desk::clear(content, idx < navTabs.size() ? navTabs[idx] : nullptr);
        brls::View* page = nullptr;
        switch (s)
        {
        case Screen::Games:
            page = makeGamesTab();
            break;
        case Screen::Setup:
            page = makeSetupTab();
            break;
        case Screen::Console:
            page = makeConsoleTab();
            break;
        case Screen::Activity:
            page = makeLogTab();
            break;
        case Screen::Settings:
            page = makeSettingsTab();
            break;
        }
        if (page)
        {
            page->setGrow(1.0f);
            content->addView(page);
        }
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override
    {
        desk::beginFrame(this);
        brls::Box::draw(vg, x, y, width, height, style, ctx);
        desk::drawOverlay(vg, this);
    }

  private:
    TaskListener listener;
    std::vector<NavTab*> navTabs;
    brls::Box* content      = nullptr;
    desk::PathText* repoPath = nullptr;
    desk::Text* repoNote    = nullptr;
    Screen currentScreen    = Screen::Games;
    bool opened             = false;

    void updateChrome()
    {
        const std::string& repo = settings().repo;
        repoPath->setPath(repo);
        if (repo.empty())
        {
            repoNote->setText("No checkout chosen");
        }
        else
        {
            std::string commit = hello()["commit"].str();
            if (!commit.empty())
                repoNote->setText("Commit " + commit.substr(0, 12));
            else
                repoNote->setText("");
        }

        const Task& doc = task("doctor");
        bool warn       = (doc.ran && !doc.ok);
        if (!warn)
        {
            const auto& checks = doc.result["checks"];
            for (size_t i = 0; i < checks.size(); ++i)
            {
                if (checks[i]["status"].str() == "missing")
                {
                    warn = true;
                    break;
                }
            }
        }
        if (navTabs.size() > static_cast<size_t>(Screen::Setup))
            navTabs[static_cast<size_t>(Screen::Setup)]->setBadge(warn);
    }
};

Shell* g_shell = nullptr;

void performSwitchRepo(const std::string& newPath, std::function<void()> after)
{
    std::string oldRepo = settings().repo;
    std::string oldNorm = stripTrailingSlashes(oldRepo);
    std::string newNorm = stripTrailingSlashes(newPath);

    settings().repo = newPath;
    saveSettings();
    resetTasks();
    forgetHello();
    gamesForget();
    refreshDoctor();

    std::string from;
    if (oldNorm != newNorm)
    {
        if (!oldRepo.empty() && !enginePath(oldRepo).empty())
            from = oldRepo;
        else
            from = newestCheckoutWithGames(newPath);
    }

    if (!from.empty())
        startTask("adopt-local", {"adopt-local", from}, [](const Task&) { refreshGames(); });
    else
        refreshGames();
    if (after)
        after();
}

} // namespace

brls::Activity* mainActivity()
{
    g_shell = new Shell();

    brls::sync([]() { checkAppUpdateAtStart(); });

    const std::string& repo = settings().repo;
    std::string commit;
    std::string src      = checkoutSource(repo, &commit);
    bool olderBundledApp = !src.empty() && checkoutOrigin(repo) == "app" &&
                           commit != payloadCommit();

    if (!payloadCommit().empty() &&
        (enginePath(repo).empty() || olderBundledApp || (usingBundled() && !bundledToolsReady())))
    {
        g_shell->show(Screen::Setup);
        useBundled();
    }
    else if (!repo.empty() && !checkoutHasRuntime(repo))
    {
        g_shell->show(Screen::Setup);
    }
    else
    {
        g_shell->show(Screen::Games);
    }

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
    std::string body = checkoutSource(path) +
                       "\n\nIts scripts run on this computer, with your keyset's path and your "
                       "console's login. Use it only if you trust where it came from.";
    desk::confirm("Use this download?", body, "Use it",
                  [path, then]() {
                      trustCheckout(path);
                      if (then)
                          then();
                  },
                  false, false);
}

void useBundled()
{
    if (payloadDir().empty())
        return;
    startFetchTask("bundled", {"bundled", payloadDir(), dataDir()}, [](const Task& t) {
        if (!t.ok)
            return;
        std::string dir = t.result["dir"].str();
        std::string py  = t.result["python"].str();
        if (!py.empty())
        {
            settings().python = py;
            saveSettings();
        }
        if (dir.empty())
            return;
        trustCheckout(dir);
        if (stripTrailingSlashes(dir) == stripTrailingSlashes(settings().repo))
        {
            performSwitchRepo(dir, nullptr);
        }
        else
        {
            std::string why;
            useRepo(dir, why);
        }
    });
}

bool useRepo(const std::string& path, std::string& why, std::function<void()> after)
{
    if (enginePath(path).empty())
    {
        why = path + " is not an Ounce2NX checkout (it has no tools/engine/o2n_engine.py).";
        return false;
    }

    if (stripTrailingSlashes(path) == stripTrailingSlashes(settings().repo) &&
        checkoutTrusted(path))
    {
        if (after)
            after();
        return true;
    }

    auto proceed = [path, after]() {
        if (!checkoutTrusted(path))
            askTrust(path, [path, after]() { performSwitchRepo(path, after); });
        else
            performSwitchRepo(path, after);
    };

    auto work = runningWork();
    if (!work.empty())
    {
        desk::confirm("Switch the checkout?", joinAnd(work) + " would stop.", "Stop and switch",
                      proceed, true);
    }
    else
    {
        proceed();
    }
    return true;
}

} // namespace o2n::gui
