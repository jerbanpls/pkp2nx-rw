// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

#include "desk.hpp"

#include <SDL.h>
#ifdef _WIN32
#undef main // SDL renames it, and Columns has a member of that name
#endif
#include <yoga/Yoga.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <unordered_set>

namespace o2n::desk
{

namespace color
{
NVGcolor window() { return nvgRGB(17, 21, 27); }
NVGcolor panel() { return nvgRGB(24, 30, 38); }
NVGcolor field() { return nvgRGB(32, 40, 52); }
NVGcolor hover() { return nvgRGBA(255, 255, 255, 13); }
NVGcolor line() { return nvgRGB(39, 49, 63); }
NVGcolor text() { return nvgRGB(237, 241, 245); }
NVGcolor text2() { return nvgRGB(155, 167, 180); }
NVGcolor text3() { return nvgRGB(104, 117, 132); }
NVGcolor accent() { return nvgRGB(56, 189, 248); }
NVGcolor accentHover() { return nvgRGB(96, 204, 250); }
NVGcolor onAccent() { return nvgRGB(9, 24, 36); }
NVGcolor ok() { return nvgRGB(52, 211, 153); }
NVGcolor warn() { return nvgRGB(251, 191, 36); }
NVGcolor bad() { return nvgRGB(248, 113, 113); }
NVGcolor alpha(NVGcolor c, float a)
{
    c.a *= a;
    return c;
}
} // namespace color

namespace
{

using SteadyClock = std::chrono::steady_clock;

double nowSeconds()
{
    return std::chrono::duration<double>(SteadyClock::now().time_since_epoch()).count();
}

int g_fontRegular  = brls::FONT_INVALID;
int g_fontSemiBold = brls::FONT_INVALID;
int g_fontMono     = brls::FONT_INVALID;
int g_fontIcons    = brls::FONT_INVALID;

SDL_Cursor* g_cursors[3] = {nullptr, nullptr, nullptr};
int g_activeCursor       = -1;

std::function<bool()> g_closeGuard;
bool g_bypassClose = false;
std::function<void()> g_escapeHandler;

bool g_focusVisible = false;
bool g_mouseInside  = false;
brls::Point g_mouse{0.0f, 0.0f};

Tipped* g_tipTarget = nullptr;
double g_tipSince   = 0.0;
brls::View* g_lastLayoutHit = nullptr;

brls::View* g_parkingFocus = nullptr;
TextField* g_editing       = nullptr;
double g_blinkStart        = 0.0;

std::unordered_set<Pressable*> g_livePressables;
std::set<SDL_Scancode> g_swallowedKeys;

struct DialogEntry
{
    brls::View* root = nullptr;
    bool enterYes    = true;
    std::function<void()> collect;
    std::function<void()> onYes;
    std::function<void()> onOther;
    std::function<void()> onNo;
};
std::vector<DialogEntry> g_dialogs;

brls::View* topRoot()
{
    auto stack = brls::Application::getActivitiesStack();
    if (stack.empty())
        return nullptr;
    return stack.back()->getContentView();
}

bool isDescendantOf(brls::View* v, brls::View* root)
{
    for (brls::View* p = v; p; p = p->getParent())
    {
        if (p == root)
            return true;
    }
    return false;
}

bool pointInView(brls::View* v, float x, float y)
{
    brls::Rect r = v->getFrame();
    return x >= r.getMinX() && x <= r.getMaxX() && y >= r.getMinY() && y <= r.getMaxY();
}

float videoScaleFactor()
{
    auto* plat = brls::Application::getPlatform();
    if (!plat)
        return 1.0f;
    auto* vc = plat->getVideoContext();
    if (!vc)
        return 1.0f;
    double sf = vc->getScaleFactor();
    return (sf > 0.0) ? static_cast<float>(sf) : 1.0f;
}

brls::Point sdlToLogical(int rx, int ry)
{
#ifdef __APPLE__
    float sf = 1.0f;
#else
    float sf = videoScaleFactor();
#endif
    float ws = brls::Application::windowScale;
    if (ws <= 0.0f)
        ws = 1.0f;
    return {static_cast<float>(rx) * sf / ws, static_cast<float>(ry) * sf / ws};
}

void updateLogicalCanvas()
{
    float sf = videoScaleFactor();
    unsigned w = std::max(320u, static_cast<unsigned>(std::lround(brls::Application::windowWidth / sf)));
    unsigned h = std::max(240u, static_cast<unsigned>(std::lround(brls::Application::windowHeight / sf)));
    if (w != brls::Application::ORIGINAL_WINDOW_WIDTH ||
        h != brls::Application::ORIGINAL_WINDOW_HEIGHT)
    {
        brls::Application::ORIGINAL_WINDOW_WIDTH  = w;
        brls::Application::ORIGINAL_WINDOW_HEIGHT = h;
        brls::Application::setWindowSize(brls::Application::windowWidth,
                                         brls::Application::windowHeight);
    }
}

std::string utf8Encode(uint32_t cp)
{
    std::string out;
    if (cp <= 0x7F)
    {
        out.push_back(static_cast<char>(cp));
    }
    else if (cp <= 0x7FF)
    {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else if (cp <= 0xFFFF)
    {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    else
    {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return out;
}

size_t utf8Prev(const std::string& s, size_t pos)
{
    if (pos == 0)
        return 0;
    --pos;
    while (pos > 0 && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80)
        --pos;
    return pos;
}

size_t utf8Next(const std::string& s, size_t pos)
{
    if (pos >= s.size())
        return s.size();
    ++pos;
    while (pos < s.size() && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80)
        ++pos;
    return pos;
}

std::vector<size_t> utf8Offsets(const std::string& s)
{
    std::vector<size_t> offs;
    for (size_t i = 0; i < s.size(); i = utf8Next(s, i))
        offs.push_back(i);
    offs.push_back(s.size());
    return offs;
}

std::string fitEnd(NVGcontext* vg, const std::string& s, float maxW)
{
    if (s.empty() || maxW <= 0.0f)
        return {};
    if (nvgTextBounds(vg, 0, 0, s.c_str(), nullptr, nullptr) <= maxW)
        return s;
    const std::string ell = "\u2026";
    auto offs             = utf8Offsets(s);
    size_t lo = 0, hi = offs.size() - 1;
    while (lo < hi)
    {
        size_t mid      = (lo + hi + 1) / 2;
        std::string tryS = s.substr(0, offs[mid]) + ell;
        if (nvgTextBounds(vg, 0, 0, tryS.c_str(), nullptr, nullptr) <= maxW)
            lo = mid;
        else
            hi = mid - 1;
    }
    return s.substr(0, offs[lo]) + ell;
}

std::string fitMiddle(NVGcontext* vg, const std::string& s, float maxW)
{
    if (s.empty() || maxW <= 0.0f)
        return {};
    if (nvgTextBounds(vg, 0, 0, s.c_str(), nullptr, nullptr) <= maxW)
        return s;
    const std::string ell = "\u2026";
    auto offs             = utf8Offsets(s);
    size_t n              = offs.size() - 1;
    size_t lo = 0, hi = n;
    while (lo < hi)
    {
        size_t keep = (lo + hi + 1) / 2;
        size_t head = keep / 3;
        size_t tail = keep - head;
        std::string tryS = s.substr(0, offs[head]) + ell + s.substr(offs[n - tail]);
        if (nvgTextBounds(vg, 0, 0, tryS.c_str(), nullptr, nullptr) <= maxW)
            lo = keep;
        else
            hi = keep - 1;
    }
    size_t head = lo / 3;
    size_t tail = lo - head;
    return s.substr(0, offs[head]) + ell + s.substr(offs[n - tail]);
}

bool fileReadable(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    return static_cast<bool>(in);
}

std::string findSystemCjkFont()
{
#ifdef _WIN32
    const char* root = std::getenv("SystemRoot");
    std::string base = std::string(root && root[0] ? root : "C:\\Windows") + "\\Fonts\\";
    const char* cands[] = {"YuGothR.ttc", "meiryo.ttc", "msgothic.ttc", "msyh.ttc", "malgun.ttf"};
    for (const char* name : cands)
    {
        std::string p = base + name;
        if (fileReadable(p))
            return p;
    }
#elif defined(__APPLE__)
    const char* cands[] = {
        "/System/Library/Fonts/Hiragino Sans GB.ttc",
        "/System/Library/Fonts/\xe3\x83\x92\xe3\x83\xa9\xe3\x82\xae\xe3\x83\x8e\xe8\xa7\x92\xe3\x82\xb4\xe3\x82\xb7\xe3\x83\x83\xe3\x82\xaf W3.ttc",
        "/System/Library/Fonts/PingFang.ttc",
        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
        "/Library/Fonts/Arial Unicode.ttf",
    };
    for (const char* p : cands)
    {
        if (fileReadable(p))
            return p;
    }
#else
    const char* dirs[] = {
        "/usr/share/fonts/noto-cjk/",
        "/usr/share/fonts/opentype/noto/",
        "/usr/share/fonts/google-noto-cjk/",
        "/usr/share/fonts/google-noto-sans-cjk-fonts/",
    };
    const char* names[] = {"NotoSansCJK-Regular.ttc", "NotoSansCJKjp-Regular.otf"};
    for (const char* d : dirs)
    {
        for (const char* n : names)
        {
            std::string p = std::string(d) + n;
            if (fileReadable(p))
                return p;
        }
    }
    const char* extra[] = {
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
        "/usr/share/fonts/droid/DroidSansFallbackFull.ttf",
        "/usr/share/fonts/google-droid-sans-fonts/DroidSansFallbackFull.ttf",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
        "/usr/share/fonts/wenquanyi/wqy-microhei/wqy-microhei.ttc",
    };
    for (const char* p : extra)
    {
        if (fileReadable(p))
            return p;
    }
    FILE* f = popen("fc-match -f '%{file}' ':lang=ja' 2>/dev/null", "r");
    if (f)
    {
        char buf[1024] = {};
        if (std::fgets(buf, sizeof(buf), f))
        {
            std::string p(buf);
            while (!p.empty() && (p.back() == '\n' || p.back() == '\r'))
                p.pop_back();
            pclose(f);
            if (!p.empty() && fileReadable(p))
                return p;
        }
        else
        {
            pclose(f);
        }
    }
#endif
    return {};
}

void collectFocusables(brls::View* v, std::vector<brls::View*>& out)
{
    if (!v || v->getVisibility() != brls::Visibility::VISIBLE || v->getAlpha() <= 0.0f)
        return;
    if (auto* p = dynamic_cast<Pressable*>(v))
    {
        if (p->isEnabled())
            out.push_back(p);
        return;
    }
    if (auto* tf = dynamic_cast<TextField*>(v))
    {
        out.push_back(tf);
        return;
    }
    if (auto* box = dynamic_cast<brls::Box*>(v))
    {
        for (brls::View* child : box->getChildren())
            collectFocusables(child, out);
    }
}

void scrollIntoView(brls::View* target)
{
    for (brls::View* p = target ? target->getParent() : nullptr; p; p = p->getParent())
    {
        if (auto* sf = dynamic_cast<brls::ScrollingFrame*>(p))
        {
            brls::Rect vis = sf->getFrame(); // on screen, as the target's frame is
            brls::Rect tf  = target->getFrame();
            float cur      = sf->getContentOffsetY();
            if (tf.getMinY() < vis.getMinY() + gap::l)
                sf->setContentOffsetY(std::max(0.0f, cur - (vis.getMinY() + gap::l - tf.getMinY())), true);
            else if (tf.getMaxY() > vis.getMaxY() - gap::l)
                sf->setContentOffsetY(std::max(0.0f, cur + (tf.getMaxY() - (vis.getMaxY() - gap::l))), true);
            return;
        }
    }
}

void moveFocus(int delta)
{
    brls::View* root = topRoot();
    if (!root)
        return;
    std::vector<brls::View*> list;
    collectFocusables(root, list);
    if (list.empty())
        return;

    brls::View* cur = brls::Application::getCurrentFocus();
    int idx         = -1;
    for (size_t i = 0; i < list.size(); ++i)
    {
        if (cur && isDescendantOf(cur, list[i]))
        {
            idx = static_cast<int>(i);
            break;
        }
    }

    int next = 0;
    if (idx < 0)
        next = (delta > 0) ? 0 : static_cast<int>(list.size()) - 1;
    else
        next = (idx + delta + static_cast<int>(list.size())) % static_cast<int>(list.size());

    brls::Application::giveFocus(list[next]);
    scrollIntoView(list[next]);
}

brls::View* hitTest(brls::View* v, float x, float y)
{
    if (!v || v->getVisibility() != brls::Visibility::VISIBLE || v->getAlpha() <= 0.0f)
        return nullptr;
    if (!pointInView(v, x, y))
        return nullptr;
    if (auto* box = dynamic_cast<brls::Box*>(v))
    {
        const auto& kids = box->getChildren();
        for (auto it = kids.rbegin(); it != kids.rend(); ++it)
        {
            if (brls::View* hit = hitTest(*it, x, y))
                return hit;
        }
    }
    return v;
}

void closeTopDialog(int choice)
{
    if (g_dialogs.empty())
        return;
    DialogEntry entry = std::move(g_dialogs.back());
    g_dialogs.pop_back();

    if (entry.collect)
        entry.collect();
    if (g_editing && isDescendantOf(g_editing, entry.root))
        g_editing->endEdit(false);

    std::function<void()> answer = choice == 1 ? entry.onYes : choice == 2 ? entry.onOther : entry.onNo;
    brls::Application::popActivity(brls::TransitionAnimation::NONE, [answer]() {
        if (answer)
            answer();
    });
}

int sdlEventFilter(void* /*userdata*/, SDL_Event* e)
{
    if (!e)
        return 1;

    switch (e->type)
    {
    case SDL_QUIT:
        if (!g_bypassClose && g_closeGuard && g_closeGuard())
            return 0;
        return 1;

    case SDL_MOUSEMOTION:
        g_mouse        = sdlToLogical(e->motion.x, e->motion.y);
        g_mouseInside  = true;
        g_focusVisible = false;
        return 1;

    case SDL_WINDOWEVENT:
        if (e->window.event == SDL_WINDOWEVENT_LEAVE)
            g_mouseInside = false;
        return 1;

    case SDL_MOUSEBUTTONDOWN:
    {
        g_focusVisible = false;
        brls::Point pt = sdlToLogical(e->button.x, e->button.y);
        if (g_editing && !pointInView(g_editing, pt.x, pt.y))
            g_editing->endEdit(true);
        return 1;
    }

    case SDL_TEXTINPUT:
        if (g_editing)
        {
            g_editing->handleText(e->text.text);
            return 0;
        }
        return 1;

    case SDL_TEXTEDITING:
        return g_editing ? 0 : 1;

    case SDL_KEYDOWN:
    {
        g_swallowedKeys.insert(e->key.keysym.scancode);
        if (g_editing)
        {
            g_editing->handleKey(*e);
            return 0;
        }

        SDL_Keycode sym = e->key.keysym.sym;
        bool shift      = (e->key.keysym.mod & KMOD_SHIFT) != 0;

        if (sym == SDLK_TAB || sym == SDLK_UP || sym == SDLK_DOWN || sym == SDLK_LEFT ||
            sym == SDLK_RIGHT)
        {
            int dir = ((sym == SDLK_TAB && !shift) || sym == SDLK_DOWN || sym == SDLK_RIGHT) ? 1 : -1;
            brls::View* root = topRoot();
            brls::View* cur  = brls::Application::getCurrentFocus();
            bool hasFocusInRoot = cur && root && isDescendantOf(cur, root);
            if (g_focusVisible || !hasFocusInRoot)
                moveFocus(dir);
            g_focusVisible = true;
            return 0;
        }

        if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER || sym == SDLK_SPACE)
        {
            bool handled = false;
            if (g_focusVisible)
            {
                brls::View* cur = brls::Application::getCurrentFocus();
                if (!cur || !isDescendantOf(cur, topRoot()))
                    cur = nullptr;
                if (auto* p = dynamic_cast<Pressable*>(cur))
                {
                    if (p->isEnabled())
                    {
                        p->click();
                        handled = true;
                    }
                }
                else if (auto* tf = dynamic_cast<TextField*>(cur))
                {
                    tf->beginEdit();
                    handled = true;
                }
            }
            if (!handled && sym != SDLK_SPACE && !g_dialogs.empty())
            {
                int choice = g_dialogs.back().enterYes ? 1 : 0;
                brls::sync([choice]() { closeTopDialog(choice); });
            }
            return 0;
        }

        if (sym == SDLK_ESCAPE)
        {
            if (!g_dialogs.empty())
            {
                brls::sync([]() { closeTopDialog(0); });
            }
            else if (g_escapeHandler)
            {
                auto fn = g_escapeHandler;
                brls::sync([fn]() { fn(); });
            }
            return 0;
        }
        return 0;
    }

    case SDL_KEYUP:
        if (g_swallowedKeys.erase(e->key.keysym.scancode) > 0)
            return 0;
        return 1;

    default:
        return 1;
    }
}

class PageBody : public brls::Box
{
  public:
    PageBody(float maxW, float padTop, float padBot, bool bottomLine)
        : brls::Box(brls::Axis::COLUMN), maxWidth(maxW), topPad(padTop), botPad(padBot),
          rule(bottomLine)
    {
        setAlignItems(brls::AlignItems::STRETCH);
        setPadding(topPad, gap::xxl, botPad, gap::xxl);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override
    {
        float side = std::max(gap::xxl, std::floor((width - maxWidth) / 2.0f));
        if (std::fabs(side - lastSide) >= 1.0f)
        {
            lastSide = side;
            setPadding(topPad, side, botPad, side);
        }
        brls::Box::draw(vg, x, y, width, height, style, ctx);
        if (rule)
        {
            nvgBeginPath(vg);
            nvgRect(vg, x, y + height - 1.0f, width, 1.0f);
            nvgFillColor(vg, a(color::line()));
            nvgFill(vg);
        }
    }

  private:
    float maxWidth, topPad, botPad;
    float lastSide = gap::xxl;
    bool rule;
};

class DeskScroller : public brls::ScrollingFrame
{
  public:
    explicit DeskScroller(bool stick) : stickToEnd(stick)
    {
        setScrollingBehavior(brls::ScrollingBehavior::NATURAL);
        setGrow(1.0f);
        setShrink(1.0f);
        setFocusable(false);
        setAlignItems(brls::AlignItems::STRETCH);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override
    {
        float maxOff = std::max(0.0f, getContentHeight() - getScrollingAreaHeight());
        float cur    = getContentOffsetY();
        if (cur > maxOff + 0.5f)
            setContentOffsetY(maxOff, false);
        else if (stickToEnd && cur >= lastMax - 4.0f && maxOff > lastMax + 0.5f)
            setContentOffsetY(maxOff, false);
        lastMax = maxOff;
        brls::ScrollingFrame::draw(vg, x, y, width, height, style, ctx);
    }

  private:
    bool stickToEnd;
    float lastMax = 0.0f;
};

class DialogRoot : public brls::Box
{
  public:
    DialogRoot() : brls::Box(brls::Axis::COLUMN)
    {
        setWidthPercentage(100.0f);
        setHeightPercentage(100.0f);
        setJustifyContent(brls::JustifyContent::CENTER);
        setAlignItems(brls::AlignItems::CENTER);
        setBackgroundColor(nvgRGBA(5, 8, 10, 150));
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
              brls::FrameContext* ctx) override
    {
        beginFrame(this);
        brls::Box::draw(vg, x, y, width, height, style, ctx);
        drawOverlay(vg, this);
    }
};

class DialogActivity : public brls::Activity
{
  public:
    explicit DialogActivity(brls::View* root) : brls::Activity(root) {}
    bool isTranslucent() override { return true; }
};

void openDialog(const std::string& title, const std::string& message, brls::View* extra,
                float explicitWidth, const std::string& cancelLbl, std::function<void()> onNo,
                const std::string& otherLbl, std::function<void()> onOther,
                const std::string& yesLbl, Kind yesKind, std::function<void()> collect,
                std::function<void()> onYes, bool enterYes)
{
    auto* root = new DialogRoot();
    auto* card = vbox();
    card->setBackgroundColor(color::panel());
    card->setBorderColor(nvgRGB(58, 68, 74));
    card->setBorderThickness(1.0f);
    card->setCornerRadius(10.0f);
    card->setPadding(gap::xl, gap::xl, gap::xl, gap::xl);

    int btnCount = (cancelLbl.empty() ? 0 : 1) + (otherLbl.empty() ? 0 : 1) + 1;
    float w      = explicitWidth > 0.0f
                       ? explicitWidth
                       : (btnCount >= 3 ? (3 * BUTTON_WIDTH + 2 * gap::s + 2 * gap::xl) : 460.0f);
    card->setWidth(w);

    card->addView(heading(title));
    if (!message.empty())
    {
        auto* msg = body(message);
        msg->setMarginTop(gap::s);
        card->addView(msg);
    }
    if (extra)
    {
        extra->setMarginTop(gap::l);
        card->addView(extra);
    }

    auto* btns = hbox();
    btns->setMarginTop(gap::xl);
    btns->setJustifyContent(brls::JustifyContent::FLEX_END);

    Button* cancelBtn = nullptr;
    if (!cancelLbl.empty())
    {
        cancelBtn = button(cancelLbl, Kind::Secondary, []() { closeTopDialog(0); });
        btns->addView(cancelBtn);
    }
    if (!otherLbl.empty())
    {
        auto* otherBtn = button(otherLbl, Kind::Secondary, []() { closeTopDialog(2); });
        if (btns->getChildren().size() > 0)
            otherBtn->setMarginLeft(gap::s);
        btns->addView(otherBtn);
    }
    auto* yesBtn = button(yesLbl, yesKind, []() { closeTopDialog(1); });
    if (btns->getChildren().size() > 0)
        yesBtn->setMarginLeft(gap::s);
    btns->addView(yesBtn);
    card->addView(btns);
    root->addView(card);

    if (g_editing)
        g_editing->endEdit(true);
    if (g_parkingFocus)
        brls::Application::giveFocus(g_parkingFocus);

    DialogEntry entry;
    entry.root     = root;
    entry.enterYes = enterYes;
    entry.collect  = std::move(collect);
    entry.onYes    = std::move(onYes);
    entry.onOther  = std::move(onOther);
    entry.onNo     = std::move(onNo);
    g_dialogs.push_back(std::move(entry));

    brls::Application::pushActivity(new DialogActivity(root), brls::TransitionAnimation::NONE);

    if (auto* tf = dynamic_cast<TextField*>(extra))
        tf->beginEdit();
    else if (!enterYes && cancelBtn)
        brls::Application::giveFocus(cancelBtn);
    else
        brls::Application::giveFocus(yesBtn);
}

void drawProgressBarImpl(NVGcontext* vg, float x, float y, float w, float h, float frac,
                         float alphaMul)
{
    float r = h / 2.0f;
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, w, h, r);
    nvgFillColor(vg, color::alpha(color::field(), alphaMul));
    nvgFill(vg);

    nvgSave(vg);
    nvgIntersectScissor(vg, x, y, w, h);
    float bx = x, bw = 0.0f;
    if (frac >= 0.0f)
    {
        bw = w * std::clamp(frac, 0.0f, 1.0f);
    }
    else
    {
        bw       = w * 0.28f;
        float t  = static_cast<float>(std::fmod(nowSeconds(), 1.6) / 1.6);
        bx       = x - bw + (w + bw) * t;
        brls::Application::setActiveEvent(true);
    }
    if (bw > 0.5f)
    {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, bx, y, bw, h, r);
        nvgFillColor(vg, color::alpha(color::accent(), alphaMul));
        nvgFill(vg);
    }
    nvgRestore(vg);
}

} // namespace

void install()
{
    g_fontRegular  = brls::Application::getFont(brls::FONT_REGULAR);
    g_fontIcons    = brls::Application::getFont(brls::FONT_MATERIAL_ICONS);
    g_fontSemiBold = brls::Application::loadFontFromFile("o2n-semibold", BRLS_ASSET("font/semibold.ttf"))
                         ? brls::Application::getFont("o2n-semibold")
                         : g_fontRegular;
    g_fontMono = brls::Application::loadFontFromFile("o2n-mono", BRLS_ASSET("font/mono.ttf"))
                     ? brls::Application::getFont("o2n-mono")
                     : g_fontRegular;

    int cjkId = brls::FONT_INVALID;
    if (brls::Application::getFont(brls::FONT_CHINESE_SIMPLIFIED) == brls::FONT_INVALID &&
        brls::Application::getFont(brls::FONT_KOREAN_REGULAR) == brls::FONT_INVALID)
    {
        std::string cjkPath = findSystemCjkFont();
        if (!cjkPath.empty() && brls::Application::loadFontFromFile("o2n-cjk", cjkPath))
        {
            cjkId = brls::Application::getFont("o2n-cjk");
            NVGcontext* vg = brls::Application::getNVGContext();
            if (vg && g_fontRegular >= 0 && cjkId >= 0)
                nvgAddFallbackFontId(vg, g_fontRegular, cjkId);
            brls::Logger::info("desk: CJK text from {}", cjkPath);
        }
        else
        {
            brls::Logger::warning("desk: no CJK font found; such text shows as boxes");
        }
    }

    NVGcontext* vg = brls::Application::getNVGContext();
    if (vg)
    {
        int fb[] = {
            g_fontRegular,
            brls::Application::getFont(brls::FONT_CHINESE_SIMPLIFIED),
            brls::Application::getFont(brls::FONT_CHINESE_TRADITIONAL),
            brls::Application::getFont(brls::FONT_KOREAN_REGULAR),
            cjkId,
            brls::Application::getFont(brls::FONT_EMOJI),
            g_fontIcons,
        };
        for (int target : {g_fontSemiBold, g_fontMono})
        {
            if (target < 0 || target == g_fontRegular)
                continue;
            for (int f : fb)
            {
                if (f >= 0 && f != target)
                    nvgAddFallbackFontId(vg, target, f);
            }
        }
    }

    g_cursors[0] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
    g_cursors[1] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
    g_cursors[2] = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_IBEAM);

    if (SDL_Window* win = SDL_GL_GetCurrentWindow())
        SDL_SetWindowMinimumSize(win, 960, 600);
    SDL_StopTextInput();
    SDL_SetEventFilter(sdlEventFilter, nullptr);

    brls::Application::getWindowSizeChangedEvent()->subscribe([]() { updateLogicalCanvas(); });
    brls::Application::getRunLoopEvent()->subscribe([]() {
        if (g_editing || g_tipTarget)
            brls::Application::setActiveEvent(true);
    });
    updateLogicalCanvas();
}

void setCloseGuard(std::function<bool()> guard)
{
    g_closeGuard = std::move(guard);
}

void closeWindow()
{
    g_bypassClose = true;
    SDL_Event ev{};
    ev.type = SDL_QUIT;
    SDL_PushEvent(&ev);
}

bool dialogOpen()
{
    return !g_dialogs.empty();
}

void setEscapeHandler(std::function<void()> f)
{
    g_escapeHandler = std::move(f);
}

bool focusVisible()
{
    return g_focusVisible;
}

bool hovered(brls::View* v)
{
    if (!g_mouseInside || !v)
        return false;
    brls::View* root = topRoot();
    if (!root || !isDescendantOf(v, root))
        return false;
    return pointInView(v, g_mouse.x, g_mouse.y);
}

void beginFrame(brls::View* root)
{
    if (root != topRoot())
        return;

    brls::View* hit = g_mouseInside ? hitTest(root, g_mouse.x, g_mouse.y) : nullptr;
    if (hit != g_lastLayoutHit)
    {
        g_lastLayoutHit = hit;
        if (std::getenv("O2N_GUI_LAYOUT"))
        {
            for (brls::View* p = hit; p; p = p->getParent())
            {
                brls::Rect r = p->getFrame();
                brls::Logger::info("layout {} {:.0f},{:.0f} {:.0f}x{:.0f}", p->describe(), r.getMinX(),
                                   r.getMinY(), r.getWidth(), r.getHeight());
            }
        }
    }

    Tipped* tip    = nullptr;
    int wantCursor = 0;
    bool cursorSet = false;
    for (brls::View* p = hit; p; p = p->getParent())
    {
        if (!tip)
        {
            if (auto* t = dynamic_cast<Tipped*>(p))
            {
                if (!t->tip.empty())
                    tip = t;
            }
        }
        if (!cursorSet)
        {
            if (auto* tf = dynamic_cast<TextField*>(p))
            {
                if (tf->getAlpha() > 0.99f)
                {
                    wantCursor = 2;
                    cursorSet  = true;
                }
            }
            else if (auto* pr = dynamic_cast<Pressable*>(p))
            {
                if (pr->isEnabled())
                {
                    wantCursor = 1;
                    cursorSet  = true;
                }
            }
        }
    }

    if (wantCursor != g_activeCursor)
    {
        g_activeCursor = wantCursor;
        if (g_cursors[wantCursor])
            SDL_SetCursor(g_cursors[wantCursor]);
    }

    if (tip != g_tipTarget)
    {
        g_tipTarget = tip;
        g_tipSince  = nowSeconds();
    }
}

void drawOverlay(NVGcontext* vg, brls::View* root)
{
    if (!g_tipTarget || root != topRoot() || g_tipTarget->tip.empty())
        return;
    if (nowSeconds() - g_tipSince < 0.6)
        return;

    nvgSave(vg);
    nvgFontFaceId(vg, fontId(Face::Regular));
    nvgFontSize(vg, size::caption);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_TOP);

