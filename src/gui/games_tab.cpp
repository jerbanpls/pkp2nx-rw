// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "desk.hpp"
#include "engine.hpp"
#include "icon.hpp"
#include "pick.hpp"
#include "screens.hpp"
#include "tasks.hpp"
#include "widgets.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace o2n::gui
{
namespace
{

constexpr float STEPS_MAX_WIDTH = 880.0f;

std::string g_openFolder;
std::map<std::string, std::string> g_lastNup;
std::map<std::string, std::string> g_lastNupParent;
std::set<std::string> g_adoptedDumpIcon;
std::set<std::string> g_checkedMovies;
std::map<std::string, std::string> g_copiedFromModules;
std::unordered_map<std::string, bool> g_modulesExpanded;

struct QueuedWrite
{
    std::string key;
    std::string value;
    bool dumpRoot = false;
};
std::map<std::string, std::deque<QueuedWrite>> g_writeQueues;
std::map<std::string, std::string> g_optimistic;
std::map<std::string, unsigned long long> g_writeSeqDone;

std::filesystem::path u8p(const std::string& s)
{
#ifdef _WIN32
    return std::filesystem::u8path(s);
#else
    return std::filesystem::path(s);
#endif
}

std::string folderOfKey(const std::string& key)
{
    size_t a = key.find(':');
    if (a == std::string::npos)
        return {};
    size_t b = key.find(':', a + 1);
    return (b == std::string::npos) ? key.substr(a + 1) : key.substr(a + 1, b - a - 1);
}

std::string parentDir(const std::string& p)
{
    if (p.empty())
        return {};
    auto par = u8p(p).parent_path();
    return par.empty() ? std::string{} : par.string();
}

std::string whenText(double ts)
{
    if (ts <= 0.0)
        return {};
    std::time_t t   = static_cast<std::time_t>(ts);
    std::time_t now = std::time(nullptr);
    double diff     = std::difftime(now, t);
    if (diff < 90.0)
        return "just now";
    if (diff < 3600.0)
        return std::to_string(static_cast<int>(diff / 60.0)) + " min ago";
    if (diff < 86400.0)
    {
        int h = static_cast<int>(diff / 3600.0);
        return std::to_string(h) + (h == 1 ? " hour ago" : " hours ago");
    }
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &t);
#else
    localtime_r(&t, &tmBuf);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "on %Y-%m-%d", &tmBuf);
    return buf;
}

std::string versionLabel(const json::Value& game, const json::Value& versionVal)
{
    if (versionVal.isNull())
        return {};
    int v                = static_cast<int>(versionVal.num(0.0));
    std::string key      = std::to_string(v);
    std::string friendly = game["version_names"][key].str();
    if (!friendly.empty())
    {
        if (v == 0)
            return "Version " + friendly + " (base game)";
        return "Version " + friendly + " (update " + key + ")";
    }
    return v == 0 ? "Base game" : ("Update " + key);
}

std::string stepDisplayName(const std::string& id, const std::string& engineTitle)
{
    if (id == "dump")
        return "Game dump";
    if (id == "nsp")
        return "Title (NSP)";
    if (id == "modules")
        return "Game modules";
    if (id == "shaders")
        return "Shader pack";
    if (id == "copy")
        return "Copy to the console";
    return engineTitle;
}

struct CopyInfo
{
    bool known   = false;
    bool any     = false;
    bool all     = false;
    bool game    = false;
    int sendable = 0;
    std::vector<std::string> stale;
};

CopyInfo parseCopyInfo(const json::Value& state)
{
    CopyInfo ci;
    if (!state.has("copy"))
        return ci;
    ci.known          = true;
    const auto& parts = state["copy"]["parts"];
    ci.all            = (parts.size() > 0);
    ci.game           = true;

    for (size_t i = 0; i < parts.size(); ++i)
    {
        const auto& p      = parts[i];
        std::string id     = p["id"].str();
        std::string title  = p["title"].str();
        std::string status = p["status"].str();
        if (status == "copied" || status == "changed")
            ci.any = true;
        if (status != "copied")
            ci.all = false;
        if ((id == "code" || id == "title" || id == "ini" || id == "romfs") && status != "copied")
            ci.game = false;
        if (status == "changed" || status == "removed")
            ci.stale.push_back(title.empty() ? id : title);
        if (id != "title" && (status == "never" || status == "changed" || status == "removed"))
            ++ci.sendable;
    }
    return ci;
}

bool dumpInUse(const std::string& folder)
{
    return running("shaders:" + folder) || running("watch:" + folder) ||
           running("movies:" + folder) || running("pull:" + folder + ":modules") ||
           running("push:" + folder + ":changed") || running("push:" + folder + ":game") ||
           running("push:" + folder + ":romfs");
}

void pumpWriteQueue(const std::string& folder)
{
    auto& q = g_writeQueues[folder];
    if (q.empty())
        return;
    QueuedWrite next    = q.front();
    std::string taskKey = "set:" + folder + ":" + (next.dumpRoot ? "exefs" : next.key);
    if (running(taskKey))
        return;
    q.pop_front();

    std::vector<std::string> args = next.dumpRoot
                                        ? std::vector<std::string>{"dump-root", folder, next.value}
                                        : std::vector<std::string>{"set-local", folder,
                                                                   next.key + "=" + next.value};
    startTask(taskKey, args, [folder, next](const Task& t) {
        g_writeSeqDone[folder + ":" + next.key] = t.finished;
        if (!t.ok)
            g_optimistic.erase(folder + ":" + next.key);
        refreshGame(folder);
        pumpWriteQueue(folder);
    });
}

void queueWrite(const std::string& folder, const std::string& key, const std::string& value,
                bool dumpRoot = false)
{
    g_optimistic[folder + ":" + key] = value;
    auto& q                          = g_writeQueues[folder];
    for (auto& item : q)
    {
        if (item.key == key && item.dumpRoot == dumpRoot)
        {
            item.value = value;
            pumpWriteQueue(folder);
            return;
        }
    }
    q.push_back({key, value, dumpRoot});
    pumpWriteQueue(folder);
}

void checkMoviesFor(const std::string& folder, const json::Value& state)
{
    if (protocolMinor() < 13)
        return;
    if (state["movies"]["status"].str() != "unknown")
        return;
    bool dumpDone = false, modDone = true;
    const auto& steps = state["steps"];
    for (size_t i = 0; i < steps.size(); ++i)
    {
        std::string id = steps[i]["id"].str();
        bool d         = steps[i]["status"].str() == "done";
        if (id == "dump")
            dumpDone = d;
        else if (id == "modules")
            modDone = d;
    }
    if (!dumpDone || !modDone)
        return;
    const Task& doc = task("doctor");
    if (!doc.ran)
        return;
    bool ffOk = false;
    for (size_t i = 0; i < doc.result["checks"].size(); ++i)
    {
        if (doc.result["checks"][i]["id"].str() == "ffmpeg")
            ffOk = doc.result["checks"][i]["status"].str() == "ok";
    }
    if (!ffOk)
        return;
    if (running("movies-check:" + folder) || running("movies:" + folder))
        return;

    std::string key = folder + "|" + state["game"]["local"]["exefs"].str() + "|" +
                      state["game"]["local"]["movie_pack"].str() + "|" +
                      state["movies"]["check"].str();
    if (!g_checkedMovies.insert(key).second)
        return;

    startTask("movies-check:" + folder, {"movies-check", folder},
              [folder](const Task&) { refreshGame(folder); });
}