    float bounds[4] = {};
    nvgTextBoxBounds(vg, 0, 0, 520.0f, g_tipTarget->tip.c_str(), nullptr, bounds);
    float tw = bounds[2] - bounds[0];
    float th = bounds[3] - bounds[1];
    float bw = tw + 20.0f;
    float bh = th + 12.0f;

    float tx = g_mouse.x + 12.0f;
    float ty = g_mouse.y + 20.0f;
    if (tx + bw > brls::Application::contentWidth - 8.0f)
        tx = std::max(8.0f, brls::Application::contentWidth - 8.0f - bw);
    if (ty + bh > brls::Application::contentHeight - 8.0f)
        ty = std::max(8.0f, g_mouse.y - bh - 8.0f);

    nvgBeginPath(vg);
    nvgRoundedRect(vg, tx, ty, bw, bh, 6.0f);
    nvgFillColor(vg, nvgRGB(44, 53, 59));
    nvgFill(vg);
    nvgStrokeColor(vg, nvgRGB(62, 73, 80));
    nvgStrokeWidth(vg, 1.0f);
    nvgStroke(vg);

    nvgFillColor(vg, color::text());
    nvgTextBox(vg, tx + 10.0f, ty + 6.0f, 520.0f, g_tipTarget->tip.c_str(), nullptr);
    nvgRestore(vg);
}

void setParkingFocus(brls::View* v)
{
    g_parkingFocus = v;
}

void drawFocusRing(NVGcontext* vg, float x, float y, float w, float h, float radius)
{
    nvgBeginPath(vg);
    nvgRoundedRect(vg, x - 3.0f, y - 3.0f, w + 6.0f, h + 6.0f, radius + 3.0f);
    nvgStrokeColor(vg, color::alpha(color::accent(), 0.9f));
    nvgStrokeWidth(vg, 2.0f);
    nvgStroke(vg);
}

int fontId(Face f)
{
    if (f == Face::SemiBold)
        return g_fontSemiBold >= 0 ? g_fontSemiBold : g_fontRegular;
    if (f == Face::Mono)
        return g_fontMono >= 0 ? g_fontMono : g_fontRegular;
    return g_fontRegular;
}

void drawGlyph(NVGcontext* vg, uint32_t codepoint, float cx, float cy, float sz, NVGcolor c)
{
    if (g_fontIcons < 0)
        return;
    std::string u = utf8Encode(codepoint);
    nvgSave(vg);
    nvgFontFaceId(vg, g_fontIcons);
    nvgFontSize(vg, sz);
    nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, c);
    nvgText(vg, cx, cy, u.c_str(), nullptr);
    nvgRestore(vg);
}

Text::Text(const std::string& value, float sz, NVGcolor c, Face face)
{
    setText(value);
    setFontSize(sz);
    setTextColor(c);
    setLineHeight(1.45f);
    setAutoAnimate(false);
    setFace(face);
}

void Text::setFace(Face face)
{
    int id = fontId(face);
    if (id >= 0)
        font = id;
    invalidate();
}

Text* text(const std::string& value, float sz, NVGcolor c, Face face)
{
    return new Text(value, sz, c, face);
}

Text* pageTitle(const std::string& value)
{
    return text(value, size::title, color::text(), Face::SemiBold);
}

Text* heading(const std::string& value)
{
    return text(value, size::lead, color::text(), Face::SemiBold);
}

Text* body(const std::string& value)
{
    auto* t = text(value, size::body, color::text2(), Face::Regular);
    t->setIsWrapping(true);
    return t;
}

Text* caption(const std::string& value)
{
    return text(value, size::caption, color::text3(), Face::Regular);
}

std::string homeShort(const std::string& path)
{
#ifdef _WIN32
    const char* raw = std::getenv("USERPROFILE");
#else
    const char* raw = std::getenv("HOME");
#endif
    if (!raw || !raw[0])
        return path;
    std::string home(raw);
    while (home.size() > 1 && (home.back() == '/' || home.back() == '\\'))
        home.pop_back();
    if (path.size() >= home.size() && path.compare(0, home.size(), home) == 0 &&
        (path.size() == home.size() || path[home.size()] == '/' || path[home.size()] == '\\'))
    {
        return "~" + path.substr(home.size());
    }
    return path;
}