class CachedImage : public brls::Image
{
  public:
    void setFile(const std::string& path)
    {
        if (path.empty() || path == "none")
        {
            if (!lastStamp.empty())
            {
                lastStamp.clear();
                clear();
            }
            setVisibility(brls::Visibility::INVISIBLE);
            return;
        }
        std::error_code ec;
        auto fp = u8p(path);
        auto sz = std::filesystem::file_size(fp, ec);
        if (ec)
        {
            setVisibility(brls::Visibility::INVISIBLE);
            return;
        }
        auto mt = std::filesystem::last_write_time(fp, ec);
        std::string stamp = path + ":" + std::to_string(sz) + ":" +
                            std::to_string(mt.time_since_epoch().count());
        if (stamp == lastStamp)
        {
            setVisibility(brls::Visibility::VISIBLE);
            return;
        }
        std::ifstream in(fp, std::ios::binary);
        if (!in)
        {
            setVisibility(brls::Visibility::INVISIBLE);
            return;
        }
        std::vector<unsigned char> buf((std::istreambuf_iterator<char>(in)),
                                       std::istreambuf_iterator<char>());
        if (buf.empty())
        {
            setVisibility(brls::Visibility::INVISIBLE);
            return;
        }
        lastStamp = stamp;
        setImageFromMem(buf.data(), buf.size());
        setVisibility(brls::Visibility::VISIBLE);
    }

  private:
    std::string lastStamp;
};

class StepMarker : public brls::View
{
  public:
    enum class State
    {
        Later,
        Now,
        Done,
        Problem,
        Busy,
    };

    StepMarker()
    {
        setWidth(24.0f);
        setHeight(24.0f);
        setShrink(0.0f);
    }

    void set(State st, int num)
    {
        state  = st;
        number = num;
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style,
              brls::FrameContext*) override
    {
        float cx = x + width / 2.0f;
        float cy = y + height / 2.0f;
        float r  = 11.0f;

        if (state == State::Busy)
        {
            nvgBeginPath(vg);
            nvgCircle(vg, cx, cy, r);
            nvgStrokeColor(vg, a(desk::color::line()));
            nvgStrokeWidth(vg, 2.0f);
            nvgStroke(vg);

            double secs = std::chrono::duration<double>(
                              std::chrono::steady_clock::now().time_since_epoch())
                              .count();
            float ang = static_cast<float>(std::fmod(secs, 1.2) / 1.2 * 2.0 * 3.14159265);
            nvgBeginPath(vg);
            nvgArc(vg, cx, cy, r, ang, ang + 0.6f * 3.14159265f, NVG_CW);
            nvgStrokeColor(vg, a(desk::color::accent()));
            nvgStrokeWidth(vg, 2.0f);
            nvgLineCap(vg, NVG_ROUND);
            nvgStroke(vg);

            drawNumberOrDot(vg, cx, cy, a(desk::color::text2()));
            brls::Application::setActiveEvent(true);
        }
        else if (state == State::Problem)
        {
            nvgBeginPath(vg);
            nvgCircle(vg, cx, cy, r);
            nvgFillColor(vg, a(desk::color::alpha(desk::color::bad(), 0.16f)));
            nvgFill(vg);
            desk::drawGlyph(vg, desk::glyph::BANG, cx, cy, 16.0f, a(desk::color::bad()));
        }
        else if (state == State::Done)
        {
            nvgBeginPath(vg);
            nvgCircle(vg, cx, cy, r);
            nvgFillColor(vg, a(desk::color::alpha(desk::color::ok(), 0.16f)));
            nvgFill(vg);
            desk::drawGlyph(vg, desk::glyph::TICK, cx, cy, 16.0f, a(desk::color::ok()));
        }
        else if (state == State::Now)
        {
            nvgBeginPath(vg);
            nvgCircle(vg, cx, cy, r);
            nvgFillColor(vg, a(desk::color::text()));
            nvgFill(vg);
            drawNumberOrDot(vg, cx, cy, a(desk::color::window()));
        }
        else
        {
            nvgBeginPath(vg);
            nvgCircle(vg, cx, cy, r);
            nvgStrokeColor(vg, a(desk::color::line()));
            nvgStrokeWidth(vg, 1.5f);
            nvgStroke(vg);
            drawNumberOrDot(vg, cx, cy, a(desk::color::text3()));
        }
    }

  private:
    State state = State::Later;
    int number  = 0;

    void drawNumberOrDot(NVGcontext* vg, float cx, float cy, NVGcolor c)
    {
        if (number <= 0)
        {
            nvgBeginPath(vg);
            nvgCircle(vg, cx, cy, 3.0f);
            nvgFillColor(vg, c);
            nvgFill(vg);
        }
        else
        {
            std::string s = std::to_string(number);
            nvgFontFaceId(vg, desk::fontId(desk::Face::SemiBold));
            nvgFontSize(vg, 12.0f);
            nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            nvgFillColor(vg, c);
            nvgText(vg, cx, cy, s.c_str(), nullptr);
        }
    }
};

class StepRailPanel : public brls::Box
{
  public:
    std::vector<StepMarker*> markers;

    StepRailPanel() : brls::Box(brls::Axis::COLUMN)
    {
        setAlignItems(brls::AlignItems::STRETCH);
        setBackgroundColor(desk::color::panel());
        setBorderColor(desk::color::line());
        setBorderThickness(1.0f);
        setCornerRadius(desk::RADIUS);
        setPadding(desk::gap::s, desk::gap::s, desk::gap::s, desk::gap::s);
        setMaxWidth(STEPS_MAX_WIDTH);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override
    {
        brls::Box::draw(vg, x, y, width, height, style, ctx);
        for (size_t i = 0; i + 1 < markers.size(); ++i)
        {
            brls::Rect a = markers[i]->getFrame();
            brls::Rect b = markers[i + 1]->getFrame();
            float top    = a.getMaxY() + 4.0f;
            float bot    = b.getMinY() - 4.0f;
            if (bot > top)
            {
                float cx = a.getMinX() + a.getWidth() / 2.0f - 1.0f;
                nvgBeginPath(vg);
                nvgRect(vg, cx, top, 2.0f, bot - top);
                nvgFillColor(vg, desk::color::line());
                nvgFill(vg);
            }
        }
    }
};

class GamesTab;
GamesTab* g_activeTab = nullptr;

class GamesTab : public brls::Box
{
  public:
    GamesTab()
        : brls::Box(brls::Axis::COLUMN),
          alive(std::make_shared<bool>(true)),
          listener([this](const std::string& key) { onTaskChanged(key); })
    {
        g_activeTab = this;
        pg          = desk::page(false, STEPS_MAX_WIDTH);
        pg.root->setGrow(1.0f);
        addView(pg.root);

        if (!g_openFolder.empty())
            showGame(g_openFolder);
        else
            showList();
    }

    ~GamesTab() override
    {
        *alive = false;
        if (g_activeTab == this)
            g_activeTab = nullptr;
    }

    void showList()
    {
        std::string closing = g_openFolder;
        g_openFolder.clear();
        inDetail = false;
        listKey.clear();
        detailKey.clear();
        pg.scroller->setContentOffsetY(0.0f, false);
        rebuildHeader();
        rebuildList();
        if (!closing.empty() && desk::focusVisible())
        {
            auto it = rowByFolder.find(closing);
            if (it != rowByFolder.end())
                brls::Application::giveFocus(it->second);
        }
    }

    void invalidateList()
    {
        listKey.clear();
        if (!inDetail)
            rebuildList();
    }

  private:
    std::shared_ptr<bool> alive;
    TaskListener listener;
    desk::Page pg{};
    desk::PageHead head{};
    desk::Button* removeBtn  = nullptr;
    desk::Button* refreshBtn = nullptr;

    bool inDetail = false;
    std::string listKey;
    std::string detailKey;
    std::unordered_map<std::string, desk::Row*> rowByFolder;

    void onTaskChanged(const std::string& key)
    {
        if (key.empty())
        {
            showList();
            return;
        }
        if (!inDetail)
        {
            if (key == "games" || key == "doctor" || key.rfind("state:", 0) == 0 ||
                key.rfind("watch:", 0) == 0 || key.rfind("push:", 0) == 0 ||
                key.rfind("pull:", 0) == 0)
            {
                if (refreshBtn)
                    desk::enable(refreshBtn, !running("games"));
                rebuildList();
            }
            return;
        }
        std::string f = folderOfKey(key);
        if (f == g_openFolder || key == "doctor" || key == "build-app" || isCardTask(key))
        {
            updateDetailHeader();
            rebuildDetail();
        }
    }