PathText::PathText(const std::string& p, float sz, NVGcolor c)
    : path(p), fontSize(sz), textColor(c)
{
    setHeight(std::ceil(fontSize * 1.45f));
    setGrow(1.0f);
    setShrink(1.0f);
    setMinWidth(0.0f);
    tip = p;
}

void PathText::setPath(const std::string& p)
{
    path = p;
    tip  = p;
}

void PathText::setColor(NVGcolor c)
{
    textColor = c;
}

void PathText::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style,
                    brls::FrameContext*)
{
    if (path.empty())
        return;
    nvgSave(vg);
    nvgFontFaceId(vg, fontId(Face::Regular));
    nvgFontSize(vg, fontSize);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, a(textColor));
    std::string shown = fitMiddle(vg, homeShort(path), width);
    nvgText(vg, x, y + height / 2.0f, shown.c_str(), nullptr);
    nvgRestore(vg);
}

Icon::Icon(uint32_t cp, float sz, NVGcolor c) : codepoint(cp), iconSize(sz), iconColor(c)
{
    setWidth(sz);
    setHeight(sz);
    setShrink(0.0f);
}

void Icon::setIcon(uint32_t cp, NVGcolor c)
{
    codepoint = cp;
    iconColor = c;
}

void Icon::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style,
                brls::FrameContext*)
{
    drawGlyph(vg, codepoint, x + width / 2.0f, y + height / 2.0f, iconSize, a(iconColor));
}