    void showGame(const std::string& folder)
    {
        g_openFolder = folder;
        inDetail     = true;
        detailKey.clear();
        pg.scroller->setContentOffsetY(0.0f, false);
        if (!running("state:" + folder))
            refreshGame(folder);
        rebuildHeader();
        rebuildDetail();
        if (desk::focusVisible() && head.back)
            brls::Application::giveFocus(head.back);
    }

    std::string listDisplayName(const std::string& folder) const
    {
        const auto& games = task("games").result["games"];
        for (size_t i = 0; i < games.size(); ++i)
        {
            if (games[i]["folder"].str() == folder)
            {
                std::string n = games[i]["name"].str();
                if (!n.empty())
                    return n;
            }
        }
        return folder;
    }

    void rebuildHeader()
    {
        desk::clear(pg.header);
        removeBtn  = nullptr;
        refreshBtn = nullptr;

        if (!inDetail)
        {
            head       = desk::pageHead(pg.header, "Games");
            refreshBtn = desk::button("Refresh", desk::Kind::Secondary, []() {
                refreshDoctor();
                g_checkedMovies.clear();
                refreshGames();
            });
            head.actions->addView(refreshBtn);
            desk::enable(refreshBtn, !running("games"));
            return;
        }

        head = desk::pageHead(pg.header, listDisplayName(g_openFolder), true,
                              [this]() { showList(); }, "Games");
        if (protocolMinor() >= 12)
        {
            removeBtn = desk::button("Remove\u2026", desk::Kind::Secondary,
                                     [this]() { openRemoveDialog(g_openFolder); });
            removeBtn->setMarginRight(desk::gap::s);
            head.actions->addView(removeBtn);
        }
        refreshBtn = desk::button("Refresh", desk::Kind::Secondary, [this]() {
            refreshDoctor();
            g_checkedMovies.clear();
            refreshGame(g_openFolder);
        });
        head.actions->addView(refreshBtn);
        updateDetailHeader();
    }

    void updateDetailHeader()
    {
        if (!inDetail)
            return;
        const Task& stT   = task("state:" + g_openFolder);
        const auto& state = stT.result;
        const auto& game  = state["game"];

        std::string name = game["name"].str();
        if (name.empty())
            name = listDisplayName(g_openFolder);
        head.title->setText(name);

        if (head.meta)
        {
            std::string ver;
            bool skipVer = game["several_versions"].truthy() &&
                           game["local"]["exefs"].str().empty();
            if (!skipVer)
                ver = versionLabel(game, game["version"]);
            std::string meta = (ver.empty() ? "" : ver + "      ") + "Profile games/" + g_openFolder;
            head.meta->setText(meta);
        }

        if (removeBtn)
        {
            bool can = state.has("remove") && !running("remove:" + g_openFolder) &&
                       !running("remove-local:" + g_openFolder);
            desk::enable(removeBtn, can);
        }
        if (refreshBtn)
            desk::enable(refreshBtn, !stT.running);
    }

    brls::View* noticePanel(const std::string& title, NVGcolor titleColor, const std::string& msg,
                            const std::string& btnLabel = "", desk::Kind btnKind = desk::Kind::Secondary,
                            std::function<void()> onBtn = {})
    {
        auto* p = desk::panel();
        p->setPadding(desk::gap::xl, desk::gap::xl, desk::gap::xl, desk::gap::xl);
        p->addView(desk::text(title, desk::size::lead, titleColor, desk::Face::SemiBold));
        if (!msg.empty())
        {
            auto* b = desk::body(msg);
            b->setMarginTop(desk::gap::s);
            p->addView(b);
        }
        if (!btnLabel.empty())
        {
            auto* bt = desk::button(btnLabel, btnKind, std::move(onBtn));
            bt->setAlignSelf(brls::AlignSelf::FLEX_START);
            bt->setMarginTop(desk::gap::l);
            p->addView(bt);
        }
        return p;
    }

    void rebuildList()
    {
        desk::clear(pg.column);
        rowByFolder.clear();

        const Task& gt    = task("games");
        const auto& games = gt.result["games"];

        if (gt.ran && !gt.ok)
        {
            if (gt.code == "no_repo")
                pg.column->addView(noticePanel("No checkout yet", desk::color::text(),
                                               "Choose the folder of a PKP2NX clone under Setup.",
                                               "Open Setup", desk::Kind::Primary,
                                               []() { goTo(Screen::Setup); }));
            else
                pg.column->addView(noticePanel("The games could not be read", desk::color::bad(),
                                               errorText(gt), "Open Setup", desk::Kind::Secondary,
                                               []() { goTo(Screen::Setup); }));
            return;
        }

        if (games.size() == 0)
        {
            if (gt.running || !gt.ran)
                pg.column->addView(noticePanel("Reading the games\u2026", desk::color::text2(), ""));
            else
                pg.column->addView(noticePanel(
                    "No games", desk::color::text(),
                    "This checkout has no game profiles in games/ (docs/profile.md)."));
            return;
        }

        bool hideExp = (settings().experimental == "off");
        std::vector<const json::Value*> normal, oc;
        int hiddenCount = 0;
        for (size_t i = 0; i < games.size(); ++i)
        {
            const auto& g = games[i];
            if (g["experimental"].truthy() && hideExp)
            {
                ++hiddenCount;
                continue;
            }
            if (g["overclocking"].truthy())
                oc.push_back(&g);
            else
                normal.push_back(&g);
        }

        if (normal.empty() && oc.empty() && hiddenCount > 0)
        {
            pg.column->addView(
                noticePanel("No games", desk::color::text(),
                            "This checkout's games are experimental: Settings can show them.",
                            "Open Settings", desk::Kind::Secondary,
                            []() { goTo(Screen::Settings); }));
            return;
        }

        auto addGroup = [this](const std::string& title, const std::vector<const json::Value*>& list,
                               bool first) {
            if (list.empty())
                return;
            if (!title.empty())
            {
                auto* h = desk::heading(title);
                if (!first)
                    h->setMarginTop(desk::gap::xl);
                h->setMarginBottom(desk::gap::m);
                pg.column->addView(h);
            }
            auto* p = desk::panel();
            p->setPadding(desk::gap::xs + 2.0f, desk::gap::xs + 2.0f, desk::gap::xs + 2.0f,
                          desk::gap::xs + 2.0f);
            for (size_t i = 0; i < list.size(); ++i)
            {
                if (i > 0)
                {
                    auto* d = desk::divider();
                    d->setMarginLeft(desk::gap::l);
                    d->setMarginRight(desk::gap::l);
                    p->addView(d);
                }
                p->addView(makeGameRow(*list[i]));
            }
            pg.column->addView(p);
        };

        if (protocolMinor() >= 13)
        {
            bool first = true;
            if (!normal.empty())
            {
                addGroup("Overclocking not required", normal, first);
                first = false;
            }
            if (!oc.empty())
                addGroup("Overclocking required", oc, first);
        }
        else
        {
            std::vector<const json::Value*> all = normal;
            all.insert(all.end(), oc.begin(), oc.end());
            addGroup("", all, true);
        }
    }