Pressable::Pressable(std::function<void()> cb) : onClick(std::move(cb))
{
    g_livePressables.insert(this);
    setFocusable(true);
    setHideHighlight(true);
    setHideClickAnimation(true);

    addGestureRecognizer(new brls::TapGestureRecognizer(
        [this](brls::TapGestureStatus st, brls::Sound* snd) {
            if (snd)
                *snd = brls::SOUND_NONE;
            if (!enabled)
            {
                pressed = false;
                return;
            }
            if (st.state == brls::GestureState::UNSURE || st.state == brls::GestureState::START ||
                st.state == brls::GestureState::STAY)
            {
                pressed = true;
            }
            else if (st.state == brls::GestureState::END)
            {
                pressed = false;
                brls::sync([this]() {
                    if (g_livePressables.count(this))
                        click();
                });
            }
            else
            {
                pressed = false;
            }
        }));

    registerAction(
        "", brls::BUTTON_A,
        [this](brls::View*) {
            if (!enabled)
                return false;
            brls::sync([this]() {
                if (g_livePressables.count(this))
                    click();
            });
            return true;
        },
        true);
}

Pressable::~Pressable()
{
    g_livePressables.erase(this);
    if (g_tipTarget == this)
        g_tipTarget = nullptr;
}

void Pressable::setEnabled(bool on)
{
    enabled = on;
    setAlpha(on ? 1.0f : 0.4f);
    if (!on)
        pressed = false;
}

void Pressable::hold(double seconds)
{
    heldUntil = std::max(heldUntil, nowSeconds() + seconds);
}

void Pressable::click()
{
    if (!enabled || !onClick || nowSeconds() < heldUntil)
        return;
    auto fn = onClick;
    fn();
}

Button::Button(const std::string& lbl, Kind k, std::function<void()> cb)
    : Pressable(std::move(cb)), kind(k)
{
    setAxis(brls::Axis::ROW);
    setJustifyContent(brls::JustifyContent::CENTER);
    setAlignItems(brls::AlignItems::CENTER);
    setShrink(0.0f);
    setHeight(CONTROL_HEIGHT);
    setPadding(0.0f, BUTTON_PAD, 0.0f, BUTTON_PAD);

    label = text(lbl, size::body, color::text(), Face::SemiBold);
    label->setSingleLine(true);
    addView(label);

    restyle();
    fit();
}

void Button::setLabel(const std::string& lbl)
{
    label->setText(lbl);
    fit();
}

void Button::setKind(Kind k)
{
    kind = k;
    restyle();
}

void Button::setEnabled(bool on)
{
    enabled = on;
    if (!on)
        pressed = false;
    restyle();
}

void Button::setSelected(bool on)
{
    selected = on;
    restyle();
}

void Button::restyle()
{
    if (!enabled)
    {
        label->setTextColor(color::text3());
        return;
    }
    switch (kind)
    {
    case Kind::Primary:
        label->setTextColor(color::onAccent());
        break;
    case Kind::Secondary:
        label->setTextColor(color::text());
        break;
    case Kind::Danger:
        label->setTextColor(color::bad());
        break;
    case Kind::Ghost:
        label->setTextColor(selected ? color::text() : color::text2());
        break;
    }
}

void Button::fit()
{
    if (!fixed)
        return;
    NVGcontext* vg = brls::Application::getNVGContext();
    if (!vg)
    {
        setWidth(BUTTON_WIDTH);
        return;
    }
    nvgSave(vg);
    nvgFontFaceId(vg, fontId(Face::SemiBold));
    nvgFontSize(vg, size::body);
    float w = nvgTextBounds(vg, 0, 0, label->getFullText().c_str(), nullptr, nullptr);
    nvgRestore(vg);
    setWidth(w > (BUTTON_WIDTH - 2 * BUTTON_PAD) ? BUTTON_WIDTH_WIDE : BUTTON_WIDTH);
}

void Button::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
                  brls::FrameContext* ctx)
{
    bool hov = enabled && hovered(this);
    bool prs = enabled && pressed;

    NVGcolor fill = nvgRGBA(0, 0, 0, 0);
    NVGcolor brd  = nvgRGBA(0, 0, 0, 0);
    bool hasFill  = true;
    bool hasBrd   = false;

    if (!enabled)
    {
        if (kind == Kind::Ghost)
            hasFill = false;
        else
        {
            fill   = color::field();
            brd    = color::line();
            hasBrd = true;
        }
    }
    else if (kind == Kind::Primary)
    {
        fill = (hov && !prs) ? color::accentHover() : color::accent();
    }
    else if (kind == Kind::Secondary)
    {
        fill   = prs ? nvgRGB(46, 58, 74) : (hov ? nvgRGB(42, 52, 66) : color::field());
        brd    = hov ? nvgRGB(62, 78, 98) : color::line();
        hasBrd = true;
    }
    else if (kind == Kind::Danger)
    {
        fill   = prs ? nvgRGB(46, 58, 74) : (hov ? color::alpha(color::bad(), 0.14f) : color::field());
        brd    = color::alpha(color::bad(), 0.45f);
        hasBrd = true;
    }
    else
    {
        if (prs)
            fill = nvgRGB(46, 58, 74);
        else if (selected)
            fill = nvgRGB(40, 50, 64);
        else if (hov)
            fill = color::field();
        else
            hasFill = false;
    }

    if (hasFill)
    {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, CONTROL_RADIUS);
        nvgFillColor(vg, a(fill));
        nvgFill(vg);
    }
    if (hasBrd)
    {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x + 0.5f, y + 0.5f, width - 1.0f, height - 1.0f, CONTROL_RADIUS);
        nvgStrokeColor(vg, a(brd));
        nvgStrokeWidth(vg, 1.0f);
        nvgStroke(vg);
    }

    Pressable::draw(vg, x, y, width, height, style, ctx);

    if (isFocused() && focusVisible())
        drawFocusRing(vg, x, y, width, height, CONTROL_RADIUS);
}

ButtonRow::ButtonRow(int c) : brls::Box(brls::Axis::ROW), cells(c)
{
    YGNodeStyleSetFlexWrap(ygNode, YGWrapWrap);
    YGNodeStyleSetGap(ygNode, YGGutterAll, gap::s);
    setAlignItems(brls::AlignItems::FLEX_START);
    setMinHeight(cells > 0 ? CONTROL_HEIGHT : 0.0f);
}

void ButtonRow::add(brls::View* b)
{
    addView(b);
}

void ButtonRow::reserve(float width)
{
    if (cells <= 0 || width <= 0.0f)
        return;
    int perLine = std::max(1, static_cast<int>(std::floor((width + gap::s) / (BUTTON_WIDTH + gap::s))));
    int lines   = (cells + perLine - 1) / perLine;
    setMinHeight(lines * CONTROL_HEIGHT + (lines - 1) * gap::s);
}

void ButtonRow::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
                     brls::FrameContext* ctx)
{
    if (std::fabs(width - laidFor) >= 1.0f)
    {
        laidFor = width;
        reserve(width);
    }
    brls::Box::draw(vg, x, y, width, height, style, ctx);
}

Button* button(const std::string& label, Kind kind, std::function<void()> onClick)
{
    return new Button(label, kind, std::move(onClick));
}

void enable(Button* b, bool on)
{
    if (b)
        b->setEnabled(on);
}