    brls::View* makeGameRow(const json::Value& game)
    {
        std::string folder = game["folder"].str();
        std::string name   = game["name"].str();
        if (name.empty())
            name = folder;

        const Task& stT   = task("state:" + folder);
        const auto& state = stT.result;
        if (stT.ran && stT.ok)
            checkMoviesFor(folder, state);

        auto* r = new desk::Row([this, folder]() { showGame(folder); });
        r->setPadding(desk::gap::m, desk::gap::l - 2.0f, desk::gap::m, desk::gap::m);
        rowByFolder[folder] = r;

        // Icon tile
        auto* tile = new brls::Box();
        tile->setWidth(48.0f);
        tile->setHeight(48.0f);
        tile->setShrink(0.0f);
        tile->setCornerRadius(desk::CONTROL_RADIUS);
        tile->setBackgroundColor(desk::color::field());
        tile->setJustifyContent(brls::JustifyContent::CENTER);
        tile->setAlignItems(brls::AlignItems::CENTER);
        tile->addView(new desk::Icon(desk::glyph::GAMES, 24.0f, desk::color::text3()));

        auto* img = new CachedImage();
        img->setPositionType(brls::PositionType::ABSOLUTE);
        img->setPositionTop(0.0f);
        img->setPositionLeft(0.0f);
        img->setWidth(48.0f);
        img->setHeight(48.0f);
        img->setCornerRadius(desk::CONTROL_RADIUS);
        img->setFile(game["local"]["icon"].str());
        tile->addView(img);
        r->addView(tile);

        // Text column
        auto* col = desk::vbox();
        col->setGrow(1.0f);
        col->setShrink(1.0f);
        col->setMinWidth(0.0f);
        col->setMarginLeft(desk::gap::l);

        auto* top = desk::hbox();
        top->addView(desk::text(name, desk::size::lead, desk::color::text(), desk::Face::SemiBold));
        if (game["experimental"].truthy())
        {
            auto* tag = desk::text("Experimental", desk::size::body, desk::color::warn());
            tag->setMarginLeft(desk::gap::m);
            top->addView(tag);
        }
        col->addView(top);

        std::string subText = game["error"].isNull() ? "" : tidy(game["error"].str());

        // Compute steps & status
        CopyInfo ci          = parseCopyInfo(state);
        const auto& steps    = state["steps"];
        int totalSteps       = 0;
        int doneSteps        = 0;
        std::string nextName;
        struct BarSpec
        {
            NVGcolor col;
        };
        std::vector<BarSpec> bars;
        bool sawUndone = false;
        for (size_t i = 0; i < steps.size(); ++i)
        {
            std::string sid = steps[i]["id"].str();
            bool d          = steps[i]["status"].str() == "done";
            ++totalSteps;
            bool isNext = false;
            if (d)
                ++doneSteps;
            else if (!sawUndone)
            {
                sawUndone = true;
                isNext    = true;
                nextName  = stepDisplayName(sid, steps[i]["title"].str());
            }
            bars.push_back({d ? desk::color::alpha(desk::color::ok(), 0.55f)
                              : (isNext ? desk::color::accent() : desk::color::line())});
            if (sid == "shaders" && state.has("movies"))
            {
                std::string ms = state["movies"]["status"].str();
                bool md        = (ms == "complete" || ms == "not_needed");
                bars.push_back({md ? desk::color::alpha(desk::color::ok(), 0.55f)
                                   : desk::color::line()});
            }
        }
        if (totalSteps > 0)
        {
            NVGcolor cCol = ci.all ? desk::color::alpha(desk::color::ok(), 0.55f)
                                   : (ci.any ? desk::color::warn()
                                             : (doneSteps == totalSteps ? desk::color::accent()
                                                                        : desk::color::line()));
            bars.push_back({cCol});
        }

        bool copyingNow = running("pull:" + folder + ":modules") ||
                          running("push:" + folder + ":changed") ||
                          running("push:" + folder + ":game") ||
                          running("push:" + folder + ":romfs");
        const Task& watchT = task("watch:" + folder);

        bool hasDot     = false;
        NVGcolor dotCol = desk::color::text3();
        std::string stWord;
        NVGcolor stCol = desk::color::text2();

        if (stT.running && !stT.ran)
        {
            stWord = "Checking\u2026";
            stCol  = desk::color::text3();
        }
        else if (copyingNow)
        {
            hasDot = true;
            dotCol = desk::color::accent();
            stWord = "Copying";
            stCol  = desk::color::text();
        }
        else if (watchT.running)
        {
            hasDot = true;
            dotCol = desk::color::accent();
            stWord = "Building shaders";
            stCol  = desk::color::text();
            if (!watchT.left.empty())
            {
                bool trans = watchT.text.find("translating") != std::string::npos;
                subText += (trans ? "Translating, " : "Compiling, ") + watchT.left;
            }
            else
            {
                subText += progressText(watchT);
            }
        }
        else if (stT.ran && !stT.ok)
        {
            hasDot  = true;
            dotCol  = desk::color::bad();
            stWord  = "Problem";
            stCol   = desk::color::text();
            subText = tidy(sentence(stT.error));
        }
        else if (state["warnings"].size() > 0)
        {
            hasDot = true;
            dotCol = desk::color::warn();
            stWord = "Pack missing";
            stCol  = desk::color::text();
        }
        else if (totalSteps > 0 && doneSteps == totalSteps && ci.all)
        {
            hasDot = true;
            dotCol = desk::color::ok();
            stWord = "Copied";
            stCol  = desk::color::text();
        }
        else if (totalSteps > 0 && doneSteps == totalSteps && ci.any)
        {
            hasDot = true;
            dotCol = desk::color::warn();
            stWord = "Copy again";
            stCol  = desk::color::text();
            if (!ci.stale.empty())
            {
                std::string joined;
                for (size_t i = 0; i < ci.stale.size(); ++i)
                {
                    if (i > 0)
                        joined += ", ";
                    joined += ci.stale[i];
                }
                subText += "Changed since the copy: " + joined + ".";
            }
        }
        else if (totalSteps > 0 && doneSteps == totalSteps)
        {
            hasDot = true;
            dotCol = desk::color::accent();
            stWord = "Ready to copy";
            stCol  = desk::color::text();
        }
        else if (totalSteps > 0)
        {
            stWord = std::to_string(doneSteps) + " of " + std::to_string(totalSteps + 1) + " done";
            stCol  = desk::color::text2();
            if (!nextName.empty())
                subText += "Next: " + nextName;
        }

        auto* sub = desk::caption(subText.empty() ? " " : subText);
        sub->setSingleLine(true);
        sub->setMarginTop(2.0f);
        col->addView(sub);
        r->addView(col);

        // Step track
        auto* track = desk::hbox();
        track->setWidth(6.0f * (18.0f + 4.0f));
        track->setHeight(desk::LINE_HEIGHT);
        track->setShrink(0.0f);
        track->setMarginLeft(desk::gap::xl);
        for (size_t i = 0; i < bars.size(); ++i)
        {
            auto* b = new brls::Box();
            b->setWidth(18.0f);
            b->setHeight(6.0f);
            b->setCornerRadius(3.0f);
            b->setBackgroundColor(bars[i].col);
            if (i > 0)
                b->setMarginLeft(4.0f);
            track->addView(b);
        }
        r->addView(track);

        // Status column
        auto* stBox = desk::hbox();
        stBox->setWidth(150.0f);
        stBox->setShrink(0.0f);
        stBox->setMarginLeft(desk::gap::l);
        auto* dot = new brls::Box();
        dot->setWidth(8.0f);
        dot->setHeight(8.0f);
        dot->setCornerRadius(4.0f);
        dot->setBackgroundColor(dotCol);
        dot->setVisibility(hasDot ? brls::Visibility::VISIBLE : brls::Visibility::INVISIBLE);
        stBox->addView(dot);
        auto* stLbl = desk::text(stWord, desk::size::body, stCol);
        stLbl->setSingleLine(true);
        stLbl->setShrink(1.0f);
        stLbl->setMarginLeft(desk::gap::s);
        stBox->addView(stLbl);
        r->addView(stBox);

        auto* chev = new desk::Icon(desk::glyph::CHEVRON, 20.0f, desk::color::text3());
        chev->setMarginLeft(desk::gap::m);
        r->addView(chev);
        return r;
    }