Check::Check(const std::string& lbl, bool on, std::function<void(bool)> cb)
    : Pressable(), checked(on), onChange(std::move(cb))
{
    setAxis(brls::Axis::ROW);
    setAlignItems(brls::AlignItems::CENTER);
    setAlignSelf(brls::AlignSelf::FLEX_START);
    setHeight(CONTROL_HEIGHT);
    setPadding(0.0f, gap::s, 0.0f, 18.0f + gap::s + 2.0f);

    auto* t = text(lbl, size::body, color::text(), Face::Regular);
    t->setSingleLine(true);
    addView(t);

    setOnClick([this]() {
        checked = !checked;
        auto fn = onChange;
        if (fn)
            fn(checked);
    });
}

void Check::setChecked(bool on)
{
    checked = on;
}

void Check::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
                 brls::FrameContext* ctx)
{
    bool hov = enabled && hovered(this);
    float bx = x + 1.0f;
    float by = y + std::floor((height - 18.0f) / 2.0f);

    nvgBeginPath(vg);
    nvgRoundedRect(vg, bx, by, 18.0f, 18.0f, 4.0f);
    if (checked)
    {
        nvgFillColor(vg, a(hov ? color::accentHover() : color::accent()));
        nvgFill(vg);
        drawGlyph(vg, glyph::TICK, bx + 9.0f, by + 9.0f, 16.0f, a(color::onAccent()));
    }
    else
    {
        nvgFillColor(vg, a(hov ? nvgRGB(48, 58, 64) : color::field()));
        nvgFill(vg);
        nvgStrokeColor(vg, a(hov ? nvgRGB(86, 98, 106) : nvgRGB(70, 82, 90)));
        nvgStrokeWidth(vg, 1.0f);
        nvgStroke(vg);
    }

    Pressable::draw(vg, x, y, width, height, style, ctx);

    if (isFocused() && focusVisible())
        drawFocusRing(vg, x - 3.0f, y + 2.0f, width + 3.0f, height - 4.0f, CONTROL_RADIUS);
}

Row::Row(std::function<void()> cb) : Pressable(std::move(cb))
{
    setAxis(brls::Axis::ROW);
    setAlignItems(brls::AlignItems::CENTER);
}

void Row::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
               brls::FrameContext* ctx)
{
    if (enabled && (pressed || hovered(this)))
    {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, CONTROL_RADIUS);
        nvgFillColor(vg, a(pressed ? nvgRGBA(255, 255, 255, 18) : color::hover()));
        nvgFill(vg);
    }
    Pressable::draw(vg, x, y, width, height, style, ctx);
    if (isFocused() && focusVisible())
        drawFocusRing(vg, x + 1.0f, y + 1.0f, width - 2.0f, height - 2.0f, CONTROL_RADIUS);
}

TextField::TextField(const std::string& ph) : placeholder(ph)
{
    setFocusable(true);
    setHideHighlight(true);
    setHideClickAnimation(true);
    setHeight(CONTROL_HEIGHT);
    setGrow(1.0f);
    setShrink(1.0f);
    setMinWidth(0.0f);

    addGestureRecognizer(new brls::TapGestureRecognizer(
        [this](brls::TapGestureStatus st, brls::Sound* snd) {
            if (snd)
                *snd = brls::SOUND_NONE;
            if (st.state == brls::GestureState::END)
                beginEdit(st.position.x);
        }));
}

TextField::~TextField()
{
    if (g_editing == this)
    {
        g_editing = nullptr;
        SDL_StopTextInput();
    }
}

void TextField::setText(const std::string& v)
{
    if (isEditing())
        return;
    value = v;
    caret = value.size();
}

void TextField::setSecret(bool s)
{
    secret = s;
}

void TextField::setPlaceholder(const std::string& t)
{
    placeholder = t;
}

void TextField::onCommit(std::function<void(const std::string&)> f)
{
    commit = std::move(f);
}

void TextField::onEnter(std::function<void()> f)
{
    enter = std::move(f);
}

void TextField::setEnabled(bool on)
{
    enabled = on;
    setAlpha(on ? 1.0f : 0.4f);
    if (!on && isEditing())
        endEdit(true);
}

bool TextField::isEditing() const
{
    return g_editing == this;
}

std::string TextField::shown() const
{
    if (!secret)
        return value;
    auto offs = utf8Offsets(value);
    std::string dots;
    dots.reserve((offs.size() - 1) * 3);
    for (size_t i = 0; i + 1 < offs.size(); ++i)
        dots += "\u2022";
    return dots;
}

size_t TextField::caretFromX(float clickX)
{
    NVGcontext* vg = brls::Application::getNVGContext();
    if (!vg)
        return value.size();
    std::string disp = shown();
    auto rawOffs     = utf8Offsets(value);
    auto dispOffs    = utf8Offsets(disp);
    float target     = clickX - (lastX + 10.0f) + scroll;

    nvgSave(vg);
    nvgFontFaceId(vg, fontId(Face::Regular));
    nvgFontSize(vg, size::body);
    float prevW = 0.0f;
    for (size_t i = 1; i < dispOffs.size(); ++i)
    {
        float curW = nvgTextBounds(vg, 0, 0, disp.c_str(), disp.c_str() + dispOffs[i], nullptr);
        if (target < (prevW + curW) * 0.5f)
        {
            nvgRestore(vg);
            return rawOffs[i - 1];
        }
        prevW = curW;
    }
    nvgRestore(vg);
    return value.size();
}

void TextField::beginEdit(float clickX)
{
    if (!enabled)
        return;
    if (g_editing && g_editing != this)
        g_editing->endEdit(true);
    before    = value;
    g_editing = this;
    SDL_StartTextInput();
    brls::Application::giveFocus(this);
    if (clickX < 0.0f)
    {
        selectAll = !value.empty();
        caret     = value.size();
    }
    else
    {
        selectAll = false;
        caret     = caretFromX(clickX);
    }
    g_blinkStart = nowSeconds();
}

void TextField::endEdit(bool keep)
{
    if (g_editing != this)
        return;
    g_editing = nullptr;
    SDL_StopTextInput();
    selectAll = false;
    scroll    = 0.0f;
    if (!keep)
    {
        value = before;
        caret = value.size();
        return;
    }
    if (value != before && commit)
    {
        std::string v = value;
        auto fn       = commit;
        brls::sync([fn, v]() { fn(v); });
    }
}

void TextField::handleText(const char* utf8)
{
    if (!utf8 || !utf8[0])
        return;
    if (selectAll)
    {
        value.clear();
        caret     = 0;
        selectAll = false;
    }
    value.insert(caret, utf8);
    caret += std::strlen(utf8);
    g_blinkStart = nowSeconds();
}

bool TextField::handleKey(const SDL_Event& e)
{
    g_blinkStart    = nowSeconds();
    SDL_Keycode sym = e.key.keysym.sym;
    bool ctrl       = (e.key.keysym.mod & (KMOD_CTRL | KMOD_GUI)) != 0;
    bool shift      = (e.key.keysym.mod & KMOD_SHIFT) != 0;

    if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER)
    {
        auto fn = enter;
        endEdit(true);
        if (fn)
            brls::sync([fn]() { fn(); });
        return true;
    }
    if (sym == SDLK_ESCAPE)
    {
        endEdit(false);
        return true;
    }
    if (sym == SDLK_TAB)
    {
        endEdit(true);
        g_focusVisible = true;
        moveFocus(shift ? -1 : 1);
        return true;
    }
    if (sym == SDLK_BACKSPACE)
    {
        if (selectAll)
        {
            value.clear();
            caret     = 0;
            selectAll = false;
        }
        else if (caret > 0)
        {
            size_t prev = utf8Prev(value, caret);
            value.erase(prev, caret - prev);
            caret = prev;
        }
        return true;
    }
    if (sym == SDLK_DELETE)
    {
        if (selectAll)
        {
            value.clear();
            caret     = 0;
            selectAll = false;
        }
        else if (caret < value.size())
        {
            size_t next = utf8Next(value, caret);
            value.erase(caret, next - caret);
        }
        return true;
    }
    if (sym == SDLK_LEFT)
    {
        caret     = selectAll ? 0 : utf8Prev(value, caret);
        selectAll = false;
        return true;
    }
    if (sym == SDLK_RIGHT)
    {
        caret     = selectAll ? value.size() : utf8Next(value, caret);
        selectAll = false;
        return true;
    }
    if (sym == SDLK_HOME)
    {
        caret     = 0;
        selectAll = false;
        return true;
    }
    if (sym == SDLK_END)
    {
        caret     = value.size();
        selectAll = false;
        return true;
    }
    if (ctrl && sym == SDLK_a)
    {
        selectAll = !value.empty();
        caret     = value.size();
        return true;
    }
    if (ctrl && (sym == SDLK_c || sym == SDLK_x) && !secret)
    {
        SDL_SetClipboardText(value.c_str());
        if (sym == SDLK_x)
        {
            value.clear();
            caret     = 0;
            selectAll = false;
        }
        return true;
    }
    if (ctrl && sym == SDLK_v)
    {
        if (char* clip = SDL_GetClipboardText())
        {
            std::string cleaned;
            for (const char* p = clip; *p; ++p)
            {
                if (*p != '\r' && *p != '\n')
                    cleaned.push_back(*p);
            }
            SDL_free(clip);
            handleText(cleaned.c_str());
        }
        return true;
    }
    return false;
}