    void rebuildDetail()
    {
        desk::clear(pg.column);

        const std::string& folder = g_openFolder;
        const Task& stT           = task("state:" + folder);
        const auto& state         = stT.result;
        const auto& game          = state["game"];

        if (stT.ran && !stT.ok)
        {
            pg.column->addView(noticePanel("This game's state could not be read", desk::color::bad(),
                                           errorText(stT)));
            return;
        }
        const auto& engineSteps = state["steps"];
        if (engineSteps.size() == 0)
        {
            pg.column->addView(noticePanel("Reading the game\u2026", desk::color::text2(), ""));
            return;
        }

        // Warnings banner
        const auto& warnings = state["warnings"];
        if (warnings.size() > 0)
        {
            auto* wp = desk::panel();
            wp->setPadding(desk::gap::l, desk::gap::l, desk::gap::l, desk::gap::l);
            wp->setBorderColor(desk::color::warn());
            wp->setMarginBottom(desk::gap::l);
            wp->setMaxWidth(STEPS_MAX_WIDTH);
            for (size_t i = 0; i < warnings.size(); ++i)
            {
                auto* wr = desk::hbox();
                if (i > 0)
                    wr->setMarginTop(desk::gap::s);
                auto* ic = new desk::Icon(desk::glyph::WARN, 18.0f, desk::color::warn());
                ic->setMarginRight(desk::gap::m);
                wr->addView(ic);
                auto* bt = desk::body(warnings[i]["text"].str());
                bt->setGrow(1.0f);
                bt->setShrink(1.0f);
                wr->addView(bt);
                wp->addView(wr);
            }
            pg.column->addView(wp);
        }

        auto* rail = new StepRailPanel();
        CopyInfo ci = parseCopyInfo(state);
        bool noConsole = !state["copy"]["needs"].str().empty();
        std::string nextId = state["next"].str();
        if (protocolMinor() >= 13 && state.has("movies"))
        {
            std::string ms = state["movies"]["status"].str();
            if (ms != "complete" && ms != "not_needed")
            {
                if (nextId.empty() || nextId == "copy")
                    nextId = "movies";
            }
        }
        if (nextId.empty())
            nextId = "copy";

        struct StepEntry
        {
            std::string id;
            std::string title;
            int num;
            const json::Value* json;
        };
        std::vector<StepEntry> ordered;
        int nextNum = 1;
        bool hasClocks = game["local"].has("handheld_clocks");
        bool insertedClocks = false;
        bool insertedMovies = false;
        for (size_t i = 0; i < engineSteps.size(); ++i)
        {
            std::string id = engineSteps[i]["id"].str();
            if (id == "nsp" && hasClocks && !insertedClocks)
            {
                ordered.push_back({"clocks", "Handheld clocks", 0, nullptr});
                insertedClocks = true;
            }
            ordered.push_back({id, stepDisplayName(id, engineSteps[i]["title"].str()), nextNum++,
                               &engineSteps[i]});
            if (id == "shaders" && protocolMinor() >= 5 && !insertedMovies)
            {
                int mnum = (protocolMinor() >= 13) ? nextNum++ : 0;
                ordered.push_back({"movies", "Movie pack", mnum, nullptr});
                insertedMovies = true;
            }
        }
        if (hasClocks && !insertedClocks)
            ordered.push_back({"clocks", "Handheld clocks", 0, nullptr});
        if (protocolMinor() >= 5 && !insertedMovies)
        {
            int mnum = (protocolMinor() >= 13) ? nextNum++ : 0;
            ordered.push_back({"movies", "Movie pack", mnum, nullptr});
        }
        ordered.push_back({"copy", "Copy to the console", nextNum++, nullptr});

        // Auto-adopt dump icon once per session
        std::string curIcon  = game["local"]["icon"].str();
        std::string dumpIcon = game["dump_icon"].str();
        if (curIcon.empty() && !dumpIcon.empty() && !running("set:" + folder + ":icon") &&
            g_adoptedDumpIcon.insert(folder).second)
        {
            pickIconFile(folder, dumpIcon, "");
        }

        for (const auto& se : ordered)
            rail->addView(makeStep(rail, folder, state, ci, noConsole, se.id, se.title, se.num,
                                   se.json, se.id == nextId));

        pg.column->addView(rail);
    }

    void pickIconFile(const std::string& folder, const std::string& path, const std::string& keep)
    {
        unsigned long long tok = beginLocalTask("set:" + folder + ":icon", "Converting the picture\u2026");
        if (tok == 0)
            return;
        std::string dir = dataDir() + "/icons";
        std::string ff  = ffmpegProgram();
        std::thread([folder, tok, path, dir, keep, ff]() {
            std::string why;
            std::string out = icon::fileFor(path, dir, folder, keep, ff, why);
            brls::sync([folder, tok, out, why]() {
                if (out.empty())
                {
                    endLocalTask("set:" + folder + ":icon", tok, "bad_icon", why);
                }
                else
                {
                    endLocalTask("set:" + folder + ":icon", tok);
                    queueWrite(folder, "icon", out);
                }
            });
        }).detach();
    }

    brls::View* makeStep(StepRailPanel* rail, const std::string& folder, const json::Value& state,
                         const CopyInfo& ci, bool noConsole, const std::string& id,
                         const std::string& title, int num, const json::Value* sjson, bool isNow)
    {
        const auto& game  = state["game"];
        const auto& local = game["local"];
        bool done         = false;
        bool blocked      = false;
        std::string detail;
        std::string showPath;

        if (sjson)
        {
            done    = sjson->operator[]("status").str() == "done";
            blocked = sjson->operator[]("status").str() == "blocked";
            detail  = sjson->operator[]("detail").str();
        }
        if (id == "clocks")
            done = true;
        else if (id == "movies")
        {
            if (state.has("movies"))
            {
                std::string ms = state["movies"]["status"].str();
                done           = (ms == "complete" || ms == "not_needed");
            }
            else
            {
                done = !local["movie_pack"].str().empty();
            }
        }
        else if (id == "copy")
        {
            done = ci.all;
        }

        auto* wrap = desk::vbox();
        auto* hdr  = desk::hbox();
        hdr->setHeight(48.0f);
        hdr->setPadding(0.0f, desk::gap::m, 0.0f, desk::gap::s);

        auto* marker = new StepMarker();
        rail->markers.push_back(marker);
        hdr->addView(marker);

        bool bright  = done || isNow;
        auto* ttlLbl = desk::text(title, desk::size::lead,
                                  bright ? desk::color::text() : desk::color::text2(),
                                  desk::Face::SemiBold);
        ttlLbl->setMarginLeft(desk::gap::m);
        ttlLbl->setShrink(1.0f);
        hdr->addView(ttlLbl);
        wrap->addView(hdr);

        auto* rowWrap = desk::hbox();
        rowWrap->setAlignItems(brls::AlignItems::FLEX_START);
        auto* railGap = new brls::Box();
        railGap->setWidth(24.0f);
        railGap->setMarginLeft(desk::gap::s);
        railGap->setShrink(0.0f);
        rowWrap->addView(railGap);

        auto* col = desk::vbox();
        col->setMarginLeft(desk::gap::m);
        col->setPadding(0.0f, desk::gap::m, 0.0f, 0.0f);
        col->setGrow(1.0f);
        col->setShrink(1.0f);
        col->setMinWidth(0.0f);

        auto* detailLbl = desk::body("");
        col->addView(detailLbl);

        auto* extras = desk::vbox();
        col->addView(extras);

        int cells = 2;
        if (id == "nsp" || id == "shaders")
            cells = 4;
        else if (id == "dump")
            cells = protocolMinor() >= 7 ? 3 : 1;
        else if (id == "clocks")
            cells = 0;

        auto* btns = new desk::ButtonRow(cells);
        btns->setMarginTop(desk::gap::m);
        if (cells == 0)
            btns->setVisibility(brls::Visibility::GONE);
        col->addView(btns);

        auto* stLine = new desk::StatusLine(2);
        stLine->setMarginTop(desk::gap::s);
        col->addView(stLine);

        auto* prob = new Problem();
        prob->setMarginTop(desk::gap::s);
        prob->setMarginBottom(desk::gap::l);
        col->addView(prob);

        const Task* activeTask = nullptr;
        bool busy              = false;
        bool failed            = false;
        bool canPrimary        = isNow && !done;

        if (id == "dump")
        {
            bool multi  = game["several_versions"].truthy();
            bool locked = multi && dumpInUse(folder);
            std::string curPath = game["dump_root"].str();
            if (curPath.empty())
                curPath = local["exefs"].str();
            bool useRoot = protocolMinor() >= 8;
            auto pf      = desk::pathField(
                useRoot ? "Your dump's folder" : "The exefs folder of your dump",
                [folder, curPath, useRoot](std::function<void(const std::string&)> cb) {
                    pickFolder(useRoot ? "Your dump's folder" : "Your dump's exefs folder", curPath,
                               [folder, useRoot, cb](const std::string& p) {
                                   if (!p.empty())
                                       queueWrite(folder, "exefs", p, useRoot);
                                   else
                                       refreshGame(folder);
                                   if (cb)
                                       cb(p);
                               });
                },
                [folder, useRoot](const std::string& p) {
                    if (!p.empty())
                        queueWrite(folder, "exefs", p, useRoot);
                });
            pf.field->setText(curPath);
            pf.field->setEnabled(!locked);
            desk::enable(pf.browse, !locked);
            if (canPrimary)
                pf.browse->setKind(desk::Kind::Primary);
            extras->addView(pf.box);

            const auto& choices = state["dump_choices"];
            if (choices.size() >= 2)
            {
                std::vector<std::string> labels;
                int curIdx       = 0;
                std::string optK = folder + ":exefs";
                std::string want = g_optimistic.count(optK) ? g_optimistic[optK]
                                                            : local["exefs"].str();
                for (size_t i = 0; i < choices.size(); ++i)
                {
                    labels.push_back(versionLabel(game, choices[i]["version"]));
                    if (choices[i]["exefs"].str() == want)
                        curIdx = static_cast<int>(i);
                }
                auto* seg = new desk::Segmented(labels, curIdx, [folder, choices](int idx) {
                    if (idx >= 0 && static_cast<size_t>(idx) < choices.size())
                        queueWrite(folder, "exefs", choices[idx]["exefs"].str(), false);
                });
                seg->setMarginTop(desk::gap::s);
                seg->setEnabled(!locked);
                extras->addView(seg);
            }

            if (done)
            {
                if (game["dump_root"].str().empty())
                {
                    detail   = "The exefs folder of your dump; its romfs folder is next to it.";
                    showPath = parentDir(local["exefs"].str());
                }
                else
                {
                    detail = versionLabel(game, game["version"]) + " from your dump's folder.";
                    showPath = game["dump_root"].str();
                }
            }

            const Task& nupT = task("nup:" + folder);
            const Task& setT = task("set:" + folder + ":exefs");
            activeTask       = (nupT.running || nupT.finished >= setT.finished) ? &nupT : &setT;
            busy             = activeTask->running;
            failed           = activeTask->ran && !activeTask->ok && activeTask->code != "stopped";

            if (protocolMinor() >= 7)
            {
                auto* nupBtn = desk::button("Extract a NUP\u2026", desk::Kind::Secondary,
                                            [folder, curPath]() {
                                                std::string start =
                                                    g_lastNup.count(folder)
                                                        ? parentDir(g_lastNup[folder])
                                                        : parentDir(curPath);
                                                pickFile("Your dump's NUP file", start,
                                                         {"NUP", "*.nup"},
                                                         [folder](const std::string& p) {
                                                             if (!p.empty())
                                                             {
                                                                 g_lastNup[folder] = p;
                                                                 startTask("nup:" + folder,
                                                                           {"nup", folder, p},
                                                                           [folder](const Task&) {
                                                                               refreshGame(folder);
                                                                           });
                                                             }
                                                         });
                                            });
                desk::enable(nupBtn, !locked && !busy);
                btns->add(nupBtn);
            }
            if (!showPath.empty())
                btns->add(desk::button("Show in folder", desk::Kind::Secondary,
                                       [showPath]() { openFolder(showPath); }));
        }
        else if (id == "clocks")
        {
            std::string cur = g_optimistic.count(folder + ":handheld_clocks")
                                  ? g_optimistic[folder + ":handheld_clocks"]
                                  : local["handheld_clocks"].str();
            int sel = (cur == "retail") ? 0 : (cur == "memory_1600" ? 1 : -1);
            auto* seg = new desk::Segmented(
                {"System Default", "Default RAM 1600"}, sel, [folder](int idx) {
                    queueWrite(folder, "handheld_clocks", idx == 0 ? "retail" : "memory_1600");
                });
            extras->addView(seg);
        }
        else if (id == "nsp")
        {
            detailLbl->setMarginRight(64.0f + desk::gap::l);
            auto* preview = new CachedImage();
            preview->setPositionType(brls::PositionType::ABSOLUTE);
            preview->setPositionTop(-40.0f);
            preview->setPositionRight(desk::gap::m);
            preview->setWidth(64.0f);
            preview->setHeight(64.0f);
            preview->setCornerRadius(desk::CONTROL_RADIUS);
            preview->setFile(local["icon"].str());
            col->addView(preview);

            const Task& nspT = task("nsp:" + folder);
            activeTask       = &nspT;
            busy             = nspT.running;
            failed           = nspT.ran && !nspT.ok && nspT.code != "stopped";
            bool appBuilding = running("build-app");

            auto* buildBtn = desk::button(
                done ? "Build again" : "Build the title",
                canPrimary ? desk::Kind::Primary : desk::Kind::Secondary, [folder]() {
                    startTask("nsp:" + folder, {"build-nsp", folder},
                              [folder](const Task&) { refreshGame(folder); });
                });
            desk::enable(buildBtn, !busy && !blocked && !appBuilding);
            btns->add(buildBtn);

            std::string curIco = local["icon"].str();
            bool hasIco        = !curIco.empty() && curIco != "none";
            auto* icoBtn       = desk::button(
                hasIco ? "Change the icon\u2026" : "Choose an icon\u2026", desk::Kind::Secondary,
                [this, folder, curIco, game]() {
                    std::string start =
                        (!curIco.empty() && curIco != "none" &&
                         curIco.find(dataDir() + "/icons") == std::string::npos)
                            ? parentDir(curIco)
                            : game["dump_root"].str();
                    pickFile("The home-screen icon", start,
                             {"Picture",
                              "*.jpg *.jpeg *.png *.bmp *.gif *.psd *.webp *.heic *.heif *.avif "
                              "*.JPG *.JPEG *.PNG *.BMP *.GIF *.PSD *.WEBP *.HEIC *.HEIF *.AVIF"},
                             [this, folder, curIco](const std::string& p) {
                                 if (!p.empty())
                                     pickIconFile(folder, p, curIco == "none" ? "" : curIco);
                             });
                });
            desk::enable(icoBtn, !busy);
            btns->add(icoBtn);

            if (hasIco)
            {
                auto* rmIco = desk::button("Remove the icon", desk::Kind::Secondary,
                                           [folder]() { queueWrite(folder, "icon", "none"); });
                desk::enable(rmIco, !busy);
                btns->add(rmIco);
            }
            if (done && ci.known)
            {
                auto* cpNsp = desk::button("Copy the title only", desk::Kind::Secondary, [folder]() {
                    startTask("push:" + folder + ":nsp", {"push", folder, "nsp"},
                              [folder](const Task&) { refreshGame(folder); });
                });
                desk::enable(cpNsp, !busy && !cardBusy() && !noConsole);
                btns->add(cpNsp);
            }
            if (done)
                showPath = parentDir(state["nsp"].str());
            if (!showPath.empty())
                btns->add(desk::button("Show in folder", desk::Kind::Secondary,
                                       [showPath]() { openFolder(showPath); }));
            if (appBuilding && !busy)
                stLine->setText("Waits while PKP2NX itself is being built under Setup.",
                                desk::color::text2());
        }
        else if (id == "modules")
        {
            const Task& pullT = task("pull:" + folder + ":modules");
            activeTask        = &pullT;
            busy              = pullT.running;
            failed            = pullT.ran && !pullT.ok && pullT.code != "stopped";
            if (done)
            {
                showPath = detail;
                if (noConsole)
                    detail += "\nNeeds the console connection.";
                auto* fbtn = desk::button("Fetch again", desk::Kind::Secondary, [folder]() {
                    startTask("pull:" + folder + ":modules", {"pull", folder, "modules"},
                              [folder](const Task&) { refreshGame(folder); });
                });
                desk::enable(fbtn, !cardBusy() && !noConsole && !busy);
                btns->add(fbtn);
                if (!showPath.empty())
                    btns->add(desk::button("Show in folder", desk::Kind::Secondary,
                                           [showPath]() { openFolder(showPath); }));
            }
            else
            {
                btns->setVisibility(brls::Visibility::GONE);
                auto* r1 = desk::hbox();
                r1->setMinHeight(desk::CONTROL_HEIGHT);
                r1->addView(desk::body("Copy the game to the console."));
                r1->addView(desk::spacer());
                if (running("push:" + folder + ":game") || running("push:" + folder + ":changed"))
                {
                    r1->addView(desk::button("Stop", desk::Kind::Danger, [folder]() {
                        stopTask("push:" + folder + ":game");
                        stopTask("push:" + folder + ":changed");
                    }));
                }
                else
                {
                    auto* b = desk::button(
                        noConsole ? "Open Console" : (ci.any ? "Copy again" : "Copy to the console"),
                        canPrimary && !ci.game ? desk::Kind::Primary : desk::Kind::Secondary,
                        [folder, noConsole, ci]() {
                            if (noConsole)
                            {
                                goTo(Screen::Console);
                                return;
                            }
                            g_copiedFromModules[folder] = "1";
                            if (ci.known)
                                startTask("push:" + folder + ":changed",
                                          {"push", folder, "changed"},
                                          [folder](const Task&) { refreshGame(folder); });
                            else
                                startTask("push:" + folder + ":game", {"push", folder, "game"},
                                          [folder](const Task& t) {
                                              if (t.ok)
                                                  startTask("push:" + folder + ":romfs",
                                                            {"push", folder, "romfs"},
                                                            [folder](const Task&) {
                                                                refreshGame(folder);
                                                            });
                                              else
                                                  refreshGame(folder);
                                          });
                        });
                    desk::enable(b, !cardBusy() || noConsole);
                    r1->addView(b);
                }
                extras->addView(r1);

                auto* r2 = desk::body(
                    "On the console: install " + folder +
                    ".nsp (/switch/pkp2nx/install; /switch/ounce2nx/install on older setups), "
                    "start the game, wait a minute.");
                r2->setMarginTop(desk::gap::s);
                extras->addView(r2);

                auto* r3 = desk::hbox();
                r3->setMinHeight(desk::CONTROL_HEIGHT);
                r3->setMarginTop(desk::gap::s);
                r3->addView(desk::body("Fetch the modules the game saved."));
                r3->addView(desk::spacer());
                if (busy)
                {
                    r3->addView(desk::button("Stop", desk::Kind::Danger, [folder]() {
                        stopTask("pull:" + folder + ":modules");
                    }));
                }
                else
                {
                    auto* fb = desk::button("Fetch the modules", desk::Kind::Secondary, [folder]() {
                        startTask("pull:" + folder + ":modules", {"pull", folder, "modules"},
                                  [folder](const Task&) { refreshGame(folder); });
                    });
                    desk::enable(fb, !cardBusy() && !noConsole);
                    r3->addView(fb);
                }
                extras->addView(r3);
            }
        }
        else if (id == "shaders")
        {
            const Task& wT = task("watch:" + folder);
            const Task& sT = task("shaders:" + folder);
            activeTask     = (wT.running || wT.finished >= sT.finished) ? &wT : &sT;
            busy           = wT.running || sT.running;
            failed         = activeTask->ran && !activeTask->ok && activeTask->code != "stopped";
            std::string js = state["job"]["state"].str();

            if (busy && wT.running)
            {
                bool stopping = running("stop:" + folder);
                auto* stopBtn = desk::button(stopping ? "Stopping\u2026" : "Stop",
                                             desk::Kind::Danger, [folder]() {
                                                 startTask("stop:" + folder, {"job-stop", folder});
                                             });
                desk::enable(stopBtn, !stopping);
                btns->add(stopBtn);
            }
            else
            {
                const char* lbl = (js == "stopped" || js == "failed")
                                      ? "Continue"
                                      : (done ? "Build again" : "Build the pack");
                auto* b = desk::button(lbl,
                                       canPrimary ? desk::Kind::Primary : desk::Kind::Secondary,
                                       [folder]() { buildShaders(folder); });
                desk::enable(b, !busy && !blocked);
                btns->add(b);
            }

            auto* pkBtn = desk::button("Choose a pack\u2026", desk::Kind::Secondary,
                                       [folder, state, local]() {
                                           std::string st = local["shader_pack"].str();
                                           if (st.empty())
                                               st = state["work"].str();
                                           pickFile("The game's shader pack", st,
                                                    {"Shader pack", "*.pack"},
                                                    [folder](const std::string& p) {
                                                        if (!p.empty())
                                                            queueWrite(folder, "shader_pack", p);
                                                    });
                                       });
            desk::enable(pkBtn, !busy);
            btns->add(pkBtn);

            auto* wfBtn = desk::button("Change the work folder\u2026", desk::Kind::Secondary,
                                       [folder, state]() {
                                           std::string st = settings().work.empty()
                                                                ? parentDir(state["work"].str())
                                                                : settings().work;
                                           pickFolder("Where shader packs are built", st,
                                                      [folder](const std::string& p) {
                                                          if (!p.empty())
                                                          {
                                                              settings().work = p;
                                                              saveSettings();
                                                              refreshDoctor();
                                                              refreshGame(folder);
                                                          }
                                                      });
                                       });
            desk::enable(wfBtn, !busy);
            btns->add(wfBtn);

            std::string workDir = state["work"].str();
            if (!js.empty() && !workDir.empty())
                btns->add(desk::button("Show the work folder", desk::Kind::Secondary,
                                       [workDir]() { openFolder(workDir); }));

            if (!workDir.empty())
                detail += (detail.empty() ? "" : "\n") + std::string("Work folder: ") + workDir;
        }
        else if (id == "movies")
        {
            const Task& mvT = task("movies:" + folder);
            const Task& mcT = task("movies-check:" + folder);
            activeTask      = &mvT;
            busy            = mvT.running || mcT.running;
            failed          = mvT.ran && !mvT.ok && mvT.code != "stopped";
            std::string ms  = state["movies"]["status"].str();
            std::string mp  = local["movie_pack"].str();

            const char* lbl = (mvT.code == "stopped" || state["movies"]["unfinished"].truthy())
                                  ? "Continue"
                                  : (mp.empty() ? "Re-encode movies"
                                                : (ms == "incomplete" ? "Re-encode"
                                                                      : "Re-encode again"));
            auto* b = desk::button(lbl, canPrimary ? desk::Kind::Primary : desk::Kind::Secondary,
                                   [folder]() {
                                       startTask("movies:" + folder, {"movies", folder},
                                                 [folder](const Task&) { refreshGame(folder); });
                                   });
            desk::enable(b, !busy);
            btns->add(b);
            if (!mp.empty())
            {
                std::string dir = parentDir(mp);
                btns->add(desk::button("Show in folder", desk::Kind::Secondary,
                                       [dir]() { openFolder(dir); }));
            }
            if (mcT.running)
                stLine->setProgress(-1.0f, "Checking the movies\u2026");
            else if (ms == "missing")
                stLine->setText(state["movies"]["text"].str() +
                                    " Re-encode them: the game needs them to play right.",
                                desk::color::warn());
            else if (ms == "incomplete")
                stLine->setText(state["movies"]["text"].str(), desk::color::warn());
            else if (ms == "no_file")
                stLine->setText(state["movies"]["text"].str(), desk::color::bad());
            else if (!state["movies"]["text"].str().empty())
                stLine->setText(state["movies"]["text"].str(), desk::color::text2());
        }
        else if (id == "copy")
        {
            const Task& chT = task("push:" + folder + ":changed");
            const Task& gmT = task("push:" + folder + ":game");
            const Task& rmT = task("remove:" + folder);
            activeTask      = (rmT.running || rmT.finished > std::max(chT.finished, gmT.finished))
                                  ? &rmT
                                  : (gmT.running || gmT.finished > chT.finished ? &gmT : &chT);
            busy            = activeTask->running;
            failed          = activeTask->ran && !activeTask->ok && activeTask->code != "stopped";

            const auto& parts = state["copy"]["parts"];
            for (size_t i = 0; i < parts.size(); ++i)
            {
                const auto& p   = parts[i];
                std::string st  = p["status"].str();
                auto* pr        = desk::hbox();
                pr->setMarginTop(i == 0 ? 0.0f : 4.0f);
                uint32_t g      = desk::glyph::TODO;
                NVGcolor c      = desk::color::text3();
                std::string txt = p["title"].str();
                if (st == "copied")
                {
                    g = desk::glyph::CHECK;
                    c = desk::color::ok();
                    txt += " — Copied " + whenText(p["time"].num(0.0));
                }
                else if (st == "changed")
                {
                    g = desk::glyph::WARN;
                    c = desk::color::warn();
                    txt += " — Changed since the copy";
                }
                else if (st == "removed")
                {
                    g = desk::glyph::WARN;
                    c = desk::color::warn();
                    txt += " — Removed since the copy";
                }
                else
                {
                    txt += (st == "never") ? " — Not copied yet" : " — Missing";
                }
                auto* ic = new desk::Icon(g, 16.0f, c);
                ic->setMarginRight(desk::gap::s);
                pr->addView(ic);
                pr->addView(desk::text(txt, desk::size::body,
                                       st == "copied" || st == "changed" || st == "removed"
                                           ? c
                                           : desk::color::text2()));
                extras->addView(pr);
            }

            if (ci.known)
            {
                auto* cb = desk::button(ci.any ? "Copy what changed" : "Copy to the console",
                                        canPrimary ? desk::Kind::Primary : desk::Kind::Secondary,
                                        [folder]() {
                                            startTask("push:" + folder + ":changed",
                                                      {"push", folder, "changed"},
                                                      [folder](const Task&) {
                                                          refreshGame(folder);
                                                      });
                                        });
                desk::enable(cb, !cardBusy() && !noConsole && (ci.sendable > 0 || ci.any));
                btns->add(cb);
            }
            if (ci.any || !ci.known)
            {
                auto* ab = desk::button(ci.known ? "Copy everything again" : "Copy to the console",
                                        !ci.known && canPrimary ? desk::Kind::Primary
                                                                : desk::Kind::Secondary,
                                        [folder]() {
                                            startTask("push:" + folder + ":game",
                                                      {"push", folder, "game"},
                                                      [folder](const Task& t) {
                                                          if (t.ok)
                                                              startTask("push:" + folder + ":romfs",
                                                                        {"push", folder, "romfs"},
                                                                        [folder](const Task&) {
                                                                            refreshGame(folder);
                                                                        });
                                                          else
                                                              refreshGame(folder);
                                                      });
                                        });
                desk::enable(ab, !cardBusy() && !noConsole);
                btns->add(ab);
            }
        }

        if (detail.empty())
            detailLbl->setVisibility(brls::Visibility::GONE);
        else
            detailLbl->setText(detail);

        if (busy)
            marker->set(StepMarker::State::Busy, num);
        else if (failed)
            marker->set(StepMarker::State::Problem, num);
        else if (done)
            marker->set(StepMarker::State::Done, num);
        else if (isNow)
            marker->set(StepMarker::State::Now, num);
        else
            marker->set(StepMarker::State::Later, num);

        if (activeTask && activeTask->running)
            stLine->setProgress(progressFraction(*activeTask), progressText(*activeTask));
        else if (activeTask && activeTask->ran && !activeTask->ok && activeTask->code == "stopped")
            stLine->setText("Stopped.", desk::color::text2());

        if (activeTask && !activeTask->running)
            prob->set((activeTask->ran && !activeTask->ok && activeTask->code != "stopped")
                          ? activeTask
                          : nullptr);

        rowWrap->addView(col);
        wrap->addView(rowWrap);
        return wrap;
    }