void TextField::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style,
                     brls::FrameContext*)
{
    lastX = x;
    lastW = width;

    bool editing = isEditing();
    bool hov     = enabled && hovered(this);

    nvgBeginPath(vg);
    nvgRoundedRect(vg, x, y, width, height, CONTROL_RADIUS);
    nvgFillColor(vg, a(nvgRGB(17, 21, 24)));
    nvgFill(vg);

    nvgBeginPath(vg);
    nvgRoundedRect(vg, x + 0.5f, y + 0.5f, width - 1.0f, height - 1.0f, CONTROL_RADIUS);
    nvgStrokeColor(vg, a(editing ? color::accent() : (hov ? nvgRGB(70, 82, 89) : color::line())));
    nvgStrokeWidth(vg, editing ? 1.5f : 1.0f);
    nvgStroke(vg);

    nvgSave(vg);
    nvgIntersectScissor(vg, x + 8.0f, y, std::max(0.0f, width - 16.0f), height);
    nvgFontFaceId(vg, fontId(Face::Regular));
    nvgFontSize(vg, size::body);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);

    float innerW = std::max(0.0f, width - 20.0f);
    float midY   = y + height / 2.0f;

    if (!editing && !secret && !value.empty())
    {
        std::string s = fitMiddle(vg, homeShort(value), innerW);
        nvgFillColor(vg, a(color::text()));
        nvgText(vg, x + 10.0f, midY, s.c_str(), nullptr);
    }
    else if (!editing && value.empty())
    {
        nvgFillColor(vg, a(color::text3()));
        nvgText(vg, x + 10.0f, midY, placeholder.c_str(), nullptr);
    }
    else
    {
        std::string disp = shown();
        auto rawOffs     = utf8Offsets(value);
        auto dispOffs    = utf8Offsets(disp);
        size_t cpIdx     = 0;
        for (size_t i = 0; i < rawOffs.size(); ++i)
        {
            if (rawOffs[i] >= caret)
            {
                cpIdx = i;
                break;
            }
        }
        size_t dispCaret = dispOffs[std::min(cpIdx, dispOffs.size() - 1)];
        float caretW     = nvgTextBounds(vg, 0, 0, disp.c_str(), disp.c_str() + dispCaret, nullptr);
        if (caretW - scroll > innerW)
            scroll = caretW - innerW;
        if (caretW < scroll)
            scroll = caretW;
        scroll = std::max(0.0f, scroll);

        float tx = x + 10.0f - scroll;
        if (selectAll && !disp.empty())
        {
            float fullW = nvgTextBounds(vg, 0, 0, disp.c_str(), nullptr, nullptr);
            nvgBeginPath(vg);
            nvgRect(vg, tx, midY - 10.0f, fullW, 20.0f);
            nvgFillColor(vg, a(color::alpha(color::accent(), 0.35f)));
            nvgFill(vg);
        }
        nvgFillColor(vg, a(color::text()));
        nvgText(vg, tx, midY, disp.c_str(), nullptr);

        if (editing && !selectAll && std::fmod(nowSeconds() - g_blinkStart, 1.0) < 0.6)
        {
            nvgBeginPath(vg);
            nvgRect(vg, tx + caretW, midY - 9.0f, 1.5f, 18.0f);
            nvgFillColor(vg, a(color::text()));
            nvgFill(vg);
        }
    }
    nvgRestore(vg);

    if (editing)
    {
        SDL_Rect rect{static_cast<int>(x), static_cast<int>(y), static_cast<int>(width),
                      static_cast<int>(height)};
        SDL_SetTextInputRect(&rect);
    }

    if (isFocused() && focusVisible() && !editing)
        drawFocusRing(vg, x, y, width, height, CONTROL_RADIUS);
}

PathField pathField(const std::string& placeholder,
                    std::function<void(std::function<void(const std::string&)>)> pick,
                    std::function<void(const std::string&)> commit)
{
    auto* box   = hbox();
    auto* field = new TextField(placeholder);
    field->onCommit(commit);
    box->addView(field);

    auto* browse = button("Browse\u2026", Kind::Secondary, [pick, commit]() {
        if (pick)
            pick([commit](const std::string& path) {
                if (!path.empty() && commit)
                    commit(path);
            });
    });
    browse->setMarginLeft(gap::s);
    box->addView(browse);
    return {box, field, browse};
}

ProgressBar::ProgressBar()
{
    setHeight(6.0f);
    setGrow(1.0f);
}

void ProgressBar::setFraction(float f)
{
    fraction = f;
}

void ProgressBar::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style,
                       brls::FrameContext*)
{
    drawProgressBarImpl(vg, x, y, width, height, fraction, getAlpha());
}

Segmented::Segmented(const std::vector<std::string>& labels, int ch,
                     std::function<void(int)> cb)
    : brls::Box(brls::Axis::ROW), chosen(ch), onChange(std::move(cb))
{
    setAlignItems(brls::AlignItems::CENTER);
    setAlignSelf(brls::AlignSelf::FLEX_START);
    setBackgroundColor(nvgRGB(17, 21, 24));
    setBorderColor(color::line());
    setBorderThickness(1.0f);
    setCornerRadius(CONTROL_RADIUS + 2.0f);
    setPadding(3.0f, 3.0f, 3.0f, 3.0f);

    float widest = 0.0f;
    if (NVGcontext* vg = brls::Application::getNVGContext())
    {
        nvgSave(vg);
        nvgFontFaceId(vg, fontId(Face::Regular));
        nvgFontSize(vg, size::body);
        for (const auto& l : labels)
            widest = std::max(widest, nvgTextBounds(vg, 0, 0, l.c_str(), nullptr, nullptr));
        nvgRestore(vg);
    }
    float need = std::ceil(widest) + 2.0f * gap::m + 2.0f;
    float tabW = (need <= TAB_WIDTH) ? TAB_WIDTH : std::max(TAB_WIDTH_WIDE, need);

    for (size_t i = 0; i < labels.size(); ++i)
    {
        int idx  = static_cast<int>(i);
        auto* bt = new Button(labels[i], Kind::Ghost, [this, idx]() {
            if (idx == chosen)
                return;
            setChosen(idx);
            if (onChange)
                onChange(idx);
        });
        bt->fixed = false;
        bt->setWidth(tabW);
        bt->setHeight(CONTROL_HEIGHT - 6.0f);
        bt->setPadding(0.0f, gap::m, 0.0f, gap::m);
        bt->setMinWidth(0.0f);
        bt->label->setFace(Face::Regular);
        if (i > 0)
            bt->setMarginLeft(2.0f);
        bt->setSelected(idx == chosen);
        addView(bt);
        buttons.push_back(bt);
    }
}

void Segmented::setChosen(int i)
{
    chosen = i;
    for (size_t k = 0; k < buttons.size(); ++k)
        buttons[k]->setSelected(static_cast<int>(k) == i);
}

void Segmented::setEnabled(bool on)
{
    for (auto* b : buttons)
        b->setEnabled(on);
}

brls::Box* vbox()
{
    auto* b = new brls::Box(brls::Axis::COLUMN);
    b->setAlignItems(brls::AlignItems::STRETCH);
    return b;
}

brls::Box* hbox()
{
    auto* b = new brls::Box(brls::Axis::ROW);
    b->setAlignItems(brls::AlignItems::CENTER);
    return b;
}

brls::View* spacer()
{
    auto* b = new brls::Box();
    b->setGrow(1.0f);
    b->setShrink(1.0f);
    b->setMinWidth(0.0f);
    return b;
}

brls::Box* panel()
{
    auto* b = vbox();
    b->setBackgroundColor(color::panel());
    b->setBorderColor(color::line());
    b->setBorderThickness(1.0f);
    b->setCornerRadius(RADIUS);
    b->setPadding(gap::l, gap::xl, gap::l, gap::xl);
    return b;
}

brls::View* divider()
{
    auto* b = new brls::Box();
    b->setHeight(1.0f);
    b->setBackgroundColor(color::line());
    return b;
}

void add(brls::Box* box, brls::View* v, float before)
{
    if (!box->getChildren().empty() && before > 0.0f)
    {
        if (box->getAxis() == brls::Axis::ROW)
            v->setMarginLeft(before);
        else
            v->setMarginTop(before);
    }
    box->addView(v);
}