    void openRemoveDialog(const std::string& folder)
    {
        const auto& state = task("state:" + folder).result;
        const auto& rm    = state["remove"];
        std::string name  = state["game"]["name"].str();
        if (name.empty())
            name = folder;

        auto* content = desk::hbox();
        content->setAlignItems(brls::AlignItems::FLEX_START);

        auto* left  = desk::vbox();
        left->setWidth(250.0f);
        left->addView(desk::heading("On the console"));
        auto cardChecks = std::make_shared<std::vector<std::pair<std::string, desk::Check*>>>();
        for (size_t i = 0; i < rm["card"].size(); ++i)
        {
            const auto& it = rm["card"][i];
            auto* ck       = new desk::Check(it["title"].str(), false);
            ck->setEnabled(!cardBusy() && state["copy"]["needs"].str().empty());
            left->addView(ck);
            cardChecks->emplace_back(it["id"].str(), ck);
        }
        auto* unCk = new desk::Check("Uninstall game", false, [cardChecks](bool on) {
            for (auto& [_, ck] : *cardChecks)
                ck->setEnabled(!on);
        });
        unCk->setMarginTop(desk::gap::s);
        left->addView(unCk);
        content->addView(left);

        auto* right = desk::vbox();
        right->setWidth(250.0f);
        right->setMarginLeft(desk::gap::xl);
        right->addView(desk::heading("On this computer"));
        auto localChecks = std::make_shared<std::vector<std::pair<std::string, desk::Check*>>>();
        bool localBusy   = running("nsp:" + folder) || running("movies:" + folder) ||
                           anyRunning("push:" + folder + ":") ||
                           state["job"]["state"].str() == "running";
        for (size_t i = 0; i < rm["local"].size(); ++i)
        {
            const auto& it = rm["local"][i];
            auto* ck       = new desk::Check(it["title"].str(), false);
            ck->setEnabled(!localBusy);
            right->addView(ck);
            localChecks->emplace_back(it["id"].str(), ck);
        }
        if (rm["local"].size() == 0)
            right->addView(desk::caption("Nothing made by the app."));
        content->addView(right);

        auto cardIds  = std::make_shared<std::vector<std::string>>();
        auto localIds = std::make_shared<std::vector<std::string>>();
        auto uninstall = std::make_shared<bool>(false);

        desk::form(
            "Remove from " + name, content, 250.0f * 2.0f + desk::gap::xl * 3.0f, "Remove",
            desk::Kind::Danger,
            [cardChecks, localChecks, unCk, cardIds, localIds, uninstall]() {
                *uninstall = unCk->isChecked();
                cardIds->clear();
                localIds->clear();
                if (!*uninstall)
                {
                    for (auto& [id, ck] : *cardChecks)
                        if (ck->isChecked())
                            cardIds->push_back(id);
                }
                for (auto& [id, ck] : *localChecks)
                    if (ck->isChecked())
                        localIds->push_back(id);
            },
            [folder, name, cardIds, localIds, uninstall]() {
                if (!*uninstall && cardIds->empty() && localIds->empty())
                    return;
                auto join = [](const std::vector<std::string>& v) {
                    std::string out;
                    for (size_t i = 0; i < v.size(); ++i)
                    {
                        if (i > 0)
                            out += ",";
                        out += v[i];
                    }
                    return out;
                };
                desk::confirm(
                    *uninstall ? ("Uninstall " + name + "?") : ("Remove from " + name + "?"),
                    *uninstall ? "Deletes every file of the game on the console."
                               : "Deletes the selected files.",
                    *uninstall ? "Uninstall" : "Remove",
                    [folder, cardIds, localIds, uninstall, join]() {
                        if (!localIds->empty())
                            startTask("remove-local:" + folder,
                                      {"remove-local", folder, join(*localIds)},
                                      [folder](const Task& t) {
                                          refreshGame(folder);
                                          if (!t.ok)
                                              desk::alert("Couldn't remove everything", errorText(t));
                                      });
                        if (*uninstall || !cardIds->empty())
                        {
                            bool un = *uninstall;
                            startTask("remove:" + folder,
                                      {"remove", folder, un ? "all" : join(*cardIds)},
                                      [folder, un](const Task& t) {
                                          refreshGame(folder);
                                          if (un && t.ok)
                                              desk::alert("Uninstalled",
                                                          "Delete the title in System Settings > "
                                                          "Data Management.");
                                      });
                        }
                    },
                    true);
            });
    }
};

} // namespace

brls::View* makeGamesTab()
{
    return new GamesTab();
}

void gamesShowList()
{
    if (g_activeTab)
        g_activeTab->showList();
}

void gamesChanged()
{
    if (g_activeTab)
        g_activeTab->invalidateList();
}

void gamesForget()
{
    g_openFolder.clear();
    gamesShowList();
}

} // namespace o2n::gui