void clear(brls::Box* box, brls::View* keep)
{
    if (brls::View* cur = brls::Application::getCurrentFocus())
    {
        if (isDescendantOf(cur, box))
            brls::Application::giveFocus(keep ? keep : g_parkingFocus);
    }
    if (g_editing && isDescendantOf(g_editing, box))
        g_editing->endEdit(true);
    box->clearViews(true);
    g_tipTarget = nullptr;
}

Page page(bool stickToEnd, float maxWidth)
{
    auto* root = vbox();
    root->setGrow(1.0f);

    auto* header = new PageBody(maxWidth, gap::xl, gap::l, true);
    header->setShrink(0.0f);
    root->addView(header);

    auto* scroller = new DeskScroller(stickToEnd);
    auto* column   = new PageBody(maxWidth, gap::xl, 48.0f, false);
    scroller->setContentView(column);
    root->addView(scroller);

    return {root, header, column, scroller};
}

PageHead pageHead(brls::Box* header, const std::string& title, bool withMeta,
                  std::function<void()> back, const std::string& backTip)
{
    auto* r = hbox();
    r->setHeight(CONTROL_HEIGHT);

    brls::View* backBtn = nullptr;
    if (back)
    {
        auto* b = new Row(std::move(back));
        b->setWidth(CONTROL_HEIGHT);
        b->setHeight(CONTROL_HEIGHT);
        b->setJustifyContent(brls::JustifyContent::CENTER);
        b->setMarginLeft(-gap::s);
        b->setMarginRight(gap::xs);
        b->tip = backTip;
        b->addView(new Icon(glyph::BACK, 20.0f, color::text2()));
        r->addView(b);
        backBtn = b;
    }

    auto* ttl = pageTitle(title);
    ttl->setSingleLine(true);
    ttl->setShrink(1.0f);
    r->addView(ttl);
    r->addView(spacer());

    auto* actions = hbox();
    actions->setShrink(0.0f);
    r->addView(actions);
    header->addView(r);

    Text* meta = nullptr;
    if (withMeta)
    {
        meta = caption(" ");
        meta->setSingleLine(true);
        meta->setMarginTop(gap::xs);
        header->addView(meta);
    }

    return {backBtn, ttl, actions, meta};
}

Columns::Columns(float bp, float sw, float sg) : breakpoint(bp), sideWidth(sw), stackGap(sg)
{
    main = vbox();
    main->setMinWidth(0.0f);
    main->setShrink(1.0f);
    side = vbox();
    side->setMinWidth(0.0f);
    side->setShrink(0.0f);
    addView(main);
    addView(side);
    arrange(false);
}

void Columns::arrange(bool isWide)
{
    wide = isWide ? 1 : 0;
    if (isWide)
    {
        setAxis(brls::Axis::ROW);
        setAlignItems(brls::AlignItems::FLEX_START);
        main->setGrow(1.0f);
        side->setMarginTop(0.0f);
        side->setMarginLeft(gap::xl);
        if (sideWidth > 0.0f)
        {
            side->setGrow(0.0f);
            side->setWidth(sideWidth);
        }
        else
        {
            main->setWidth(0.0f);
            side->setWidth(0.0f);
            side->setGrow(1.0f);
        }
    }
    else
    {
        setAxis(brls::Axis::COLUMN);
        setAlignItems(brls::AlignItems::STRETCH);
        main->setGrow(0.0f);
        side->setGrow(0.0f);
        main->setWidth(brls::View::AUTO);
        side->setWidth(brls::View::AUTO);
        side->setMarginLeft(0.0f);
        side->setMarginTop(stackGap);
    }
}

void Columns::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
                   brls::FrameContext* ctx)
{
    int want = (width >= breakpoint) ? 1 : 0;
    if (want != wide)
        arrange(want != 0);
    brls::Box::draw(vg, x, y, width, height, style, ctx);
}

Stack::Stack() : brls::Box(brls::Axis::COLUMN)
{
    setAlignItems(brls::AlignItems::STRETCH);
}

void Stack::addPage(brls::View* v)
{
    if (!pages.empty())
    {
        v->setPositionType(brls::PositionType::ABSOLUTE);
        v->setPositionTop(0.0f);
        v->setPositionLeft(0.0f);
        v->setPositionRight(0.0f);
        v->setVisibility(brls::Visibility::INVISIBLE);
    }
    pages.push_back(v);
    addView(v);
}

void Stack::showPage(size_t i)
{
    for (size_t k = 0; k < pages.size(); ++k)
        pages[k]->setVisibility(k == i ? brls::Visibility::VISIBLE : brls::Visibility::INVISIBLE);
}

StatusLine::StatusLine(int l) : lines(std::max(1, l))
{
    setHeight(LINE_HEIGHT * lines);
    setShrink(0.0f);
    setMinWidth(0.0f);
}

void StatusLine::clear()
{
    value.clear();
    progress = false;
    tip.clear();
}

void StatusLine::setText(const std::string& t, NVGcolor c)
{
    value = t;
    std::replace(value.begin(), value.end(), '\n', ' ');
    textColor = c;
    progress  = false;
}

void StatusLine::setProgress(float f, const std::string& t)
{
    setText(t, color::text2());
    progress = true;
    fraction = f;
}

void StatusLine::draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style,
                      brls::FrameContext*)
{
    float tx = x;
    if (progress)
    {
        float bw = std::min(200.0f, std::floor(width / 3.0f));
        float by = y + std::floor((LINE_HEIGHT - 6.0f) / 2.0f);
        drawProgressBarImpl(vg, x, by, bw, 6.0f, fraction, getAlpha());
        tx = x + bw + gap::m;
    }

    if (value.empty())
    {
        tip.clear();
        return;
    }

    float maxW = std::max(0.0f, x + width - tx);
    nvgSave(vg);
    nvgFontFaceId(vg, fontId(Face::Regular));
    nvgFontSize(vg, size::body);
    nvgTextAlign(vg, NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE);
    nvgFillColor(vg, a(textColor));

    int maxRows = progress ? 1 : std::min(lines, 8);
    NVGtextRow rows[8];
    int nrows      = nvgTextBreakLines(vg, value.c_str(), nullptr, maxW, rows, maxRows);
    bool truncated = false;
    for (int i = 0; i < nrows; ++i)
    {
        float ry = y + i * LINE_HEIGHT + LINE_HEIGHT / 2.0f;
        if (i == maxRows - 1 && rows[i].next && *rows[i].next != '\0')
        {
            std::string rest(rows[i].start);
            std::string s = fitEnd(vg, rest, maxW);
            nvgText(vg, tx, ry, s.c_str(), nullptr);
            truncated = true;
        }
        else
        {
            nvgText(vg, tx, ry, rows[i].start, rows[i].end);
        }
    }
    nvgRestore(vg);
    tip = truncated ? value : std::string{};
}

void confirm(const std::string& title, const std::string& message, const std::string& yes,
             std::function<void()> onYes, bool danger, bool enterYes)
{
    openDialog(title, message, nullptr, 0.0f, "Cancel", {}, "", {}, yes,
               danger ? Kind::Danger : Kind::Primary, {}, std::move(onYes),
               danger ? false : enterYes);
}

void choose(const std::string& title, const std::string& message, const std::string& other,
            std::function<void()> onOther, const std::string& yes, std::function<void()> onYes)
{
    openDialog(title, message, nullptr, 0.0f, "Cancel", {}, other, std::move(onOther), yes,
               Kind::Primary, {}, std::move(onYes), true);
}

void alert(const std::string& title, const std::string& message)
{
    openDialog(title, message, nullptr, 0.0f, "", {}, "", {}, "OK", Kind::Primary, {}, {}, true);
}

void ask(const std::string& title, const std::string& message, const std::string& current,
         const std::string& ok, std::function<void(const std::string&)> done)
{
    auto* tf = new TextField();
    tf->setText(current);
    tf->setGrow(0.0f);
    tf->onEnter([]() { closeTopDialog(1); });

    auto captured = std::make_shared<std::string>();
    openDialog(
        title, message, tf, 0.0f, "Cancel", {}, "", {}, ok, Kind::Primary,
        [tf, captured]() { *captured = tf->getText(); },
        [done, captured]() {
            if (done)
                done(*captured);
        },
        true);
}

void form(const std::string& title, brls::View* content, float width, const std::string& yes,
          Kind yesKind, std::function<void()> collect, std::function<void()> onYes)
{
    openDialog(title, "", content, width, "Cancel", {}, "", {}, yes, yesKind, std::move(collect),
               std::move(onYes), yesKind != Kind::Danger);
}

} // namespace o2n::desk
